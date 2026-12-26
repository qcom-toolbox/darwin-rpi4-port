// SPDX-License-Identifier: BSD-2-Clause
// Just enough of the kernel to compile xnu/graphics/PIEMacScanout.cpp on a PC. See scanout_test.cpp.
#pragma once
#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

typedef int IOReturn, kern_return_t;
typedef unsigned task_t, mach_port_name_t;
typedef uint64_t IOPhysicalAddress;
enum : IOReturn { kIOReturnSuccess = 0, kIOReturnUnsupported = int(0xe00002c7), kIOReturnBusy = int(0xe00002d5) };
enum { kIODirectionInOut = 3, kIOMapWriteCombineCache = 1, kIOMapInhibitCache = 2 };

extern uint8_t gMemory[];                      // physical memory from address 0
extern uint32_t gRegisters[];
extern uint64_t gTime;                          // microseconds
extern int gLocked;

struct IOLock {};
inline IOLock *IOLockAlloc() { return new IOLock; }
inline void IOLockLock(IOLock *) { if (gLocked++) { puts("LOCKED TWICE"); abort(); } }
inline void IOLockUnlock(IOLock *) { gLocked--; }
inline void *IOMallocZeroData(size_t n) { return calloc(1, n); }
inline void IOFreeData(void *p, size_t) { free(p); }
#define IOLog(...) ((void)0)
void vsync();
inline void IOSleep(unsigned) { vsync(); }
#define bcopy(from, to, n) memmove(to, from, n)
#define bzero(p, n) memset(p, 0, n)
#define MIN(a, b) std::min(a, b)
#define __builtin_arm_dsb(x) ((void)0)
#define __printflike(a, b)
#define vscnprintf vsnprintf
inline uint64_t mach_absolute_time() { return gTime; }
inline void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t * 1000; }
inline bool PE_parse_boot_argn(const char *, void *, size_t) { return false; }

struct OSObject { void retain() {} void release() {} };
template <class T> void release(T *&p) { p = nullptr; }
#define OSSafeReleaseNULL(p) release(p)
#define OSDynamicCast(type, p) static_cast<type *>(p)
struct OSDictionary;
struct IOMemoryMap : OSObject {
	uint64_t at, length;
	uint64_t getVirtualAddress() { return at; }
	uint64_t getLength() { return length; }
};
struct IOMemoryDescriptor : OSObject {
	uint64_t at, length;
	static IOMemoryDescriptor *withPhysicalAddress(uint64_t at, uint64_t length, int) {
		auto *d = new IOMemoryDescriptor;
		d->at = at;
		d->length = length;
		return d;
	}
	IOReturn prepare() { return kIOReturnSuccess; }
	IOMemoryMap *map(int) {
		auto *m = new IOMemoryMap;
		m->at = uint64_t(gMemory + at);
		m->length = length;
		return m;
	}
};
struct IOService : OSObject {
	static OSDictionary *nameMatching(const char *) { return nullptr; }
	static IOService *copyMatchingService(OSDictionary *) { return new IOService; }
	IOMemoryMap *mapDeviceMemoryWithIndex(unsigned, int) {
		auto *m = new IOMemoryMap;
		m->at = uint64_t(gRegisters);
		m->length = 0x8000;
		return m;
	}
};
extern uint64_t gPool[2];
struct OSData : OSObject {
	unsigned getLength() { return sizeof(gPool); }
	const void *getBytesNoCopy() { return gPool; }
};
struct IORegistryEntry : OSObject {
	static IORegistryEntry *fromPath(const char *, void *) { return new IORegistryEntry; }
	OSObject *getProperty(const char *) { return new OSData; }
};
inline void *gIODTPlane;

struct sysctl_req { void *p; };
#define SYSCTL_HANDLER_ARGS (struct sysctl_req *req)
#define SYSCTL_PROC(...) static_assert(true)
inline int proc_suser(void *) { return 0; }
extern std::string gInfo;
inline int sysctlOut(const void *p, size_t n) { gInfo.assign(static_cast<const char *>(p), n); return 0; }
#define SYSCTL_OUT(req, p, n) sysctlOut(p, n)
