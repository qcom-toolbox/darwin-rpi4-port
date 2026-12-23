// SPDX-License-Identifier: MIT
// IOMobileFramebuffer for XNU 26.5's WindowServer on the firmware's framebuffer (boot-arg macgfx=1). The CPU puts
// the layers together. Derived from ProjectMalum's Big Sur version, arm64/tools/iomobile-framebuffer-arm64.cpp,
// Copyright (c) 2026 cam396 (MIT); changed for 26.5's swap layout and calls: docs/M13-macos-gui.md.
#include <IOKit/IOBSD.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <pexpert/pexpert.h>
#include <sys/kauth.h>
#include <sys/proc.h>
#include "PIEMacSurface.h"

static constexpr unsigned kLayers = 4;
static constexpr uint32_t kSwapSize = 0x588;
static constexpr uint32_t kBGRA = 'BGRA', kHalf = 'RGhA', kX2R10 = 'l10r', kX2R10b = 'w30r';
enum { oTicket = 0x98, oSurface = 0x9c, oSource = 0xac, oDest = 0x10c, oUpdated = 0x14c, oDisabled = 0x150, oTransform = 0x15c };

struct Rect {
	int32_t x, y, w, h;
};
struct Layer {
	PIESurfaceView surface;
	Rect           from, to;
};

class IOMobileFramebuffer final : public IOService {
	OSDeclareDefaultStructors(IOMobileFramebuffer)
public:
	bool start(IOService *provider) override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
	void show(const Layer *layers);
	uint32_t width, height, pitch, id;
	bool     on;
private:
	IOLock             *lock;
	IOMemoryDescriptor *memory;
	IOMemoryMap        *mapping;
	uint8_t            *screen;
	uint32_t           *line;
	bool                taken;
};

class IOMobileFramebufferUserClient final : public IOUserClient {
	OSDeclareDefaultStructors(IOMobileFramebufferUserClient)
public:
	bool initWithTask(task_t, void *, UInt32, OSDictionary *) override;
	bool start(IOService *provider) override;
	IOReturn clientClose() override;
	void free() override;
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
private:
	IOReturn method(uint32_t selector, IOExternalMethodArguments *a);
	IOReturn swap(const uint8_t *in);
	task_t               owner;
	IOMobileFramebuffer *display;
	IOLock              *gate;
	Layer                layers[kLayers];
	uint32_t             ticket, done, shown;
	uint64_t             told[2];
	bool                 shut;
};

OSDefineMetaClassAndStructors(IOMobileFramebuffer, IOService)
OSDefineMetaClassAndStructors(IOMobileFramebufferUserClient, IOUserClient)

bool
IOMobileFramebuffer::start(IOService *provider)
{
	PE_Video v = {};
	if (!IOService::start(provider) || getPlatform()->getConsoleInfo(&v) != kIOReturnSuccess || !v.v_baseAddr ||
	    v.v_depth != 32 || !v.v_width || !v.v_height || v.v_rowBytes < v.v_width * 4) {
		return false;
	}
	width = uint32_t(v.v_width);
	height = uint32_t(v.v_height);
	pitch = uint32_t(v.v_rowBytes);
	id = uint32_t(getRegistryEntryID());
	lock = IOLockAlloc();
	line = static_cast<uint32_t *>(IOMallocData(width * 4));
	memory = IOMemoryDescriptor::withPhysicalAddress(v.v_baseAddr & ~3ul, uint64_t(pitch) * height, kIODirectionInOut);
	mapping = memory ? memory->map(kIOMapWriteCombineCache) : nullptr;
	if (!lock || !line || !mapping) {
		return false;
	}
	screen = reinterpret_cast<uint8_t *>(mapping->getVirtualAddress());
	on = true;
	// The framework first counts the display nodes of the device tree, and waits for that many of these services.
	IORegistryEntry *io = IORegistryEntry::fromPath("/arm-io", gIODTPlane), *node = OSTypeAlloc(IORegistryEntry);
	static const char type[] = "display-subsystem";
	if (io && node && node->init()) {
		node->setName("disp0");
		node->setProperty("device_type", const_cast<char *>(type), sizeof(type));
		node->attachToParent(io, gIODTPlane);
	}
	OSSafeReleaseNULL(node);
	OSSafeReleaseNULL(io);
	setName("IOMobileFramebuffer");
	setProperty("external", kOSBooleanFalse);
	setProperty("dfr", kOSBooleanFalse);
	setProperty("AppleTV", kOSBooleanFalse);
	setProperty("canvas-width", width, 32);
	setProperty("canvas-height", height, 32);
	setProperty("DisplayWidth", width, 32);
	setProperty("DisplayHeight", height, 32);
	registerService();
	IOLog("PIEDisplay: %ux%u, %u bytes per row, at 0x%lx\n", width, height, pitch, (unsigned long)v.v_baseAddr);
	return true;
}

// One pixel of a line of a layer as premultiplied BGRA.
static inline uint32_t
half8(uint16_t h)       // half float, 0.0 to 1.0, already in the display's encoding
{
	int e = h >> 10 & 31, m = h & 1023;
	if (h >> 15 || e < 5) {
		return 0;
	}
	if (e >= 15) {
		return 255;
	}
	return uint32_t(((1024 + m) * 255 + (1 << (24 - e))) >> (25 - e));
}

static void
blend(uint32_t *out, const Layer &l, uint32_t row)
{
	const uint8_t *in = l.surface.bytes + l.surface.offset + uint64_t(row) * l.surface.pitch;
	for (int32_t x = 0; x < l.to.w; x++) {
		uint32_t sx = l.from.x + (l.from.w == l.to.w ? x : int32_t(int64_t(x) * l.from.w / l.to.w)), c;
		if (l.surface.format == kHalf) {
			const uint16_t *h = reinterpret_cast<const uint16_t *>(in) + 4 * sx;
			c = half8(h[3]) << 24 | half8(h[0]) << 16 | half8(h[1]) << 8 | half8(h[2]);
		} else {
			c = reinterpret_cast<const uint32_t *>(in)[sx];
			if (l.surface.format != kBGRA) {
				c = 0xff000000 | (c >> 22 & 255) << 16 | (c >> 12 & 255) << 8 | (c >> 2 & 255);
			}
		}
		uint32_t a = c >> 24;
		if (a == 255) {
			out[x] = c;
		} else if (a || c) {
			uint32_t old = out[x], n = 255 - a, r = 0xff000000;
			for (unsigned s = 0; s < 24; s += 8) {
				uint32_t t = (c >> s & 255) + ((old >> s & 255) * n + 127) / 255;
				r |= (t > 255 ? 255 : t) << s;
			}
			out[x] = r;
		}
	}
}

void
IOMobileFramebuffer::show(const Layer *layers)
{
	IOLockLock(lock);
	if (!taken) {
		taken = true;
		getPlatform()->setConsoleInfo(nullptr, kPEReleaseScreen);      // the text console stops drawing (serial goes on)
	}
	for (uint32_t y = 0; y < height; y++) {
		for (uint32_t x = 0; x < width; x++) {
			line[x] = 0xff000000;
		}
		for (unsigned i = 0; on && i < kLayers; i++) {
			const Layer &l = layers[i];
			int32_t r = int32_t(y) - l.to.y;
			if (l.surface.object && r >= 0 && r < l.to.h) {
				blend(line + l.to.x, l, l.from.y + uint32_t(int64_t(r) * l.from.h / l.to.h));
			}
		}
		bcopy(line, screen + uint64_t(y) * pitch, width * 4);
	}
	OSSynchronizeIO();
	IOLockUnlock(lock);
}

bool
IOMobileFramebufferUserClient::initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties)
{
	if (!IOUserClient::initWithTask(task, security, type, properties)) {
		return false;
	}
	owner = task;
	task_reference(owner);
	gate = IOLockAlloc();
	return gate;
}

bool
IOMobileFramebufferUserClient::start(IOService *provider)
{
	display = OSDynamicCast(IOMobileFramebuffer, provider);
	return display && IOUserClient::start(provider);
}

IOReturn
IOMobileFramebufferUserClient::clientClose()
{
	IOLockLock(gate);
	shut = true;
	for (auto &l : layers) {
		PIESurfaceDrop(l.surface);
	}
	IOLockUnlock(gate);
	terminate();
	return kIOReturnSuccess;
}

void
IOMobileFramebufferUserClient::free()
{
	for (auto &l : layers) {
		PIESurfaceDrop(l.surface);
	}
	if (gate) {
		IOLockFree(gate);
	}
	if (owner) {
		task_deallocate(owner);
	}
	IOUserClient::free();
}

static bool
inside(const Rect &r, uint32_t w, uint32_t h)
{
	return r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && uint64_t(r.x) + r.w <= w && uint64_t(r.y) + r.h <= h;
}

IOReturn
IOMobileFramebufferUserClient::swap(const uint8_t *in)
{
	auto word = [in](uint32_t o) { uint32_t v; bcopy(in + o, &v, 4); return v; };
	uint32_t updated = word(oUpdated), disabled = word(oDisabled);
	Layer next[kLayers] = {};
	for (unsigned i = 0; i < kLayers; i++) {
		if (!(updated >> i & 1) || disabled >> i & 1) {
			continue;
		}
		Layer &l = next[i];
		uint32_t sid = word(oSurface + 4 * i);
		bcopy(in + oSource + 16 * i, &l.from, 16);
		bcopy(in + oDest + 16 * i, &l.to, 16);
		if (!sid || (!l.to.w && !l.to.h)) {
			continue;                               // nothing of it is visible
		}
		PIESurfaceView &s = l.surface;
		uint32_t bytes = 0;
		if (PIESurfaceHold(owner, sid, s)) {
			bytes = s.format == kHalf ? 8 : s.format == kBGRA || s.format == kX2R10 || s.format == kX2R10b ? 4 : 0;
		}
		if (!s.object || !bytes || s.planes || !inside(l.from, s.width, s.height) || !inside(l.to, display->width, display->height) ||
		    s.pitch < uint64_t(s.width) * bytes || s.length < s.offset + uint64_t(s.pitch) * s.height) {
			static uint32_t told;
			if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 12) {
				IOLog("PIEDisplay: layer %u not shown: surface %u%s %ux%u format 0x%x planes %u, %d,%d %dx%d to %d,%d %dx%d\n", i, sid,
				    s.object ? "" : " (unknown)", s.width, s.height, s.format, s.planes, l.from.x, l.from.y, l.from.w, l.from.h,
				    l.to.x, l.to.y, l.to.w, l.to.h);
			}
			PIESurfaceDrop(s);
		}
	}
	for (unsigned i = 0; i < kLayers; i++) {
		if ((updated | disabled) >> i & 1) {
			PIESurfaceDrop(layers[i].surface);
			layers[i] = next[i];
		}
	}
	display->show(layers);
	done = word(oTicket);
	if (shown++ < 6) {
		IOLog("PIEDisplay: frame %u: layers 0x%x off 0x%x, surfaces %u %u %u %u, transform %u\n", done, updated, disabled,
		    layers[0].surface.id, layers[1].surface.id, layers[2].surface.id, layers[3].surface.id, word(oTransform));
	}
	return kIOReturnSuccess;
}

IOReturn
IOMobileFramebufferUserClient::method(uint32_t selector, IOExternalMethodArguments *a)
{
	const uint64_t *in = a->scalarInput;
	uint64_t *out = a->scalarOutput;
	uint32_t ni = a->scalarInputCount, no = a->scalarOutputCount;
	switch (selector) {
	case 4:                                         // a frame begins
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		out[0] = ++ticket;
		return kIOReturnSuccess;
	case 5:                                         // and is complete
		return a->structureInput && a->structureInputSize == kSwapSize ? swap(static_cast<const uint8_t *>(a->structureInput)) :
		       kIOReturnBadArgument;
	case 6:                                         // every frame is on the screen when call 5 returns
		return kIOReturnSuccess;
	case 7:
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		out[0] = display->id;
		return kIOReturnSuccess;
	case 8:
		if (no < 2) {
			return kIOReturnBadArgument;
		}
		out[0] = display->width;
		out[1] = display->height;
		return kIOReturnSuccess;
	case 12:
		if (ni < 1) {
			return kIOReturnBadArgument;
		}
		display->on = in[0];
		display->show(layers);
		return kIOReturnSuccess;
	case 18:                                        // the main display
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		out[0] = 1;
		return kIOReturnSuccess;
	case 29: {                                      // size in mm, at 96 dpi
		uint32_t mm[2] = {display->width * 254 / 960, display->height * 254 / 960};
		if (a->structureOutputSize < sizeof(mm)) {
			return kIOReturnBadArgument;
		}
		bcopy(mm, a->structureOutput, sizeof(mm));
		return kIOReturnSuccess;
	}
	case 0x45:                                      // accessibility colour matrix: accepted, NOT applied
	case 0x48:                                      // notifications of events that never happen here
		return kIOReturnSuccess;
	case 0x5b:
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		out[0] = done;
		return kIOReturnSuccess;
	case 0x53: {
		mach_port_name_t name = 0;
		if (no < 1 || ni < 1 || in[0] >= kLayers) {
			return kIOReturnBadArgument;
		}
		IOReturn ret = layers[in[0]].surface.object ? PIESurfacePort(owner, layers[in[0]].surface, &name) : kIOReturnNotFound;
		out[0] = name;
		return ret;
	}
	}
	return kIOReturnUnsupported;
}

IOReturn
IOMobileFramebufferUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *,
    OSObject *, void *)
{
	if (current_task() != owner) {
		return kIOReturnNotPermitted;
	}
	IOLockLock(gate);
	IOReturn ret = shut ? kIOReturnNotOpen : method(selector, a);
	if (selector < 128 && !(told[selector / 64] >> selector % 64 & 1)) {
		told[selector / 64] |= 1ull << selector % 64;
		IOLog("PIEDisplay: pid %d: call 0x%x (%u numbers: 0x%llx 0x%llx, %u bytes%s; room for %u, %u): 0x%x\n", proc_selfpid(), selector,
		    a->scalarInputCount, a->scalarInputCount > 0 ? a->scalarInput[0] : 0, a->scalarInputCount > 1 ? a->scalarInput[1] : 0,
		    a->structureInputSize, a->asyncWakePort ? ", async" : "", a->scalarOutputCount, a->structureOutputSize, ret);
	}
	IOLockUnlock(gate);
	return ret;
}

IOReturn
IOMobileFramebuffer::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	// The screen is for root and for programs that Apple lets at it, such as WindowServer.
	if (!kauth_cred_issuser(kauth_cred_get()) && !IOTaskHasEntitlement(task, "com.apple.private.allow-explicit-graphics-priority") &&
	    !IOTaskHasEntitlement(task, "com.apple.hid.system.server-access")) {
		IOLog("PIEDisplay: pid %d may not open the display\n", proc_selfpid());
		return kIOReturnNotPrivileged;
	}
	auto c = OSTypeAlloc(IOMobileFramebufferUserClient);
	if (!c) {
		return kIOReturnNoMemory;
	}
	if (!c->initWithTask(task, security, type, properties) || !c->attach(this)) {
		c->release();
		return kIOReturnNoMemory;
	}
	if (!c->start(this)) {
		c->detach(this);
		c->release();
		return kIOReturnNotReady;
	}
	IOLog("PIEDisplay: opened by pid %d, type %u\n", proc_selfpid(), unsigned(type));
	*handler = c;
	return kIOReturnSuccess;
}

bool
PIEDisplayStart(IOService *provider)
{
	auto d = OSTypeAlloc(IOMobileFramebuffer);
	bool ok = d && d->init() && d->attach(provider);
	if (ok && !d->start(provider)) {
		d->detach(provider);
		ok = false;
	}
	OSSafeReleaseNULL(d);
	return ok;
}
