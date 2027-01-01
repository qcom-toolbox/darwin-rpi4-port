// SPDX-License-Identifier: MIT
// The Raspberry Pi 4's GPU, V3D 4.2 (device tree: brcm,2711-v3d): power, address translation, buffers, jobs.
// docs/M14-gpu.md has the plan and the sources. The register facts are those of Linux's drivers/gpu/drm/v3d and
// drivers/pmdomain/bcm/bcm2835-power.c. The calls for programs are ProjectMalum's (malum-kext/v3d_jobs.h, MIT,
// Copyright (c) 2026 cam396 and the pectin contributors), so that its Metal plug-in can use this driver later.
//
// Nothing here touches the GPU until it is asked to: with the boot argument v3d=1, by a program that opens the service, or
// by "sysctl kern.v3dtest=N". v3d=2 and 3 are dry runs without a GPU, for QEMU: the registers are plain memory. With 2
// every job runs into its time limit, with 3 every job is done at once, except a copy to nowhere, which fails.
//
// macgpu=1 announces the GPU to XNU's Metal, which then loads ProjectMalum's plug-in; WindowServer and root may use it,
// with macgpu=2 every program. All programs share one address space on the GPU: one can read what another has drawn, as on
// Linux. With XNU 12 (macos12=1) 1 counts as 2: its programs draw all that has the accent colour (ticks, the arrows of
// menus) through Metal, and leave it out without. "sysctl kern.macgpu=0" gives WindowServer back to the CPU at its next start, and so do
// three starts in a row that did not last ten minutes.
#include <IOKit/IOBSD.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <sys/kauth.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include "PIEMacSurface.h"
#include "RPiPlatform.h"

// Power management and the bus bridges ("rpivid_asb"); every write needs the password.
enum : uint32_t {
	kPassword = 0x5a000000, kPMGrafx = 0x10c, kResetReleased = 1 << 6,
	kBridgeSlave = 0x08, kBridgeMaster = 0x0c, kBridgeStop = 1 << 0, kBridgeStopped = 1 << 1,
};
// Registers shared by the cores ("hub").
enum : uint32_t {
	kHubIdent0 = 0x08, kHubIdent1 = 0x0c, kHubIdent2 = 0x10, kHubIdent3 = 0x14,
	kHubIntSts = 0x50, kHubIntClr = 0x58, kHubIntMaskSet = 0x60, kHubIntMaskClr = 0x64,
	kHubCopyDone = 1 << 1, kHubFault = 1 << 3 | 1 << 4 | 1 << 5,
	kCopyCs = 0x400, kCopyIcfg = 0x408, kCopyIia = 0x40c, kCopyIca = 0x410, kCopyIis = 0x414, kCopyIua = 0x418,
	kCopyIoa = 0x41c, kCopyIos = 0x420, kCopyCoef = 0x424, kCopyUseCoef = 1u << 31,
	kPageCache = 0x1000, kPageCacheEnable = 1, kPageCacheFlush = 2, kPageCacheFlushing = 4,
	kMMUCtl = 0x1200, kMMUTable = 0x1204, kMMUFaultId = 0x122c, kMMUIllegal = 0x1230, kMMUFaultAddress = 0x1234,
	kMMUDebug = 0x1238, kMMUClear = 1 << 2, kMMUClearing = 1 << 7,
	// Enable; stop and report accesses to pages that are not there, writes to read-only pages, addresses above the cap.
	kMMUOn = 1 << 0 | 1 << 16 | 1 << 18 | 1 << 19 | 1 << 10 | 1 << 11 | 1 << 25 | 1 << 26,
};
// Registers of the one core.
enum : uint32_t {
	kIdent0 = 0x00, kIdent1 = 0x04, kIdent2 = 0x08, kSliceCaches = 0x24, kL2 = 0x30, kL2Start = 0x34, kL2End = 0x38,
	kL2Busy = 1 << 0, kL2Clean = 2 << 1, kL2FlushWrites = 1 << 8,
	kIntSts = 0x50, kIntClr = 0x58, kIntMaskSet = 0x60, kIntMaskClr = 0x64,
	kRenderDone = 1 << 0, kBinDone = 1 << 1, kBinNoMemory = 1 << 2, kComputeDone = 1 << 7,
	kBinCs = 0x100, kRenderCs = 0x104, kBinCa = 0x110, kRenderCa = 0x114, kBinTiles = 0x15c, kBinStart = 0x160,
	kRenderStart = 0x164, kBinEnd = 0x168, kRenderEnd = 0x16c, kBinMemory = 0x170, kBinMemorySize = 0x174,
	kBinTilesEnable = 1 << 1, kMoreMemory = 0x308, kMoreMemorySize = 0x30c,
	kGuardStatus = 0x800, kGuardConfig = 0x804, kGuardStop = 1 << 1, kGuardBusy = 0x7f7f0038,
	kComputeStatus = 0x900, kComputeConfig = 0x904, kErrors = 0xf20,
};
enum : uint32_t { kPageValid = 1 << 28, kPageWritable = 1 << 29, kIllegalOn = 1u << 31 };
static constexpr uint32_t kGPUPage = 4096, kPages = 1 << 20, kUserPage = 16384;
static constexpr uint32_t kSpare = 8 << 20, kSparePiece = 1 << 20;     // for lists of a job that need more memory than it brought
static constexpr uint32_t kLimitMs = 2000;               // for one job. Faults end it at once; a texture of 64 MB takes the copy unit 0.4 s
static constexpr uint32_t kFirmwareClock = 5;           // the firmware's number for V3D's clock

// The calls and their records, as in ProjectMalum's v3d_jobs.h.
enum {
	kGetInfo = 0, kCreateBuffer = 2, kReleaseBuffer = 3, kSubmitCopy = 4, kSubmitRender = 5, kSubmitCompute = 6, kSyncBuffer = 7,
	kImportSurface = 8, kDisplaySize = 9, kQueueRender = 12, kQueueCopy = 13, kWaitJob = 14, kAskQueue = 15, kDisplaySwaps = 19,
	kSetPicture = 20, kDirect = 21, kQueueCompute = 22,
	// The same calls again, under numbers that the sandbox of Safari's GPU process lets pass without a line in the log.
	kQuietRender = 28, kQuietCopy = 29, kQuietRelease = 30, kQuietCompute = 31,
	// Memory types: what the display reads (PIEMacScanout.cpp).
	kScreenMemory = 0xFB00, kScreens = 3,
};
struct GPUInfo {
	uint32_t hubIdent[4], ident[3], version, revision, qpus, vaBits, paBits, board, armHz[3], v3dHz[3], temperature, throttled;
	uint32_t test[5];
	uint64_t shown, copies, renders, computes;
};
struct CopyJob {
	uint32_t icfg, iia, iis, ica, iua, ioa, ios, ioc, coef[4];
};
struct RenderJob {
	uint32_t binStart, binEnd, start, end, tileMemory, tileMemorySize, tileState;
};
struct ComputeJob {
	uint32_t config[7], config7;
};
enum : uint32_t { kJobBuffers = 64, kCleanAround = 1, kMarksReads = 2, kOnlyRead = 1u << 31 };
struct QueuedCopy {
	CopyJob job;
	uint32_t flags, count, buffers[kJobBuffers];
};
struct QueuedRender {
	RenderJob job;
	uint32_t flags, count, buffers[kJobBuffers];
};
struct QueuedCompute {
	ComputeJob job;
	uint32_t count, buffers[kJobBuffers];
};
static_assert(sizeof(GPUInfo) == 136 && sizeof(CopyJob) == 48 && sizeof(RenderJob) == 28 && sizeof(ComputeJob) == 32);
static_assert(sizeof(QueuedCopy) == 312 && sizeof(QueuedRender) == 292 && sizeof(QueuedCompute) == 292);
// Why a job failed, and what is known about the address: the numbers of v3d_jobs.h.
enum : uint32_t {
	kFailOffline = 1, kFailFlush = 3, kFailBinFault = 4, kFailBinMemory = 5, kFailBinTime = 6, kFailRenderFault = 7, kFailRenderTime = 8,
	kFailClean = 9, kFailCopy = 15, kFailCompute = 16,
	kKnowAddress = 1, kInBuffer = 2, kBehindBuffer = 4, kListed = 16, kWasReset = 64,
};

struct Buffer {
	Buffer             *next, **link;               // by address; link: what points to this one
	Buffer             *later;                      // of those given back: by time
	IOMemoryDescriptor *memory;
	OSObject           *surface;                    // the one it belongs to, if it was not made here
	const void         *owner;
	uint64_t            last;                       // given back: the job after which it can go
	uint32_t            handle, page, pages;        // where the GPU sees it, in GPU pages
	bool                uncached;                   // never in the CPU's caches
	uint32_t address() const { return page * kGPUPage; }
	void *bytes() const { return static_cast<IOBufferMemoryDescriptor *>(memory)->getBytesNoCopy(); }
};

struct Job {
	enum Kind : uint8_t { kCopy, kRender, kCompute } kind;
	bool        dropped;                            // its program does not want it any more
	const void *owner;
	union {
		CopyJob    copy;
		RenderJob  render;
		ComputeJob compute;
	};
	uint32_t    flags, count;
	uint64_t    onlyRead;                           // a bit for each buffer
	Buffer     *buffers[kJobBuffers];               // not their numbers: a program may give one back while the job runs
};
static_assert(kJobBuffers <= 64);
// What became of a job, for those who ask later.
struct Outcome {
	uint64_t    number, us, detail[4];
	const void *owner;
	IOReturn    result;
};

// Metal asks for services of this class (IOGraphicsFamily's, which this system does not have) and reads their properties.
class IOAccelerator : public IOService {
	OSDeclareDefaultStructors(IOAccelerator)
};

// The picture of a surface that WindowServer has converted to the display's format, in a buffer of its own.
struct Picture {
	Buffer      *buffer;
	IOMemoryMap *map;
	uint32_t     surface, pitch;
	uint64_t     used;
};

class PIEV3D final : public IOAccelerator {
	OSDeclareFinalStructors(PIEV3D)
public:
	bool start(IOService *provider) override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
	bool serializeProperties(OSSerialize *s) const override;
	using IOAccelerator::copyProperty;
	OSObject *copyProperty(const OSSymbol *key) const override;
	// All of these with the lock held.
	IOReturn powerOn();
	Buffer *create(uint64_t size, const void *owner);
	Buffer *import(task_t task, uint32_t surface, const void *owner);
	Buffer *add(IOMemoryDescriptor *memory, OSObject *surface, const void *owner);
	Buffer *find(uint32_t handle, const void *owner);
	void release(Buffer *b);
	bool sync(Buffer *b, uint64_t from = 0, uint64_t bytes = 0);
	IOReturn list(Job &j, uint32_t count, const uint32_t *numbers);
	IOReturn submit(const Job &j, uint64_t *number);
	uint64_t lastDrawing(const OSObject *surface);
	void waitForDisplay(const Job &j);
	IOReturn waitFor(uint64_t number, uint64_t us, bool drop, const void *owner);
	IOReturn run(Job::Kind kind, const void *record, size_t size, const void *owner, uint64_t *us);
	IOReturn copy(const CopyJob &j, uint64_t *us) { return run(Job::kCopy, &j, sizeof(j), this, us); }
	void leave(const void *owner);
	void info(GPUInfo &i);
	IOReturn test(int which);
	void announce();
	IOReturn setPicture(uint32_t surface, Buffer *b, uint32_t pitch);
	bool picture(const PIESurfaceView &surface, PIESurfaceView &out);
	const Outcome &outcome(uint64_t number) { return outcomes[number % kOutcomes]; }
	enum { kHandles = 16384, kQueue = kPIEJobs, kOutcomes = 1024 };
	IOLock  *lock;
	bool     on;
	uint64_t submitted, completed, lastFailed, failures;
	char     report[6000];
private:
	void say(const char *format, ...) __printflike(2, 3);
	uint32_t read(uintptr_t base, uint32_t reg) { return *reinterpret_cast<volatile uint32_t *>(base + reg); }
	void write(uintptr_t base, uint32_t reg, uint32_t value) {
		__builtin_arm_dsb(0xf);                 // what the GPU is to read must have left the CPU
		*reinterpret_cast<volatile uint32_t *>(base + reg) = value;
	}
	bool clears(uintptr_t base, uint32_t reg, uint32_t bits, unsigned limit);
	bool bridge(uint32_t reg, bool run);
	uint32_t clock(uint32_t tag, uint32_t value);
	bool mapAll();
	bool prepare();
	bool flushPages();
	void powerOff();
	void recover(const char *what);
	void remove(Buffer *b);
	void removeGone();
	static void interrupt(OSObject *target, void *, IOService *, int);
	void look();
	uint32_t wait(uint32_t coreBits, uint32_t hubBits, uint64_t begin, unsigned limitMs);
	void dropCaches();
	bool cleanCaches();
	// These run in the driver's own thread, without the lock. They return 0 or why it failed.
	[[noreturn]] static void work(void *self, wait_result_t);
	uint32_t runCopy(const CopyJob &j);
	uint32_t runRender(const RenderJob &j);
	uint32_t runCompute(const ComputeJob &j);
	void syncAll(const Job &j, bool after);
	void count(const Job &j, uint64_t us);
	void measure();
	void describe(Outcome &o, const Job &j, uint32_t why);
	IOReturn testCopy();
	IOReturn testFault();
	IOReturn testQueue();

	IOService   *device;
	IOMemoryMap *maps[4];
	uintptr_t    pm, asb, hub, core;
	uint32_t    *table;                             // one entry for each GPU page of the 4 GB
	IOBufferMemoryDescriptor *tableMemory, *scratch, *dryRegisters;
	Buffer     **handles, *first, *gone, **goneEnd, *spare;
	uint32_t     lastHandle, spareUsed;
	Picture      pictures[6];
	Job         *jobs;
	Outcome     *outcomes;
	Job         *running;                           // the one the GPU is at
	bool         dead, tableChanged;
	IOSimpleLock *statusLock;                       // the status registers, also at interrupt time
	bool         powered, interrupts;
	uint32_t     seen, interruptCount;              // what they said, until somebody takes it: core, hub << 16
	uint32_t     faultAddress, faultId, counts[3], clockHz;
	size_t       said;
	uint64_t     busy, busyThen, measured;          // in microseconds: at work so far; the same and the time at the last look
	OSNumber    *load, *memoryUse;                  // in the property PerformanceStatistics
};

class PIEV3DUserClient final : public IOUserClient {
	OSDeclareFinalStructors(PIEV3DUserClient)
public:
	bool start(IOService *provider) override;
	IOReturn clientClose() override;
	IOReturn clientMemoryForType(UInt32, IOOptionBits *, IOMemoryDescriptor **) override;
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
	bool initWithTask(task_t owner, void *security, UInt32 type, OSDictionary *properties) override {
		task = owner;                           // for the surfaces it may use
		return IOUserClient::initWithTask(owner, security, type, properties);
	}
	void free() override {
		OSSafeReleaseNULL(used);
		OSSafeReleaseNULL(last);
		IOUserClient::free();
	}
	OSNumber *used, *last;                          // nanoseconds of the GPU; when its last job was over. In the property AppUsage
private:
	void answer(IOExternalMethodArguments *a, uint64_t number);
	bool maySeeScreen();
	Buffer *screen(unsigned index);
	IOReturn direct(IOExternalMethodArguments *a);
	template <typename Record> IOReturn queue(IOExternalMethodArguments *a, Job::Kind kind, uint32_t flags, uint32_t count, const uint32_t *buffers);
	PIEV3D  *gpu;
	task_t   task;
	uint32_t screens[kScreens];                     // the handles
	bool     shut;
};

OSDefineMetaClassAndStructors(IOAccelerator, IOService)
OSDefineMetaClassAndFinalStructors(PIEV3D, IOAccelerator)
OSDefineMetaClassAndFinalStructors(PIEV3DUserClient, IOUserClient)

static PIEV3D *gGPU;
static uint32_t v3d_mode, v3d_open;                     // the boot arguments v3d, and v3dopen=1: not only for root
extern "C" bool pie_macos12;                            // osfmk/ipc/ipc_policy.c, xnu/patches/0021
static int      macgpu, macgpuStarts;                   // the boot argument; WindowServer's starts in a row with the GPU
static uint64_t macgpuLast;
enum { kMacgpuStarts = 3, kMacgpuCalm = 600 * 1000 * 1000 };       // microseconds

static bool
isWindowServer(task_t task)
{
	return !strcmp(proc_best_name(current_proc()), "WindowServer") && IOTaskHasEntitlement(task, "com.apple.private.kernel.work-interval");
}

static bool
dry()
{
	return v3d_mode == 2 || v3d_mode == 3;
}

static uint64_t
now()                   // in microseconds
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000;
}

#pragma mark Power

void
PIEV3D::say(const char *format, ...)
{
	char line[400];
	va_list list;
	va_start(list, format);
	vsnprintf(line, sizeof(line), format, list);
	va_end(list);
	IOLog("PIEV3D: %s\n", line);
	if (said < sizeof(report)) {
		said += size_t(snprintf(report + said, sizeof(report) - said, "%s\n", line));
	}
}

bool
PIEV3D::clears(uintptr_t base, uint32_t reg, uint32_t bits, unsigned limit)     // in microseconds
{
	if (v3d_mode == 3) {
		return true;
	}
	for (uint64_t begin = now();; IODelay(1)) {
		bool late = now() - begin > limit;
		if (!(read(base, reg) & bits)) {
			return true;
		}
		if (late) {
			return false;
		}
	}
}

// Lets one of the two bridges between the GPU and memory run, or stops it.
bool
PIEV3D::bridge(uint32_t reg, bool run)
{
	uint32_t old = read(asb, reg) & 0xffffff;
	write(asb, reg, kPassword | (run ? old & ~kBridgeStop : old | kBridgeStop));
	for (uint64_t begin = now();; IODelay(1)) {
		bool late = now() - begin > 100;
		if (!(read(asb, reg) & kBridgeStopped) == run || dry()) {
			return true;
		}
		if (late) {
			say("bridge %x does not %s: %08x", reg, run ? "start" : "stop", read(asb, reg));
			return false;
		}
	}
}

// One of the firmware's calls about V3D's clock. Returns the answer, 0 for none.
uint32_t
PIEV3D::clock(uint32_t tag, uint32_t value)
{
	uint32_t data[3] = {kFirmwareClock, value, 0};
	if (dry()) {
		return 0;
	}
	// Setting the rate takes a third word: whether to leave the "turbo" settings alone.
	return RPiFirmwareProperty(tag, data, tag == 0x00038002 ? 12 : 8) == kIOReturnSuccess ? data[1] : 0;
}

bool
PIEV3D::mapAll()
{
	if (core) {
		return true;
	}
	IOService *power = IOService::copyMatchingService(IOService::nameMatching("brcm,bcm2711-pm"));
	if (!power) {
		say("no power controller in the device tree");
		return false;
	}
	power->getResources();
	maps[0] = power->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
	maps[1] = power->mapDeviceMemoryWithIndex(2, kIOMapInhibitCache);
	power->release();
	maps[2] = device->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
	maps[3] = device->mapDeviceMemoryWithIndex(1, kIOMapInhibitCache);
	if (!maps[0] || !maps[1] || !maps[2] || !maps[3]) {
		say("registers not mapped: %d %d %d %d", !!maps[0], !!maps[1], !!maps[2], !!maps[3]);
		return false;
	}
	say("registers at 0x%llx, 0x%llx, 0x%llx, 0x%llx", maps[0]->getPhysicalAddress(), maps[1]->getPhysicalAddress(),
	    maps[2]->getPhysicalAddress(), maps[3]->getPhysicalAddress());
	if (dry()) {
		dryRegisters = IOBufferMemoryDescriptor::withOptions(kIODirectionInOut, 0xd000, PAGE_SIZE);
		if (!dryRegisters) {
			return false;
		}
		uintptr_t base = uintptr_t(dryRegisters->getBytesNoCopy());
		bzero(reinterpret_cast<void *>(base), 0xd000);
		pm = base;
		asb = base + 0x1000;
		hub = base + 0x2000;
		core = base + 0x8000;
		const uint32_t hubs[4] = { 0x42554856, 0x000e1124, 0x00000100, 0x00000e00 };   // what a real Pi 4 says
		const uint32_t cores[3] = { 0x04443356, 0x81001422, 0x40078121 };
		for (unsigned i = 0; i < 4; i++) {
			write(hub, kHubIdent0 + i * 4, hubs[i]);
		}
		for (unsigned i = 0; i < 3; i++) {
			write(core, kIdent0 + i * 4, cores[i]);
		}
		write(hub, kMMUDebug, 0x550);
		return true;
	}
	pm = maps[0]->getVirtualAddress();
	asb = maps[1]->getVirtualAddress();
	hub = maps[2]->getVirtualAddress();
	core = maps[3]->getVirtualAddress();
	return true;
}

// The order is Linux's: clock, reset released, then the bridges, the one to memory first. Until all of that is done, the
// GPU's own registers must not be touched: the access never ends well.
IOReturn
PIEV3D::powerOn()
{
	if (on) {
		return kIOReturnSuccess;
	}
	if (dead || !table || !mapAll()) {
		return kIOReturnNotReady;
	}
	say("before: power %08x, bridges %08x %08x, clock %u Hz", read(pm, kPMGrafx), read(asb, kBridgeMaster),
	    read(asb, kBridgeSlave), clock(0x00030002, 0));
	uint32_t most = clock(0x00030004, 0);
	clock(0x00038001, 1);                           // on
	if (most) {
		clock(0x00038002, most);
	}
	clockHz = clock(0x00030002, 0);
	IODelay(10);                                    // the reset takes 32 clocks to get through
	write(pm, kPMGrafx, kPassword | (read(pm, kPMGrafx) & 0xffffff) | kResetReleased);
	IODelay(10);
	if (!bridge(kBridgeMaster, true) || !bridge(kBridgeSlave, true)) {
		powerOff();
		return kIOReturnTimeout;
	}
	say("after: power %08x, bridges %08x %08x, clock %u Hz of at most %u, measured %u", read(pm, kPMGrafx),
	    read(asb, kBridgeMaster), read(asb, kBridgeSlave), clockHz, most, clock(0x00030047, 0));
	if (!prepare()) {
		powerOff();
		dead = true;
		return kIOReturnUnsupported;
	}
	if (!interrupts && !dry()) {                    // only now: before, the GPU could ask without end and nobody would answer it
		interrupts = device->registerInterrupt(0, this, &PIEV3D::interrupt) == kIOReturnSuccess;
		say("interrupt: %s", interrupts ? "yes" : "NONE, so it looks every millisecond");
		if (interrupts) {
			device->enableInterrupt(0);
		}
	}
	if (interrupts) {
		write(core, kIntMaskClr, kRenderDone | kBinDone | kBinNoMemory | kComputeDone);
		write(hub, kHubIntMaskClr, kHubCopyDone | kHubFault);
	}
	on = true;
	if (!spare) {
		spare = create(kSpare, this);
	}
	return kIOReturnSuccess;
}

void
PIEV3D::powerOff()
{
	on = false;
	IOInterruptState old = IOSimpleLockLockDisableInterrupt(statusLock);
	if (powered) {
		write(core, kIntMaskSet, ~0u);
		write(hub, kHubIntMaskSet, ~0u);
		powered = false;                        // from here on no interrupt reads its registers
	}
	IOSimpleLockUnlockEnableInterrupt(statusLock, old);
	bridge(kBridgeSlave, false);
	bridge(kBridgeMaster, false);
	write(pm, kPMGrafx, kPassword | (read(pm, kPMGrafx) & 0xffffff & ~kResetReleased));
	IODelay(10);
}

// What the GPU needs after each reset.
bool
PIEV3D::prepare()
{
	uint32_t h0 = read(hub, kHubIdent0), h1 = read(hub, kHubIdent1), h2 = read(hub, kHubIdent2), h3 = read(hub, kHubIdent3);
	uint32_t c1 = read(core, kIdent1), d = read(hub, kMMUDebug), version = (h1 & 15) * 10 + (h1 >> 4 & 15);
	say("hub %08x %08x %08x %08x, core %08x %08x %08x, mmu %08x", h0, h1, h2, h3, read(core, kIdent0), c1,
	    read(core, kIdent2), d);
	say("V3D %u.%u.%u: %u cores, %u slices of %u QPUs, %u texture units, addresses of %u bits, memory of %u bits", version / 10,
	    version % 10, h3 >> 8 & 255, h1 >> 8 & 15, c1 >> 4 & 15, c1 >> 8 & 15, c1 >> 12 & 15, 30 + (d >> 4 & 15), 30 + (d >> 8 & 15));
	if (version != 42) {
		say("not the GPU this driver is for");
		return false;
	}
	write(core, kIntMaskSet, ~0u);
	write(hub, kHubIntMaskSet, ~0u);
	write(core, kIntClr, ~0u);
	write(hub, kHubIntClr, ~0u);
	write(core, kL2Start, 0);
	write(core, kL2End, ~0u);
	uint32_t config = read(core, kGuardConfig);
	if (config & kGuardStop) {
		write(core, kGuardConfig, config & ~kGuardStop);
	}
	write(hub, kMMUTable, uint32_t(tableMemory->getPhysicalSegment(0, nullptr, kIOMemoryMapperNone) / kGPUPage));
	write(hub, kMMUCtl, kMMUOn);
	write(hub, kMMUIllegal, uint32_t(scratch->getPhysicalSegment(0, nullptr, kIOMemoryMapperNone) / kGPUPage) | kIllegalOn);
	write(hub, kPageCache, kPageCacheEnable);
	bool ok = flushPages();
	powered = true;
	return ok;
}

bool
PIEV3D::flushPages()
{
	write(hub, kPageCache, kPageCacheEnable | kPageCacheFlush);
	bool ok = clears(hub, kPageCache, kPageCacheFlushing, 50000);
	write(hub, kMMUCtl, read(hub, kMMUCtl) | kMMUClear);
	ok = clears(hub, kMMUCtl, kMMUClearing, 50000) && ok;
	if (!ok) {
		say("the GPU does not take the new page table: %08x %08x", read(hub, kPageCache), read(hub, kMMUCtl));
	}
	tableChanged = false;
	return ok;
}

#pragma mark Buffers

bool
PIEV3D::start(IOService *provider)
{
	if (!IOAccelerator::start(provider)) {
		return false;
	}
	device = provider;
	PE_parse_boot_argn("macgpu", &macgpu, sizeof(macgpu));
	if (pie_macos12 && macgpu == 1) {
		macgpu = 2;
	}
	PE_parse_boot_argn("v3d", &v3d_mode, sizeof(v3d_mode));
	PE_parse_boot_argn("v3dopen", &v3d_open, sizeof(v3d_open));
	lock = IOLockAlloc();
	statusLock = IOSimpleLockAlloc();
	handles = IONewZero(Buffer *, kHandles);
	jobs = IONewZero(Job, kQueue);
	outcomes = IONewZero(Outcome, kOutcomes);
	goneEnd = &gone;
	// The table must be in one piece, which is easiest to get this early.
	tableMemory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache, kPages * 4, ~uint64_t(kGPUPage - 1));
	scratch = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache, PAGE_SIZE, ~uint64_t(kGPUPage - 1));
	if (!lock || !statusLock || !handles || !jobs || !outcomes || !tableMemory || !scratch) {
		IOLog("PIEV3D: no memory\n");
		return false;
	}
	table = static_cast<uint32_t *>(tableMemory->getBytesNoCopy());
	bzero(table, kPages * 4);
	bzero(scratch->getBytesNoCopy(), PAGE_SIZE);
	thread_t thread;
	if (kernel_thread_start(work, this, &thread) != KERN_SUCCESS) {
		return false;
	}
	thread_deallocate(thread);
	gGPU = this;
	if (macgpu) {
		announce();
	}
	registerService();
	IOLog("PIEV3D: ready, the GPU itself is not touched yet\n");
	if (v3d_mode == 1) {
		IOLockLock(lock);
		test(9);
		IOLockUnlock(lock);
	}
	return true;
}

// Gives the GPU an address for memory that is wired already.
Buffer *
PIEV3D::add(IOMemoryDescriptor *memory, OSObject *surface, const void *owner)
{
	uint64_t size = memory->getLength();
	uint32_t pages = uint32_t((size + kGPUPage - 1) / kGPUPage), page = 16;     // never address 0: it means "none" to parts of the GPU
	Buffer **at = &first;
	// One page stays free behind each buffer: what runs over its end is stopped there.
	while (*at && page + pages + 1 > (*at)->page) {
		page = ((*at)->page + (*at)->pages + 1 + 15) & ~15u;
		at = &(*at)->next;
	}
	uint32_t handle = lastHandle;
	for (unsigned i = 0; i < kHandles; i++) {               // the one freed longest ago, not the last one
		handle = handle % (kHandles - 1) + 1;
		if (!handles[handle]) {
			break;
		}
	}
	if (page + pages >= kPages || handles[handle]) {
		return nullptr;
	}
	for (uint32_t i = 0; i < pages;) {
		IOByteCount length = 0;
		uint64_t from = memory->getPhysicalSegment(uint64_t(i) * kGPUPage, &length, kIOMemoryMapperNone);
		if (!from || from % kGPUPage || length < kGPUPage) {
			bzero(table + page, i * 4);
			return nullptr;
		}
		for (; length >= kGPUPage && i < pages; i++, from += kGPUPage, length -= kGPUPage) {
			table[page + i] = uint32_t(from / kGPUPage) | kPageValid | kPageWritable;
		}
	}
	auto *b = IOMallocType(Buffer);
	*b = Buffer{*at, at, nullptr, memory, surface, owner, 0, handle, page, pages, false};
	if (*at) {
		(*at)->link = &b->next;
	}
	*at = b;
	handles[handle] = b;
	lastHandle = handle;
	tableChanged = true;
	return b;
}

Buffer *
PIEV3D::create(uint64_t size, const void *owner)
{
	if (!size || size > 512u << 20) {
		return nullptr;
	}
	size = (size + kUserPage - 1) & ~uint64_t(kUserPage - 1);
	// The driver's own can be read and written here. Those of programs get no kernel address: there is room for 96 MB at most.
	const bool own = owner == this;
	auto *memory = own ? IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared, size, kUserPage) :
	    IOBufferMemoryDescriptor::inTaskWithOptions(nullptr, kIODirectionInOut | kIOMemoryKernelUserShared | kIOMemoryPageable,
	    size, kUserPage);
	if (!memory) {
		return nullptr;
	}
	if (memory->prepare() == kIOReturnSuccess) {
		if (own) {
			bzero(memory->getBytesNoCopy(), size);
		}
		if (Buffer *b = add(memory, nullptr, owner)) {
			sync(b);
			return b;
		}
		memory->complete();
	}
	memory->release();
	return nullptr;
}

// The pixels of a surface (IOSurface), so that the GPU can draw into what a program or the display shows.
Buffer *
PIEV3D::import(task_t task, uint32_t surface, const void *owner)
{
	IOMemoryDescriptor *memory;
	OSObject *object = PIESurfaceCopy(task, surface, &memory);
	if (!object) {
		return nullptr;
	}
	if (memory->prepare() == kIOReturnSuccess) {
		if (Buffer *b = add(memory, object, owner)) {
			memory->retain();
			b->uncached = PIESurfacePlace(object) >= 0;
			sync(b);                        // what the CPU has of it must not come down on the GPU's pixels later
			return b;
		}
		memory->complete();
	}
	object->release();
	return nullptr;
}

Buffer *
PIEV3D::find(uint32_t handle, const void *owner)
{
	Buffer *b = handle < kHandles ? handles[handle] : nullptr;
	return b && b->owner == owner ? b : nullptr;
}

// Its program cannot use it from here on. A job that was sent before may: address and memory stay until those are over.
void
PIEV3D::release(Buffer *b)
{
	handles[b->handle] = nullptr;
	for (auto &p : pictures) {
		if (p.buffer == b) {
			OSSafeReleaseNULL(p.map);
			p = {};
		}
	}
	b->last = submitted;
	b->later = nullptr;
	*goneEnd = b;
	goneEnd = &b->later;
	removeGone();
}

void
PIEV3D::removeGone()
{
	Buffer *list = nullptr, **end = &list;
	while (gone && gone->last <= completed) {
		Buffer *b = gone;
		gone = b->later;
		*b->link = b->next;
		if (b->next) {
			b->next->link = b->link;
		}
		bzero(table + b->page, b->pages * 4);
		b->later = nullptr;
		*end = b;
		end = &b->later;
	}
	if (!gone) {
		goneEnd = &gone;
	}
	if (!list) {
		return;
	}
	__builtin_arm_dsb(0xf);
	if (on) {
		flushPages();                           // before the memory goes to somebody else
	}
	while (Buffer *b = list) {
		list = b->later;
		b->memory->complete();
		b->memory->release();
		OSSafeReleaseNULL(b->surface);
		IOFreeType(b, Buffer);
	}
}

// The GPU does not see the CPU's caches. Before a job this writes them back, after it, it makes the CPU read anew.
// All of it, or the bytes at an address of the GPU.
bool
PIEV3D::sync(Buffer *b, uint64_t from, uint64_t bytes)
{
	uint64_t size = b->memory->getLength(), offset = 0;
	if (bytes) {
		offset = from - b->address();
		if (from < b->address() || offset > size || bytes > size - offset) {
			return false;
		}
		bytes += offset & 63;                   // whole cache lines
		offset &= ~63ull;
		size = MIN((bytes + 63) & ~63ull, size - offset);
	}
	if (b->uncached) {
		return true;
	}
	b->memory->performOperation(kIOMemoryIncoherentIOFlush, offset, size);
	return true;
}

#pragma mark Jobs

// Takes what the status registers say, and clears them there. Both at interrupt time and from the driver's thread.
void
PIEV3D::look()
{
	uint32_t h = read(hub, kHubIntSts), c = read(core, kIntSts);
	if (h & kHubFault) {
		faultAddress = read(hub, kMMUFaultAddress);
		faultId = read(hub, kMMUFaultId);
	}
	if (h) {
		write(hub, kHubIntClr, h);
	}
	if (c) {
		write(core, kIntClr, c);
	}
	__atomic_fetch_or(&seen, (c & 0xffff) | h << 16, __ATOMIC_RELEASE);
}

void
PIEV3D::interrupt(OSObject *target, void *, IOService *, int)
{
	auto *g = static_cast<PIEV3D *>(target);
	IOSimpleLockLock(g->statusLock);
	if (g->powered) {                               // reading a register of a GPU without power can stop the machine
		g->interruptCount++;
		g->look();
	}
	IOSimpleLockUnlock(g->statusLock);
	thread_wakeup(&g->seen);
}

// The status bits that ended the wait: the core's, or the hub's shifted by 16. 0: time is up.
uint32_t
PIEV3D::wait(uint32_t coreBits, uint32_t hubBits, uint64_t begin, unsigned limitMs)
{
	const uint32_t mask = coreBits | (hubBits | kHubFault) << 16;
	if (v3d_mode == 3) {                            // the make-believe GPU is always done after a moment
		IOSleep(1);
		return (coreBits & ~uint32_t(kBinNoMemory)) | hubBits << 16;
	}
	for (;;) {
		uint64_t spent = now() - begin;
		IOInterruptState old = IOSimpleLockLockDisableInterrupt(statusLock);
		look();
		uint32_t got = seen & mask;
		seen &= ~got;
		IOSimpleLockUnlockEnableInterrupt(statusLock, old);
		if (got) {
			return got;
		}
		if (spent > limitMs * 1000ull) {
			return 0;
		}
		if (spent < 40) {                       // most small jobs: going to sleep and back would take longer
			IODelay(1);
			continue;
		}
		// Asleep until the interrupt. A look every millisecond all the same, should it not come.
		uint64_t until;
		clock_interval_to_deadline(1000, kMicrosecondScale, &until);
		assert_wait_deadline(&seen, THREAD_UNINT, until);
		if (__atomic_load_n(&seen, __ATOMIC_ACQUIRE) & mask) {
			clear_wait(current_thread(), THREAD_AWAKENED);
		}
		thread_block(THREAD_CONTINUE_NULL);
	}
}

void
PIEV3D::dropCaches()
{
	write(core, kL2, kL2Busy);                      // "flush": forget everything
	write(core, kSliceCaches, 0x0f0f0f0f);
}

bool
PIEV3D::cleanCaches()
{
	bool ok = clears(core, kL2, kL2Busy, 100000);   // GFXH-1897: not while a flush is still going on
	write(core, kL2, kL2FlushWrites);
	ok = clears(core, kL2, kL2FlushWrites, 100000) && ok;
	write(core, kL2, kL2Busy | kL2Clean);
	return clears(core, kL2, kL2Busy, 100000) && ok;
}

// A job failed: the GPU may still be busy with it, so it is reset.
void
PIEV3D::recover(const char *what)
{
	say("%s failed: fault %08x by %02x, status %08x %08x, mmu %08x, bin %08x at %08x, render %08x at %08x, copy %08x, compute %08x, "
	    "errors %08x", what, faultAddress, faultId & 255, read(core, kIntSts), read(hub, kHubIntSts), read(hub, kMMUCtl), read(core, kBinCs),
	    read(core, kBinCa), read(core, kRenderCs), read(core, kRenderCa), read(hub, kCopyCs), read(core, kComputeStatus), read(core, kErrors));
	write(core, kGuardConfig, read(core, kGuardConfig) | kGuardStop);
	if (!clears(core, kGuardStatus, kGuardBusy, 10000)) {
		say("memory accesses still going on: %08x", read(core, kGuardStatus));
	}
	powerOff();
	IOReturn again = powerOn();
	if (again != kIOReturnSuccess) {
		say("the GPU did not come back: 0x%x", again);
		dead = true;
	}
}

uint32_t
PIEV3D::runCopy(const CopyJob &j)
{
	uint64_t begin = now();
	write(hub, kCopyIia, j.iia);
	write(hub, kCopyIis, j.iis);
	write(hub, kCopyIca, j.ica);
	write(hub, kCopyIua, j.iua);
	write(hub, kCopyIoa, j.ioa);
	write(hub, kCopyIos, j.ios);
	write(hub, kCopyCoef, j.coef[0]);
	if (j.coef[0] & kCopyUseCoef) {
		for (unsigned i = 1; i < 4; i++) {
			write(hub, kCopyCoef + i * 4, j.coef[i]);
		}
	}
	write(hub, kCopyIcfg, j.icfg | 1);              // starts it; bit 0: tell when it is done
	return wait(0, kHubCopyDone, begin, kLimitMs) == uint32_t(kHubCopyDone) << 16 && (v3d_mode != 3 || j.ioa) ? 0 : kFailCopy;
}

uint32_t
PIEV3D::runRender(const RenderJob &j)
{
	uint64_t begin = now();
	if (j.binEnd > j.binStart) {
		write(core, kMoreMemorySize, 0);
		dropCaches();
		if (j.tileMemory) {
			write(core, kBinMemory, j.tileMemory);
			write(core, kBinMemorySize, j.tileMemorySize);
		}
		if (j.tileState) {
			write(core, kBinTiles, j.tileState | kBinTilesEnable);
		}
		spareUsed = 0;
		write(core, kBinStart, j.binStart);
		write(core, kBinEnd, j.binEnd);         // starts it
		for (;;) {
			uint32_t got = wait(kBinDone | kBinNoMemory, 0, begin, kLimitMs);
			if (got & kBinDone) {
				break;
			}
			if (got != kBinNoMemory) {
				return got ? kFailBinFault : kFailBinTime;
			}
			// The list outgrew the memory that came with the job. The next job starts with all of the reserve again.
			if (!spare || spareUsed + kSparePiece > kSpare) {
				return kFailBinMemory;
			}
			write(core, kMoreMemory, spare->address() + spareUsed);
			write(core, kMoreMemorySize, kSparePiece);
			spareUsed += kSparePiece;
		}
	}
	if (j.end > j.start) {
		dropCaches();
		write(core, kRenderStart, j.start);
		write(core, kRenderEnd, j.end);
		uint32_t got = wait(kRenderDone, 0, begin, kLimitMs);
		if (got != kRenderDone) {
			return got ? kFailRenderFault : kFailRenderTime;
		}
	}
	return cleanCaches() ? 0 : kFailClean;
}

uint32_t
PIEV3D::runCompute(const ComputeJob &j)
{
	dropCaches();
	uint64_t begin = now();
	for (unsigned i = 1; i < 7; i++) {
		write(core, kComputeConfig + i * 4, j.config[i]);
	}
	write(core, kComputeConfig, j.config[0]);       // starts it
	bool ok = wait(kComputeDone, 0, begin, kLimitMs) == kComputeDone;
	return !ok ? kFailCompute : cleanCaches() ? 0 : kFailClean;
}

// The buffers that a queued job names stay until it is over, also when their program gives them back (release).
void
PIEV3D::syncAll(const Job &j, bool after)
{
	for (uint32_t i = 0; i < j.count && j.flags & kCleanAround; i++) {
		if (!(after && j.flags & kMarksReads && j.onlyRead >> i & 1)) {
			sync(j.buffers[i]);
		}
	}
}

// The last job not over yet that draws into a surface; 0: none.
uint64_t
PIEV3D::lastDrawing(const OSObject *surface)
{
	for (uint64_t n = submitted; n > completed; n--) {
		const Job &j = jobs[n % kQueue];
		for (uint32_t i = 0; i < j.count; i++) {
			if (j.buffers[i]->surface == surface && !(j.flags & kMarksReads && j.onlyRead >> i & 1)) {
				return n;
			}
		}
	}
	return 0;
}

// The display may still be reading what is to be drawn over.
void
PIEV3D::waitForDisplay(const Job &j)
{
	for (uint32_t i = 0; i < j.count; i++) {
		const OSObject *surface = j.buffers[i]->surface;
		const int place = surface && !(j.flags & kMarksReads && j.onlyRead >> i & 1) ? PIESurfacePlace(surface) : -1;
		if (place >= 0) {
			PIEScanoutWait(place);
		}
	}
}

// What can be told about a job that failed (MALUM_QUERY_QUEUE in v3d_jobs.h).
void
PIEV3D::describe(Outcome &o, const Job &j, uint32_t why)
{
	uint64_t at = uint64_t(faultAddress) << 3;      // the register leaves out what a page table of 4 GB cannot reach
	uint32_t flags = kWasReset;
	if (faultId | faultAddress) {
		flags |= kKnowAddress;
	} else {
		at = why <= kFailBinTime ? read(core, kBinCa) : why <= kFailRenderTime ? read(core, kRenderCa) : 0;
	}
	for (Buffer *b = first; b; b = b->next) {
		uint64_t from = b->address(), size = uint64_t(b->pages) * kGPUPage;
		if (at >= from && at < from + size + kGPUPage) {
			bool behind = at >= from + size;
			flags |= behind ? kBehindBuffer : kInBuffer;
			o.detail[2] = b->handle | (at - from - (behind ? size : 0)) << 32;
			for (uint32_t i = 0; i < j.count; i++) {
				flags |= j.buffers[i] == b ? kListed : 0;
			}
		}
	}
	o.detail[0] = why | flags << 16 | uint64_t(read(core, kBinCs) & 0xffff) << 32 | uint64_t(read(core, kRenderCs) & 0xffff) << 48;
	o.detail[1] = at;
	o.detail[3] = o.us;
}

// The driver's own thread: one job after the other, in the order they came.
void
PIEV3D::work(void *self, wait_result_t)
{
	auto *g = static_cast<PIEV3D *>(self);
	static const char *const names[] = {"copy", "render", "compute"};
	IOLockLock(g->lock);
	for (;;) {
		while (g->completed == g->submitted) {
			IOLockSleep(g->lock, &g->submitted, THREAD_UNINT);
		}
		const uint64_t number = g->completed + 1;
		Job &j = g->jobs[number % kQueue];
		Outcome &o = g->outcomes[number % kOutcomes];
		o = Outcome{number, 0, {}, j.owner, kIOReturnAborted};
		if (!j.dropped) {
			g->running = &j;
			g->faultAddress = g->faultId = 0;
			uint32_t why = !g->on ? kFailOffline : g->tableChanged && !g->flushPages() ? kFailFlush : 0;
			if (!why) {
				__atomic_store_n(&g->seen, 0, __ATOMIC_RELAXED);        // of an earlier job that failed
				IOLockUnlock(g->lock);
				g->waitForDisplay(j);
				g->syncAll(j, false);
				uint64_t begin = now();
				why = j.kind == Job::kCopy ? g->runCopy(j.copy) : j.kind == Job::kRender ? g->runRender(j.render) :
				    g->runCompute(j.compute);
				o.us = now() - begin;
				if (!why) {
					g->syncAll(j, true);
				}
				IOLockLock(g->lock);
				if (why) {
					g->describe(o, j, why);
					g->recover(names[j.kind]);
				}
			}
			g->counts[j.kind] += !why;
			o.result = why ? kIOReturnIOError : kIOReturnSuccess;
			if (why) {
				o.detail[0] = why == kFailOffline || why == kFailFlush ? why : o.detail[0];
				g->lastFailed = number;
				g->failures++;
			}
			g->running = nullptr;
		}
		g->count(j, o.us);
		PIEScanoutJobDone(number, o.result == kIOReturnSuccess);
		g->completed = number;
		g->removeGone();
		IOLockWakeup(g->lock, &g->completed, false);
	}
}

// The buffers a job says it uses. To be followed by submit() without letting go of the lock.
IOReturn
PIEV3D::list(Job &j, uint32_t count, const uint32_t *numbers)
{
	if (count > kJobBuffers) {
		return kIOReturnBadArgument;
	}
	for (uint32_t i = 0; i < count; i++) {
		j.buffers[i] = find(numbers[i] & ~kOnlyRead, j.owner);
		if (!j.buffers[i]) {
			return kIOReturnBadArgument;
		}
		j.onlyRead |= uint64_t(numbers[i] >> 31) << i;
	}
	j.count = count;
	return kIOReturnSuccess;
}

IOReturn
PIEV3D::submit(const Job &j, uint64_t *number)
{
	if (!on || dead) {
		return kIOReturnNotReady;
	}
	if (submitted - completed >= kQueue) {
		return kIOReturnBusy;
	}
	jobs[(submitted + 1) % kQueue] = j;
	*number = ++submitted;
	IOLockWakeup(lock, &submitted, true);
	return kIOReturnSuccess;
}

// Waits until the job and all before it are over. drop: if it has not even begun by then, it never will.
IOReturn
PIEV3D::waitFor(uint64_t number, uint64_t us, bool drop, const void *owner)
{
	uint64_t until;
	if (number > submitted) {
		return kIOReturnBadArgument;
	}
	clock_interval_to_deadline(uint32_t(MIN(us, 10000000)), kMicrosecondScale, &until);
	while (completed < number) {                    // not to be interrupted: a signal would look like a job that failed
		int got = us ? IOLockSleepDeadline(lock, &completed, until, THREAD_UNINT) : THREAD_TIMED_OUT;
		if (got != THREAD_AWAKENED && completed < number) {
			Job &j = jobs[number % kQueue];
			if (drop && us && &j != running && j.owner == owner) {
				j.dropped = true;
				return kIOReturnAborted;
			}
			return got == THREAD_TIMED_OUT ? kIOReturnTimeout : kIOReturnAborted;
		}
	}
	const Outcome &o = outcome(number);
	return number == 0 ? kIOReturnSuccess : o.number == number ? o.result : kIOReturnNotFound;
}

// One job, from the call to its end.
IOReturn
PIEV3D::run(Job::Kind kind, const void *record, size_t size, const void *owner, uint64_t *us)
{
	Job j = {};
	uint64_t number;
	j.kind = kind;
	j.owner = owner;
	memcpy(&j.copy, record, size);
	IOReturn ret = submit(j, &number);
	while (ret == kIOReturnBusy) {
		IOLockSleep(lock, &completed, THREAD_UNINT);
		ret = submit(j, &number);
	}
	if (ret != kIOReturnSuccess) {
		return ret;
	}
	while (completed < number) {                    // each job has its time limit, so this ends
		IOLockSleep(lock, &completed, THREAD_UNINT);
	}
	*us = outcome(number).us;
	return outcome(number).result;
}

// A program is gone: its jobs that have not begun, and its buffers.
void
PIEV3D::leave(const void *owner)
{
	for (uint64_t n = completed + 1; n <= submitted; n++) {
		Job &j = jobs[n % kQueue];
		if (j.owner == owner) {
			j.dropped = &j != running;
			j.owner = nullptr;
		}
	}
	for (uint32_t h = 1; h < kHandles; h++) {
		if (Buffer *b = find(h, owner)) {
			release(b);
		}
	}
}

void
PIEV3D::info(GPUInfo &i)
{
	i = GPUInfo{};
	for (unsigned n = 0; n < 4; n++) {
		i.hubIdent[n] = read(hub, kHubIdent0 + n * 4);
	}
	for (unsigned n = 0; n < 3; n++) {
		i.ident[n] = read(core, kIdent0 + n * 4);
	}
	uint32_t d = read(hub, kMMUDebug);
	i.version = (i.hubIdent[1] & 15) * 10 + (i.hubIdent[1] >> 4 & 15);
	i.revision = i.hubIdent[3] >> 8 & 255;
	i.qpus = (i.ident[1] >> 4 & 15) * (i.ident[1] >> 8 & 15);
	i.vaBits = 30 + (d >> 4 & 15);
	i.paBits = 30 + (d >> 8 & 15);
	i.v3dHz[0] = i.v3dHz[2] = clockHz;
	i.copies = counts[0];
	i.renders = counts[1];
	i.computes = counts[2];
}

#pragma mark Tests

// The copy unit turns rows of pixels into the GPU's own picture layouts (Mesa: src/broadcom/common/v3d_tfu.h). A picture
// one 4x4 tile high comes out as the tiles one after the other: simple enough to check every pixel.
IOReturn
PIEV3D::testCopy()
{
	enum : uint32_t { kRGBA8 = 4 << 9, kToLineOfTiles = 3 << 3, kToUIF = 6 << 3, kWide = 1024, kHigh = 768 };
	Buffer *from = create(kWide * kHigh * 4, this), *to = create(kWide * kHigh * 4, this);
	IOReturn ret = kIOReturnNoMemory;
	if (from && to) {
		uint32_t *f = static_cast<uint32_t *>(from->bytes()), *t = static_cast<uint32_t *>(to->bytes());
		uint32_t bad = 0, first = 0, sumFrom = 0, sumTo = 0, xorFrom = 0, xorTo = 0;
		for (uint32_t i = 0; i < kWide * kHigh; i++) {
			f[i] = i * 2654435761u ^ 0xff000000;
			t[i] = 0xdeadbeef;
		}
		sync(from);
		sync(to);
		CopyJob j = {};
		j.icfg = kRGBA8;
		j.iia = from->address();
		j.iis = 64;                             // pixels from row to row
		j.ioa = to->address() | kToLineOfTiles;
		j.ios = 4 << 16 | 64;                   // height, width
		uint64_t us = 0;
		ret = copy(j, &us);
		sync(to);
		for (uint32_t y = 0; y < 4; y++) {
			for (uint32_t x = 0; x < 64; x++) {
				if (t[x / 4 * 16 + y * 4 + x % 4] != f[y * 64 + x] && bad++ == 0) {
					first = y * 64 + x;
				}
			}
		}
		bool over = t[256] != 0xdeadbeef;
		say("copy of 64x4 pixels: %s, %llu us, %u wrong (first %u), %s", ret ? "FAILED" : "done", us, bad, first,
		    over ? "WROTE TOO MUCH" : "nothing written behind it");
		if (ret == kIOReturnSuccess && (bad || over)) {
			say("got %08x %08x %08x %08x %08x, sent %08x %08x %08x %08x %08x", t[0], t[1], t[2], t[3], t[4], f[0], f[1], f[2], f[3], f[4]);
			ret = kIOReturnIOError;
		}
		if (ret == kIOReturnSuccess) {
			j.iis = kWide;
			j.ioa = to->address() | kToUIF;
			j.ios = kHigh << 16 | kWide;
			uint64_t total = 0;
			for (unsigned i = 0; i < 8 && ret == kIOReturnSuccess; i++, total += us) {
				ret = copy(j, &us);
			}
			sync(to);
			for (uint32_t i = 0; i < kWide * kHigh; i++) {
				sumFrom += f[i];
				sumTo += t[i];
				xorFrom ^= f[i];
				xorTo ^= t[i];
			}
			bool same = sumFrom == sumTo && xorFrom == xorTo;
			say("8 copies of 1024x768 pixels: %s, %llu us, %llu MB/s, %s", ret ? "FAILED" : "done", total,
			    total ? 8ull * kWide * kHigh * 4 / total : 0, same ? "every pixel arrived" : "pixels are WRONG");
			if (ret == kIOReturnSuccess && !same) {
				ret = kIOReturnIOError;
			}
		}
	}
	if (from) {
		release(from);
	}
	if (to) {
		release(to);
	}
	return ret;
}

// A job that reads memory it was not given must end with a report, not with a stopped machine; then the GPU works again.
IOReturn
PIEV3D::testFault()
{
	Buffer *to = create(65536, this);
	if (!to) {
		return kIOReturnNoMemory;
	}
	CopyJob j = {};
	j.icfg = 4 << 9;
	j.iia = 0xe0000000;
	j.iis = 64;
	j.ioa = to->address() | 3 << 3;
	j.ios = 4 << 16 | 64;
	uint64_t us = 0;
	IOReturn ret = copy(j, &us);
	bool caught = ret == kIOReturnIOError && faultId | faultAddress;
	say("copy from memory that is not there: %s", caught ? "stopped and reported, as it should be" : "NOT CAUGHT");
	release(to);
	return caught && !dead ? kIOReturnSuccess : kIOReturnIOError;
}

// Many jobs at once: all of them run, in order; one that fails takes no other with it; a buffer given back too early
// stays until the jobs before are over; a job that nobody wants any more does not run.
IOReturn
PIEV3D::testQueue()
{
	enum : uint32_t { kJobs = 200, kBad = 120, kPart = 64 * 4 * 4 };
	Buffer *from = create(kJobs * kPart, this), *to = create(kJobs * kPart, this), *early = create(kJobs * kPart, this);
	if (!from || !to || !early) {
		return kIOReturnNoMemory;
	}
	uint32_t *f = static_cast<uint32_t *>(from->bytes()), *t = static_cast<uint32_t *>(to->bytes());
	for (uint32_t i = 0; i < kJobs * kPart / 4; i++) {
		f[i] = i * 2654435761u;
		t[i] = 0xdeadbeef;
	}
	sync(from);
	sync(to);
	const uint64_t before = submitted, begin = now(), goneBefore = failures;
	const uint32_t interruptsBefore = interruptCount;
	uint64_t number = 0;
	IOReturn ret = kIOReturnSuccess;
	for (uint32_t i = 0; i < kJobs && ret == kIOReturnSuccess; i++) {
		Job j = {};
		j.kind = Job::kCopy;
		j.owner = this;
		j.copy.icfg = 4 << 9;
		j.copy.iia = i == kBad ? 0xe0000000 : from->address() + i * kPart;
		j.copy.iis = 64;
		j.copy.ioa = i == kBad && v3d_mode == 3 ? 0 : (i % 2 ? to : early)->address() + i * kPart | 3 << 3;
		j.copy.ios = 4 << 16 | 64;
		ret = submit(j, &number);
	}
	const uint64_t sent = now() - begin;
	const uint32_t earlyHandle = early->handle, waiting = uint32_t(submitted - completed);
	release(early);
	bool stays = gone != nullptr, unknown = !find(earlyHandle, this);
	IOReturn late = waitFor(number, 5000000, false, this);
	const uint64_t took = now() - begin;
	uint32_t wrong = 0, bad = 0;
	for (uint32_t i = 0; i < kJobs; i++) {
		const Outcome &o = outcome(before + 1 + i);
		bad += o.number != before + 1 + i || o.result != (i == kBad ? kIOReturnIOError : kIOReturnSuccess);
	}
	sync(to);
	for (uint32_t i = 1; i < kJobs && v3d_mode != 3; i += 2) {
		for (uint32_t y = 0; y < 4; y++) {
			for (uint32_t x = 0; x < 64; x++) {
				wrong += t[i * kPart / 4 + x / 4 * 16 + y * 4 + x % 4] != f[i * kPart / 4 + y * 64 + x];
			}
		}
	}
	const Outcome &o = outcome(before + 1 + kBad);
	say("%u jobs: sent 0x%x in %llu us, %u waiting then, done 0x%x in %llu us, %u interrupts", kJobs, ret, sent, waiting, late, took,
	    interruptCount - interruptsBefore);
	say("%u with another result than expected, %u pixels wrong, %llu failed: reason %llu, flags %llx, address %llx", bad, wrong,
	    failures - goneBefore, o.detail[0] & 255, o.detail[0] >> 16 & 0xffff, o.detail[1]);
	say("a buffer given back early: %s, %s, %s", unknown ? "its number is gone at once" : "STILL KNOWN", stays ? "its memory stayed" :
	    "ITS MEMORY WENT", gone ? "AND IS STILL THERE" : "and went after the last job");
	bool ok = ret == kIOReturnSuccess && late == kIOReturnSuccess && !bad && !wrong && unknown && stays && !gone && failures == goneBefore + 1;
	// Ten more; the last one is taken back before its turn comes.
	Job j = {};
	j.kind = Job::kCopy;
	j.owner = this;
	j.copy.icfg = 4 << 9;
	j.copy.iia = from->address();
	j.copy.iis = 1024;
	j.copy.ioa = to->address() | 6 << 3;
	j.copy.ios = 32 << 16 | 1024;
	for (unsigned i = 0; i < 10 && ret == kIOReturnSuccess; i++) {
		ret = submit(j, &number);
	}
	IOReturn dropped = waitFor(number, 1, true, this), other = waitFor(number, 5000000, false, this), ahead = waitFor(number - 1, 0, false, this);
	say("a job taken back: 0x%x, 0x%x, the one before it 0x%x", dropped, other, ahead);
	ok = ok && ret == kIOReturnSuccess && dropped == kIOReturnAborted && other == kIOReturnAborted && ahead == kIOReturnSuccess &&
	    waitFor(submitted + 1, 0, false, this) == kIOReturnBadArgument;
	release(from);
	release(to);
	return ok ? kIOReturnSuccess : kIOReturnError;
}

// 1: power on and identify. 2: copies. 3: an illegal access, reset, copies again. 4: the queue. 9: all of them.
IOReturn
PIEV3D::test(int which)
{
	said = 0;
	report[0] = 0;
	bool was = on;
	IOReturn ret = powerOn();
	if (was) {
		say("the GPU is on already, %u copies, %u renders, %u computes so far", counts[0], counts[1], counts[2]);
	}
	if (ret == kIOReturnSuccess && (which == 2 || which == 9)) {
		ret = testCopy();
	}
	if (ret == kIOReturnSuccess && (which == 3 || which == 9)) {
		ret = testFault();
		if (ret == kIOReturnSuccess) {
			ret = testCopy();
		}
	}
	if (ret == kIOReturnSuccess && (which == 4 || which == 9)) {
		ret = testQueue();
	}
	say("test %d: %s (0x%x)", which, ret == kIOReturnSuccess ? "PASS" : "FAIL", ret);
	return ret;
}

static int
v3dtest(struct sysctl_oid *oid, void *arg1, int arg2, struct sysctl_req *req)
{
	int which = 0, changed = 0, error = sysctl_io_number(req, 0, sizeof(which), &which, &changed);
	if (error || !changed) {
		return error;
	}
	if (!gGPU) {
		return ENXIO;
	}
	IOLockLock(gGPU->lock);
	IOReturn ret = gGPU->test(which);
	IOLockUnlock(gGPU->lock);
	return ret == kIOReturnSuccess ? 0 : EIO;
}
SYSCTL_PROC(_kern, OID_AUTO, v3dtest, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, v3dtest, "I", "GPU tests: 1 power, 2 copies, 3 faults, 4 queue, 9 all");

static int
v3dreport(struct sysctl_oid *oid, void *arg1, int arg2, struct sysctl_req *req)
{
	if (!gGPU) {
		return ENXIO;
	}
	IOLockLock(gGPU->lock);
	int error = SYSCTL_OUT(req, gGPU->report, strlen(gGPU->report) + 1);
	IOLockUnlock(gGPU->lock);
	return error;
}
SYSCTL_PROC(_kern, OID_AUTO, v3d, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, v3dreport, "A", "what the last GPU test said");

#pragma mark XNU

// Each program's share of the GPU, where Activity Monitor and others look for it.
void
PIEV3D::count(const Job &j, uint64_t us)
{
	busy += us;
	if (us && j.owner && j.owner != this) {
		auto *c = static_cast<const PIEV3DUserClient *>(j.owner);       // it is there: leave() takes it out of the jobs
		if (c->used && c->last) {
			c->used->addValue(int64_t(us * 1000));
			c->last->setValue(mach_absolute_time());
		}
	}
}

// How busy the GPU was since somebody asked last, if that was not just now.
void
PIEV3D::measure()
{
	if (!load || !memoryUse) {
		return;
	}
	IOLockLock(lock);
	const uint64_t t = now();
	if (t - measured >= 500000) {
		uint64_t pages = 0;
		for (const Buffer *b = first; b; b = b->next) {
			pages += b->pages;
		}
		load->setValue(MIN((busy - busyThen) * 100 / (t - measured), 100ull));
		memoryUse->setValue(pages * kGPUPage);
		busyThen = busy;
		measured = t;
	}
	IOLockUnlock(lock);
}

bool
PIEV3D::serializeProperties(OSSerialize *s) const
{
	const_cast<PIEV3D *>(this)->measure();
	return IOAccelerator::serializeProperties(s);
}

OSObject *
PIEV3D::copyProperty(const OSSymbol *key) const
{
	if (key && key->isEqualTo("PerformanceStatistics")) {
		const_cast<PIEV3D *>(this)->measure();
	}
	return IOAccelerator::copyProperty(key);
}

// What Metal, and those that list the graphics cards, look for.
void
PIEV3D::announce()
{
	setProperty("MetalPluginName", "MalumV3DMetal");
	setProperty("MetalPluginClassName", "MalumV3DMTLDevice");
	setProperty("IOMatchCategory", "IOAccelerator");
	setProperty("model", "Broadcom VideoCore VI (V3D 4.2)");
	setProperty("IOAccelRevision", 2, 32);
	setProperty("IOAcceleratorTypes", 1, 32);
	setProperty("GPUCoreCount", 8, 32);
	setProperty("gpu-core-count", 8, 32);
	load = OSNumber::withNumber(0ull, 64);
	memoryUse = OSNumber::withNumber(0ull, 64);
	if (OSDictionary *d = load && memoryUse ? OSDictionary::withCapacity(3) : nullptr) {
		d->setObject("Device Utilization %", load);
		d->setObject("In use system memory", memoryUse);
		d->setObject("Alloc system memory", memoryUse);
		setProperty("PerformanceStatistics", d);
		d->release();
	}
}

// 0: WindowServer draws with the CPU (userland/wsnogpu asks). Its own question counts as a start.
static int
macgpuSwitch(struct sysctl_oid *oid, void *arg1, int arg2, struct sysctl_req *req)
{
	int value = gGPU ? macgpu : 0, changed = 0;
	if (value && !req->newptr && req->oldptr && isWindowServer(current_task())) {
		IOLockLock(gGPU->lock);
		IOReturn ret = gGPU->powerOn();
		if (now() - macgpuLast > kMacgpuCalm) {
			macgpuStarts = 0;
		}
		macgpuLast = now();
		IOLockUnlock(gGPU->lock);
		if (ret != kIOReturnSuccess || __atomic_add_fetch(&macgpuStarts, 1, __ATOMIC_RELAXED) > kMacgpuStarts) {
			value = 0;
		}
		IOLog("PIEV3D: WindowServer's start %d: it draws with the %s\n", macgpuStarts, value ? "GPU" : "CPU");
	}
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);
	if (error || !changed) {
		return error;
	}
	if (!gGPU || value < 0 || value > 2) {
		return EINVAL;
	}
	macgpu = value;
	macgpuStarts = 0;
	if (value) {
		gGPU->announce();
	}
	return 0;
}
SYSCTL_PROC(_kern, OID_AUTO, macgpu, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, macgpuSwitch, "I",
    "XNU on the GPU: 0 no, 1 WindowServer, 2 every program");

// WindowServer draws half floats; its plug-in converts each finished picture for the display into a buffer.
IOReturn
PIEV3D::setPicture(uint32_t surface, Buffer *b, uint32_t pitch)
{
	Picture *place = pictures;
	for (auto &p : pictures) {
		if (p.surface == surface) {
			place = &p;
			break;
		}
		place = p.used < place->used ? &p : place;
	}
	if (place->buffer != b) {
		OSSafeReleaseNULL(place->map);
		*place = {};
		place->map = b->memory->map(kIOMapCopybackCache);
		if (!place->map) {
			return kIOReturnNoMemory;
		}
		place->buffer = b;
	}
	place->surface = surface;
	place->pitch = pitch;
	place->used = submitted + 1;
	return kIOReturnSuccess;
}

bool
PIEV3D::picture(const PIESurfaceView &s, PIESurfaceView &out)
{
	for (auto &p : pictures) {
		if (s.format == 'RGhA' && p.surface == s.id && p.map && p.pitch >= uint64_t(s.width) * 4 && uint64_t(p.pitch) * s.height <= p.map->getLength()) {
			sync(p.buffer);
			p.map->retain();
			out = {p.map, reinterpret_cast<const uint8_t *>(p.map->getVirtualAddress()), p.map->getLength(), s.id, s.width, s.height,
			       p.pitch, 0, 4, 'BGRA', 0};
			return true;
		}
	}
	for (Buffer *b = first; b; b = b->next) {
		if (b->surface == s.object) {
			sync(b);
			s.object->retain();
			out = s;
			return true;
		}
	}
	return false;
}

bool
PIEGPUPicture(const PIESurfaceView &surface, PIESurfaceView &picture)
{
	if (!gGPU || !gGPU->on) {
		return false;
	}
	IOLockLock(gGPU->lock);
	bool found = gGPU->picture(surface, picture);
	IOLockUnlock(gGPU->lock);
	return found;
}

bool
PIEGPUShow(const PIESurfaceView &surface)
{
	if (surface.place < 0) {
		return false;
	}
	if (!gGPU) {
		return PIEScanoutShow(surface.place, surface.id, 0);
	}
	IOLockLock(gGPU->lock);
	bool shown = PIEScanoutShow(surface.place, surface.id, gGPU->lastDrawing(surface.object));
	IOLockUnlock(gGPU->lock);
	return shown;
}

bool
PIEGPUDrawsScreen(task_t task)
{
	return gGPU && gGPU->on && macgpu && isWindowServer(task);
}

#pragma mark Programs

IOReturn
PIEV3D::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	// All programs share one GPU address space, so without macgpu=2 only root and WindowServer may use it.
	if (!v3d_open && macgpu < 2 && IOUserClient::clientHasPrivilege(security, kIOClientPrivilegeAdministrator) != kIOReturnSuccess &&
	    !(macgpu && isWindowServer(task))) {
		return kIOReturnNotPrivileged;
	}
	IOLockLock(lock);
	said = 0;
	IOReturn ret = powerOn();
	IOLockUnlock(lock);
	if (ret != kIOReturnSuccess) {
		return ret;
	}
	auto *c = OSTypeAlloc(PIEV3DUserClient);
	if (!c || !c->initWithTask(task, security, type, properties) || !c->attach(this)) {
		OSSafeReleaseNULL(c);
		return kIOReturnNoMemory;
	}
	if (!c->start(this)) {
		c->detach(this);
		c->release();
		return kIOReturnError;
	}
	*handler = c;
	return kIOReturnSuccess;
}

bool
PIEV3DUserClient::start(IOService *provider)
{
	gpu = OSDynamicCast(PIEV3D, provider);
	setProperty(kIOUserClientDefaultLockingKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSetPropertiesKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSingleThreadExternalMethodKey, kOSBooleanFalse);
	setProperty(kIOUserClientEntitlementsKey, kOSBooleanFalse);     // checked in newUserClient
	used = OSNumber::withNumber(0ull, 64);
	last = OSNumber::withNumber(0ull, 64);
	OSDictionary *d = used && last ? OSDictionary::withCapacity(3) : nullptr;
	OSArray *list = d ? OSArray::withCapacity(1) : nullptr;
	if (const OSSymbol *api = list ? OSSymbol::withCString("Metal") : nullptr) {
		d->setObject("API", api);
		d->setObject("accumulatedGPUTime", used);
		d->setObject("lastSubmittedTime", last);
		list->setObject(d);
		setProperty("AppUsage", list);
		api->release();
	}
	OSSafeReleaseNULL(list);
	OSSafeReleaseNULL(d);
	return gpu && IOUserClient::start(provider);
}

IOReturn
PIEV3DUserClient::clientClose()
{
	IOLockLock(gpu->lock);
	shut = true;
	if (screens[0] | screens[1] | screens[2]) {
		PIEScanoutLeave();
	}
	gpu->leave(this);
	IOLockUnlock(gpu->lock);
	terminate();
	return kIOReturnSuccess;
}

IOReturn
PIEV3DUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	IOLockLock(gpu->lock);
	Buffer *b = shut ? nullptr : gpu->find(type, this);
	if (b) {
		b->memory->retain();
		*memory = b->memory;
		*options = kIOMapCopybackCache;
	}
	IOMemoryDescriptor *m = !shut && type - kScreenMemory < kScreens && maySeeScreen() ? PIEScanoutMemory(type - kScreenMemory) : nullptr;
	if (m) {
		m->retain();
		*memory = m;
		*options = kIOMapWriteCombineCache;
	}
	IOLockUnlock(gpu->lock);
	return b || m ? kIOReturnSuccess : kIOReturnNotFound;
}

// The first calls about the display, to see how far a program comes with it.
static void
tellDisplayCall(uint32_t selector, const IOExternalMethodArguments *a, IOReturn ret)
{
	static uint32_t told[32];
	const uint64_t *in = a->scalarInput, *out = a->scalarOutput;
	const uint32_t ins = in ? a->scalarInputCount : 0, outs = out ? a->scalarOutputCount : 0;
	if ((selector == kDisplaySize || selector == kDisplaySwaps || selector == kSetPicture || selector == kDirect) && told[selector]++ < 10) {
		IOLog("PIEV3D: pid %d: call %u (%llu, %llu, %llu, %llu, %llu): 0x%x (%llx, %llx, %llx, %llx)\n", proc_selfpid(), selector,
		    ins > 0 ? in[0] : 0, ins > 1 ? in[1] : 0, ins > 2 ? in[2] : 0, ins > 3 ? in[3] : 0, ins > 4 ? in[4] : 0, ret,
		    outs > 0 ? out[0] : 0, outs > 1 ? out[1] : 0, outs > 2 ? out[2] : 0, outs > 3 ? out[3] : 0);
	}
}

// What everybody sees is not for every program to read or to paint.
bool
PIEV3DUserClient::maySeeScreen()
{
	return isWindowServer(task) || kauth_cred_issuser(kauth_cred_get());
}

// The display's memory, with an address for the GPU. Each program has its own handle for it, which goes when the program does.
Buffer *
PIEV3DUserClient::screen(unsigned index)
{
	IOMemoryDescriptor *m = PIEScanoutMemory(index);
	Buffer *b = m ? gpu->find(screens[index], this) : nullptr;
	if (!m || (b && b->memory == m)) {
		return b;
	}
	if (m->prepare() != kIOReturnSuccess) {
		return nullptr;
	}
	b = gpu->add(m, nullptr, this);
	if (!b) {
		m->complete();
		return nullptr;
	}
	m->retain();
	b->uncached = true;
	screens[index] = b->handle;
	return b;
}

// The GPU writes a finished picture where the display reads it. First number: 3: memory for the next picture of a surface (and its
// width, height, bytes per row; the display) -> number, address for the GPU, bytes, handle; 1: it is drawn, or will be when a job
// is over; 2: it will not be; 4: the display for a surface, 2 for none. (0 is 3 for drivers that know only two such memories.)
IOReturn
PIEV3DUserClient::direct(IOExternalMethodArguments *a)
{
	const uint64_t *in = a->scalarInput;
	uint64_t *out = a->scalarOutput;
	const uint32_t count = a->scalarInputCount;
	uint32_t width, height, pitch, index;
	if (!in || count < 3 || count > 6 || (in[1] | in[2]) > UINT32_MAX) {
		return kIOReturnBadArgument;
	}
	if (!maySeeScreen()) {
		return kIOReturnNotPrivileged;
	}
	const uint32_t surface = uint32_t(in[1]);
	const bool possible = PIEScanoutSize(width, height, pitch);
	switch (in[0]) {
	case 1:
	case 2: {
		const uint64_t job = in[0] == 1 && count > 3 ? in[3] : 0;
		if (job > gpu->submitted || (count > 4 && in[4])) {
			return kIOReturnBadArgument;
		}
		const bool over = gpu->completed >= job;
		const Outcome &o = gpu->outcome(job);
		const bool good = in[0] == 1 && (!job || !over || (o.number == job && o.result == kIOReturnSuccess));
		return PIEScanoutGive(surface, uint32_t(in[2]), good, job, over) ? kIOReturnSuccess : kIOReturnUnsupported;
	}
	case 3: {
		bool lost = false;
		if (count < 5 || (in[3] | in[4]) > UINT32_MAX || !out || a->scalarOutputCount < 4) {
			return kIOReturnBadArgument;
		}
		if (!possible || (count > 5 && in[5])) {
			return kIOReturnUnsupported;
		}
		if (uint64_t job = PIEScanoutPending()) {
			gpu->waitFor(job, 100000, false, this);         // lets go of the lock meanwhile
		}
		IOReturn ret = shut ? kIOReturnNotOpen : PIEScanoutTake(surface, uint32_t(in[2]), uint32_t(in[3]), uint32_t(in[4]), index, lost);
		if (ret != kIOReturnSuccess) {
			return ret;
		}
		Buffer *b = screen(index);
		if (!b) {
			PIEScanoutGive(surface, index, false, 0, true);
			return kIOReturnNoMemory;
		}
		out[0] = index | (lost ? 0x100 : 0);
		out[1] = b->address();
		out[2] = uint64_t(pitch) * height;
		out[3] = b->handle;
		a->scalarOutputCount = 4;
		return kIOReturnSuccess;
	}
	case 4:
		if (!out || !a->scalarOutputCount) {
			return kIOReturnBadArgument;
		}
		out[0] = possible ? 0 : 2;
		a->scalarOutputCount = 1;
		return kIOReturnSuccess;
	}
	return kIOReturnUnsupported;
}

// What the queue looks like now; for one job of its own also why it failed.
void
PIEV3DUserClient::answer(IOExternalMethodArguments *a, uint64_t number)
{
	uint64_t v[10] = {gpu->completed, gpu->submitted, gpu->lastFailed, gpu->failures, gpu->submitted - gpu->completed, 0};
	const Outcome &o = gpu->outcome(number);
	if (number && o.number == number && o.owner == this) {
		memcpy(v + 6, o.detail, sizeof(o.detail));
	}
	a->scalarOutputCount = a->scalarOutput ? MIN(a->scalarOutputCount, number ? 10 : 6) : 0;
	for (uint32_t i = 0; i < a->scalarOutputCount; i++) {
		a->scalarOutput[i] = v[i];
	}
}

template <typename Record> IOReturn
PIEV3DUserClient::queue(IOExternalMethodArguments *a, Job::Kind kind, uint32_t flags, uint32_t count, const uint32_t *buffers)
{
	if (!a->structureInput || a->structureInputSize != sizeof(Record) || !a->scalarOutput || !a->scalarOutputCount) {
		return kIOReturnBadArgument;
	}
	Job j = {};
	j.kind = kind;
	j.owner = this;
	j.flags = flags;
	memcpy(&j.copy, a->structureInput, sizeof(static_cast<const Record *>(a->structureInput)->job));
	a->scalarOutputCount = 1;
	IOReturn ret = gpu->list(j, count, buffers);
	return ret == kIOReturnSuccess ? gpu->submit(j, &a->scalarOutput[0]) : ret;
}

IOReturn
PIEV3DUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
	const uint64_t *in = a->scalarInput;
	uint64_t us = 0;
	IOReturn ret = kIOReturnBadArgument;
	switch (selector) {
	case kQuietRender:
		selector = kQueueRender;
		break;
	case kQuietCopy:
		selector = kQueueCopy;
		break;
	case kQuietCompute:
		selector = kQueueCompute;
		break;
	case kQuietRelease:
		selector = kReleaseBuffer;
		break;
	}
	IOLockLock(gpu->lock);
	if (shut) {
		IOLockUnlock(gpu->lock);
		return kIOReturnNotOpen;
	}
	switch (selector) {
	case kGetInfo:
		if (!gpu->on) {                         // reading its registers now could stop the machine
			ret = kIOReturnNotReady;
		} else if (a->structureOutput && a->structureOutputSize >= sizeof(GPUInfo)) {
			GPUInfo i;
			gpu->info(i);
			memcpy(a->structureOutput, &i, sizeof(i));
			a->structureOutputSize = sizeof(i);
			ret = kIOReturnSuccess;
		}
		break;
	case kCreateBuffer:                             // size -> handle, address for the GPU, size
	case kImportSurface:                            // number of a surface -> the same
		if (a->scalarInputCount == 1 && a->scalarOutputCount >= 3) {
			Buffer *b = selector == kCreateBuffer ? gpu->create(in[0], this) :
			    in[0] <= UINT32_MAX ? gpu->import(task, uint32_t(in[0]), this) : nullptr;
			ret = b ? kIOReturnSuccess : selector == kCreateBuffer ? kIOReturnNoMemory : kIOReturnNotFound;
			if (b) {
				a->scalarOutput[0] = b->handle;
				a->scalarOutput[1] = b->address();
				a->scalarOutput[2] = b->memory->getLength();
				a->scalarOutputCount = 3;
			}
		}
		break;
	case kReleaseBuffer:
	case kSyncBuffer:                               // handle; or handle, address for the GPU, bytes
		if (in && in[0] <= UINT32_MAX && (a->scalarInputCount == 1 || (selector == kSyncBuffer && a->scalarInputCount == 3 && in[2]))) {
			Buffer *b = gpu->find(uint32_t(in[0]), this);
			ret = b ? kIOReturnSuccess : kIOReturnNotFound;
			if (b && selector == kSyncBuffer) {
				bool all = a->scalarInputCount == 1;
				ret = gpu->sync(b, all ? 0 : in[1], all ? 0 : in[2]) ? ret : kIOReturnNotFound;
			} else if (b) {
				gpu->release(b);
			}
		}
		break;
	case kSubmitCopy:
		if (a->structureInput && a->structureInputSize == sizeof(CopyJob)) {
			// The copy unit of V3D 4.2 writes textures only. Programs for later ones ask for plain rows, with format 0 here.
			uint32_t to = static_cast<const CopyJob *>(a->structureInput)->ioa;
			ret = to && (to >> 3 & 7) < 3 ? kIOReturnUnsupported :
			    gpu->run(Job::kCopy, a->structureInput, sizeof(CopyJob), this, &us);
		}
		break;
	case kSubmitRender:
		if (a->structureInput && a->structureInputSize == sizeof(RenderJob)) {
			ret = gpu->run(Job::kRender, a->structureInput, sizeof(RenderJob), this, &us);
		}
		break;
	case kSubmitCompute:
		if (a->structureInput && a->structureInputSize == sizeof(ComputeJob)) {
			ret = gpu->run(Job::kCompute, a->structureInput, sizeof(ComputeJob), this, &us);
		}
		break;
	case kQueueRender: {
		auto *q = static_cast<const QueuedRender *>(a->structureInput);
		ret = q && a->structureInputSize == sizeof(*q) ? queue<QueuedRender>(a, Job::kRender, q->flags, q->count, q->buffers) : ret;
		break;
	}
	case kQueueCopy: {
		auto *q = static_cast<const QueuedCopy *>(a->structureInput);
		ret = q && a->structureInputSize == sizeof(*q) ? queue<QueuedCopy>(a, Job::kCopy, 0, q->count, q->buffers) : ret;
		break;
	}
	case kQueueCompute: {                           // the program cleans the caches for these and for copies itself
		auto *q = static_cast<const QueuedCompute *>(a->structureInput);
		ret = q && a->structureInputSize == sizeof(*q) ? queue<QueuedCompute>(a, Job::kCompute, 0, q->count, q->buffers) : ret;
		break;
	}
	case kWaitJob:                                  // number, microseconds, 1: take it back if it has not begun by then
		if (in && (a->scalarInputCount == 2 || (a->scalarInputCount == 3 && in[2] <= 1))) {
			ret = gpu->waitFor(in[0], in[1], a->scalarInputCount == 3 && in[2] == 1, this);
			answer(a, 0);
		}
		break;
	case kDisplaySize:                              // display -> 1, width, height, bytes in a row, bytes: of what the GPU may write to
		if (in && a->scalarInputCount == 1 && a->scalarOutput && a->scalarOutputCount >= 5) {
			uint32_t width, height, pitch;
			ret = PIEScanoutSize(width, height, pitch) && !in[0] ? kIOReturnSuccess : kIOReturnUnsupported;
			const uint64_t v[5] = {1, width, height, pitch, uint64_t(pitch) * height};
			memcpy(a->scalarOutput, v, sizeof(v));
			a->scalarOutputCount = 5;
		}
		break;
	case kDirect:
		ret = direct(a);
		break;
	case kDisplaySwaps:                             // version 2 -> displays: finished pictures go to IOMobileFramebuffer
		if (in && a->scalarInputCount == 1 && in[0] == 2 && a->scalarOutput && a->scalarOutputCount == 1) {
			ret = macgpu ? kIOReturnSuccess : kIOReturnUnsupported;
			a->scalarOutput[0] = 2;
		}
		break;
	case kSetPicture:                               // number of a surface, handle, bytes in a row: the same picture as BGRA
		if (in && a->scalarInputCount == 3 && in[0] && in[0] <= UINT32_MAX && in[1] <= UINT32_MAX && in[2] <= 65536 && !(in[2] & 3)) {
			Buffer *b = gpu->find(uint32_t(in[1]), this);
			PIEScanoutForget(uint32_t(in[0]));
			ret = b ? gpu->setPicture(uint32_t(in[0]), b, uint32_t(in[2])) : kIOReturnNotFound;
		}
		break;
	case kAskQueue:
		answer(a, in && a->scalarInputCount == 1 ? in[0] : 0);
		ret = kIOReturnSuccess;
		break;
	default:
		ret = kIOReturnUnsupported;
	}
	if (selector >= kSubmitCopy && selector <= kSubmitCompute && a->scalarOutput && a->scalarOutputCount) {
		a->scalarOutput[0] = us;
		a->scalarOutputCount = 1;
	}
	tellDisplayCall(selector, a, ret);
	IOLockUnlock(gpu->lock);
	return ret;
}
