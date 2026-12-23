// SPDX-License-Identifier: MIT
// IOHIDSystem as XNU 26.5's WindowServer needs it to start: the shared page with the cursor, and the calls that
// tell it about displays (boot-arg macgfx=1). Our own code; the calls and the page's layout are those of Apple's
// published IOHIDFamily-2238.120.5 (IOHIDUserClient.cpp, IOHIDShared.h). No events arrive yet.
#include <IOKit/IOBSD.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOKitKeysPrivate.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOSharedDataQueue.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSUnserialize.h>
#include <sys/proc.h>
#include "PIEMacSurface.h"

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

bool
PIEInputStart(IOService *provider)
{
	auto s = OSTypeAlloc(IOHIDSystem);
	bool ok = s && s->init() && s->attach(provider);
	if (ok && !s->start(provider)) {
		s->detach(provider);
		ok = false;
	}
	OSSafeReleaseNULL(s);
	return ok;
}
