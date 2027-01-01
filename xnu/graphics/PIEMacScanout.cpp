// SPDX-License-Identifier: MIT
// Finished pictures reach the screen without being copied: the GPU writes them where the Pi 4's display hardware (HVS 5, the
// "hardware video scaler") reads them, and the pointer is a layer of its own there. Off until asked for: boot argument or
// sysctl kern.macflip. Without a Pi's display hardware, in QEMU, macflipdry=1 has the lists written into plain memory, and
// kern.piescreen shows what they say.
//
// Two ways. WindowServer's own full-screen buffers, if the display can read their format, are allocated in this memory from the
// start (PIEMacSurface.cpp asks for it), and a swap names the other one in the list. A picture in another format is converted by
// the GPU into memory of its own here (PIEScanoutTake).
//
// The HVS puts each line of the screen together from a list of layers, in a memory of its own. The firmware has made one
// for its framebuffer. This code leaves that one alone and writes others behind it: the firmware's own entry with another
// address, and one for the pointer. At the start of a frame the HVS goes over to the list that its head register names, so
// a picture is never seen half. Registers and layout of the lists: Linux, drivers/gpu/drm/vc4 (vc4_regs.h, vc4_plane.c).
// When a picture may be shown, and what the calls mean: ProjectMalum, display_bcm2712.cpp, Copyright (c) 2026 cam396 (MIT).
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include "PIEMacSurface.h"

namespace {

enum : uint32_t {
	kHead = 0x20, kActive = 0x30, kControl = 0x40, kStatus = 0x48, kChannelStride = 0x10,           // registers, one set for each output
	kList = 0x4000, kListWords = 4096, kChannels = 3,
	kEnabled = 1u << 31, kReset = 1u << 30,                                                         // of the control register
	kEnd = 1u << 31, kValid = 1u << 30, kUnity = 1u << 15, kFormat = 31, kRGBA8888 = 7,             // of the first word of a layer
	kPremultiplied = 1u << 29 | 0xfffu << 4,                                                        // of its third
	kContext = 0xc0c0c0c0,                                                                          // the HVS writes there itself
	kLayerWords = 8,                                // control, position, blending, size, context, address, context, bytes per row
	kOurs = 3584, kLists = 8, kWords = 32,          // our lists, near the end of that memory
	kScreens = 3, kOwn = 6, kPlaces = kScreens + kOwn, kPointers = 4, kPointerSide = 512, kPointerRow = kPointerSide * 4, kPointerBytes = kPointerRow * kPointerSide,
	kHoldUs = 100000,                               // a picture that is never asked for is in the way this long
};
enum State : uint8_t { kNothing, kDrawing, kGiven };

struct List {
	int screen, pointer;                            // which of our memory it reads; -1: the firmware's, none
};

struct Scanout {
	IOLock               *lock;
	bool                  on, direct, lost, dry, blank;
	volatile uint32_t    *hvs;
	uint32_t              channel, firmware, layer[kLayerWords], before[kLists * kWords];
	uint32_t              width, height, pitch;
	uint64_t              framebuffer;              // the firmware's
	const uint8_t        *framebufferBytes;
	uint64_t              pool, screenBytes, bus;   // bus: what the HVS adds to an address
	IOMemoryDescriptor   *memory[kPlaces];          // first for converted pictures, then WindowServer's own buffers
	IOMemoryMap          *maps[kPlaces], *pointerMap;
	uint32_t              own, inUse;              // how many of those there is room for; which are in use
	List                  lists[kLists];
	uint64_t              used[kPlaces];
	// what is to be seen
	int                   screen, pointer;
	int32_t               x, y, w, h;
	uint32_t              shown;                    // the surface whose picture that is, if it came this way
	// the picture that is on its way
	State                 state;
	bool                  asked, over;              // WindowServer wants it on the screen; the GPU is done with it
	uint32_t              surface, index;
	uint64_t              job, since;
	// WindowServer's own buffers that are to be shown when a job is over, the oldest first. None is left out: WindowServer may be
	// ahead, and then the next job draws into the buffer that is on the screen until this one is.
	struct { uint64_t job; uint32_t surface; int place; } next[kPIEJobs];      // as many as there can be jobs
	unsigned              nexts;
	uint64_t              waited, waits;            // for the GPU before showing; for the display before drawing
	uint64_t              handed, undrawn, flips, moves, late, dropped, failed, taken;
} s;

uint32_t
read(uint32_t reg)
{
	return s.hvs[reg / 4];
}

uint64_t
now()                   // in microseconds
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000;
}

uint32_t
listAt(uint32_t reg)    // the word at which the list begins that the register names
{
	return read(reg + 4 * s.channel) & (kListWords - 1);
}

int
oursAt(uint32_t word)
{
	return word >= kOurs && word < kOurs + kLists * kWords ? int((word - kOurs) / kWords) : -1;
}

// Which of our lists, pictures and pointers the hardware reads now or from the next frame on.
struct Busy {
	uint32_t lists, screens, pointers;
	Busy() : lists(0), screens(0), pointers(0) {
		static const uint32_t registers[] = {kActive, kHead, kActive};                          // twice: it may change in between
		for (uint32_t reg : registers) {
			int l = oursAt(listAt(reg));
			if (l >= 0) {
				lists |= 1u << l;
				screens |= s.lists[l].screen >= 0 ? 1u << s.lists[l].screen : 0;
				pointers |= s.lists[l].pointer >= 0 ? 1u << s.lists[l].pointer : 0;
			}
		}
	}
};

uint64_t
placeAt(unsigned i)             // in memory
{
	return s.pool + i * s.screenBytes + (i < kScreens ? 0 : kPointers * kPointerBytes);
}

void
nextList(uint32_t word)         // from the next frame on
{
	__builtin_arm_dsb(0xf);                         // the picture, the list, then its number
	s.hvs[(kHead + 4 * s.channel) / 4] = word;
	__builtin_arm_dsb(0xf);
	if (s.dry) {
		s.hvs[(kActive + 4 * s.channel) / 4] = word;
	}
}

// Shows s.screen and s.pointer from the next frame on.
void
arm()
{
	const Busy busy;
	uint32_t words[2 * kLayerWords + 1], count = kLayerWords;
	int l = 0;
	while (busy.lists >> l & 1) {
		l++;                                    // two at most are busy
	}
	memcpy(words, s.layer, sizeof(s.layer));
	words[4] = words[6] = kContext;
	const bool ours = s.screen >= 0 && !s.blank;    // else the firmware's framebuffer, which is black then
	if (ours) {
		words[5] = uint32_t(s.bus + placeAt(unsigned(s.screen)));
		words[7] = (words[7] & ~0xffffu) | s.pitch;
	}
	if (s.pointer >= 0 && !s.blank) {
		uint32_t *p = words + count;
		p[0] = s.layer[0];                      // same format, not scaled
		p[1] = s.layer[1] + (uint32_t(s.y) << 16 | uint32_t(s.x));
		p[2] = kPremultiplied;
		p[3] = uint32_t(s.h) << 16 | uint32_t(s.w);
		p[4] = p[6] = kContext;
		p[5] = uint32_t(s.bus + s.pool + kScreens * s.screenBytes + uint64_t(s.pointer) * kPointerBytes);
		p[7] = kPointerRow;
		count += kLayerWords;
	}
	words[count++] = kEnd;
	volatile uint32_t *to = s.hvs + kList / 4 + kOurs + uint32_t(l) * kWords;
	for (uint32_t i = 0; i < count; i++) {
		to[i] = words[i];
	}
	if (oursAt(listAt(kHead)) < 0) {
		s.taken++;                              // at first; later: the firmware had something to show
	}
	s.lists[l] = {s.screen, s.pointer};
	nextList(kOurs + uint32_t(l) * kWords);
}

// The picture on its way is asked for, and the GPU is done with it.
void
showGiven()
{
	s.state = kNothing;
	s.screen = int(s.index);
	s.shown = s.surface;
	s.used[s.index] = ++s.flips;
	arm();
}

// One of WindowServer's own buffers.
void
showPlace(int place, uint32_t surface)
{
	s.shown = surface;
	if (s.screen != place) {
		s.screen = place;
		s.flips++;
		arm();
	}
}

bool
isLayer(const uint32_t *w)      // the firmware's framebuffer, not scaled
{
	return (w[0] & (kEnd | kValid | kUnity | kFormat)) == (kValid | kUnity | kRGBA8888) && (w[0] >> 24 & 63) == kLayerWords &&
	    (w[3] & 0x1fff) == s.width && (w[3] >> 16 & 0x1fff) == s.height && !((w[5] ^ s.framebuffer) & 0x3fffffff);
}

// The registers. Reading them is all this does.
bool
map()
{
	uint32_t off = 0;
	if (s.hvs) {
		return true;
	}
	if (PE_parse_boot_argn("macflipdry", &off, sizeof(off)) && off) {       // to try the code without the hardware
		s.dry = true;
		s.hvs = static_cast<volatile uint32_t *>(IOMallocZeroData(0x8000));
		return s.hvs != nullptr;
	}
	IOService *device = IOService::copyMatchingService(IOService::nameMatching("brcm,bcm2711-hvs"));
	IOMemoryMap *registers = device ? device->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache) : nullptr;
	OSSafeReleaseNULL(device);
	if (!registers || registers->getLength() < 0x8000) {
		OSSafeReleaseNULL(registers);
		return false;
	}
	s.hvs = reinterpret_cast<volatile uint32_t *>(registers->getVirtualAddress());         // for good
	return true;
}

// The output that shows the firmware's framebuffer, and the entry for it.
bool
findLayer()
{
	for (uint32_t c = 0; c < kChannels; c++) {
		if ((read(kControl + c * kChannelStride) & (kEnabled | kReset)) != kEnabled) {
			continue;
		}
		uint32_t at = read(kActive + 4 * c) & (kListWords - 1), first = at;
		for (unsigned i = 0; i < 16 && at + kLayerWords < kListWords; i++) {
			uint32_t w[kLayerWords];
			for (uint32_t k = 0; k < kLayerWords; k++) {
				w[k] = read(kList + 4 * (at + k));
			}
			if (isLayer(w) && (first + 64 <= kOurs || first >= kOurs + kLists * kWords)) {
				s.channel = c;
				s.firmware = first;
				memcpy(s.layer, w, sizeof(w));
				s.bus = w[5] & 0xc0000000;
				return true;
			}
			if (w[0] & kEnd || !(w[0] >> 24 & 63)) {
				break;
			}
			at += w[0] >> 24 & 63;
		}
	}
	return false;
}

// Memory that the display can reach: American Pi(e) has set it aside.
bool
findMemory()
{
	if (s.pool) {
		return true;
	}
	uint64_t range[2] = {};
	IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);
	OSData *data = chosen ? OSDynamicCast(OSData, chosen->getProperty("pieboot,display-pool")) : nullptr;
	if (data && data->getLength() >= sizeof(range)) {
		memcpy(range, data->getBytesNoCopy(), sizeof(range));
	}
	OSSafeReleaseNULL(chosen);
	s.screenBytes = (uint64_t(s.pitch) * s.height + 0xfffff) & ~0xfffffull;
	if (range[1] < kScreens * s.screenBytes + kPointers * kPointerBytes || range[0] + range[1] > 1u << 30) {
		IOLog("PIEScanout: no memory set aside for the display\n");
		return false;
	}
	s.pool = range[0];
	s.own = uint32_t(MIN((range[1] - kScreens * s.screenBytes - kPointers * kPointerBytes) / s.screenBytes, uint64_t(kOwn)));
	return true;
}

// Never cached, so that the CPU, the GPU and the display see the same. For good.
bool
mapPlace(unsigned i)
{
	if (!s.maps[i]) {
		OSSafeReleaseNULL(s.memory[i]);
		s.memory[i] = IOMemoryDescriptor::withPhysicalAddress(placeAt(i), s.screenBytes, kIODirectionInOut);
		s.maps[i] = s.memory[i] && s.memory[i]->prepare() == kIOReturnSuccess ? s.memory[i]->map(kIOMapWriteCombineCache) : nullptr;
		if (!s.maps[i]) {
			return false;
		}
	}
	bzero(reinterpret_cast<void *>(s.maps[i]->getVirtualAddress()), s.screenBytes);
	return true;
}

bool
prepareMemory()
{
	if (s.pointerMap) {
		return true;
	}
	if (!findMemory()) {
		return false;
	}
	for (unsigned i = 0; i < kScreens; i++) {
		if (!s.maps[i] && !mapPlace(i)) {
			return false;
		}
	}
	IOMemoryDescriptor *m = IOMemoryDescriptor::withPhysicalAddress(s.pool + kScreens * s.screenBytes, kPointers * kPointerBytes, kIODirectionInOut);
	s.pointerMap = m ? m->map(kIOMapWriteCombineCache) : nullptr;
	OSSafeReleaseNULL(m);
	return s.pointerMap != nullptr;
}

struct Locked {
	Locked() { IOLockLock(s.lock); }
	~Locked() { IOLockUnlock(s.lock); }
};

} // namespace

void
PIEScanoutInit(uint32_t width, uint32_t height, uint32_t pitch, uint64_t physical, const void *framebuffer)
{
	s.lock = IOLockAlloc();
	s.framebuffer = physical;
	s.framebufferBytes = static_cast<const uint8_t *>(framebuffer);
	s.width = width;
	s.height = height;
	s.pitch = pitch;
	s.screen = s.pointer = -1;
}

// mode 1: finished pictures and the pointer; 2: only the pointer; 0: back to what the firmware shows.
bool
PIEScanoutSwitch(int mode)
{
	Locked l;
	if (mode && !s.on) {
		if (s.width > 4095 || s.pitch > 0xffff || !map()) {
			IOLog("PIEScanout: no display hardware\n");
			return false;
		}
		if (s.dry && !read(kControl)) {
			const uint32_t layer[] = {kValid | kLayerWords << 24 | 2 << 13 | kUnity | kRGBA8888, 0, kEnd >> 1 | 0xfff0, s.height << 16 | s.width,
			    kContext, uint32_t(s.framebuffer) | 0xc0000000, kContext, s.pitch, kEnd};
			for (uint32_t i = 0; i < 9; i++) {
				s.hvs[kList / 4 + 64 + i] = layer[i];
			}
			s.hvs[kHead / 4] = 64;
			s.hvs[kActive / 4] = 64;
			s.hvs[kControl / 4] = kEnabled;
		}
		if (!findLayer()) {
			IOLog("PIEScanout: the framebuffer is not a plain layer of the display: sysctl kern.macflip_info\n");
			return false;
		}
		if (!prepareMemory()) {
			return false;
		}
		for (uint32_t i = 0; i < kLists * kWords; i++) {
			s.before[i] = read(kList + 4 * (kOurs + i));
		}
		s.on = s.lost = true;
		s.screen = s.pointer = -1;
		s.state = kNothing;
		s.shown = 0;
		arm();
		IOLog("PIEScanout: output %u, layer %08x %08x %08x %08x %08x %08x\n", s.channel, s.layer[0], s.layer[1], s.layer[2], s.layer[3],
		    s.layer[5], s.layer[7]);
	} else if (!mode && s.on) {
		s.on = false;
		s.state = kNothing;
		s.nexts = 0;
		nextList(s.firmware);
		for (unsigned i = 0; i < 100 && oursAt(listAt(kActive)) >= 0; i++) {
			IOSleep(1);
		}
		for (uint32_t i = 0; i < kLists * kWords; i++) {
			s.hvs[kList / 4 + kOurs + i] = s.before[i];
		}
	}
	s.direct = mode == 1;
	return true;
}

int
PIEScanoutMode()
{
	return !s.on ? 0 : s.direct ? 1 : 2;
}

bool
PIEScanoutSize(uint32_t &width, uint32_t &height, uint32_t &pitch)
{
	width = s.width;
	height = s.height;
	pitch = s.pitch;
	return s.on && s.direct;
}

// The screen is to be dark: the display has painted the firmware's framebuffer black.
void
PIEScanoutBlank(bool blank)
{
	Locked l;
	if (s.blank != blank) {
		s.blank = blank;
		if (s.on) {
			arm();
		}
	}
}

IOMemoryDescriptor *
PIEScanoutMemory(unsigned index)
{
	return index < kScreens ? s.memory[index] : nullptr;
}

// What is on the screen now, without the pointer; nullptr: what is in the firmware's framebuffer.
const void *
PIEScanoutPicture()
{
	int i = s.on ? s.screen : -1;
	return i >= 0 ? reinterpret_cast<const void *>(s.maps[i]->getVirtualAddress()) : nullptr;
}

#pragma mark Own buffers of WindowServer

// Memory for a full-screen buffer that the display can show as it is. -1: to be allocated as any other.
int
PIEScanoutOwn(uint32_t width, uint32_t height, uint32_t pitch, uint64_t bytes, IOMemoryDescriptor **memory)
{
	if (!s.lock) {
		return -1;
	}
	Locked l;
	if (!s.on || !s.direct || width != s.width || height != s.height || pitch != s.pitch || !findMemory() || bytes > s.screenBytes) {
		return -1;
	}
	const Busy busy;
	for (unsigned n = 0; n < s.own; n++) {
		const int i = int(kScreens + n);
		if (s.inUse >> i & 1 || busy.screens >> i & 1 || s.screen == i) {      // given back, but still to be seen
			continue;
		}
		if (!mapPlace(unsigned(i))) {
			return -1;
		}
		s.inUse |= 1u << i;
		*memory = s.memory[i];
		(*memory)->retain();
		return i;
	}
	return -1;
}

void
PIEScanoutReturn(int place)
{
	Locked l;
	s.inUse &= ~(1u << place);
	unsigned left = 0;
	for (unsigned i = 0; i < s.nexts; i++) {
		if (s.next[i].place != place) {
			s.next[left++] = s.next[i];
		}
	}
	s.nexts = left;
}

const uint8_t *
PIEScanoutBytes(int place)
{
	return reinterpret_cast<const uint8_t *>(s.maps[place]->getVirtualAddress());
}

// WindowServer wants to see what is in this memory. job: the GPU still draws there until that is over; 0: it does not.
bool
PIEScanoutShow(int place, uint32_t surface, uint64_t job)
{
	Locked l;
	if (!s.on || !s.direct) {
		return false;
	}
	s.dropped += s.state == kGiven && s.asked;      // older than what comes now
	s.state = kNothing;
	if (!job) {
		s.nexts = 0;
		showPlace(place, surface);
		return true;
	}
	if (s.nexts && s.next[s.nexts - 1].job == job && s.next[s.nexts - 1].place == place) {
		return true;                            // asked again
	}
	if (s.nexts == kPIEJobs) {
		memmove(s.next, s.next + 1, --s.nexts * sizeof(s.next[0]));
		s.dropped++;
	}
	s.next[s.nexts++] = {job, surface, place};
	s.waited++;
	return true;
}

// Before the GPU draws there again: the display may still read the picture that was to be seen until the end of this frame.
void
PIEScanoutWait(int place)
{
	for (unsigned ms = 0; ms < 25; ms++) {
		{
			Locked l;
			if (!s.on || s.screen == place || !(Busy().screens >> place & 1)) {
				return;
			}
			s.waits += ms == 0;
		}
		IOSleep(1);
	}
}

#pragma mark For the driver of the GPU

// The job that has to be over before there is room for the next picture; 0: none.
uint64_t
PIEScanoutPending()
{
	Locked l;
	return s.on && s.state == kGiven && s.asked && !s.over ? s.job : 0;
}

// Memory for the next picture of a surface. lost: what is in it cannot be relied on.
IOReturn
PIEScanoutTake(uint32_t surface, uint32_t width, uint32_t height, uint32_t pitch, unsigned &index, bool &lost)
{
	Locked l;
	if (!s.on || !s.direct || !surface || width != s.width || height != s.height || pitch != s.pitch) {
		return kIOReturnUnsupported;
	}
	if (s.state != kNothing && now() - s.since < kHoldUs && (s.surface != surface || (s.asked && s.state == kGiven))) {
		s.late++;
		return kIOReturnBusy;
	}
	s.dropped += s.state != kNothing;
	const Busy busy;
	int best = -1;
	for (int i = 0; i < int(kScreens); i++) {       // the one shown last: least has changed since
		if (!(busy.screens >> i & 1) && i != s.screen && (best < 0 || s.used[i] > s.used[best])) {
			best = i;
		}
	}
	if (best < 0) {                                 // the frame before is still being read, and another one waits
		s.state = kNothing;
		s.late++;
		return kIOReturnBusy;
	}
	s.state = kDrawing;
	s.asked = s.over = false;
	s.surface = surface;
	s.index = index = unsigned(best);
	s.since = now();
	s.job = 0;
	lost = s.lost;
	s.lost = false;
	s.handed++;
	return kIOReturnSuccess;
}

// It is drawn, or will be when the job is over. over: it is already.
bool
PIEScanoutGive(uint32_t surface, unsigned index, bool drawn, uint64_t job, bool over)
{
	Locked l;
	if (s.state != kDrawing || s.surface != surface || s.index != index || !drawn) {
		if (s.state == kDrawing && s.surface == surface) {
			s.state = kNothing;
		}
		s.lost = true;
		s.undrawn++;
		return !drawn;
	}
	s.state = kGiven;
	s.job = job;
	s.over = over;
	s.since = now();
	if (s.asked && over) {
		showGiven();
	}
	return true;
}

// The surface has a new picture somewhere else.
void
PIEScanoutForget(uint32_t surface)
{
	if (!s.on) {
		return;
	}
	Locked l;
	if (s.surface == surface) {
		s.state = kNothing;
	}
	s.shown = s.shown == surface ? 0 : s.shown;
}

void
PIEScanoutLeave()
{
	if (!s.on) {
		return;
	}
	Locked l;
	s.state = kNothing;
	s.shown = 0;
	s.lost = true;
}

void
PIEScanoutJobDone(uint64_t job, bool good)
{
	if (!s.on) {
		return;
	}
	Locked l;
	if (!good) {
		s.lost = true;                          // whatever it was to draw
	}
	unsigned over = 0;
	while (over < s.nexts && s.next[over].job <= job) {
		over++;
	}
	if (over) {
		const auto last = s.next[over - 1];
		s.nexts -= over;
		memmove(s.next, s.next + over, s.nexts * sizeof(s.next[0]));
		if (good || last.job != job) {
			showPlace(last.place, last.surface);
		} else {
			s.failed++;
		}
	}
	if (s.state != kGiven || s.job != job) {
		return;
	}
	s.over = true;
	if (!good) {
		s.failed++;
		s.state = kNothing;                     // the screen keeps the picture before
	} else if (s.asked) {
		showGiven();
	}
}

#pragma mark For the display

// WindowServer wants to see this surface. True: its picture is on the screen, or will be when the GPU is done.
bool
PIEScanoutSwap(uint32_t surface)
{
	Locked l;
	if (!s.on || !s.direct) {
		return false;
	}
	s.nexts = 0;
	if (s.state != kNothing && s.surface == surface) {
		s.asked = true;
		if (s.state == kGiven && s.over) {
			showGiven();
		}
		return true;
	}
	if (s.shown == surface && s.screen >= 0) {
		return true;
	}
	if (s.state == kGiven && s.asked) {             // older than what comes now
		s.state = kNothing;
		s.dropped++;
	}
	return false;
}

// The picture is in the firmware's framebuffer this time.
void
PIEScanoutFirmware()
{
	Locked l;
	s.nexts = 0;
	if (s.on && s.screen >= 0) {
		s.screen = -1;
		s.shown = 0;
		arm();
	}
}

// pixels: w * h premultiplied BGRA, if they are new; nullptr: only the place is. w 0: no pointer.
void
PIEScanoutPointer(const uint32_t *pixels, int32_t x, int32_t y, int32_t w, int32_t h)
{
	Locked l;
	if (!s.on) {
		return;
	}
	const uint32_t side = kPointerSide;
	int32_t columns = MIN(w, int32_t(side)), rows = MIN(h, int32_t(side));
	if (columns <= 0 || rows <= 0) {
		if (s.pointer < 0) {
			return;
		}
		s.pointer = -1;
	} else {
		if (pixels) {
			const Busy busy;
			int p = 0;
			while (busy.pointers >> p & 1) {
				p++;                    // two at most are busy
			}
			uint8_t *to = reinterpret_cast<uint8_t *>(s.pointerMap->getVirtualAddress()) + uint32_t(p) * kPointerBytes;
			for (int32_t r = 0; r < rows; r++) {
				bcopy(pixels + size_t(r) * size_t(w), to + uint32_t(r) * kPointerRow, size_t(columns) * 4);
			}
			s.pointer = p;
		} else if (s.pointer < 0 || (s.x == x && s.y == y && s.w == columns && s.h == rows)) {
			return;
		}
		s.x = x;
		s.y = y;
		s.w = columns;
		s.h = rows;
	}
	s.moves++;
	arm();
}

#pragma mark What it looks like

namespace {

struct Text {
	static constexpr size_t kSize = 6000;
	char   *bytes;
	size_t  used;
	__printflike(2, 3) void say(const char *format, ...) {
		va_list list;
		va_start(list, format);
		used += size_t(vscnprintf(bytes + used, kSize - used, format, list));
		va_end(list);
	}
};

const uint8_t *
bytesAt(uint32_t bus)
{
	const uint64_t at = bus & 0x3fffffff, bytes = uint64_t(s.pitch) * s.height;
	if (at - (s.framebuffer & 0x3fffffff) < bytes) {
		return s.framebufferBytes + (at - (s.framebuffer & 0x3fffffff));
	}
	for (unsigned i = 0; i < kPlaces; i++) {
		if (s.maps[i] && at - placeAt(i) < bytes) {
			return reinterpret_cast<const uint8_t *>(s.maps[i]->getVirtualAddress()) + (at - placeAt(i));
		}
	}
	const uint64_t pointers = s.pool + kScreens * s.screenBytes;
	return at - pointers < kPointers * kPointerBytes ? reinterpret_cast<const uint8_t *>(s.pointerMap->getVirtualAddress()) + (at - pointers) : nullptr;
}

} // namespace

// It does what the hardware does: goes through the list that is in use. So a wrong list makes a wrong screenshot.
bool
PIEScreenRow(uint32_t row, uint32_t *pixels)
{
	if (!s.on || row >= s.height) {
		return false;
	}
	Locked l;
	uint32_t at = s.on ? listAt(kActive) : kListWords;
	bzero(pixels, size_t(s.width) * 4);
	for (unsigned i = 0; i < 4 && at + kLayerWords < kListWords; i++, at += kLayerWords) {
		uint32_t w[kLayerWords];
		for (uint32_t k = 0; k < kLayerWords; k++) {
			w[k] = read(kList + 4 * (at + k));
		}
		if (w[0] & kEnd || (w[0] >> 24 & 63) != kLayerWords) {
			break;
		}
		const uint32_t x = w[1] & 0x3fff, y = w[1] >> 16 & 0xfff, high = w[3] >> 16 & 0x1fff;
		const uint32_t wide = x < s.width ? MIN(w[3] & 0x1fff, s.width - x) : 0;
		const uint8_t *from = bytesAt(w[5]);
		if (!from || row < y || row - y >= high) {
			continue;
		}
		const uint32_t *in = reinterpret_cast<const uint32_t *>(from + uint64_t(row - y) * (w[7] & 0xffff));
		for (uint32_t k = 0; k < wide; k++) {
			const uint32_t c = in[k], left = w[2] >> 30 ? 0 : 255 - (c >> 24), old = pixels[x + k];
			uint32_t sum = 0xff000000;
			for (unsigned b = 0; b < 24; b += 8) {
				sum |= MIN((c >> b & 255) + ((old >> b & 255) * left + 127) / 255, 255u) << b;
			}
			pixels[x + k] = sum;
		}
	}
	return true;
}

static int
macflipInfo SYSCTL_HANDLER_ARGS
{
	if (proc_suser(req->p)) {
		return EPERM;
	}
	Text t = {s.lock ? static_cast<char *>(IOMallocZeroData(Text::kSize)) : nullptr, 0};
	if (!t.bytes) {
		return ENXIO;
	}
	IOLockLock(s.lock);
	if (map()) {
		for (uint32_t r = 0; r < 0x80; r += 4) {
			t.say("%s%08x", r % 32 ? " " : r ? "\n" : "", read(r));
		}
		for (uint32_t c = 0; c < kChannels; c++) {
			uint32_t at = read(kActive + 4 * c) & (kListWords - 1);
			t.say("\noutput %u: control %08x, status %08x, list at %u, next %u", c, read(kControl + c * kChannelStride), read(kStatus + c * kChannelStride),
			    at, read(kHead + 4 * c) & (kListWords - 1));
			for (unsigned i = 0; i < 6 && at + 32 < kListWords && read(kControl + c * kChannelStride) & kEnabled; i++) {
				uint32_t w = read(kList + 4 * at), words = w & kEnd ? 1 : w >> 24 & 63;
				t.say("\n ");
				for (uint32_t k = 0; k < words && k < 32; k++) {
					t.say(" %08x", read(kList + 4 * (at + k)));
				}
				if (w & kEnd || !words) {
					break;
				}
				at += words;
			}
		}
		uint32_t some = 0;
		for (uint32_t i = 0; i < kLists * kWords; i++) {
			some += read(kList + 4 * (kOurs + i)) != 0;
		}
		t.say("\nour place: %u of %u words are not 0", some, uint32_t(kLists * kWords));
	}
	t.say("\non %d, direct %d, screen %d, pointer %d at %d,%d %dx%d, state %d; handed out %llu, given back undrawn %llu; pictures %llu, pointer %llu, late %llu, dropped %llu, failed %llu, lists taken %llu\nWindowServer's own buffers: room for %u, in use %d; waited %llu for the GPU, %llu for the display\n",
	    s.on, s.direct, s.screen, s.pointer, s.x, s.y, s.w, s.h, int(s.state), s.handed, s.undrawn, s.flips, s.moves, s.late, s.dropped, s.failed, s.taken,
	    s.own, __builtin_popcount(s.inUse >> kScreens), s.waited, s.waits);
	IOLockUnlock(s.lock);
	int error = SYSCTL_OUT(req, t.bytes, t.used + 1);
	IOFreeData(t.bytes, Text::kSize);
	return error;
}
SYSCTL_PROC(_kern, OID_AUTO, macflip_info, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, macflipInfo, "A",
    "the display hardware's lists, and the pictures shown without a copy");
