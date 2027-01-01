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
#include <sys/sysctl.h>
#include "PIEMacSurface.h"

static constexpr unsigned kLayers = 4, kBuffers = 4, kPointer = 1;
static constexpr uint32_t kSwapSize = 0x588;
static constexpr uint32_t kSwapSize12 = 0x320, kEarlier12 = 0x48;       // XNU 12.6: shorter, and each of these fields earlier
static constexpr uint32_t kBGRA = 'BGRA', kHalf = 'RGhA', kX2R10 = 'l10r', kX2R10b = 'w30r';
enum { oTicket = 0x98, oSurface = 0x9c, oSource = 0xac, oDest = 0x10c, oUpdated = 0x14c, oDisabled = 0x150, oTransform = 0x15c };

struct Rect {
	int32_t x, y, w, h;
};
struct Layer {
	PIESurfaceView surface;
	Rect           from, to;
};
// A layer of the screen. WindowServer opens the display twice, once for the picture (layer 0) and once for the
// pointer (layer 1, 128x128), so the layers belong to the display; a connection only sets some of them.
struct Slot {
	Layer          now;
	const void    *client;                          // the connection that set it last
	uint32_t      *copy;                            // its pixels when it was handed over
	Rect           copied;                          // and where they belong; w 0: there are none
	uint8_t       *raw;                             // of a full-screen buffer also the bytes as they came
	size_t         rawSize;
	uint32_t       rawFormat;
	PIESurfaceView buffers[kBuffers];               // the program's full-screen buffers; retained, not counted as in use
};

static int gLogFrames;
SYSCTL_INT(_kern, OID_AUTO, macframes, CTLFLAG_RW | CTLFLAG_LOCKED, &gLogFrames, 0, "log every frame of the XNU display");

class IOMobileFramebuffer final : public IOService {
	OSDeclareDefaultStructors(IOMobileFramebuffer)
public:
	bool start(IOService *provider) override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
	// With the lock held:
	void takeScreen();
	void show(int32_t from, int32_t to);
	void fetchBack();
	void showPointer(bool changed);
	bool flip(int mode);
	uint32_t width, height, pitch, id;
	int      flipWanted;                            // boot argument macflip: when the first program opens the display
	bool     on, ownPointer;                        // the pointer is a layer of the display hardware
	IOLock  *lock;                                  // one call at a time, from all connections
	Slot     slots[kLayers];
private:
	IOMemoryDescriptor *memory;
	IOMemoryMap        *mapping;
	uint8_t            *screen;
	uint32_t           *line;
	bool                taken, painted;
};

static IOMobileFramebuffer *gDisplay;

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
	IOReturn swap(const uint8_t *in);                       // laid out as in XNU 26
	size_t copySize() { return size_t(display->width) * display->height * 4; }
	void leave();
	bool isBuffer(const PIESurfaceView &s);
	bool isWhole(const Rect &r) { return !r.x && !r.y && r.w == int32_t(display->width) && r.h == int32_t(display->height); }
	task_t               owner;
	IOMobileFramebuffer *display;
	uint32_t             ticket, done, shown;
	uint64_t             told[2];
	uint32_t            *line;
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
	PIEScanoutInit(width, height, pitch, v.v_baseAddr & ~3ul, screen);
	PE_parse_boot_argn("macflip", &flipWanted, sizeof(flipWanted));
	gDisplay = this;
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

// The kernel's memcmp goes byte by byte, too slow for whole pictures. Count: a multiple of 8.
static bool
sameBytes(const void *a, const void *b, size_t count)
{
	const uint64_t *p = static_cast<const uint64_t *>(a), *q = static_cast<const uint64_t *>(b), *end = p + count / 8;
	for (; end - p >= 4; p += 4, q += 4) {
		if ((p[0] ^ q[0]) | (p[1] ^ q[1]) | (p[2] ^ q[2]) | (p[3] ^ q[3])) {
			return false;
		}
	}
	for (; p < end; p++, q++) {
		if (*p != *q) {
			return false;
		}
	}
	return true;
}

static const uint8_t *
rowOf(const PIESurfaceView &s, uint32_t row)
{
	return s.bytes + s.offset + uint64_t(row) * s.pitch;
}

// One line of a layer's surface, scaled to its place on the screen.
static void
fetch(uint32_t *out, const Layer &l, uint32_t format, const uint8_t *in)
{
	if (format == kBGRA && l.from.w == l.to.w) {
		bcopy(in + 4 * uint64_t(l.from.x), out, size_t(l.to.w) * 4);
		return;
	}
	for (int32_t x = 0; x < l.to.w; x++) {
		uint32_t sx = l.from.x + (l.from.w == l.to.w ? x : int32_t(int64_t(x) * l.from.w / l.to.w)), c;
		if (format == kHalf) {
			const uint16_t *h = reinterpret_cast<const uint16_t *>(in) + 4 * sx;
			c = half8(h[3]) << 24 | half8(h[0]) << 16 | half8(h[1]) << 8 | half8(h[2]);
		} else {
			c = reinterpret_cast<const uint32_t *>(in)[sx];
			if (format != kBGRA) {
				c = 0xff000000 | (c >> 22 & 255) << 16 | (c >> 12 & 255) << 8 | (c >> 2 & 255);
			}
		}
		out[x] = c;
	}
}

static void
blend(uint32_t *out, const uint32_t *in, int32_t count)
{
	for (int32_t x = 0; x < count; x++) {
		uint32_t c = in[x], a = c >> 24;
		if (a == 255) {
			out[x] = c;
		} else if (c) {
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
IOMobileFramebuffer::takeScreen()
{
	if (!taken) {
		taken = true;
		getPlatform()->setConsoleInfo(nullptr, kPEReleaseScreen);      // the text console stops drawing (serial goes on)
	}
}

// Puts lines of the screen together from the copies of the layers, in the firmware's framebuffer.
void
IOMobileFramebuffer::show(int32_t from, int32_t to)
{
	takeScreen();
	if (!painted) {
		painted = true;
		from = 0;
		to = int32_t(height);
	}
	for (int32_t y = from; y < to; y++) {
		for (uint32_t x = 0; x < width; x++) {
			line[x] = 0xff000000;
		}
		for (unsigned i = 0; on && i < kLayers; i++) {
			const Rect &at = slots[i].copied;
			int32_t r = y - at.y;
			if (at.w > 0 && r >= 0 && r < at.h && !(i == kPointer && ownPointer)) {
				blend(line + at.x, slots[i].copy + size_t(r) * at.w, at.w);
			}
		}
		bcopy(line, screen + uint64_t(y) * pitch, width * 4);
	}
	OSSynchronizeIO();
}

// The picture that went to the screen without a copy, for when this driver puts the layers together again.
void
IOMobileFramebuffer::fetchBack()
{
	Slot &s = slots[0];
	const uint8_t *picture = static_cast<const uint8_t *>(PIEScanoutPicture());
	if (!picture || !s.now.surface.object || (!s.copy && !(s.copy = static_cast<uint32_t *>(IOMallocData(size_t(width) * height * 4))))) {
		return;
	}
	for (uint32_t y = 0; y < height; y++) {
		bcopy(picture + uint64_t(y) * pitch, s.copy + size_t(y) * width, width * 4);
	}
	s.copied = {0, 0, int32_t(width), int32_t(height)};
	s.rawFormat = 0;
}

void
IOMobileFramebuffer::showPointer(bool changed)
{
	const Slot &p = slots[kPointer];
	PIEScanoutPointer(changed ? p.copy : nullptr, p.copied.x, p.copied.y, p.copied.w, p.copied.h);
}

// 1: finished pictures and the pointer go to the screen without a copy; 2: only the pointer; 0: neither.
bool
IOMobileFramebuffer::flip(int mode)
{
	if (mode && !PIEScanoutSwitch(mode)) {
		return false;
	}
	if (mode && !ownPointer) {
		ownPointer = true;
		showPointer(true);
		if (painted) {
			show(0, int32_t(height));       // without the pointer
		}
	} else if (!mode && ownPointer) {
		ownPointer = false;
		fetchBack();
		show(0, int32_t(height));
		PIEScanoutSwitch(0);
	}
	return true;
}

static int
macflipSwitch(struct sysctl_oid *oid, void *arg1, int arg2, struct sysctl_req *req)
{
	int value = PIEScanoutMode(), changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);
	if (error || !changed) {
		return error;
	}
	if (!gDisplay || value < 0 || value > 2) {
		return EINVAL;
	}
	IOLockLock(gDisplay->lock);
	gDisplay->flipWanted = 0;
	bool ok = gDisplay->flip(value);
	IOLockUnlock(gDisplay->lock);
	return ok ? 0 : ENOTSUP;
}
SYSCTL_PROC(_kern, OID_AUTO, macflip, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, macflipSwitch, "I",
    "straight from memory to the screen: 0 nothing, 1 finished pictures and the pointer, 2 only the pointer");

bool
IOMobileFramebufferUserClient::initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties)
{
	if (!IOUserClient::initWithTask(task, security, type, properties)) {
		return false;
	}
	owner = task;
	task_reference(owner);
	return true;
}

bool
IOMobileFramebufferUserClient::start(IOService *provider)
{
	display = OSDynamicCast(IOMobileFramebuffer, provider);
	line = display ? static_cast<uint32_t *>(IOMallocData(display->width * 4)) : nullptr;
	return line && IOUserClient::start(provider);
}

static void
forgetBuffers(Slot &slot)
{
	for (auto &b : slot.buffers) {
		OSSafeReleaseNULL(b.object);
	}
}

// With the lock held: this connection's layers are not shown any more. The picture stays until the next frame.
void
IOMobileFramebufferUserClient::leave()
{
	for (auto &s : display->slots) {
		if (s.client == this) {
			PIESurfaceDrop(s.now.surface);
			forgetBuffers(s);
			s.client = nullptr;
			s.copied = {};
			if (&s == &display->slots[kPointer] && display->ownPointer) {
				display->showPointer(false);
			}
		}
	}
}

IOReturn
IOMobileFramebufferUserClient::clientClose()
{
	IOLockLock(display->lock);
	shut = true;
	leave();
	IOLockUnlock(display->lock);
	terminate();
	return kIOReturnSuccess;
}

// WindowServer's software compositor draws the screen into two buffers by turns, but into each only what changed
// since the last frame. What the other one got in between is missing (with a GPU driver, the GPU copies it). Seen as
// black areas that come and go. So: a buffer that is new is completed from the last one, and each frame's changed
// lines are copied into all other buffers.
bool
IOMobileFramebufferUserClient::isBuffer(const PIESurfaceView &s)
{
	return s.object && s.width == display->width && s.height == display->height;
}

static bool
sameShape(const PIESurfaceView &a, const PIESurfaceView &b)
{
	return a.width == b.width && a.height == b.height && a.pitch == b.pitch && a.format == b.format;
}

static void
completeBuffer(Slot &slot, const PIESurfaceView &s, const PIESurfaceView &last)
{
	for (auto &b : slot.buffers) {
		if (b.object == s.object) {
			return;
		}
	}
	// The oldest comes first and has to go when the list is full. (The newest must not: XNU 12 makes two new buffers after
	// each sleep of the display. After the second sleep each would drive out the other for ever.)
	unsigned count = 0;
	for (auto &b : slot.buffers) {
		if (b.object && sameShape(b, s)) {
			slot.buffers[count++] = b;
		} else {
			OSSafeReleaseNULL(b.object);
		}
	}
	if (count == kBuffers) {
		slot.buffers[0].object->release();
		for (count = 0; count < kBuffers - 1; count++) {
			slot.buffers[count] = slot.buffers[count + 1];
		}
	}
	for (unsigned i = count; i < kBuffers; i++) {
		slot.buffers[i] = {};
	}
	slot.buffers[count] = s;
	s.object->retain();
	if (!last.object || !sameShape(s, last) || last.object == s.object) {
		return;
	}
	unsigned words = s.format == kHalf ? 2 : 1;             // what was never drawn is zero, also its alpha
	for (uint32_t y = 0; y < s.height; y++) {
		uint32_t *to = reinterpret_cast<uint32_t *>(const_cast<uint8_t *>(s.bytes) + s.offset + uint64_t(y) * s.pitch);
		const uint32_t *from = reinterpret_cast<const uint32_t *>(last.bytes + last.offset + uint64_t(y) * last.pitch);
		for (uint32_t x = 0; x < s.width * words; x += words) {
			if (!to[x] && !to[x + words - 1]) {
				to[x] = from[x];
				to[x + words - 1] = from[x + words - 1];
			}
		}
	}
}

static void
carryOver(Slot &slot, const PIESurfaceView &s, int32_t from, int32_t to)
{
	for (auto &b : slot.buffers) {
		if (b.object && b.object != s.object && sameShape(b, s)) {
			for (int32_t y = from; y < to; y++) {
				uint64_t at = uint64_t(y) * s.pitch;
				bcopy(s.bytes + s.offset + at, const_cast<uint8_t *>(b.bytes) + b.offset + at, s.width * size_t(s.format == kHalf ? 8 : 4));
			}
		}
	}
}

static uint8_t *
rawCopy(Slot &slot, size_t size)
{
	if (slot.rawSize != size) {
		if (slot.raw) {
			IOFreeData(slot.raw, slot.rawSize);
		}
		slot.raw = static_cast<uint8_t *>(IOMallocData(size));
		slot.rawSize = slot.raw ? size : 0;
		slot.rawFormat = 0;
	}
	return slot.raw;
}

void
IOMobileFramebufferUserClient::free()
{
	if (display) {
		IOLockLock(display->lock);
		leave();
		IOLockUnlock(display->lock);
		if (line) {
			IOFreeData(line, display->width * 4);
		}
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
	// The program draws on in a surface that it has shown before; a frame that only moves the cursor must not let
	// that be seen. So each layer is copied here, once, and the screen is made of the copies. Only lines that
	// changed are drawn again.
	int32_t from = int32_t(display->height), to = 0;
	auto changed = [&](int32_t y0, int32_t y1) { from = y0 < from ? y0 : from; to = y1 > to ? y1 : to; };
	// Without a copy (PIEMacScanout.cpp) only if there is nothing but the picture and the pointer.
	const bool newPicture = (updated | disabled) & 1;
	bool compose = false, others = false, direct;
	for (unsigned i = 1; i < kLayers; i++) {
		const Layer &l = (updated | disabled) >> i & 1 ? next[i] : display->slots[i].now;
		others = others || (l.surface.object && !(i == kPointer && display->ownPointer));
	}
	direct = newPicture ? !others && isBuffer(next[0].surface) && isWhole(next[0].from) && isWhole(next[0].to) &&
	    (PIEGPUShow(next[0].surface) || PIEScanoutSwap(next[0].surface.id)) : !others && PIEScanoutPicture();
	if (!newPicture && others && PIEScanoutPicture()) {
		display->fetchBack();
		changed(0, int32_t(display->height));
		compose = true;
	}
	for (unsigned i = 0; i < kLayers; i++) {
		if (!((updated | disabled) >> i & 1)) {
			continue;
		}
		Slot &slot = display->slots[i];
		Layer &l = slot.now, &n = next[i];
		if (slot.client != this) {
			forgetBuffers(slot);
			slot.client = this;
			slot.rawFormat = 0;
		}
		const bool pointer = i == kPointer && display->ownPointer;
		if (i == 0 && direct) {
			display->takeScreen();
			PIESurfaceDrop(l.surface);
			l = n;                          // the copy stays what it is, and so does the firmware's framebuffer
			continue;
		}
		compose = compose || i == 0 || (!pointer && (n.surface.object || slot.copied.w > 0));
		if (n.surface.object && !slot.copy && !(slot.copy = static_cast<uint32_t *>(IOMallocData(copySize())))) {
			PIESurfaceDrop(n.surface);
		}
		bool same = n.surface.object && slot.copied.w > 0 && (pointer ? slot.copied.w == n.to.w && slot.copied.h == n.to.h :
		    !memcmp(&slot.copied, &n.to, sizeof(n.to)));
		bool newPixels = !same;
		if (!same && slot.copied.w > 0 && !pointer) {
			changed(slot.copied.y, slot.copied.y + slot.copied.h);
		}
		if (n.surface.object) {
			bool buffer = isBuffer(n.surface) && isWhole(n.from) && isWhole(n.to);
			int32_t first = n.to.h, end = 0;
			// The GPU puts whole pictures together itself, and may have left one in the display's format.
			PIESurfaceView picture = n.surface;
			bool gpu = PIEGPUPicture(n.surface, picture);
			if (buffer && !gpu) {
				completeBuffer(slot, n.surface, l.surface);
			}
			// For the full-screen buffers also the lines as they came: most have not changed, which is seen
			// at once then, without converting their colours.
			size_t rowBytes = size_t(picture.width) * (picture.format == kHalf ? 8 : 4);
			uint8_t *raw = buffer && !(rowBytes & 7) ? rawCopy(slot, rowBytes * n.surface.height) : nullptr;
			bool rawSame = raw && same && slot.rawFormat == picture.format;
			for (int32_t y = 0; y < n.to.h; y++) {
				uint32_t *out = slot.copy + size_t(y) * n.to.w;
				const uint8_t *in = rowOf(picture, n.from.y + uint32_t(int64_t(y) * n.from.h / n.to.h));
				if (raw) {
					uint8_t *kept = raw + size_t(y) * rowBytes;
					if (rawSame && sameBytes(kept, in, rowBytes)) {
						continue;
					}
					bcopy(in, kept, rowBytes);
					in = kept;
				}
				fetch(line, n, picture.format, in);
				if (!same || memcmp(out, line, size_t(n.to.w) * 4)) {
					bcopy(line, out, size_t(n.to.w) * 4);
					newPixels = true;
					if (!pointer) {
						changed(n.to.y + y, n.to.y + y + 1);
					}
					first = y < first ? y : first;
					end = y + 1;
				}
			}
			slot.rawFormat = raw ? picture.format : 0;
			if (gpu) {
				picture.object->release();
			} else if (buffer) {
				carryOver(slot, n.surface, first, end);
			}
		}
		PIESurfaceDrop(l.surface);
		l = n;
		slot.copied = n.surface.object ? n.to : Rect{};
		if (pointer) {
			display->showPointer(newPixels);
		}
	}
	if (compose) {
		display->show(from, to);
		if (!direct) {
			PIEScanoutFirmware();
		}
	}
	if (gLogFrames) {
		clock_sec_t sec;
		clock_usec_t us;
		clock_get_system_microtime(&sec, &us);
		IOLog("PIEDisplay: %lu.%03u frame %u: layers 0x%x off 0x%x, surfaces %u %u %u %u, lines %d to %d\n", (unsigned long)sec, us / 1000,
		    word(oTicket), updated, disabled, word(oSurface), word(oSurface + 4), word(oSurface + 8), word(oSurface + 12), from, to);
		const Slot &slot = display->slots[0];
		const PIESurfaceView &v = slot.now.surface;
		IOLog("PIEDisplay:   picture %u: %ux%u, %u bytes per row, format 0x%x, %d,%d %dx%d to %d,%d %dx%d; known buffers %u %u %u %u\n", v.id, v.width,
		    v.height, v.pitch, v.format, slot.now.from.x, slot.now.from.y, slot.now.from.w, slot.now.from.h, slot.now.to.x, slot.now.to.y,
		    slot.now.to.w, slot.now.to.h, slot.buffers[0].id, slot.buffers[1].id, slot.buffers[2].id, slot.buffers[3].id);
	}
	done = word(oTicket);
	if (shown++ < 6) {
		IOLog("PIEDisplay: frame %u: layers 0x%x off 0x%x, surfaces %u %u %u %u, transform %u\n", done, updated, disabled,
		    word(oSurface), word(oSurface + 4), word(oSurface + 8), word(oSurface + 12), word(oTransform));
	}
	return kIOReturnSuccess;
}

// A whole number as the bits of a float: the kernel does not use the floating point registers. 0 < n < 2^24
static uint32_t
floatBits(uint32_t n)
{
	int top = 31 - __builtin_clz(n);
	return uint32_t(127 + top) << 23 | (n << (23 - top) & 0x7fffff);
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
		return !a->structureInput ? kIOReturnBadArgument :
		       a->structureInputSize == kSwapSize ? swap(static_cast<const uint8_t *>(a->structureInput)) :
		       a->structureInputSize == kSwapSize12 ? swap(static_cast<const uint8_t *>(a->structureInput) - kEarlier12) :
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
		display->show(0, int32_t(display->height));
		PIEScanoutBlank(!display->on);
		return kIOReturnSuccess;
	case 18:                                        // the main display
		if (no < 1) {
			return kIOReturnBadArgument;
		}
		out[0] = 1;
		return kIOReturnSuccess;
	case 29: {                                      // size in mm, at 96 dpi; two floats
		uint32_t mm[2] = {floatBits(display->width * 254 / 960), floatBits(display->height * 254 / 960)};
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
		const Slot &slot = display->slots[in[0]];
		IOReturn ret = slot.client == this && slot.now.surface.object ? PIESurfacePort(owner, slot.now.surface, &name) : kIOReturnNotFound;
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
	IOLockLock(display->lock);
	IOReturn ret = shut ? kIOReturnNotOpen : method(selector, a);
	if (selector < 128 && !(told[selector / 64] >> selector % 64 & 1)) {
		told[selector / 64] |= 1ull << selector % 64;
		IOLog("PIEDisplay: pid %d: call 0x%x (%u numbers: 0x%llx 0x%llx, %u bytes%s; room for %u, %u): 0x%x\n", proc_selfpid(), selector,
		    a->scalarInputCount, a->scalarInputCount > 0 ? a->scalarInput[0] : 0, a->scalarInputCount > 1 ? a->scalarInput[1] : 0,
		    a->structureInputSize, a->asyncWakePort ? ", async" : "", a->scalarOutputCount, a->structureOutputSize, ret);
	}
	IOLockUnlock(display->lock);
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
	IOLockLock(lock);
	if (int mode = flipWanted) {
		flipWanted = 0;
		IOLog("PIEDisplay: macflip=%d: %s\n", mode, mode > 0 && mode < 3 && flip(mode) ? "on" : "NOT POSSIBLE");
	}
	IOLockUnlock(lock);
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
