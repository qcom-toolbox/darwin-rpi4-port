// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// XNU 12's bluetoothd does not touch its chip before the kernel has a service named "IOBluetoothHCIController". With a serial
// chip it speaks to the chip itself; from the kernel it wants the chip's power pins, a sign of life, and somebody who takes
// what Bluetooth keyboards and mice say. Here: a service of that name to which it can connect.
//   notification port   the kernel's messages to bluetoothd: a Mach message with a number. 7 is the sign of life: 120 s without one,
//                       and bluetoothd starts anew
//   memory 0xfe, 0xff   rings of 4097 bytes, data from the kernel and data to the kernel; before them where to read and to write next
//   traps 0...12        0 reset, 1 power on, 2 power off, 6 no saving of power, 7 there is data for the kernel, 8 and 9 sleep and
//                       wake, 10 a connection may send, 11 and 12 the sign of life on and off
//   method 0            orders, each a structure of 116 bytes: 7 addresses, their 7 lengths, the order's number. 5 is a new keyboard or
//                       mouse (number of the connection, address, packet size, names, report descriptor), 6 takes it away again
// The data are Bluetooth packets: connection, length, length, channel, kind (0xa1: a report of the device), the report.
// The chip is switched on and prepared already (pie-bluetooth) and has to stay so, because a reset by its pin would take away
// its patch file. So the other traps only say yes.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOKitKeysPrivate.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOWorkLoop.h>
#include <mach/message.h>
#include <sys/systm.h>
#include "PIEBluetoothHCI.h"
#include "PIEBluetoothHID.h"

extern "C" mach_msg_return_t mach_msg_send_from_kernel_proper(mach_msg_header_t *, mach_msg_size_t);

namespace {
constexpr uint32_t kSignOfLife = 7, kSignSeconds = 20;
constexpr uint32_t kFromKernel = 0xfe, kToKernel = 0xff, kTraps = 13, kOrder = 116, kRoom = 65536;
constexpr uint32_t kRing = 4097, kDevices = 8, kDescriptor = 4096;
}

class PIEBluetoothHCI final : public IOService {
	OSDeclareFinalStructors(PIEBluetoothHCI)
public:
	IOReturn newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **) override;
};

class PIEBluetoothHCIClient final : public IOUserClient {
	OSDeclareFinalStructors(PIEBluetoothHCIClient)
public:
	bool start(IOService *) override;
	void stop(IOService *) override;
	void free() override;
	IOReturn clientClose() override { removeAll(); terminate(); return kIOReturnSuccess; }
	IOReturn clientMemoryForType(UInt32, IOOptionBits *, IOMemoryDescriptor **) override;
	IOReturn registerNotificationPort(mach_port_t, UInt32, UInt32) override;
	IOReturn externalMethod(uint32_t, IOExternalMethodArguments *, IOExternalMethodDispatch *, OSObject *, void *) override;
	IOExternalTrap *getTargetAndTrapForIndex(IOService **, UInt32) override;
private:
	template <unsigned N> IOReturn trap(void *a, void *, void *, void *, void *, void *) { return trapped(N, a); }
	IOReturn trapped(unsigned, void *);
	IOReturn addDevice(const uint64_t *);
	IOReturn removeDevice(const uint64_t *);
	void removeAll();
	void readRing();
	void signOfLife(bool on);
	IOExternalTrap traps[kTraps];
	IOBufferMemoryDescriptor *from = nullptr, *to = nullptr;
	mach_port_t port = MACH_PORT_NULL;
	uint32_t count[kTraps] = {}, orders = 0;
	IOWorkLoop *loop = nullptr;
	IOTimerEventSource *timer = nullptr;
	IOLock *lock = nullptr;                                         // devices, packets, port
	struct { uint16_t connection; PIEBluetoothHID *hid; } devices[kDevices] = {};
	uint8_t packets[kRing] = {};
};

OSDefineMetaClassAndFinalStructors(PIEBluetoothHCI, IOService)
OSDefineMetaClassAndFinalStructors(PIEBluetoothHCIClient, IOUserClient)

// The kernel's keyboard and mouse (xnu/graphics/PIEMacInput.cpp): it takes what USB devices say, and ours.
static IOService *gInput;
static const OSSymbol *gUsage, *gSync;

void
PIEInputUsage(uint32_t usage, int32_t value)
{
	if (gInput) { gInput->callPlatformFunction(gUsage, false, (void *)(uintptr_t)usage, (void *)(intptr_t)value, nullptr, nullptr); }
}

void
PIEInputSync(void)
{
	if (gInput) { gInput->callPlatformFunction(gSync, false, nullptr, nullptr, nullptr, nullptr); }
}

// Once and for good: the service stays as long as the kernel runs.
static void
findInput()
{
	OSDictionary *d = gInput ? nullptr : IOService::serviceMatching("IOHIDEventService");
	if (!d) { return; }
	if (!gUsage) { gUsage = OSSymbol::withCString("PIEInputUsage"); gSync = OSSymbol::withCString("PIEInputSync"); }
	IOService *s = IOService::copyMatchingService(d);
	d->release();
	if (!s) { IOLog("PIEBluetooth: the kernel has no keyboard, keys and movement go nowhere\n"); return; }
	if (!gUsage || !gSync || !OSCompareAndSwapPtr(nullptr, s, reinterpret_cast<void * volatile *>(&gInput))) { s->release(); }
}

IOService *
PIEBluetoothHCIPublish(IOService *provider)
{
	auto *s = OSTypeAlloc(PIEBluetoothHCI);
	if (!s || !s->init() || !s->attach(provider)) { OSSafeReleaseNULL(s); return nullptr; }
	s->setName("IOBluetoothHCIController");
	s->registerService();
	return s;
}

IOReturn
PIEBluetoothHCI::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	if (IOUserClient::clientHasPrivilege(task, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) { return kIOReturnNotPrivileged; }
	auto *c = OSTypeAlloc(PIEBluetoothHCIClient);
	if (!c || !c->initWithTask(task, security, type, properties) || !c->attach(this)) { OSSafeReleaseNULL(c); return kIOReturnNoMemory; }
	if (!c->start(this)) { c->detach(this); c->release(); return kIOReturnNoMemory; }
	*handler = c;
	return kIOReturnSuccess;
}

bool
PIEBluetoothHCIClient::start(IOService *provider)
{
	setProperty(kIOUserClientDefaultLockingKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSetPropertiesKey, kOSBooleanTrue);
	setProperty(kIOUserClientDefaultLockingSingleThreadExternalMethodKey, kOSBooleanTrue);
	setProperty(kIOUserClientEntitlementsKey, kOSBooleanFalse);
	const IOTrap functions[kTraps] = {
#define TRAP(n) static_cast<IOTrap>(&PIEBluetoothHCIClient::trap<n>)
		TRAP(0), TRAP(1), TRAP(2), TRAP(3), TRAP(4), TRAP(5), TRAP(6), TRAP(7), TRAP(8), TRAP(9), TRAP(10), TRAP(11), TRAP(12)
#undef TRAP
	};
	for (unsigned i = 0; i < kTraps; i++) { traps[i].object = this; traps[i].func = functions[i]; }
	from = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionInOut | kIOMemoryKernelUserShared, kRoom, PAGE_SIZE);
	to = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionInOut | kIOMemoryKernelUserShared, kRoom, PAGE_SIZE);
	if (!from || !to) { return false; }
	bzero(from->getBytesNoCopy(), kRoom); bzero(to->getBytesNoCopy(), kRoom);
	lock = IOLockAlloc();
	loop = IOWorkLoop::workLoop();
	timer = IOTimerEventSource::timerEventSource(this, [](OSObject *o, IOTimerEventSource *) { static_cast<PIEBluetoothHCIClient *>(o)->signOfLife(true); });
	if (!lock || !loop || !timer || loop->addEventSource(timer) != kIOReturnSuccess) { return false; }
	return IOUserClient::start(provider);
}

void
PIEBluetoothHCIClient::stop(IOService *provider)
{
	timer->cancelTimeout();
	loop->removeEventSource(timer);
	IOUserClient::stop(provider);
}

// Sends one and orders the next.
void
PIEBluetoothHCIClient::signOfLife(bool on)
{
	if (!on) { timer->cancelTimeout(); return; }
	struct { mach_msg_header_t head; uint32_t number; } m = {};
	IOLockLock(lock);
	m.head.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
	m.head.msgh_size = sizeof(m);
	m.head.msgh_remote_port = port;
	m.number = kSignOfLife;
	mach_msg_return_t r = port == MACH_PORT_NULL ? MACH_SEND_INVALID_DEST : mach_msg_send_from_kernel_proper(&m.head, sizeof(m));
	IOLockUnlock(lock);
	if (r == MACH_MSG_SUCCESS) { timer->setTimeoutMS(kSignSeconds * 1000); } else { IOLog("PIEBluetooth: bluetoothd takes no message (%#x)\n", r); }
}

void
PIEBluetoothHCIClient::free()
{
	if (port != MACH_PORT_NULL) { releaseNotificationPort(port); }
	if (lock) { removeAll(); IOLockFree(lock); lock = nullptr; }
	OSSafeReleaseNULL(timer); OSSafeReleaseNULL(loop);
	OSSafeReleaseNULL(from); OSSafeReleaseNULL(to);
	IOUserClient::free();
}

IOReturn
PIEBluetoothHCIClient::registerNotificationPort(mach_port_t p, UInt32 type, UInt32)
{
	IOLog("PIEBluetooth: notification port, type 0x%x\n", unsigned(type));
	IOLockLock(lock);
	mach_port_t old = port;
	port = p;
	IOLockUnlock(lock);
	if (old != MACH_PORT_NULL) { releaseNotificationPort(old); }
	return kIOReturnSuccess;
}

IOReturn
PIEBluetoothHCIClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
	IOBufferMemoryDescriptor *m = type == kFromKernel ? from : type == kToKernel ? to : nullptr;
	if (!m) { return kIOReturnBadArgument; }
	m->retain();
	*memory = m; *options = 0;
	return kIOReturnSuccess;
}

IOExternalTrap *
PIEBluetoothHCIClient::getTargetAndTrapForIndex(IOService **target, UInt32 index)
{
	if (index >= kTraps) { return nullptr; }
	*target = this;
	return &traps[index];
}

IOReturn
PIEBluetoothHCIClient::trapped(unsigned index, void *a)
{
	if (count[index]++ < 1) { IOLog("PIEBluetooth: trap %u, %#lx\n", index, (unsigned long)(uintptr_t)a); }
	if (index == 7) { readRing(); }
	if (index == 11 || index == 12) { signOfLife(index == 11); }
	return kIOReturnSuccess;
}

// Takes everything out of the ring and gives the reports to their devices. bluetoothd writes into the memory, so nothing in it is trusted.
void
PIEBluetoothHCIClient::readRing()
{
	auto *memory = static_cast<uint8_t *>(to->getBytesNoCopy());
	auto *place = reinterpret_cast<volatile uint32_t *>(memory);    // [0] read next, [1] write next
	IOLockLock(lock);
	uint32_t at = place[0], end = place[1], n = 0;
	OSMemoryBarrier();
	if (at < kRing && end < kRing) {
		while (at != end) { packets[n++] = memory[8 + at]; at = at + 1 == kRing ? 0 : at + 1; }
		OSMemoryBarrier();
		place[0] = at;
	}
	for (uint32_t i = 0; n - i >= 8;) {
		uint32_t connection = (packets[i] | packets[i + 1] << 8) & 0xfff, length = packets[i + 4] | packets[i + 5] << 8;
		i += 8;
		if (length > n - i) { break; }
		if (length > 1 && packets[i] == 0xa1) {
			for (auto &d : devices) { if (d.hid && d.connection == connection) { PIEBluetoothHIDReport(d.hid, packets + i + 1, length - 1); } }
		}
		i += length;
	}
	IOLockUnlock(lock);
}

// Order 5. The addresses are bluetoothd's, which is waiting in this call.
IOReturn
PIEBluetoothHCIClient::addDevice(const uint64_t *order)
{
	const uint64_t *size = order + 7;
	uint16_t connection = 0;
	if (size[0] != sizeof(connection) || size[4] == 0 || size[4] > kDescriptor || copyin(order[0], &connection, sizeof(connection))) { return kIOReturnBadArgument; }
	uint32_t length = uint32_t(size[4]);
	auto *descriptor = static_cast<uint8_t *>(IOMallocData(length));
	if (!descriptor) { return kIOReturnNoMemory; }
	PIEBluetoothHID *hid = copyin(order[4], descriptor, length) ? nullptr : PIEBluetoothHIDCreate(descriptor, length);
	IOFreeData(descriptor, length);
	IOLog("PIEBluetooth: input device on connection 0x%x, %u bytes of descriptor%s\n", connection, length, hid ? "" : ": neither keys nor movement");
	if (!hid) { return kIOReturnUnsupported; }
	findInput();
	IOLockLock(lock);
	for (auto &d : devices) { if (d.hid && d.connection == (connection & 0xfff)) { PIEBluetoothHIDDestroy(d.hid); d.hid = nullptr; } }
	for (auto &d : devices) { if (!d.hid) { d.connection = connection & 0xfff; d.hid = hid; hid = nullptr; break; } }
	if (hid) { PIEBluetoothHIDDestroy(hid); }
	IOLockUnlock(lock);
	return hid ? kIOReturnNoResources : kIOReturnSuccess;
}

// Order 6.
IOReturn
PIEBluetoothHCIClient::removeDevice(const uint64_t *order)
{
	uint16_t connection = 0;
	if (order[7] != sizeof(connection) || copyin(order[0], &connection, sizeof(connection))) { return kIOReturnBadArgument; }
	IOLog("PIEBluetooth: the input device on connection 0x%x is gone\n", connection);
	IOLockLock(lock);
	for (auto &d : devices) { if (d.hid && d.connection == (connection & 0xfff)) { PIEBluetoothHIDDestroy(d.hid); d.hid = nullptr; } }
	IOLockUnlock(lock);
	return kIOReturnSuccess;
}

void
PIEBluetoothHCIClient::removeAll()
{
	IOLockLock(lock);
	for (auto &d : devices) { if (d.hid) { PIEBluetoothHIDDestroy(d.hid); d.hid = nullptr; } }
	IOLockUnlock(lock);
}

IOReturn
PIEBluetoothHCIClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *)
{
	if (selector != 0 || !a->structureInput || a->structureInputSize != kOrder) { return kIOReturnUnsupported; }
	uint64_t order[15] = {};
	bcopy(a->structureInput, order, kOrder);
	uint32_t number = uint32_t(order[14]);
	IOReturn result = number == 5 ? addDevice(order) : number == 6 ? removeDevice(order) : kIOReturnSuccess;
	if (number != 5 && number != 6 && orders++ < 20) { IOLog("PIEBluetooth: order %u\n", number); }
	if (a->structureOutput) {
		bzero(a->structureOutput, a->structureOutputSize);
		if (a->structureOutputSize >= sizeof(result)) { bcopy(&result, a->structureOutput, sizeof(result)); }
	}
	return kIOReturnSuccess;
}
