// SPDX-License-Identifier: MIT
// The Raspberry Pi 4's GPU, V3D 4.2 (device tree: brcm,2711-v3d): power, address translation, buffers, jobs.
// docs/M14-gpu.md has the plan and the sources. The register facts are those of Linux's drivers/gpu/drm/v3d and
// drivers/pmdomain/bcm/bcm2835-power.c. The calls for programs are ProjectMalum's (malum-kext/v3d_jobs.h, MIT,
// Copyright (c) 2026 cam396 and the pectin contributors), so that its Metal plug-in can use this driver later.
//
// Nothing here touches the GPU until it is asked to: with the boot argument v3d=1, by a root program that opens the
// service, or by "sysctl kern.v3dtest=N". v3d=2 is a dry run without a GPU, for QEMU: the registers are plain memory,
// and every job runs into its time limit.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include "RPiPlatform.h"

// Power management and the bus bridges ("rpivid_asb"); every write needs the password.
enum : uint32_t {
	kPassword = 0x5a000000, kPMGrafx = 0x10c, kResetReleased = 1 << 6,
	kBridgeSlave = 0x08, kBridgeMaster = 0x0c, kBridgeStop = 1 << 0, kBridgeStopped = 1 << 1,
};
// Registers shared by the cores ("hub").
enum : uint32_t {
	kHubIdent0 = 0x08, kHubIdent1 = 0x0c, kHubIdent2 = 0x10, kHubIdent3 = 0x14,
	kHubIntSts = 0x50, kHubIntClr = 0x58, kHubIntMaskSet = 0x60,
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
	kIntSts = 0x50, kIntClr = 0x58, kIntMaskSet = 0x60,
	kRenderDone = 1 << 0, kBinDone = 1 << 1, kBinNoMemory = 1 << 2, kComputeDone = 1 << 7,
	kBinCs = 0x100, kRenderCs = 0x104, kBinCa = 0x110, kRenderCa = 0x114, kBinTiles = 0x15c, kBinStart = 0x160,
	kRenderStart = 0x164, kBinEnd = 0x168, kRenderEnd = 0x16c, kBinMemory = 0x170, kBinMemorySize = 0x174,
	kBinTilesEnable = 1 << 1, kMoreMemory = 0x308, kMoreMemorySize = 0x30c,
	kGuardStatus = 0x800, kGuardConfig = 0x804, kGuardStop = 1 << 1, kGuardBusy = 0x7f7f0038,
	kComputeStatus = 0x900, kComputeConfig = 0x904, kErrors = 0xf20,
};
enum : uint32_t { kPageValid = 1 << 28, kPageWritable = 1 << 29, kIllegalOn = 1u << 31 };
static constexpr uint32_t kGPUPage = 4096, kPages = 1 << 20, kUserPage = 16384;
static constexpr uint32_t kFirmwareClock = 5;           // the firmware's number for V3D's clock

// The calls and their records, as in ProjectMalum's v3d_jobs.h.
enum { kGetInfo = 0, kCreateBuffer = 2, kReleaseBuffer = 3, kSubmitCopy = 4, kSubmitRender = 5, kSubmitCompute = 6, kSyncBuffer = 7 };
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
static_assert(sizeof(GPUInfo) == 136 && sizeof(CopyJob) == 48 && sizeof(RenderJob) == 28 && sizeof(ComputeJob) == 32);

struct Buffer {
	IOBufferMemoryDescriptor *memory;
	uint32_t                  page, pages;          // where the GPU sees it, in GPU pages
	const void               *owner;
	uint32_t address() const { return page * kGPUPage; }
	void *bytes() const { return memory->getBytesNoCopy(); }
};

class PIEV3D final : public IOService {
	OSDeclareFinalStructors(PIEV3D)
public:
	bool start(IOService *provider) override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
	// All of these with the lock held.
	IOReturn powerOn();
	Buffer *create(uint64_t size, const void *owner);
	Buffer *find(uint32_t handle, const void *owner);
	void release(Buffer *b);
	void sync(Buffer *b);
	IOReturn copy(const CopyJob &j, uint64_t *us);
	IOReturn render(const RenderJob &j, uint64_t *us);
	IOReturn compute(const ComputeJob &j, uint64_t *us);
	void info(GPUInfo &i);
	IOReturn test(int which);
	uint32_t handle(const Buffer *b) { return uint32_t(b - buffers) + 1; }
	IOLock *lock;
	bool    on;
	char    report[6000];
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
	IOReturn recover(const char *what);
	uint32_t wait(uint32_t coreBits, uint32_t hubBits, uint64_t begin, unsigned limitMs);
	void dropCaches();
	bool cleanCaches();
	IOReturn testCopy();
	IOReturn testFault();

	IOService   *device;
	IOMemoryMap *maps[4];
	uintptr_t    pm, asb, hub, core;
	uint32_t    *table;                             // one entry for each GPU page of the 4 GB
	IOBufferMemoryDescriptor *tableMemory, *scratch, *dry;
	Buffer       buffers[256];
	bool         dead, tableChanged;
	uint32_t     faultAddress, faultId, counts[3], clockHz;
	size_t       said;
};

class PIEV3DUserClient final : public IOUserClient {
	OSDeclareFinalStructors(PIEV3DUserClient)
public:
	bool start(IOService *provider) override;
	IOReturn clientClose() override;
	IOReturn clientMemoryForType(UInt32, IOOptionBits *, IOMemoryDescriptor **) override;
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
private:
	PIEV3D *gpu;
	bool    shut;
};

OSDefineMetaClassAndFinalStructors(PIEV3D, IOService)
OSDefineMetaClassAndFinalStructors(PIEV3DUserClient, IOUserClient)

static PIEV3D *gGPU;
static uint32_t v3d_mode;                               // the boot argument v3d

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
		if (!(read(asb, reg) & kBridgeStopped) == run || v3d_mode == 2) {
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
	if (v3d_mode == 2) {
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
	if (v3d_mode == 2) {
		dry = IOBufferMemoryDescriptor::withOptions(kIODirectionInOut, 0xd000, PAGE_SIZE);
		if (!dry) {
			return false;
		}
		uintptr_t base = uintptr_t(dry->getBytesNoCopy());
		bzero(reinterpret_cast<void *>(base), 0xd000);
		pm = base;
		asb = base + 0x1000;
		hub = base + 0x2000;
		write(hub, kHubIdent1, 0x124);          // version 4.2, one core; the rest is made up too
		core = base + 0x8000;
		write(core, kIdent1, 0x420);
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
	on = true;
	return kIOReturnSuccess;
}

void
PIEV3D::powerOff()
{
	on = false;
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
	// No interrupts yet: the status bits are polled.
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
	return flushPages();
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
	if (!IOService::start(provider)) {
		return false;
	}
	device = provider;
	PE_parse_boot_argn("v3d", &v3d_mode, sizeof(v3d_mode));
	lock = IOLockAlloc();
	// The table must be in one piece, which is easiest to get this early.
	tableMemory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache, kPages * 4, ~uint64_t(kGPUPage - 1));
	scratch = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache, PAGE_SIZE, ~uint64_t(kGPUPage - 1));
	if (!lock || !tableMemory || !scratch) {
		IOLog("PIEV3D: no memory\n");
		return false;
	}
	table = static_cast<uint32_t *>(tableMemory->getBytesNoCopy());
	bzero(table, kPages * 4);
	bzero(scratch->getBytesNoCopy(), PAGE_SIZE);
	gGPU = this;
	registerService();
	IOLog("PIEV3D: ready, the GPU itself is not touched yet\n");
	if (v3d_mode == 1) {
		IOLockLock(lock);
		test(9);
		IOLockUnlock(lock);
	}
	return true;
}

Buffer *
PIEV3D::create(uint64_t size, const void *owner)
{
	Buffer *b = nullptr;
	for (auto &e : buffers) {
		if (!e.memory) {
			b = &e;
			break;
		}
	}
	if (!b || !size || size > 512u << 20) {
		return nullptr;
	}
	size = (size + kUserPage - 1) & ~uint64_t(kUserPage - 1);
	uint32_t pages = uint32_t(size / kGPUPage), page = 16;     // never address 0: it means "none" to parts of the GPU
	for (bool again = true; again;) {
		again = false;
		for (auto &e : buffers) {
			// One page stays free behind each buffer: what runs over its end is stopped there.
			if (e.memory && page < e.page + e.pages + 1 && e.page < page + pages + 1) {
				page = (e.page + e.pages + 1 + 15) & ~15u;
				again = true;
			}
		}
	}
	if (page + pages >= kPages) {
		return nullptr;
	}
	auto *memory = IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared, size, kUserPage);
	if (!memory || memory->prepare() != kIOReturnSuccess) {
		OSSafeReleaseNULL(memory);
		return nullptr;
	}
	bzero(memory->getBytesNoCopy(), size);
	for (uint32_t i = 0; i < pages; i++) {
		uint64_t at = memory->getPhysicalSegment(uint64_t(i) * kGPUPage, nullptr, kIOMemoryMapperNone);
		table[page + i] = uint32_t(at / kGPUPage) | kPageValid | kPageWritable;
	}
	tableChanged = true;
	*b = Buffer{memory, page, pages, owner};
	sync(b);
	return b;
}

Buffer *
PIEV3D::find(uint32_t handle, const void *owner)
{
	Buffer *b = handle && handle <= sizeof(buffers) / sizeof(*buffers) ? &buffers[handle - 1] : nullptr;
	return b && b->memory && b->owner == owner ? b : nullptr;
}

void
PIEV3D::release(Buffer *b)
{
	bzero(table + b->page, b->pages * 4);
	__builtin_arm_dsb(0xf);
	if (on) {
		flushPages();                           // before the memory goes to somebody else
	}
	b->memory->complete();
	b->memory->release();
	*b = Buffer{};
}

// The GPU does not see the CPU's caches. Before a job this writes them back, after it, it makes the CPU read anew.
void
PIEV3D::sync(Buffer *b)
{
	b->memory->performOperation(kIOMemoryIncoherentIOFlush, 0, b->memory->getLength());
}

#pragma mark Jobs

// The status bits that ended the wait: the core's, or the hub's shifted by 16. 0: time is up.
uint32_t
PIEV3D::wait(uint32_t coreBits, uint32_t hubBits, uint64_t begin, unsigned limitMs)
{
	for (;;) {
		uint64_t spent = now() - begin;
		uint32_t h = read(hub, kHubIntSts) & (hubBits | kHubFault), c = read(core, kIntSts) & coreBits;
		if (h & kHubFault) {
			faultAddress = read(hub, kMMUFaultAddress);
			faultId = read(hub, kMMUFaultId);
		}
		if (h | c) {
			write(hub, kHubIntClr, h);
			write(core, kIntClr, c);
			return c | h << 16;
		}
		if (spent > limitMs * 1000ull) {
			return 0;
		}
		if (spent < 300) {
			IODelay(1);
		} else {
			IOSleep(1);
		}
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
IOReturn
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
	return kIOReturnIOError;
}

IOReturn
PIEV3D::copy(const CopyJob &j, uint64_t *us)
{
	if (!on || (tableChanged && !flushPages())) {
		return kIOReturnNotReady;
	}
	faultAddress = faultId = 0;
	write(hub, kHubIntClr, kHubCopyDone | kHubFault);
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
	uint32_t got = wait(0, kHubCopyDone, begin, 200);
	*us = now() - begin;
	if (got != uint32_t(kHubCopyDone) << 16) {
		return recover("copy");
	}
	counts[0]++;
	return kIOReturnSuccess;
}

IOReturn
PIEV3D::render(const RenderJob &j, uint64_t *us)
{
	if (!on || (tableChanged && !flushPages())) {
		return kIOReturnNotReady;
	}
	faultAddress = faultId = 0;
	uint64_t begin = now();
	bool ok = true;
	if (j.binEnd > j.binStart) {
		write(core, kMoreMemorySize, 0);
		dropCaches();
		write(core, kIntClr, kBinDone | kBinNoMemory);
		write(hub, kHubIntClr, kHubFault);
		if (j.tileMemory) {
			write(core, kBinMemory, j.tileMemory);
			write(core, kBinMemorySize, j.tileMemorySize);
		}
		if (j.tileState) {
			write(core, kBinTiles, j.tileState | kBinTilesEnable);
		}
		write(core, kBinStart, j.binStart);
		write(core, kBinEnd, j.binEnd);         // starts it
		// No reserve yet for a list that outgrows its memory: such a job fails.
		ok = wait(kBinDone | kBinNoMemory, 0, begin, 500) == kBinDone;
	}
	if (ok && j.end > j.start) {
		dropCaches();
		write(core, kIntClr, kRenderDone);
		write(hub, kHubIntClr, kHubFault);
		write(core, kRenderStart, j.start);
		write(core, kRenderEnd, j.end);
		ok = wait(kRenderDone, 0, begin, 1000) == kRenderDone && cleanCaches();
	}
	*us = now() - begin;
	if (!ok) {
		return recover("render");
	}
	counts[1]++;
	return kIOReturnSuccess;
}

IOReturn
PIEV3D::compute(const ComputeJob &j, uint64_t *us)
{
	if (!on || (tableChanged && !flushPages())) {
		return kIOReturnNotReady;
	}
	faultAddress = faultId = 0;
	dropCaches();
	write(core, kIntClr, kComputeDone);
	write(hub, kHubIntClr, kHubFault);
	uint64_t begin = now();
	for (unsigned i = 1; i < 7; i++) {
		write(core, kComputeConfig + i * 4, j.config[i]);
	}
	write(core, kComputeConfig, j.config[0]);       // starts it
	bool ok = wait(kComputeDone, 0, begin, 500) == kComputeDone;
	ok = cleanCaches() && ok;
	*us = now() - begin;
	if (!ok) {
		return recover("compute");
	}
	counts[2]++;
	return kIOReturnSuccess;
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

// 1: power on and identify. 2: copies. 3: an illegal access, reset, copies again. 9: all of them.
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
SYSCTL_PROC(_kern, OID_AUTO, v3dtest, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, v3dtest, "I", "GPU tests: 1 power, 2 copies, 3 faults, 9 all");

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

#pragma mark Programs

IOReturn
PIEV3D::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	// All programs share one GPU address space, so for now only root may use it.
	if (IOUserClient::clientHasPrivilege(security, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) {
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
	return gpu && IOUserClient::start(provider);
}

IOReturn
PIEV3DUserClient::clientClose()
{
	IOLockLock(gpu->lock);
	shut = true;
	for (uint32_t h = 1; h <= 256; h++) {
		if (Buffer *b = gpu->find(h, this)) {
			gpu->release(b);
		}
	}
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
	IOLockUnlock(gpu->lock);
	return b ? kIOReturnSuccess : kIOReturnNotFound;
}

IOReturn
PIEV3DUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
	const uint64_t *in = a->scalarInput;
	uint64_t us = 0;
	IOReturn ret = kIOReturnBadArgument;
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
		if (a->scalarInputCount == 1 && a->scalarOutputCount >= 3) {
			Buffer *b = gpu->create(in[0], this);
			ret = b ? kIOReturnSuccess : kIOReturnNoMemory;
			if (b) {
				a->scalarOutput[0] = gpu->handle(b);
				a->scalarOutput[1] = b->address();
				a->scalarOutput[2] = b->memory->getLength();
				a->scalarOutputCount = 3;
			}
		}
		break;
	case kReleaseBuffer:
	case kSyncBuffer:
		if (a->scalarInputCount == 1 && in[0] <= UINT32_MAX) {
			Buffer *b = gpu->find(uint32_t(in[0]), this);
			ret = b ? kIOReturnSuccess : kIOReturnNotFound;
			if (b && selector == kSyncBuffer) {
				gpu->sync(b);
			} else if (b) {
				gpu->release(b);
			}
		}
		break;
	case kSubmitCopy:
		if (a->structureInput && a->structureInputSize == sizeof(CopyJob)) {
			ret = gpu->copy(*static_cast<const CopyJob *>(a->structureInput), &us);
		}
		break;
	case kSubmitRender:
		if (a->structureInput && a->structureInputSize == sizeof(RenderJob)) {
			ret = gpu->render(*static_cast<const RenderJob *>(a->structureInput), &us);
		}
		break;
	case kSubmitCompute:
		if (a->structureInput && a->structureInputSize == sizeof(ComputeJob)) {
			ret = gpu->compute(*static_cast<const ComputeJob *>(a->structureInput), &us);
		}
		break;
	default:
		ret = kIOReturnUnsupported;
	}
	if (selector >= kSubmitCopy && selector <= kSubmitCompute && a->scalarOutput && a->scalarOutputCount) {
		a->scalarOutput[0] = us;
		a->scalarOutputCount = 1;
	}
	IOLockUnlock(gpu->lock);
	return ret;
}
