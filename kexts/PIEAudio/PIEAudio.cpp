// SPDX-License-Identifier: BSD-2-Clause
// The Pi 4's headphone jack. Two outputs of the second PWM block (pins 40 and 41) switch at 192 kHz; how long they are high
// in each period is the sample. One DMA channel feeds them from a ring that it reads round and round, from the start of the
// driver until the end: silence costs nothing, and the time of every sample is known without an interrupt.
// The samples come from a program that maps the ring (userland/audio/PIEAudioHAL.c), because the kernel has no floating point.
// Registers: "BCM2835 ARM Peripherals" chapters 4, 6 and 9, "BCM2711 ARM Peripherals", and Linux's device tree for the Pi 4.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOKitKeysPrivate.h>
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <pie/rpi.h>
#include "PIEAudio.h"

namespace {
constexpr uint64_t kPeripherals = 0xfe000000;           // for the CPU; 0x7e000000 for the DMA controller
constexpr uint64_t kGPIO = 0x200000, kPWM = 0x20c800, kClocks = 0x101000, kDMA = 0x7000;
constexpr uint32_t kBusMemory = 0xc0000000;             // the first gigabyte as the DMA controller sees it, past the caches
constexpr uint32_t kFunctions4 = 0x10 / 4;              // pins 40...49, three bits each; 4 is "alternate function 0"
enum { PWM_CTL = 0, PWM_STA = 1, PWM_DMAC = 2, PWM_RNG1 = 4, PWM_FIFO = 6, PWM_RNG2 = 8 };
constexpr uint32_t kOn = 1 << 0 | 1 << 5 | 1 << 7 | 1 << 8 | 1 << 13 | 1 << 15;        // both channels: on, from the FIFO, one pulse a period
constexpr uint32_t kClearFifo = 1 << 6, kErrors = 1 << 2 | 1 << 3 | 1 << 4 | 1 << 5 | 1 << 8;
enum { CM_PWMCTL = 0xa0 / 4, CM_PWMDIV = 0xa4 / 4 };
constexpr uint32_t kPassword = 0x5a000000, kSourcePLLD = 6, kClockOn = 1 << 4, kClockBusy = 1 << 7;
enum { DMA_CS = 0, DMA_CB = 1, DMA_SOURCE = 3, DMA_DEBUG = 8, DMA_ENABLE = 0xff0 / 4 };
constexpr unsigned kChannel = 4, kRequest = 1;          // a channel the firmware leaves to us; the second PWM block's request line
constexpr uint32_t kReset = 1u << 31, kActive = 1, kFlags = 1 << 28 | 1 << 29 | 15 << 20 | 8 << 16;
constexpr uint32_t kTransfer = 1 << 3 | 1 << 6 | 1 << 8 | kRequest << 16 | 1 << 26;    // wait for answers, paced by the request, source counts up

constexpr uint32_t kDivider = 6, kRange = 651, kPerFrame = 4;   // 750 MHz / 6 / 651 / 4 = 48003 Hz
constexpr uint64_t kPLLD = 750000000;
constexpr uint32_t kPeriods = 65536, kRingBytes = kPeriods * 8; // a third of a second
constexpr uint32_t kSilence = kRange / 2;
}

class PIEAudio final : public IOService {
	OSDeclareFinalStructors(PIEAudio)
public:
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	void free() override;
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
	void info(uint64_t *out);
	void position(uint64_t *out);
	void silence();
	IOMemoryDescriptor *ringMemory() { return ring; }
private:
	volatile uint32_t *map(unsigned index, uint64_t offset, uint32_t length);
	void fill(uint32_t first, uint32_t count, bool ramp);
	bool clock();
	void off();
	void monitor();
	uint32_t place();
	IOMemoryMap *maps[4] = {}, *ringMap = nullptr;
	IOBufferMemoryDescriptor *ring = nullptr, *control = nullptr;
	volatile uint32_t *gpio = nullptr, *pwm = nullptr, *clocks = nullptr, *dma = nullptr, *channel = nullptr;
	uint32_t *samples = nullptr, ringBus = 0;
	uint64_t zero = 0, turn = 0, per = 1;
	bool dry = false;
};

class PIEAudioUserClient final : public IOUserClient {
	OSDeclareFinalStructors(PIEAudioUserClient)
public:
	bool start(IOService *provider) override;
	IOReturn clientClose() override;
	IOReturn clientMemoryForType(UInt32, IOOptionBits *, IOMemoryDescriptor **) override;
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
private:
	PIEAudio *audio = nullptr;
	bool plays = false;
};

OSDefineMetaClassAndFinalStructors(PIEAudio, IOService)
OSDefineMetaClassAndFinalStructors(PIEAudioUserClient, IOUserClient)

volatile uint32_t *
PIEAudio::map(unsigned index, uint64_t offset, uint32_t length)
{
	IODeviceMemory *memory = IODeviceMemory::withRange(kPeripherals + offset, length);
	maps[index] = memory ? memory->map(kIOMapInhibitCache) : nullptr;
	OSSafeReleaseNULL(memory);
	return maps[index] ? reinterpret_cast<volatile uint32_t *>(maps[index]->getVirtualAddress()) : nullptr;
}

// The PWM block's clock: the 750 MHz of PLLD, divided by a whole number, so that every period has the same length.
bool
PIEAudio::clock()
{
	auto wait = [this](uint32_t busy) { for (int i = 0; i < 1000 && (clocks[CM_PWMCTL] & kClockBusy) != busy; i++) { IODelay(1); } };
	clocks[CM_PWMCTL] = kPassword | (clocks[CM_PWMCTL] & 15);
	wait(0);
	if (clocks[CM_PWMCTL] & kClockBusy) { return false; }
	clocks[CM_PWMDIV] = kPassword | kDivider << 12;
	clocks[CM_PWMCTL] = kPassword | kSourcePLLD;
	IODelay(10);
	clocks[CM_PWMCTL] = kPassword | kSourcePLLD | kClockOn;
	wait(kClockBusy);
	return true;
}

// From 0 up to silence over the given periods, or only silence.
void
PIEAudio::fill(uint32_t first, uint32_t count, bool ramp)
{
	for (uint32_t i = 0; i < count; i++) {
		samples[2 * (first + i)] = samples[2 * (first + i) + 1] = ramp ? uint32_t(uint64_t(kSilence) * i / count) : kSilence;
	}
	__asm__ volatile ("dsb sy");
}

void
PIEAudio::silence()
{
	fill(0, kPeriods, false);
}

uint32_t
PIEAudio::place()
{
	uint32_t at = channel[DMA_SOURCE] - ringBus;
	return at < kRingBytes ? at & ~7u : 0;          // at the very end it starts again
}

void
PIEAudio::position(uint64_t *out)
{
	if (dry) {
		uint64_t now = mach_absolute_time();
		out[0] = uint64_t(__uint128_t(now - zero) * per * kRingBytes / turn) % kRingBytes & ~7ull;
		out[1] = now;
		return;
	}
	uint64_t best = ~0ull;
	for (int i = 0; i < 4; i++) {                   // the reading that was least disturbed
		boolean_t on = ml_set_interrupts_enabled(FALSE);
		uint64_t a = mach_absolute_time();
		uint32_t at = place();
		uint64_t b = mach_absolute_time();
		ml_set_interrupts_enabled(on);
		if (b - a < best) { best = b - a; out[0] = at; out[1] = a + (b - a) / 2; }
	}
}

void
PIEAudio::info(uint64_t *out)
{
	const PIEAudioInfo i = {kRingBytes, kRange, kSilence, kPerFrame, zero, turn, per, dry};
	static_assert(sizeof(i) == kPIEAudioInfoCount * sizeof(uint64_t), "the fields of PIEAudioInfo");
	bcopy(&i, out, sizeof(i));
}

// Does the screen have loudspeakers? It says so in the second block of its description (CTA-861: byte 3, bit 6).
void
PIEAudio::monitor()
{
	uint32_t block[2 + 32] = {1};
	if (RPiFirmwareProperty(0x00030020, block, sizeof(block)) != kIOReturnSuccess || block[1] != 0) { return; }
	const uint8_t *b = reinterpret_cast<const uint8_t *>(&block[2]);
	if (b[0] != 2) { return; }
	setProperty("MonitorHasAudio", b[3] & 0x40 ? kOSBooleanTrue : kOSBooleanFalse);
	IOLog("PIEAudio: the screen on HDMI %s sound\n", b[3] & 0x40 ? "takes" : "does not take");
}

bool
PIEAudio::start(IOService *provider)
{
	if (!IOService::start(provider)) { return false; }
	gpio = map(0, kGPIO, 0x100); pwm = map(1, kPWM, 0x28); clocks = map(2, kClocks, 0x200); dma = map(3, kDMA, 0x1000);
	ring = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache | kIOMemoryKernelUserShared, kRingBytes, 0x3ffff000ull);
	control = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
	    kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapWriteCombineCache, PAGE_SIZE, 0x3ffff000ull);
	if (!gpio || !pwm || !clocks || !dma || !ring || !control) {
		IOLog("PIEAudio: no memory below 1 GB, or no registers\n");
		return false;
	}
	ring->performOperation(kIOMemoryIncoherentIOFlush, 0, kRingBytes);
	control->performOperation(kIOMemoryIncoherentIOFlush, 0, PAGE_SIZE);
	ringMap = ring->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache);
	IOMemoryMap *controlMap = control->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache);
	if (!ringMap || !controlMap) { OSSafeReleaseNULL(controlMap); return false; }
	samples = reinterpret_cast<uint32_t *>(ringMap->getVirtualAddress());
	channel = dma + kChannel * 0x100 / 4;
	ringBus = kBusMemory | uint32_t(ring->getPhysicalSegment(0, nullptr, kIOMemoryMapperNone));
	const uint32_t controlBus = kBusMemory | uint32_t(control->getPhysicalSegment(0, nullptr, kIOMemoryMapperNone));

	// One turn of the ring in units of mach_absolute_time().
	mach_timebase_info_data_t base;
	clock_timebase_info(&base);
	turn = uint64_t(kPeriods) * kRange * kDivider * base.denom * (1000000000ull / 250000000ull);
	per = base.numer * (kPLLD / 250000000ull);

	fill(0, kPeriods / 2, true);                    // no click when it starts
	fill(kPeriods / 2, kPeriods / 2, false);
	dry = !clock();
	if (!dry) {
		pwm[PWM_CTL] = 0; IODelay(10);
		pwm[PWM_RNG1] = kRange; IODelay(10);
		pwm[PWM_RNG2] = kRange; IODelay(10);
		// Is it the real block? Its queue says that it is empty, and after one value that it is not. An emulator has plain
		// memory or nothing here, and its DMA would never return from a transfer that starts itself again.
		pwm[PWM_CTL] = kClearFifo; IODelay(10);
		const uint32_t before = pwm[PWM_STA];
		pwm[PWM_FIFO] = kSilence; IODelay(10);
		const uint32_t after = pwm[PWM_STA];
		dry = pwm[PWM_RNG1] != kRange || pwm[PWM_RNG2] != kRange || !(before & 2) || (after & 2);
		if (dry) { IOLog("PIEAudio: no PWM block here: %08x, %08x\n", before, after); }
	}
	if (dry) {
		silence();
		zero = mach_absolute_time();
	} else {
		volatile uint32_t *c = reinterpret_cast<volatile uint32_t *>(controlMap->getVirtualAddress());
		c[0] = kTransfer; c[1] = ringBus; c[2] = 0x7e000000 + kPWM + PWM_FIFO * 4; c[3] = kRingBytes;
		c[4] = 0; c[5] = controlBus; c[6] = c[7] = 0;           // when it is done, the same again
		__asm__ volatile ("dsb sy");
		pwm[PWM_CTL] = kClearFifo; IODelay(10);
		pwm[PWM_STA] = kErrors;
		pwm[PWM_DMAC] = 1u << 31 | 7 << 8 | 7;
		dma[DMA_ENABLE] |= 1u << kChannel;
		channel[DMA_CS] = kReset; IODelay(10);
		channel[DMA_DEBUG] = 7;
		channel[DMA_CB] = controlBus;
		channel[DMA_CS] = kFlags | kActive;
		IODelay(50);
		pwm[PWM_CTL] = kOn;
		RPiGPIOUpdate(&gpio[kFunctions4], 7 | 7 << 3, 4 | 4 << 3);
		IOSleep(20);
		uint64_t at[2];
		position(at);
		if (at[0] == 0 || (channel[DMA_CS] & 1 << 8)) {
			IOLog("PIEAudio: nothing moves: PWM %08x %08x, DMA %08x %08x\n", pwm[PWM_CTL], pwm[PWM_STA], channel[DMA_CS], channel[DMA_DEBUG]);
			off();
			OSSafeReleaseNULL(controlMap);
			return false;
		}
		zero = at[1] - uint64_t(__uint128_t(at[0]) * turn / (__uint128_t(per) * kRingBytes));
		// The ramp must not be played twice, that would be a bang. So it goes away piece by piece, close behind what is played:
		// even a long delay here does no harm as long as it is shorter than the rest of the turn.
		for (uint32_t gone = 0; gone < kPeriods / 2;) {
			IOSleep(10);
			position(at);
			const uint32_t now = uint32_t(at[0] / 8), end = now < gone || now > kPeriods / 2 ? kPeriods / 2 : now;
			fill(gone, end - gone, false);
			gone = end;
		}
	}
	OSSafeReleaseNULL(controlMap);
	IOLog("PIEAudio: headphone jack, %u Hz, ring at 0x%08x%s\n", unsigned(kPLLD / kDivider / kRange / kPerFrame), ringBus, dry ? ", dry (no such hardware)" : "");
	monitor();
	registerService();
	return true;
}

void
PIEAudio::off()
{
	if (!channel || dry) { return; }
	channel[DMA_CS] = kReset;
	pwm[PWM_CTL] = 0;
	pwm[PWM_DMAC] = 0;
	clocks[CM_PWMCTL] = kPassword | kSourcePLLD;
}

void
PIEAudio::stop(IOService *provider)
{
	off();
	IOService::stop(provider);
}

void
PIEAudio::free()
{
	OSSafeReleaseNULL(ringMap);
	OSSafeReleaseNULL(ring);
	OSSafeReleaseNULL(control);
	for (auto &m : maps) { OSSafeReleaseNULL(m); }
	IOService::free();
}

IOReturn
PIEAudio::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	auto *c = OSTypeAlloc(PIEAudioUserClient);
	if (!c || !c->initWithTask(task, security, type, properties) || !c->attach(this)) {
		OSSafeReleaseNULL(c);
		return kIOReturnNoMemory;
	}
	if (!c->start(this)) {
		c->detach(this);
		c->release();
		return kIOReturnUnsupported;
	}
	*handler = c;
	return kIOReturnSuccess;
}

bool
PIEAudioUserClient::start(IOService *provider)
{
	setProperty(kIOUserClientDefaultLockingKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSetPropertiesKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSingleThreadExternalMethodKey, kOSBooleanTrue);
	setProperty(kIOUserClientEntitlementsKey, kOSBooleanFalse);
	audio = OSDynamicCast(PIEAudio, provider);
	return audio && IOUserClient::start(provider);
}

IOReturn
PIEAudioUserClient::clientClose()
{
	if (plays) { plays = false; audio->silence(); }
	terminate();
	return kIOReturnSuccess;
}

IOReturn
PIEAudioUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	if (type != 0) { return kIOReturnBadArgument; }
	*memory = audio->ringMemory();
	(*memory)->retain();
	*options = kIOMapWriteCombineCache;
	return kIOReturnSuccess;
}

IOReturn
PIEAudioUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
	switch (selector) {
	case kPIEAudioInfo:
		if (a->scalarOutputCount != kPIEAudioInfoCount) { return kIOReturnBadArgument; }
		audio->info(a->scalarOutput);
		return kIOReturnSuccess;
	case kPIEAudioPosition:
		if (a->scalarOutputCount != 2) { return kIOReturnBadArgument; }
		audio->position(a->scalarOutput);
		return kIOReturnSuccess;
	case kPIEAudioRun:
		if (a->scalarInputCount != 1) { return kIOReturnBadArgument; }
		if (plays && !a->scalarInput[0]) { audio->silence(); }
		plays = a->scalarInput[0] != 0;
		return kIOReturnSuccess;
	}
	return kIOReturnUnsupported;
}
