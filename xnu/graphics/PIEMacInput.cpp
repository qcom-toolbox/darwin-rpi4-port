// SPDX-License-Identifier: MIT
// IOHIDSystem as XNU 26.5's WindowServer needs it to start: the shared page with the cursor, and the calls that
// tell it about displays (boot-arg macgfx=1). Our own code; the calls and the page's layout are those of Apple's
// published IOHIDFamily-2238.120.5 (IOHIDUserClient.cpp, IOHIDShared.h). Below it, a keyboard and a mouse as
// IOHIDEventService: what the HID event system inside WindowServer reads its events from.
#include <IOKit/IOBSD.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOKitKeysPrivate.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOSharedDataQueue.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSUnserialize.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include "PIEMacSurface.h"

bool PIEInputUsage(uint32_t usage, int32_t value);      // for Drivers/usb/PIEUSBHID.cpp
void PIEInputSync();

struct EventSlot {
	int32_t next, sema;
	uint8_t event[88];
};

struct SharedPage {                                     // an EvOffsets, then an EvGlobals
	int32_t   globals, drivers;
	int32_t   cursorSema, eventNumber, buttons, eventFlags, clock;
	int16_t   cursor[2];
	int32_t   frame;
	int16_t   work[4], mouse[4];
	int32_t   version, size, lastFrame;
	int32_t   screenFixed[2], desktopFixed[2];      // 24.8
	uint32_t  reserved[27], bits;
	int32_t   movedMask, waitSema, lastSent, lastConsumed, waitUp;
	uint8_t   timedOut, waitEnabled, globalWaitEnabled, pad;
	int32_t   waitThreshold, head, tail, last;
	EventSlot queue[240];
};
static_assert(__builtin_offsetof(SharedPage, version) == 8 + 44);
static_assert(__builtin_offsetof(SharedPage, queue) == 8 + 224);
static_assert(sizeof(EventSlot) == 96);

class IOHIDSystem final : public IOService {
	OSDeclareDefaultStructors(IOHIDSystem)
public:
	bool start(IOService *provider) override;
	IOReturn setProperties(OSObject *properties) override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
	void clearPage();
	void moveCursor(int32_t x, int32_t y);          // 24.8
	IOBufferMemoryDescriptor *memory;
	SharedPage               *page;
	uint32_t                  displays;
};

class IOHIDUserClient final : public IOUserClient {
	OSDeclareDefaultStructors(IOHIDUserClient)
public:
	bool initWithTask(task_t, void *, UInt32, OSDictionary *) override;
	bool start(IOService *provider) override;
	IOReturn clientClose() override;
	void free() override;
	IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
	IOReturn registerNotificationPort(mach_port_t port, UInt32 type, UInt32 refCon) override;
	IOReturn setProperties(OSObject *properties) override;
	IOService *getService() override { return system; }
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
private:
	IOReturn method(uint32_t selector, IOExternalMethodArguments *a);
	IOHIDSystem       *system;
	IOSharedDataQueue *queue;
	IOLock            *gate;
	mach_port_t        port;
	uint32_t           kind, told;                  // kind 0: the server, 1: parameters, 3: the event queue
};

OSDefineMetaClassAndStructors(IOHIDSystem, IOService)
OSDefineMetaClassAndStructors(IOHIDUserClient, IOUserClient)

static constexpr uint32_t kQueueToken = 100;

bool
IOHIDSystem::start(IOService *provider)
{
	static constexpr uint32_t bytes = (sizeof(SharedPage) + 16383) & ~16383u;
	if (!IOService::start(provider)) {
		return false;
	}
	memory = IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared, bytes, 16384);
	// WindowServer asks for these before it serves HID events itself: a missing one makes it wait for itself.
	OSObject *defaults = OSUnserialize("{ HIDDefaultParameters = .true.; HIDClickTime = 500000000:64; HIDClickSpace = (3:32, 3:32);"
	    " HIDKeyRepeat = 83333333:64; HIDInitialKeyRepeat = 500000000:64; HIDPointerAcceleration = 45056:32;"
	    " HIDMouseAcceleration = 45056:32; HIDTrackpadAcceleration = 45056:32; HIDScrollAcceleration = 20480:32;"
	    " HIDMouseScrollAcceleration = 20480:32; HIDTrackpadScrollAcceleration = 20480:32; HIDPointerButtonMode = 2:32;"
	    " HIDF12EjectDelay = 250:32; HIDKeyboardEjectDelay = 0:32; HIDSlowKeysDelay = 0:32; HIDStickyKeysDisabled = 0:32;"
	    " HIDStickyKeysOn = 0:32; HIDStickyKeysShiftToggles = 0:32; HIDMouseKeysOptionToggles = 0:32; HIDFKeyMode = 0:32; }", nullptr);
	if (!memory || !defaults) {
		OSSafeReleaseNULL(defaults);
		return false;
	}
	page = static_cast<SharedPage *>(memory->getBytesNoCopy());
	clearPage();
	setProperty("HIDParameters", defaults);
	defaults->release();
	setName("IOHIDSystem");
	registerService();
	return true;
}

void
IOHIDSystem::clearPage()
{
	bzero(page, memory->getLength());
	page->globals = 8;
	page->version = 4;
	page->size = sizeof(SharedPage) - 8;
	page->waitEnabled = page->globalWaitEnabled = 1;
	page->lastFrame = 7;
	page->waitThreshold = 72;
	page->eventNumber = 13;
	for (unsigned i = 0; i < 240; i++) {
		page->queue[i].next = (i + 1) % 240;
	}
	page->head = page->tail = 1;
}

void
IOHIDSystem::moveCursor(int32_t x, int32_t y)
{
	page->screenFixed[0] = page->desktopFixed[0] = x;
	page->screenFixed[1] = page->desktopFixed[1] = y;
	page->cursor[0] = int16_t(x >> 8);
	page->cursor[1] = int16_t(y >> 8);
}

IOReturn
IOHIDSystem::setProperties(OSObject *properties)        // key repeat, tracking speed ...: kept, not used
{
	OSDictionary *d = OSDynamicCast(OSDictionary, properties);
	OSObject *o = copyProperty("HIDParameters");
	OSDictionary *have = OSDynamicCast(OSDictionary, o), *all = have ? OSDictionary::withDictionary(have) : nullptr;
	bool ok = d && all && all->merge(d) && all->getCount() < 256 && setProperty("HIDParameters", all);
	OSSafeReleaseNULL(all);
	OSSafeReleaseNULL(o);
	return ok ? kIOReturnSuccess : kIOReturnBadArgument;
}

bool
IOHIDUserClient::initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties)
{
	const char *right = type == 0 ? "com.apple.hid.system.server-access" : type == 3 ? "com.apple.hid.system.user-access-service" : nullptr;
	if (!IOUserClient::initWithTask(task, security, type, properties) || (type != 0 && type != 1 && type != 3)) {
		return false;
	}
	if (right && !IOTaskHasEntitlement(task, right)) {
		IOLog("PIEInput: pid %d may not open type %u\n", proc_selfpid(), unsigned(type));
		return false;
	}
	kind = type;
	gate = IOLockAlloc();
	return gate;
}

bool
IOHIDUserClient::start(IOService *provider)
{
	system = OSDynamicCast(IOHIDSystem, provider);
	if (!system || !IOUserClient::start(provider)) {
		return false;
	}
	setProperty(kIOUserClientDefaultLockingKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSetPropertiesKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSingleThreadExternalMethodKey, kOSBooleanFalse);
	return true;
}

IOReturn
IOHIDUserClient::clientClose()
{
	terminate();
	return kIOReturnSuccess;
}

void
IOHIDUserClient::free()
{
	if (queue) {
		queue->setNotificationPort(MACH_PORT_NULL);
		queue->release();
	}
	if (port) {
		releaseNotificationPort(port);
	}
	if (gate) {
		IOLockFree(gate);
	}
	IOUserClient::free();
}

IOReturn
IOHIDUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **out)
{
	IOLockLock(gate);
	IOMemoryDescriptor *m = nullptr;
	if (kind == 0 && type == 0) {
		m = system->memory;
		m->retain();
	} else if (kind == 3 && type == kQueueToken && queue) {
		m = queue->getMemoryDescriptor();       // retained for us
	}
	IOLockUnlock(gate);
	*options = 0;
	*out = m;
	return m ? kIOReturnSuccess : kIOReturnBadArgument;
}

IOReturn
IOHIDUserClient::registerNotificationPort(mach_port_t p, UInt32, UInt32)
{
	IOLockLock(gate);
	mach_port_t old = port;
	port = p;
	if (queue) {
		queue->setNotificationPort(port);
	}
	IOLockUnlock(gate);
	if (old) {
		releaseNotificationPort(old);
	}
	return kIOReturnSuccess;
}

IOReturn
IOHIDUserClient::setProperties(OSObject *properties)
{
	return system->setProperties(properties);
}

IOReturn
IOHIDUserClient::method(uint32_t selector, IOExternalMethodArguments *a)
{
	const uint64_t *in = a->scalarInput;
	uint32_t ni = a->scalarInputCount, no = a->scalarOutputCount;
	SharedPage *p = system->page;
	if (kind == 3) {
		switch (selector) {
		case 0:
			if (ni < 2 || no < 1 || in[0] || !in[1] || in[1] > (1u << 20)) {
				return kIOReturnBadArgument;
			}
			if (!queue && !(queue = IOSharedDataQueue::withCapacity(uint32_t(in[1])))) {
				return kIOReturnNoMemory;
			}
			if (port) {
				queue->setNotificationPort(port);
			}
			a->scalarOutput[0] = kQueueToken;
			return kIOReturnSuccess;
		case 1:                                 // it goes with the connection
		case 2:
			return kIOReturnSuccess;
		}
		return kIOReturnUnsupported;
	}
	if (kind == 1 && selector < 3) {
		return kIOReturnUnsupported;
	}
	switch (selector) {
	case 0:
		system->clearPage();
		return kIOReturnSuccess;
	case 1: case 2: case 11:
		return kIOReturnSuccess;
	case 3:                                         // an event to pass on: only the position is used
		return kIOReturnSuccess;
	case 4: {                                       // x, y in 24.8
		int32_t at[2];
		if (a->structureInputSize < sizeof(at)) {
			return kIOReturnBadArgument;
		}
		bcopy(a->structureInput, at, sizeof(at));
		system->moveCursor(at[0], at[1]);
		return kIOReturnSuccess;
	}
	case 5:
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		a->scalarOutput[0] = 0;
		return kind == 1 ? kIOReturnSuccess : kIOReturnUnsupported;
	case 6:
		if (kind == 0) {                        // the desktop's edges
			if (a->structureInputSize < sizeof(p->work)) {
				return kIOReturnBadArgument;
			}
			bcopy(a->structureInput, p->work, sizeof(p->work));
			return kIOReturnSuccess;
		}
		return kIOReturnBadArgument;
	case 7:
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		a->scalarOutput[0] = 256 + __atomic_fetch_add(&system->displays, 1, __ATOMIC_RELAXED) % 32;
		return kIOReturnSuccess;
	case 8: case 9: case 12:
		return kIOReturnSuccess;
	case 10:
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		a->scalarOutput[0] = 1;                 // the user is active
		return kIOReturnSuccess;
	}
	return kIOReturnUnsupported;
}

IOReturn
IOHIDUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
	IOLockLock(gate);
	IOReturn ret = method(selector, a);
	bool first = selector < 32 && !(told >> selector & 1);
	if (first) {
		told |= 1u << selector;
	}
	IOLockUnlock(gate);
	if (first && kind != 1) {
		IOLog("PIEInput: pid %d, type %u: call %u (%u numbers, %u bytes): 0x%x\n", proc_selfpid(), kind, selector,
		    a->scalarInputCount, a->structureInputSize, ret);
	}
	return ret;
}

IOReturn
IOHIDSystem::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	auto c = OSTypeAlloc(IOHIDUserClient);
	if (!c) {
		return kIOReturnNoMemory;
	}
	if (!c->initWithTask(task, security, type, properties)) {
		c->release();
		return kIOReturnNotPermitted;
	}
	if (!c->attach(this)) {
		c->release();
		return kIOReturnNoMemory;
	}
	if (!c->start(this)) {
		c->detach(this);
		c->release();
		return kIOReturnNotReady;
	}
	*handler = c;
	return kIOReturnSuccess;
}

// ---- Keyboard and mouse ----
// Service, user client and queue element as in Apple's IOHIDFamily-2238.120.5 (IOHIDEventService.cpp,
// IOHIDEventServiceUserClient.cpp, IOHIDEventData.h). The payloads are not in the published headers: they are what
// IOHIDEventCreateKeyboardEvent, ...RelativePointerEvent, ...ButtonEvent and ...ScrollEvent of XNU 26.5 build.

struct __attribute__((packed, aligned(4))) QueueElement {
	uint64_t time, sender;
	uint32_t options, attributes, count;
};
struct EventHead { uint32_t size, type, options; uint8_t depth, pad[3]; };
struct KeyEvent { EventHead head; uint16_t page, usage; uint32_t down, flags; uint8_t presses, pad[3]; };
struct ButtonEvent { EventHead head; uint32_t mask; int32_t pressure; uint8_t number, clicks, pad[2]; uint32_t down; };
struct ScrollEvent { EventHead head; int32_t x, y, z; };               // 16.16
struct PointerEvent { EventHead head; uint64_t x, y, z; uint32_t buttons, pad; };      // IEEE doubles
struct PointerEvent12 { EventHead head; int32_t x, y, z; uint32_t buttons; };          // XNU 12: 16.16; the others are the same there
static_assert(sizeof(QueueElement) == 28 && sizeof(KeyEvent) == 0x20 && sizeof(ButtonEvent) == 0x20);
static_assert(sizeof(PointerEvent) == 0x30 && sizeof(PointerEvent12) == 0x20 && sizeof(ScrollEvent) == 0x1c);
extern "C" bool pie_macos12;                            // osfmk/ipc/ipc_policy.c, xnu/patches/0021
enum { kEventButton = 2, kEventKey = 3, kEventScroll = 6, kEventPointer = 17, kAbsolute = 1 };

class IOHIDEventService final : public IOService {
	OSDeclareDefaultStructors(IOHIDEventService)
public:
	bool setup(IOService *provider, bool keyboard);
	IOReturn setProperties(OSObject *properties) override;
	using IOService::callPlatformFunction;
	IOReturn callPlatformFunction(const OSSymbol *, bool, void *, void *, void *, void *) override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
};

class IOHIDEventServiceUserClient final : public IOUserClient {
	OSDeclareDefaultStructors(IOHIDEventServiceUserClient)
public:
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	IOReturn clientClose() override;
	void free() override;
	IOService *getService() override { return service; }
	IOReturn setProperties(OSObject *properties) override { return service->setProperties(properties); }
	IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
	IOReturn registerNotificationPort(mach_port_t port, UInt32 type, UInt32 refCon) override;
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
	IOHIDEventService *service;
	IOSharedDataQueue *queue;
	bool               open;
};

OSDefineMetaClassAndStructors(IOHIDEventService, IOService)
OSDefineMetaClassAndStructors(IOHIDEventServiceUserClient, IOUserClient)

static IOLock *gInputLock;                              // everything below, and the clients' queue and open
static IOHIDEventService *gKeyboard, *gMouse;
static IOHIDEventServiceUserClient *gKeyboardClient, *gMouseClient;
static uint8_t gDown[256];                              // keys of usage page 7
static struct { int32_t x, y, wheel; uint32_t buttons, sent; } gPointer;

bool
IOHIDEventService::setup(IOService *provider, bool keyboard)
{
	OSObject *p = OSUnserialize(keyboard ?
	    "{ PrimaryUsagePage = 1:32; PrimaryUsage = 6:32; DeviceUsagePairs = ({ DeviceUsagePage = 1:32; DeviceUsage = 6:32; });"
	    " Product = \"Pi 4 USB keyboard\"; LocationID = 1:32; HIDVirtualDevice = .false.;"
	    " Transport = \"USB\"; VendorID = 0:32; ProductID = 1:32; HIDServiceSupport = .true.;"
	    " IOCFPlugInTypes = { \"7DDEECA8-A7B4-11DA-8A0E-0014519758EF\" = \"IOHIDFamily.kext/Contents/PlugIns/IOHIDLib.plugin\"; }; }" :
	    "{ PrimaryUsagePage = 1:32; PrimaryUsage = 2:32; DeviceUsagePairs = ({ DeviceUsagePage = 1:32; DeviceUsage = 2:32; });"
	    " Product = \"Pi 4 USB mouse\"; LocationID = 2:32; HIDVirtualDevice = .false.; HIDPointerButtonCount = 3:32;"
	    " HIDPointerResolution = 26214400:32; HIDScrollResolution = 589824:32; HIDPointerAccelerationType = \"HIDMouseAcceleration\";"
	    " HIDScrollAccelerationType = \"HIDMouseScrollAcceleration\";"
	    " Transport = \"USB\"; VendorID = 0:32; ProductID = 2:32; HIDServiceSupport = .true.;"
	    " IOCFPlugInTypes = { \"7DDEECA8-A7B4-11DA-8A0E-0014519758EF\" = \"IOHIDFamily.kext/Contents/PlugIns/IOHIDLib.plugin\"; }; }",
	    nullptr);
	OSDictionary *d = OSDynamicCast(OSDictionary, p);
	bool ok = d && init(d) && attach(provider);
	OSSafeReleaseNULL(p);
	if (ok) {
		registerService();
	}
	return ok;
}

IOReturn
IOHIDEventService::setProperties(OSObject *properties)  // kept, not used
{
	OSDictionary *d = OSDynamicCast(OSDictionary, properties);
	if (!d || d->getCount() > 64) {
		return kIOReturnBadArgument;
	}
	OSObject *o = copyProperty("HIDEventServiceProperties");
	OSDictionary *have = OSDynamicCast(OSDictionary, o);
	OSDictionary *all = have ? OSDictionary::withDictionary(have) : OSDictionary::withCapacity(8);
	bool ok = all && all->merge(d) && all->getCount() < 256 && setProperty("HIDEventServiceProperties", all);
	OSSafeReleaseNULL(all);
	OSSafeReleaseNULL(o);
	return ok ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn
IOHIDEventService::newUserClient(task_t task, void *id, UInt32 type, OSDictionary *, IOUserClient **out)
{
	// It delivers every key press, passwords too.
	if (!IOTaskHasEntitlement(task, "com.apple.hid.system.user-access-service")) {
		return kIOReturnNotPrivileged;
	}
	auto c = OSTypeAlloc(IOHIDEventServiceUserClient);
	if (!c || !c->initWithTask(task, id, type, nullptr) || !c->attach(this)) {
		OSSafeReleaseNULL(c);
		return kIOReturnNoMemory;
	}
	if (!c->start(this)) {
		c->detach(this);
		c->release();
		return kIOReturnNoMemory;
	}
	*out = c;
	return kIOReturnSuccess;
}

bool
IOHIDEventServiceUserClient::start(IOService *provider)
{
	service = OSDynamicCast(IOHIDEventService, provider);
	queue = IOSharedDataQueue::withCapacity(16384);
	setProperty(kIOUserClientDefaultLockingKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSetPropertiesKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSingleThreadExternalMethodKey, kOSBooleanTrue);
	setProperty(kIOUserClientEntitlementsKey, kOSBooleanFalse);     // checked in newUserClient
	return service && queue && IOUserClient::start(provider);
}

void
IOHIDEventServiceUserClient::stop(IOService *provider)
{
	IOLockLock(gInputLock);
	open = false;
	if (gKeyboardClient == this) {
		gKeyboardClient = nullptr;
	}
	if (gMouseClient == this) {
		gMouseClient = nullptr;
	}
	IOLockUnlock(gInputLock);
	IOUserClient::stop(provider);
}

IOReturn
IOHIDEventServiceUserClient::clientClose()
{
	terminate();
	return kIOReturnSuccess;
}

void
IOHIDEventServiceUserClient::free()
{
	OSSafeReleaseNULL(queue);
	IOUserClient::free();
}

IOReturn
IOHIDEventServiceUserClient::clientMemoryForType(UInt32, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	*options = 0;
	*memory = queue->getMemoryDescriptor();         // a new reference
	return *memory ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn
IOHIDEventServiceUserClient::registerNotificationPort(mach_port_t port, UInt32, UInt32)
{
	IOLockLock(gInputLock);
	queue->setNotificationPort(port);
	IOLockUnlock(gInputLock);
	return kIOReturnSuccess;
}

IOReturn
IOHIDEventServiceUserClient::externalMethod(uint32_t call, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
	auto &slot = service == gKeyboard ? gKeyboardClient : gMouseClient;
	IOReturn ret = kIOReturnUnsupported;
	IOLockLock(gInputLock);
	if (call == 0 && a->scalarInputCount == 1) {            // open
		ret = !slot || slot == this ? kIOReturnSuccess : kIOReturnExclusiveAccess;
		if (ret == kIOReturnSuccess && !isInactive()) {
			slot = this;
			open = true;
		}
	} else if (call == 1) {                                 // close
		open = false;
		slot = slot == this ? nullptr : slot;
		ret = kIOReturnSuccess;
	} else if (call == 3) {                                 // set an element: the keyboard's lights, not done
		ret = kIOReturnSuccess;
	}
	IOLockUnlock(gInputLock);
	IOLog("PIEInput: %s service, pid %d: call %u: %#x\n", service == gKeyboard ? "keyboard" : "mouse", proc_selfpid(), call, ret);
	return ret;
}

// An integer as an IEEE double (the kernel does not use the floating-point registers).
static uint64_t
asDouble(int32_t v)
{
	if (!v) {
		return 0;
	}
	uint64_t m = v < 0 ? -int64_t(v) : v, e = 63 - __builtin_clzll(m);
	return (v < 0 ? 1ull << 63 : 0) | (1023 + e) << 52 | ((m << (52 - e)) & ((1ull << 52) - 1));
}

static QueueElement
element(IOService *s, uint64_t now, uint32_t count, uint32_t options)
{
	QueueElement q = { now, s->getRegistryEntryID(), options, 0, count };
	return q;
}

// From the USB driver: a usage has this value now (keys: 0 or 1; mouse axes: how far). Returns true when XNU
// takes the event, so that the text console does not get it as well.
bool
PIEInputUsage(uint32_t usage, int32_t value)
{
	uint16_t page = usage >> 16, id = uint16_t(usage);
	bool taken = false;
	if (!gInputLock) {
		return false;
	}
	IOLockLock(gInputLock);
	if (page == 7 && id < 256) {
		taken = gKeyboardClient && gKeyboardClient->open;
		if (gDown[id] != (value != 0)) {
			gDown[id] = value != 0;
			if (taken) {
				struct __attribute__((packed)) { QueueElement q; KeyEvent e; } m = {};
				m.q = element(gKeyboard, mach_absolute_time(), 1, kAbsolute);
				m.e.head.size = sizeof(m.e);
				m.e.head.type = kEventKey;
				m.e.head.options = kAbsolute;
				m.e.page = page;
				m.e.usage = id;
				m.e.down = value != 0;
				m.e.presses = 1;
				gKeyboardClient->queue->enqueue(&m, sizeof(m));
			}
		}
	} else if ((page == 1 && (id == 0x30 || id == 0x31 || id == 0x38)) || (page == 9 && id >= 1 && id <= 8)) {
		taken = gMouseClient && gMouseClient->open;
		if (page == 9) {
			uint32_t bit = 1u << (id - 1);
			gPointer.buttons = value ? gPointer.buttons | bit : gPointer.buttons & ~bit;
		} else {
			(id == 0x30 ? gPointer.x : id == 0x31 ? gPointer.y : gPointer.wheel) += value;
		}
	}
	IOLockUnlock(gInputLock);
	return taken;
}

// The end of a USB report: the mouse's axes and buttons as one event, with one child per button that changed.
void
PIEInputSync()
{
	struct __attribute__((packed)) Button { QueueElement q; ButtonEvent e; } buttons[8] = {};
	uint8_t m[sizeof(QueueElement) + sizeof(PointerEvent) + sizeof(buttons)];
	struct __attribute__((packed)) { QueueElement q; ScrollEvent e; } w = {};
	if (!gInputLock) {
		return;
	}
	IOLockLock(gInputLock);
	auto p = gPointer;
	uint32_t changed = p.buttons ^ p.sent, n = 0;
	gPointer = { 0, 0, 0, p.buttons, p.buttons };
	if (gMouseClient && gMouseClient->open) {
		uint64_t now = mach_absolute_time();
		if (p.x || p.y || changed) {
			for (uint32_t i = 0; i < 8; i++) {
				if (changed >> i & 1) {
					auto &b = buttons[n++];
					uint32_t down = p.buttons >> i & 1;
					b.q = element(gMouse, now, 1, kAbsolute);
					b.e.head.size = sizeof(b.e);
					b.e.head.type = kEventButton;
					b.e.head.options = kAbsolute;
					b.e.head.depth = 1;
					b.e.mask = p.buttons;
					b.e.pressure = down ? 0x10000 : 0;
					b.e.number = uint8_t(i + 1);
					b.e.clicks = 1;
					b.e.down = down;
				}
			}
			PointerEvent e = {};
			PointerEvent12 old = {};
			uint32_t size = pie_macos12 ? sizeof(old) : sizeof(e), at = 0;
			auto add = [&](const void *part, size_t length) { bcopy(part, m + at, length); at += uint32_t(length); };
			e.head.size = old.head.size = size;
			e.head.type = old.head.type = kEventPointer;
			e.x = asDouble(p.x);
			e.y = asDouble(p.y);
			old.x = p.x * 65536;
			old.y = p.y * 65536;
			e.buttons = old.buttons = p.buttons;
			QueueElement q = element(gMouse, now, 1 + n, 0);
			add(&q, sizeof(q));
			add(pie_macos12 ? static_cast<const void *>(&old) : &e, size);
			add(buttons, n * sizeof(buttons[0]));
			gMouseClient->queue->enqueue(m, at);
		}
		if (p.wheel) {
			w.q = element(gMouse, now, 1, 0);
			w.e.head.size = sizeof(w.e);
			w.e.head.type = kEventScroll;
			w.e.y = p.wheel << 16;
			gMouseClient->queue->enqueue(&w, sizeof(w));
		}
	}
	IOLockUnlock(gInputLock);
}

// The same two for drivers that are loaded later (kexts/PIEBluetooth: Bluetooth keyboards and mice), which find this service by its class.
IOReturn
IOHIDEventService::callPlatformFunction(const OSSymbol *name, bool wait, void *usage, void *value, void *p3, void *p4)
{
	if (name->isEqualTo("PIEInputUsage")) {
		return PIEInputUsage(uint32_t(uintptr_t(usage)), int32_t(intptr_t(value))) ? kIOReturnSuccess : kIOReturnNotOpen;
	}
	if (name->isEqualTo("PIEInputSync")) {
		PIEInputSync();
		return kIOReturnSuccess;
	}
	return IOService::callPlatformFunction(name, wait, usage, value, p3, p4);
}

// For tests without a USB keyboard (QEMU): sysctl kern.macinput="k USAGE DOWN" or "m DX DY BUTTONS" or "w LINES", decimal, root only.
static int
testInput SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1, arg2)
	char text[48] = "";
	int error = sysctl_handle_string(oidp, text, sizeof(text), req);
	if (error || !req->newptr) {
		return error;
	}
	long v[3] = {};
	const char *c = text + 1;
	for (int i = 0; i < 3 && *c; i++) {
		char *end;
		v[i] = strtol(c, &end, 10);
		c = end;
	}
	if (text[0] == 'k') {
		PIEInputUsage(7u << 16 | uint16_t(v[0]), v[1] != 0);
	} else if (text[0] == 'm') {
		PIEInputUsage(1u << 16 | 0x30, int32_t(v[0]));
		PIEInputUsage(1u << 16 | 0x31, int32_t(v[1]));
		for (int i = 0; i < 3; i++) {
			PIEInputUsage(9u << 16 | (i + 1), v[2] >> i & 1);
		}
		PIEInputSync();
	} else if (text[0] == 'w') {
		PIEInputUsage(1u << 16 | 0x38, int32_t(v[0]));
		PIEInputSync();
	} else {
		return EINVAL;
	}
	return 0;
}
SYSCTL_PROC(_kern, OID_AUTO, macinput, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, testInput, "A",
    "test: a key or mouse event for XNU");

static bool
startDevices(IOService *provider)
{
	gInputLock = IOLockAlloc();
	auto k = OSTypeAlloc(IOHIDEventService), m = OSTypeAlloc(IOHIDEventService);
	gKeyboard = k;
	gMouse = m;
	return gInputLock && k && m && k->setup(provider, true) && m->setup(provider, false);
}

// XNU's Bluetooth service looks for its chip once, when it starts: for a serial one by this name. The driver for the Pi's chip
// (kexts/PIEBluetooth) comes later and brings the port, /dev/cu.BLTH, which the service waits for. Only where that driver is
// installed, or the service would be started again and again: macbt=1, and by default with macos12=1.
static void
announceBluetooth(IOService *provider)
{
	uint32_t twelve = 0, on = 0;
	PE_parse_boot_argn("macos12", &twelve, sizeof(twelve));
	on = twelve;
	PE_parse_boot_argn("macbt", &on, sizeof(on));
	IOService *chip = on ? OSTypeAlloc(IOService) : nullptr;
	if (chip && chip->init() && chip->attach(provider)) {
		chip->setName("BLTH");
		chip->registerService();
	}
	OSSafeReleaseNULL(chip);
}

bool
PIEInputStart(IOService *provider)
{
	announceBluetooth(provider);
	auto s = OSTypeAlloc(IOHIDSystem);
	bool ok = s && s->init() && s->attach(provider);
	if (ok && !s->start(provider)) {
		s->detach(provider);
		ok = false;
	}
	OSSafeReleaseNULL(s);
	return ok && startDevices(provider);
}
