// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2026 The Blueberry Pie OS Authors (the serial family's side, after their kexts/Serial/RPiPL011Serial.cpp)
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// The Pi 4's Bluetooth chip (in the CYW43455) for XNU's own Bluetooth service. It hangs on pins 30...33, which two serial ports
// can reach: the PL011, which is our console, and the small one in the "auxiliary" block, which is used here.
// bluetoothd looks for a service named "BLTH" when it starts (our kernel announces it, see PIEInputStart), takes a serial chip
// then, and opens /dev/cu.BLTH. That port appears when the chip is prepared; until then it is /dev/cu.pie-bluetooth.
// Registers: "BCM2711 ARM Peripherals", chapter 2.2, with the published corrections (receive is bit 0 of IER, with bit 2).
// The port has 8 bytes of memory in each direction: the interrupt moves the bytes itself, the work loop only wakes who waits.
// The chip's clock is that of the VideoCore, so its rate is asked for again once a second.
#include <IOKit/IOCommandGate.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOFilterInterruptEventSource.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/serial/IORS232SerialStreamSync.h>
#include <IOKit/serial/IOSerialDriverSync.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <pie/rpi.h>
#include "PIEBluetoothHCI.h"

namespace {
// After the command fc79 a chip of this maker says its number. XNU's Bluetooth service has a list of them, and it switches off a chip
// that is not in there, as the one of the CYW43455. So bluetoothd reads another number: that of a BCM20702A3, the oldest in the
// list, for which it expects the least. Nothing else is changed on the way.
constexpr uint8_t kChip = 107, kKnownChip = 63;
constexpr uint64_t kGPIO = 0xfe200000, kAux = 0xfe215000;
enum { AUX_IRQ = 0, AUX_ON = 1, IO = 0x40 / 4, IER = 0x44 / 4, IIR = 0x48 / 4, LCR = 0x4c / 4, MCR = 0x50 / 4, LSR = 0x54 / 4,
       CNTL = 0x60 / 4, STAT = 0x64 / 4, BAUD = 0x68 / 4 };
constexpr uint32_t kReceive = 1 << 0 | 1 << 2, kTransmit = 1 << 1;                      // IER
constexpr uint32_t kCanRead = 1 << 0, kCanWrite = 1 << 1, kAllSent = 1 << 9;            // STAT
constexpr uint32_t kRun = 1 << 0 | 1 << 1 | 1 << 2 | 1 << 3 | 3 << 4;                   // CNTL: both ways, RTS and CTS by itself, stop at 4 free bytes
constexpr uint32_t kInterrupt = 32 + 93;
constexpr uint32_t kFunctions3 = 0x0c / 4, kPulls1 = 0xe8 / 4, kPulls2 = 0xec / 4;
constexpr uint32_t kClockRate = 0x00030002, kCore = 4, kSetPin = 0x00038041, kPower = 128;       // the firmware's pin 0: the chip's Bluetooth half on
constexpr uint32_t kQueue = 16384;
constexpr UInt32 kExternal = PD_S_MASK | (PD_RS232_S_MASK & ~PD_RS232_S_LOOP);

struct Ring {
	uint8_t *bytes = nullptr;
	uint32_t in = 0, out = 0, count = 0;
	uint32_t room() const { return kQueue - count; }
	void clear() { in = out = count = 0; }
	void put(uint8_t b) { bytes[in] = b; in = (in + 1) % kQueue; count++; }
	uint8_t get() { uint8_t b = bytes[out]; out = (out + 1) % kQueue; count--; return b; }
};
}

class PIEBluetooth final : public IOSerialDriverSync {
	OSDeclareFinalStructors(PIEBluetooth)
public:
	bool start(IOService *) override;
	void stop(IOService *) override;
	void free() override;
	IOWorkLoop *getWorkLoop() const override { return loop; }
	IOReturn setProperties(OSObject *) override;
	IOReturn acquirePort(bool, void *) override;
	IOReturn releasePort(void *) override;
	IOReturn setState(UInt32, UInt32, void *) override;
	UInt32 getState(void *) override;
	IOReturn watchState(UInt32 *, UInt32, void *) override;
	UInt32 nextEvent(void *) override { return PD_E_EOQ; }
	IOReturn executeEvent(UInt32, UInt32, void *) override;
	IOReturn requestEvent(UInt32, UInt32 *, void *) override;
	IOReturn enqueueEvent(UInt32 e, UInt32 d, bool, void *r) override { return executeEvent(e, d, r); }
	IOReturn dequeueEvent(UInt32 *e, UInt32 *d, bool, void *) override;
	IOReturn enqueueData(UInt8 *, UInt32, UInt32 *, bool, void *) override;
	IOReturn dequeueData(UInt8 *, UInt32, UInt32 *, UInt32, void *) override;
private:
	IOMemoryMap *gpioMap = nullptr, *auxMap = nullptr;
	volatile uint32_t *gpio = nullptr, *aux = nullptr;
	IOWorkLoop *loop = nullptr;
	IOCommandGate *gate = nullptr;
	IOFilterInterruptEventSource *source = nullptr;
	IOTimerEventSource *timer = nullptr;
	IORS232SerialStreamSync *nub = nullptr;
	IOService *controller = nullptr;
	IOSimpleLock *lock = nullptr;                   // the rings and the registers, also in the interrupt
	Ring tx, rx;
	uint32_t lastOut = 0;                           // the last bytes of each direction, for the chip's number
	uint64_t lastIn = 0;
	bool asked = false;
	bool running = false, going = false;            // going: the driver is being stopped
	uint32_t core = 0, baud = 115200, flow = 0, parity = PD_RS232_PARITY_NONE, latency = 0, delay = 0, least = 0, on = 0x11, off = 0x13;
	uint32_t txLow = kQueue / 4, txHigh = kQueue * 3 / 4, rxLow = kQueue / 4, rxHigh = kQueue * 3 / 4;
	UInt32 state = 0, watched = 0;
	uint32_t lost = 0, interrupts = 0;
	uint64_t received = 0, sent = 0;

	bool coreClock();
	void power(bool on);
	bool publish(const char *name);
	bool divisor(uint32_t rate, uint32_t &value);
	void program();
	void pump();
	void service();
	void activate(bool);
	void change(UInt32 to, UInt32 mask);
	void states();
	IOReturn execute(UInt32, UInt32);
	IOReturn request(UInt32, UInt32 *);
	static bool filter(OSObject *, IOFilterInterruptEventSource *);
};

OSDefineMetaClassAndFinalStructors(PIEBluetooth, IOSerialDriverSync)

bool
PIEBluetooth::coreClock()
{
	uint32_t data[2] = {kCore, 0};
	if (RPiFirmwareProperty(kClockRate, data, sizeof(data)) != kIOReturnSuccess || data[1] < 1000000) { return false; }
	if (data[1] != core) {
		IOLog("PIEBluetooth: the port's clock is %u Hz%s\n", data[1], core ? " now" : "");
		core = data[1];
		setProperty("Clock", core, 32);
		return true;
	}
	return false;
}

void
PIEBluetooth::power(bool on)
{
	uint32_t data[2] = {kPower, on};
	IOReturn r = RPiFirmwareProperty(kSetPin, data, sizeof(data));
	if (r != kIOReturnSuccess) { IOLog("PIEBluetooth: the firmware does not switch the chip %s: 0x%x\n", on ? "on" : "off", r); }
}

// The rate is clock / (8 * (value + 1)). No more than 3 % off, or the chip would not understand.
bool
PIEBluetooth::divisor(uint32_t rate, uint32_t &value)
{
	if (rate < 300 || !core) { return false; }
	uint64_t v = (uint64_t(core) + 4ull * rate) / (8ull * rate);
	if (v < 1 || v > 65536) { return false; }
	value = uint32_t(v - 1);
	uint64_t real = core / (8 * v), off = real > rate ? real - rate : rate - real;
	return off * 100 <= 3ull * rate;
}

void
PIEBluetooth::program()
{
	uint32_t value = 0;
	if (!divisor(baud, value)) { return; }
	for (int i = 0; i < 20000 && running && !(aux[STAT] & kAllSent); i++) { IODelay(1); }
	IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
	aux[CNTL] = 0;
	aux[LCR] = 3;                                   // 8 bits
	aux[MCR] = 0;
	aux[BAUD] = value;
	aux[CNTL] = running ? kRun : 0;
	IOSimpleLockUnlockEnableInterrupt(lock, s);
	setProperty("BaudRate", core / (8 * (value + 1)), 32);
}

// With the lock: what has come into the ring, what waits out of the other one.
void
PIEBluetooth::pump()
{
	uint32_t want = 0;
	if (!running) { aux[IER] = 0; return; }
	for (;;) {
		if (rx.room() == 0) { break; }          // the chip is held back by RTS until there is room again
		if (!(aux[STAT] & kCanRead)) { want |= kReceive; break; }
		rx.put(uint8_t(aux[IO])); received++;
	}
	if (aux[LSR] & 2) { lost++; }
	if (state & PD_S_TX_ENABLE) {
		while (tx.count && (aux[STAT] & kCanWrite)) { aux[IO] = tx.get(); sent++; }
		if (tx.count) { want |= kTransmit; }
	}
	aux[IER] = want;
}

bool
PIEBluetooth::filter(OSObject *owner, IOFilterInterruptEventSource *source)
{
	auto *self = static_cast<PIEBluetooth *>(owner);
	if (!(self->aux[AUX_IRQ] & 1)) { return false; }
	IOSimpleLockLock(self->lock);
	self->interrupts++;
	uint32_t had = self->rx.count;
	self->pump();
	bool wake = self->rx.count != had || self->tx.count <= self->txLow;
	IOSimpleLockUnlock(self->lock);
	if (wake) { source->signalInterrupt(); }
	return false;                                   // the interrupt itself stays on
}

void
PIEBluetooth::service()
{
	IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
	pump();
	bool data = rx.count != 0, room = tx.room() != 0;
	IOSimpleLockUnlockEnableInterrupt(lock, s);
	states();
	if (data) { gate->commandWakeup(&rx, false); }
	if (room) { gate->commandWakeup(&tx, false); }
}

bool
PIEBluetooth::start(IOService *provider)
{
	if (!IOSerialDriverSync::start(provider)) { return false; }
	auto map = [](uint64_t at, IOMemoryMap *&m) -> volatile uint32_t * {
		IODeviceMemory *d = IODeviceMemory::withRange(at, 0x100);
		m = d ? d->map(kIOMapInhibitCache) : nullptr;
		OSSafeReleaseNULL(d);
		return m ? reinterpret_cast<volatile uint32_t *>(m->getVirtualAddress()) : nullptr;
	};
	gpio = map(kGPIO, gpioMap); aux = map(kAux, auxMap);
	lock = IOSimpleLockAlloc();
	tx.bytes = static_cast<uint8_t *>(IOMallocData(kQueue)); rx.bytes = static_cast<uint8_t *>(IOMallocData(kQueue));
	loop = IOWorkLoop::workLoop();
	gate = IOCommandGate::commandGate(this);
	timer = IOTimerEventSource::timerEventSource(this, [](OSObject *o, IOTimerEventSource *t) {
		auto *self = static_cast<PIEBluetooth *>(o);
		if (self->coreClock()) { self->program(); }
		self->service();
		if (self->running && !self->going) { t->setTimeoutMS(1000); }
	});
	if (!gpio || !aux || !lock || !tx.bytes || !rx.bytes || !loop || !gate || !timer || loop->addEventSource(gate) != kIOReturnSuccess ||
	    loop->addEventSource(timer) != kIOReturnSuccess) {
		return false;
	}
	coreClock();
	if (!core) { IOLog("PIEBluetooth: no clock\n"); return false; }

	// The interrupt, named as the device tree would: this port is switched off there, so nobody else has it.
	IOService *mailbox = IOService::copyMatchingService(IOService::nameMatching("brcm,bcm2835-mbox"));
	OSObject *controllers = mailbox ? mailbox->copyProperty(gIOInterruptControllersKey) : nullptr;
	OSData *number = OSData::withBytes(&kInterrupt, sizeof(kInterrupt));
	OSArray *numbers = number ? OSArray::withObjects((const OSObject **)&number, 1) : nullptr;
	if (controllers && numbers) { setProperty(gIOInterruptControllersKey, controllers); setProperty(gIOInterruptSpecifiersKey, numbers); }
	OSSafeReleaseNULL(mailbox); OSSafeReleaseNULL(controllers); OSSafeReleaseNULL(number); OSSafeReleaseNULL(numbers);

	aux[AUX_ON] |= 1;
	aux[IER] = 0; aux[CNTL] = 0; aux[IIR] = 0xc6;
	RPiGPIOUpdate(&gpio[kPulls1], 3u << 28 | 3u << 30, 1u << 28);           // 30 CTS: pulled up; 31 RTS
	RPiGPIOUpdate(&gpio[kPulls2], 3 << 0 | 3 << 2, 1 << 2);                 // 32 to the chip; 33 from it: pulled up
	RPiGPIOUpdate(&gpio[kFunctions3], 07777, 02222);                        // all four: "alternate function 5"
	source = IOFilterInterruptEventSource::filterInterruptEventSource(this, [](OSObject *o, IOInterruptEventSource *, int) {
		static_cast<PIEBluetooth *>(o)->service();
	}, filter, this, 0);
	if (!source || loop->addEventSource(source) != kIOReturnSuccess) { IOLog("PIEBluetooth: no interrupt\n"); return false; }
	source->enable();
	power(false); IOSleep(50); power(true); IOSleep(150);

	if (!publish("pie-bluetooth")) { return false; }
	registerService();
	return true;
}

// The port under this name; the one before goes away.
bool
PIEBluetooth::publish(const char *name)
{
	if (nub) { nub->terminate(kIOServiceSynchronous); OSSafeReleaseNULL(nub); }
	nub = OSTypeAlloc(IORS232SerialStreamSync);
	if (!nub || !nub->init(nullptr, nullptr)) { OSSafeReleaseNULL(nub); return false; }
	nub->setProperty(kIOTTYBaseNameKey, name);
	nub->setProperty(kIOTTYSuffixKey, "");
	if (!nub->attach(this)) { OSSafeReleaseNULL(nub); return false; }
	nub->registerService();
	IOLog("PIEBluetooth: /dev/cu.%s, clock %u Hz\n", name, core);
	return true;
}

void
PIEBluetooth::stop(IOService *provider)
{
	gate->runActionBlock(^IOReturn {
		going = true; activate(false); state = 0;
		gate->commandWakeup(&state, false); gate->commandWakeup(&tx, false); gate->commandWakeup(&rx, false);
		return kIOReturnSuccess;
	});
	if (controller) { controller->terminate(kIOServiceSynchronous); }
	if (nub) { nub->terminate(kIOServiceSynchronous); }
	power(false);
	IOSerialDriverSync::stop(provider);
}

void
PIEBluetooth::free()
{
	if (source) { source->disable(); if (loop) { loop->removeEventSource(source); } }
	if (timer) { timer->cancelTimeout(); if (loop) { loop->removeEventSource(timer); } }
	if (gate && loop) { loop->removeEventSource(gate); }
	OSSafeReleaseNULL(controller); OSSafeReleaseNULL(nub); OSSafeReleaseNULL(source); OSSafeReleaseNULL(timer); OSSafeReleaseNULL(gate); OSSafeReleaseNULL(loop);
	if (lock) { IOSimpleLockFree(lock); lock = nullptr; }
	if (tx.bytes) { IOFreeData(tx.bytes, kQueue); }
	if (rx.bytes) { IOFreeData(rx.bytes, kQueue); }
	OSSafeReleaseNULL(gpioMap); OSSafeReleaseNULL(auxMap);
	IOSerialDriverSync::free();
}

// From an administrator (userland/bluetooth): "Reset": the chip off and on again. "Ready": its patch file is loaded, so
// bluetoothd may have it.
IOReturn
PIEBluetooth::setProperties(OSObject *properties)
{
	auto *d = OSDynamicCast(OSDictionary, properties);
	if (!d || (!d->getObject("Reset") && !d->getObject("Ready"))) { return kIOReturnUnsupported; }
	if (IOUserClient::clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess) { return kIOReturnNotPrivileged; }
	if (d->getObject("Ready")) {
		IOService *announced = IOService::copyMatchingService(IOService::nameMatching("BLTH"));
		if (!announced) { setName("BLTH"); registerService(); }         // a kernel that does not do it
		OSSafeReleaseNULL(announced);
		if (!publish("BLTH")) { return kIOReturnNoMemory; }
		if (!controller) { controller = PIEBluetoothHCIPublish(this); }         // now bluetoothd begins, so it comes last
		return controller ? kIOReturnSuccess : kIOReturnNoMemory;
	}
	power(false); IOSleep(50); power(true); IOSleep(150);
	return kIOReturnSuccess;
}

#pragma mark on the work loop

void
PIEBluetooth::activate(bool start)
{
	if (start == running) { return; }
	if (start) {
		coreClock();
		IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
		tx.clear(); rx.clear();
		running = true;
		IOSimpleLockUnlockEnableInterrupt(lock, s);
		program();
		s = IOSimpleLockLockDisableInterrupt(lock);
		aux[IIR] = 0xc6;                        // empty both ways
		pump();
		IOSimpleLockUnlockEnableInterrupt(lock, s);
		change(PD_S_ACTIVE | PD_RS232_S_DTR | PD_RS232_S_RTS, PD_S_ACTIVE | PD_RS232_S_DTR | PD_RS232_S_RTS);
		states();
		timer->setTimeoutMS(1000);
	} else {
		timer->cancelTimeout();
		for (int i = 0; i < 20 && tx.count && !going; i++) { IOSleep(1); }
		IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
		running = false;
		aux[IER] = 0; aux[CNTL] = 0;
		tx.clear(); rx.clear();
		IOSimpleLockUnlockEnableInterrupt(lock, s);
		change(0, PD_S_ACTIVE | PD_S_TX_BUSY | PD_S_RX_BUSY | PD_RS232_S_DTR | PD_RS232_S_RTS);
		states();
		gate->commandWakeup(&tx, false); gate->commandWakeup(&rx, false);
		setProperty("Received", received, 64); setProperty("Sent", sent, 64); setProperty("Interrupts", interrupts, 32); setProperty("Overruns", lost, 32);
	}
}

void
PIEBluetooth::change(UInt32 to, UInt32 mask)
{
	UInt32 next = (state & ~mask) | (to & mask), delta = next ^ state;
	state = next;
	if (delta & watched) { watched = 0; gate->commandWakeup(&state, false); }
}

void
PIEBluetooth::states()
{
	UInt32 s = PD_RS232_S_CAR | PD_RS232_S_DSR | PD_RS232_S_CTS;
	s |= tx.count == 0 ? PD_S_TXQ_EMPTY : 0;
	s |= tx.count <= txLow ? PD_S_TXQ_LOW_WATER : 0;
	s |= tx.count >= txHigh ? PD_S_TXQ_HIGH_WATER : 0;
	s |= tx.count == kQueue ? PD_S_TXQ_FULL : 0;
	s |= rx.count == 0 ? PD_S_RXQ_EMPTY : 0;
	s |= rx.count <= rxLow ? PD_S_RXQ_LOW_WATER : 0;
	s |= rx.count >= rxHigh ? PD_S_RXQ_HIGH_WATER : 0;
	s |= rx.count == kQueue ? PD_S_RXQ_FULL : 0;
	if (running && (tx.count || !(aux[STAT] & kAllSent))) { s |= PD_S_TX_BUSY; }
	change(s, PD_S_TXQ_MASK | PD_S_RXQ_MASK | PD_S_TX_BUSY | PD_RS232_S_CAR | PD_RS232_S_DSR | PD_RS232_S_CTS);
}

#pragma mark IOSerialDriverSync

IOReturn
PIEBluetooth::acquirePort(bool sleep, void *)
{
	return gate->runActionBlock(^IOReturn {
		while (state & PD_S_ACQUIRED) {
			if (!sleep) { return kIOReturnExclusiveAccess; }
			watched |= PD_S_ACQUIRED;
			if (gate->commandSleep(&state, THREAD_INTERRUPTIBLE) == THREAD_INTERRUPTED) { return kIOReturnIPCError; }
			if (going) { return kIOReturnOffline; }
		}
		if (going) { return kIOReturnOffline; }
		state = PD_S_ACQUIRED;
		states();
		return kIOReturnSuccess;
	});
}

IOReturn
PIEBluetooth::releasePort(void *)
{
	return gate->runActionBlock(^IOReturn {
		if (!(state & PD_S_ACQUIRED)) { return kIOReturnNotOpen; }
		activate(false);
		state = 0; watched = 0;
		gate->commandWakeup(&state, false);
		return kIOReturnSuccess;
	});
}

UInt32
PIEBluetooth::getState(void *)
{
	UInt32 s = 0, *out = &s;
	gate->runActionBlock(^IOReturn { states(); *out = state; return kIOReturnSuccess; });
	return s;
}

IOReturn
PIEBluetooth::setState(UInt32 to, UInt32 mask, void *)
{
	if (mask & (PD_S_ACQUIRED | PD_S_ACTIVE | ~kExternal)) { return kIOReturnBadArgument; }
	return gate->runActionBlock(^IOReturn {
		if (!(state & PD_S_ACQUIRED)) { return kIOReturnNotOpen; }
		change(to, mask);
		if (running) { service(); }
		return kIOReturnSuccess;
	});
}

// Until a bit of mask is as in want. Without "active" in mask the end of the port's use ends the wait too.
IOReturn
PIEBluetooth::watchState(UInt32 *out, UInt32 mask, void *)
{
	if (!out) { return kIOReturnBadArgument; }
	return gate->runActionBlock(^IOReturn {
		if (!(state & PD_S_ACQUIRED)) { return kIOReturnNotOpen; }
		UInt32 want = *out, m = mask;
		const bool also = !(m & (PD_S_ACQUIRED | PD_S_ACTIVE));
		if (also) { want &= ~PD_S_ACTIVE; m |= PD_S_ACTIVE; }
		for (;;) {
			states();
			UInt32 found = ~(want ^ state) & m;
			if (found) { *out = state; return also && (found & PD_S_ACTIVE) ? kIOReturnIOError : kIOReturnSuccess; }
			if (going) { return kIOReturnOffline; }
			watched |= m;
			if (gate->commandSleep(&state, THREAD_INTERRUPTIBLE) == THREAD_INTERRUPTED) { return kIOReturnIPCError; }
		}
	});
}

IOReturn
PIEBluetooth::executeEvent(UInt32 event, UInt32 data, void *)
{
	return gate->runActionBlock(^IOReturn { return execute(event, data); });
}

IOReturn
PIEBluetooth::execute(UInt32 event, UInt32 data)
{
	if (!(state & PD_S_ACQUIRED)) { return kIOReturnNotOpen; }
	uint32_t value = 0;
	switch (event) {
	case PD_E_ACTIVE: activate(data != 0); return kIOReturnSuccess;
	case PD_E_DATA_RATE:                            // in half bits
		if (data >> 1 == 0) { return kIOReturnSuccess; }
		if (!divisor(data >> 1, value)) { IOLog("PIEBluetooth: %u baud is not possible with %u Hz\n", data >> 1, core); return kIOReturnBadArgument; }
		if (baud != data >> 1) { baud = data >> 1; if (running) { program(); service(); } }
		return kIOReturnSuccess;
	case PD_E_RX_DATA_RATE: return data == 0 || data >> 1 == baud ? kIOReturnSuccess : kIOReturnBadArgument;
	case PD_E_DATA_SIZE: case PD_E_RX_DATA_SIZE: return data == 0 || data >> 1 == 8 ? kIOReturnSuccess : kIOReturnBadArgument;
	case PD_E_DATA_INTEGRITY: case PD_E_RX_DATA_INTEGRITY:
		return data == PD_RS232_PARITY_DEFAULT || data == PD_RS232_PARITY_NONE ? kIOReturnSuccess : kIOReturnBadArgument;
	case PD_RS232_E_STOP_BITS: case PD_RS232_E_RX_STOP_BITS: return data == 0 || data == 2 ? kIOReturnSuccess : kIOReturnBadArgument;
	case PD_E_FLOW_CONTROL: flow = data & (PD_RS232_A_RFR | PD_RS232_A_CTS); return kIOReturnSuccess;      // it is always on
	case PD_RS232_E_LINE_BREAK: return kIOReturnSuccess;
	case PD_E_TXQ_FLUSH: case PD_E_RXQ_FLUSH: {
		IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
		if (event == PD_E_TXQ_FLUSH) { tx.clear(); } else { rx.clear(); }
		pump();
		IOSimpleLockUnlockEnableInterrupt(lock, s);
		states();
		if (event == PD_E_TXQ_FLUSH) { gate->commandWakeup(&tx, false); }
		return kIOReturnSuccess;
	}
	case PD_RS232_E_XON_BYTE: on = data; return kIOReturnSuccess;
	case PD_RS232_E_XOFF_BYTE: off = data; return kIOReturnSuccess;
	case PD_E_DATA_LATENCY: latency = data; return kIOReturnSuccess;
	case PD_E_DELAY: delay = data; return kIOReturnSuccess;
	case PD_RS232_E_MIN_LATENCY: least = data; return kIOReturnSuccess;
	case PD_E_TXQ_LOW_WATER: case PD_E_TXQ_HIGH_WATER: case PD_E_RXQ_LOW_WATER: case PD_E_RXQ_HIGH_WATER:
		if (data == 0 || data >= kQueue) { return kIOReturnBadArgument; }
		*(event == PD_E_TXQ_LOW_WATER ? &txLow : event == PD_E_TXQ_HIGH_WATER ? &txHigh : event == PD_E_RXQ_LOW_WATER ? &rxLow : &rxHigh) = data;
		states();
		return kIOReturnSuccess;
	case PD_E_EXTERNAL_CLOCK_MODE: return data == 0 ? kIOReturnSuccess : kIOReturnBadArgument;
	}
	return kIOReturnBadArgument;
}

IOReturn
PIEBluetooth::requestEvent(UInt32 event, UInt32 *data, void *)
{
	return data ? gate->runActionBlock(^IOReturn { return request(event, data); }) : kIOReturnBadArgument;
}

IOReturn
PIEBluetooth::request(UInt32 event, UInt32 *data)
{
	switch (event) {
	case PD_E_ACTIVE: *data = running; break;
	case PD_E_DATA_RATE: case PD_E_RX_DATA_RATE: *data = baud << 1; break;
	case PD_E_DATA_SIZE: case PD_E_RX_DATA_SIZE: *data = 8 << 1; break;
	case PD_E_DATA_INTEGRITY: case PD_E_RX_DATA_INTEGRITY: *data = parity; break;
	case PD_RS232_E_STOP_BITS: case PD_RS232_E_RX_STOP_BITS: *data = 2; break;
	case PD_E_FLOW_CONTROL: *data = flow; break;
	case PD_E_TXQ_SIZE: case PD_E_RXQ_SIZE: *data = kQueue; break;
	case PD_E_TXQ_LOW_WATER: *data = txLow; break;
	case PD_E_TXQ_HIGH_WATER: *data = txHigh; break;
	case PD_E_RXQ_LOW_WATER: *data = rxLow; break;
	case PD_E_RXQ_HIGH_WATER: *data = rxHigh; break;
	case PD_E_TXQ_AVAILABLE: *data = tx.room(); break;
	case PD_E_RXQ_AVAILABLE: *data = rx.count; break;
	case PD_RS232_E_XON_BYTE: *data = on; break;
	case PD_RS232_E_XOFF_BYTE: *data = off; break;
	case PD_E_DATA_LATENCY: *data = latency; break;
	case PD_E_DELAY: *data = delay; break;
	case PD_RS232_E_MIN_LATENCY: *data = least; break;
	case PD_RS232_E_LINE_BREAK: case PD_E_EXTERNAL_CLOCK_MODE: *data = 0; break;
	default: return kIOReturnBadArgument;
	}
	return kIOReturnSuccess;
}

IOReturn
PIEBluetooth::dequeueEvent(UInt32 *event, UInt32 *data, bool, void *)
{
	if (!event || !data) { return kIOReturnBadArgument; }
	*event = PD_E_EOQ; *data = 0;
	return kIOReturnSuccess;
}

IOReturn
PIEBluetooth::enqueueData(UInt8 *buffer, UInt32 size, UInt32 *count, bool sleep, void *)
{
	if (!buffer || !count) { return kIOReturnBadArgument; }
	*count = 0;
	return gate->runActionBlock(^IOReturn {
		for (;;) {
			if (!running || going) { return kIOReturnNotOpen; }
			IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
			while (*count < size && tx.room()) {
				const uint8_t b = buffer[(*count)++];
				lastOut = lastOut << 8 | b;
				if (lastOut == 0x0179fc00) { asked = controller != nullptr; }
				tx.put(b);
			}
			pump();
			IOSimpleLockUnlockEnableInterrupt(lock, s);
			states();
			if (*count == size || !sleep) { return kIOReturnSuccess; }
			if (gate->commandSleep(&tx, THREAD_INTERRUPTIBLE) == THREAD_INTERRUPTED) { return kIOReturnIPCError; }
		}
	});
}

IOReturn
PIEBluetooth::dequeueData(UInt8 *buffer, UInt32 size, UInt32 *count, UInt32 min, void *)
{
	if (!buffer || !count || min > size) { return kIOReturnBadArgument; }
	*count = 0;
	return gate->runActionBlock(^IOReturn {
		for (;;) {
			if (!running || going) { return kIOReturnNotOpen; }
			IOInterruptState s = IOSimpleLockLockDisableInterrupt(lock);
			while (*count < size && rx.count) {
				uint8_t b = rx.get();
				if (asked && (lastIn & 0xffff0000ffffff) == 0x040e000079fc00) { asked = false; b = b == kChip ? kKnownChip : b; }
				lastIn = lastIn << 8 | b;
				buffer[(*count)++] = b;
			}
			pump();                                 // there is room again
			IOSimpleLockUnlockEnableInterrupt(lock, s);
			states();
			if (*count >= min) { return kIOReturnSuccess; }
			if (gate->commandSleep(&rx, THREAD_INTERRUPTIBLE) == THREAD_INTERRUPTED) { return kIOReturnIPCError; }
		}
	});
}
