// SPDX-License-Identifier: MIT
// IOSurfaceRoot for XNU 26.5's own IOSurface.framework, in memory that the CPU draws into (boot-arg macgfx=1).
// Derived from ProjectMalum's Big Sur version, arm64/tools/iosurface-arm64.cpp, Copyright (c) 2026 cam396 (MIT).
// Changed for 26.5: the calls, sizes and layouts below, traps, planes, global look-up.
// The interface was read from the owner's 26.5 (25F71) framework: docs/M13-macos-gui.md.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSerialize.h>
#include <libkern/c++/OSUnserialize.h>
#include <mach/mach_interface.h>
#include <pexpert/pexpert.h>
#include <sys/proc.h>
#include "PIEMacSurface.h"

#define super IOUserClient

static constexpr uint32_t kUserPage     = 16384;        // XNU's page size
static constexpr uint32_t kRowAlign     = 64;
static constexpr uint32_t kMaxDimension = 16384;
static constexpr uint64_t kMaxBytes     = 256ull << 20;
static constexpr uint32_t kMaxPlanes    = 4;            // the reply has room for 20

struct SurfaceLimits {                                  // selector 13
	uint32_t rowAlignMask, offsetAlignMask;
	uint64_t maxBytesPerRow, maxWidth, maxHeight;
	uint16_t clientWritable, version;               // the framework wants version 1 at 0x22
	uint32_t pad;
};

struct PlaneInfo {
	uint64_t width, height, unknown10;
	uint64_t offset, bytesPerRow, size;
	uint16_t bytesPerElement;
	uint8_t  elementWidth, elementHeight, components;
	uint8_t  rest[0x98 - 0x35];
};
static_assert(sizeof(PlaneInfo) == 0x98);
static_assert(__builtin_offsetof(PlaneInfo, elementHeight) == 0x33);

struct SurfaceInfo {                                    // the reply that describes a surface; client object + 0x70
	uint64_t  pixels;                               // 0x00  address in the client; ~0: "you have it already"
	uint64_t  shared;                               // 0x08  address of SharedState
	uint64_t  timestamps;                           // 0x10
	uint32_t  id, pad1c;                            // 0x18
	uint64_t  allocSize, width, height, bytesPerRow, offset;        // 0x20 ..
	uint32_t  format, pad4c;                        // 0x48
	uint64_t  mapped;                               // 0x50
	uint32_t  planeCount, pad5c;                    // 0x58
	uint16_t  bytesPerElement;                      // 0x60
	uint8_t   elementWidth, elementHeight;          // 0x62
	uint32_t  pad64;
	uint32_t  seed, pad6c;                          // 0x68
	uint32_t  cacheMode, pad74;                     // 0x70
	uint64_t  pad78;
	uint64_t  protection;                           // 0x80
	PlaneInfo planes[20];                           // 0x88
};
static_assert(__builtin_offsetof(SurfaceInfo, format) == 0x48);
static_assert(__builtin_offsetof(SurfaceInfo, planeCount) == 0x58);
static_assert(__builtin_offsetof(SurfaceInfo, bytesPerElement) == 0x60);
static_assert(__builtin_offsetof(SurfaceInfo, seed) == 0x68);
static_assert(__builtin_offsetof(SurfaceInfo, planes) == 0x88);
static_assert(sizeof(SurfaceInfo) == 0xc68);

struct SharedState {                                    // a page that every client can read
	uint64_t registryID;                            // 0x00
	uint32_t pad08, seed;                           // 0x0c
	uint64_t pad10, useCount;                       // 0x18
	uint32_t valuesSeed, pad24, valuesSize;         // 0x20, 0x28
	uint8_t  pad2c[8];
	uint8_t  bulk[0x84];                            // 0x34: colour metadata
};
static_assert(__builtin_offsetof(SharedState, useCount) == 0x18);
static_assert(__builtin_offsetof(SharedState, valuesSize) == 0x28);
static_assert(__builtin_offsetof(SharedState, bulk) == 0x34);

struct BulkValues {                                     // selector 27
	uint8_t  bytes[0x88];
	uint64_t size, mask;
	uint32_t id, pad;
};
static_assert(sizeof(BulkValues) == 0xa0);
static const struct { uint8_t offset, size; } kBulk[22] = {
	{0, 0x20}, {0x20, 0x10}, {0x30, 8}, {0x38, 1}, {0x39, 1}, {0x3a, 1}, {0x3b, 1}, {0x3c, 1}, {0x3d, 1}, {0x3e, 1}, {0x3f, 1},
	{0x40, 0x18}, {0x58, 4}, {0x5c, 8}, {0x64, 1}, {0x68, 8}, {0x70, 4}, {0x65, 1}, {0x66, 1}, {0x74, 0xc}, {0x80, 2}, {0x82, 2},
};

class PIESurface final : public OSObject {
	OSDeclareDefaultStructors(PIESurface)
public:
	bool allocate(OSDictionary *properties);
	void free() override;
	void use(int64_t by) { __atomic_add_fetch(&state->useCount, by, __ATOMIC_ACQ_REL); }
	const uint8_t *bytes();                         // for the display: in the kernel's address space
	IOMemoryDescriptor *pixels;                     // its own memory, or the client's (IOSurfaceAddress)
	IOMemoryMap  *view;                             // only once it has been on screen
	IOBufferMemoryDescriptor *stateMemory, *timeMemory;
	OSDictionary *values;
	IOLock       *lock;
	SharedState  *state;
	SurfaceInfo   info;
	bool          global;
	int32_t       writers;                          // for the frame log only
};

class PIESurfaceMapping final : public OSObject {
	OSDeclareDefaultStructors(PIESurfaceMapping)
public:
	bool map(PIESurface *surface, task_t task);
	void describe(SurfaceInfo *out);
	void free() override;
	PIESurface        *surface;
	IOMemoryMap       *pixels, *shared, *times;
	int64_t            uses;
	task_t             owner;
	PIESurfaceMapping *next;
	bool               listed;
};

class PIESurfaceRight final : public OSObject {
	OSDeclareDefaultStructors(PIESurfaceRight)
public:
	void free() override;
	bool start() { return OSObject::init(); }
	PIESurface *surface;
};

class IOSurfaceRootUserClient final : public IOUserClient {
	OSDeclareDefaultStructors(IOSurfaceRootUserClient)
public:
	bool initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties) override;
	IOReturn clientClose() override;
	void free() override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *,
	    OSObject *, void *) override;
	IOExternalTrap *getTargetAndTrapForIndex(IOService **target, UInt32 index) override;
	bool mapGraphicsPage(IOBufferMemoryDescriptor *page);
private:
	IOReturn method(uint32_t selector, IOExternalMethodArguments *args);
	IOReturn create(IOExternalMethodArguments *args);
	IOReturn setValue(IOExternalMethodArguments *args);
	IOReturn copyValues(IOExternalMethodArguments *args);
	IOReturn removeValue(IOExternalMethodArguments *args);
	IOReturn insert(PIESurface *surface, SurfaceInfo *out);
	PIESurfaceMapping *find(uint64_t id, unsigned *index = nullptr);
	template <uint32_t N> IOReturn trap(void *, void *, void *, void *, void *, void *);
	IOReturn trapped(uint32_t index, uint64_t id, uint64_t a, uint64_t b, uint64_t c);
	task_t       owner;
	IOLock      *gate;
	OSArray     *mine;
	IOMemoryMap *graphicsPage;
	bool         shut;
};

class IOSurfaceRoot final : public IOService {
	OSDeclareDefaultStructors(IOSurfaceRoot)
public:
	IOService *probe(IOService *provider, SInt32 *score) override;
	bool start(IOService *provider) override;
	IOReturn newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties,
	    IOUserClient **handler) override;
private:
	IOBufferMemoryDescriptor *graphicsPage;
};

OSDefineMetaClassAndStructors(PIESurface, OSObject)
OSDefineMetaClassAndStructors(PIESurfaceMapping, OSObject)
OSDefineMetaClassAndStructors(PIESurfaceRight, OSObject)
OSDefineMetaClassAndStructors(IOSurfaceRootUserClient, IOUserClient)
OSDefineMetaClassAndStructors(IOSurfaceRoot, IOService)

static IOLock            *gListLock;            // order: a client's lock, then this one, then a surface's
static PIESurfaceMapping *gMappings;
static uint32_t           gNextID;

static bool
number(OSDictionary *d, const char *key, uint64_t &value)
{
	OSObject *o = d->getObject(key);
	OSNumber *n = OSDynamicCast(OSNumber, o);
	if (n) {
		value = n->unsigned64BitValue();
	}
	return !o || n;
}

// Everything for one task's pages: whole 16K pages, so that no other kernel memory is in them.
static IOBufferMemoryDescriptor *
sharedMemory(uint64_t size, IOOptionBits more = 0)
{
	return IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared | more,
	           (size + kUserPage - 1) & ~uint64_t(kUserPage - 1), kUserPage);
}

bool
PIESurface::allocate(OSDictionary *p)
{
	uint64_t width = 0, height = 0, bpe = 0, row = 0, alloc = 0, format = 0, offset = 0, ew = 1, eh = 1, cache = 0, end = 0;
	uint64_t address = 0;
	if (!OSObject::init() ||
	    !number(p, "IOSurfaceAddress", address) || p->getObject("IOSurfaceAddressRanges") ||
	    !number(p, "IOSurfaceWidth", width) || !number(p, "IOSurfaceHeight", height) ||
	    !number(p, "IOSurfaceBytesPerElement", bpe) || !number(p, "IOSurfaceBytesPerRow", row) ||
	    !number(p, "IOSurfaceElementWidth", ew) || !number(p, "IOSurfaceElementHeight", eh) ||
	    !number(p, "IOSurfaceAllocSize", alloc) || !number(p, "IOSurfacePixelFormat", format) ||
	    !number(p, "IOSurfaceOffset", offset) || !number(p, "IOSurfaceCacheMode", cache)) {
		return false;
	}
	// IOSurfaceMemoryRegion (QuartzCore's screen buffers: "PurpleGfxMem") only says where the memory should come from.
	// There is one kind of memory here, and the display driver takes all of it.
	OSArray *planes = OSDynamicCast(OSArray, p->getObject("IOSurfacePlaneInfo"));
	if (!width && !height && alloc) {               // only bytes
		width = alloc;
		height = bpe = 1;
	} else if (width > kMaxDimension || height > kMaxDimension) {
		return false;
	}
	if (!width || !height || !ew || !eh || ew > 16 || eh > 16 || bpe > 64 || alloc > kMaxBytes || offset > kMaxBytes ||
	    row > kMaxBytes || (planes && planes->getCount() > kMaxPlanes)) {
		return false;
	}
	if (planes && planes->getCount()) {
		for (unsigned i = 0; i < planes->getCount(); i++) {
			OSDictionary *d = OSDynamicCast(OSDictionary, planes->getObject(i));
			uint64_t pw = 0, ph = 0, pr = 0, po = ~0ull, ps = 0, pb = 1, pew = 1, peh = 1;
			if (!d || !number(d, "IOSurfacePlaneWidth", pw) || !number(d, "IOSurfacePlaneHeight", ph) ||
			    !number(d, "IOSurfacePlaneBytesPerRow", pr) || !number(d, "IOSurfacePlaneOffset", po) ||
			    !number(d, "IOSurfacePlaneSize", ps) || !number(d, "IOSurfacePlaneBytesPerElement", pb) ||
			    !number(d, "IOSurfacePlaneElementWidth", pew) || !number(d, "IOSurfacePlaneElementHeight", peh) ||
			    !pw || !ph || !pb || !pew || !peh || pw > kMaxDimension || ph > kMaxDimension || pb > 64 || pew > 16 ||
			    peh > 16 || pr > kMaxBytes || ps > kMaxBytes || (po != ~0ull && po > kMaxBytes)) {
				return false;
			}
			uint64_t least = (pw + pew - 1) / pew * pb, rows = (ph + peh - 1) / peh;
			pr = pr ? pr : (least + kRowAlign - 1) & ~uint64_t(kRowAlign - 1);
			po = po != ~0ull ? po : (end + kRowAlign - 1) & ~uint64_t(kRowAlign - 1);
			ps = ps ? ps : pr * rows;
			if (pr < least || ps < pr * rows || ps > kMaxBytes) {
				return false;
			}
			PlaneInfo &q = info.planes[i];
			q.width = pw; q.height = ph; q.offset = po; q.bytesPerRow = pr; q.size = ps;
			q.bytesPerElement = uint16_t(pb); q.elementWidth = uint8_t(pew); q.elementHeight = uint8_t(peh);
			end = po + ps > end ? po + ps : end;
		}
		info.planeCount = planes->getCount();
		row = row ? row : info.planes[0].bytesPerRow;
		bpe = bpe ? bpe : info.planes[0].bytesPerElement;
	} else {
		bpe = bpe ? bpe : 1;
		uint64_t least = (width + ew - 1) / ew * bpe;
		row = row ? row : (least + kRowAlign - 1) & ~uint64_t(kRowAlign - 1);
		if (row < least) {
			return false;
		}
		end = offset + row * ((height + eh - 1) / eh);
	}
	alloc = alloc ? alloc : end;
	if (alloc < end || alloc > kMaxBytes) {
		return false;
	}
	uint64_t whole = (alloc + kUserPage - 1) & ~uint64_t(kUserPage - 1);
	if (address) {
		// Memory that the caller has already (CoreImage): whole pages, which other clients then see too, as on a Mac.
		if (address & (kUserPage - 1) || address + whole < address) {
			return false;
		}
		pixels = IOMemoryDescriptor::withAddressRange(address, whole, kIODirectionInOut | kIOMemoryPersistent, current_task());
	} else {
		// No kernel address (there is room for 96 MB at most, and one picture can need 144), and pages when they are used.
		pixels = IOBufferMemoryDescriptor::inTaskWithOptions(nullptr, kIODirectionInOut | kIOMemoryKernelUserShared |
		    kIOMemoryPageable, whole, kUserPage);
	}
	stateMemory = sharedMemory(kUserPage);
	timeMemory = sharedMemory(kUserPage);
	values = OSDictionary::withCapacity(4);
	lock = IOLockAlloc();
	if (!pixels || !stateMemory || !timeMemory || !values || !lock) {
		return false;
	}
	state = static_cast<SharedState *>(stateMemory->getBytesNoCopy());
	bzero(state, kUserPage);
	bzero(timeMemory->getBytesNoCopy(), kUserPage);
	global = p->getObject("IOSurfaceIsGlobal") == kOSBooleanTrue;
	info.id = __atomic_add_fetch(&gNextID, 1, __ATOMIC_RELAXED);
	state->registryID = 0x100000000ull | info.id;
	info.allocSize = alloc; info.width = width; info.height = height; info.bytesPerRow = row; info.offset = offset;
	info.format = uint32_t(format); info.mapped = pixels->getLength();
	info.bytesPerElement = uint16_t(bpe); info.elementWidth = uint8_t(ew); info.elementHeight = uint8_t(eh);
	info.cacheMode = uint32_t(cache);
	return true;
}

const uint8_t *
PIESurface::bytes()
{
	IOLockLock(lock);
	if (!view && pixels->prepare() == kIOReturnSuccess) {
		view = pixels->map();
		if (!view) {
			pixels->complete();
		}
	}
	IOLockUnlock(lock);
	return view ? reinterpret_cast<const uint8_t *>(view->getVirtualAddress()) : nullptr;
}

void
PIESurface::free()
{
	if (view) {
		OSSafeReleaseNULL(view);
		pixels->complete();
	}
	OSSafeReleaseNULL(pixels);
	OSSafeReleaseNULL(stateMemory);
	OSSafeReleaseNULL(timeMemory);
	OSSafeReleaseNULL(values);
	if (lock) {
		IOLockFree(lock);
	}
	OSObject::free();
}

bool
PIESurfaceMapping::map(PIESurface *s, task_t task)
{
	if (!OSObject::init()) {
		return false;
	}
	owner = task;
	surface = s;
	surface->retain();
	pixels = s->pixels->createMappingInTask(task, 0, kIOMapAnywhere);
	shared = s->stateMemory->createMappingInTask(task, 0, kIOMapAnywhere | kIOMapReadOnly);
	times = s->timeMemory->createMappingInTask(task, 0, kIOMapAnywhere | kIOMapReadOnly);
	if (!pixels || !shared || !times) {
		return false;
	}
	IOLockLock(gListLock);
	next = gMappings;
	gMappings = this;
	listed = true;
	IOLockUnlock(gListLock);
	return true;
}

void
PIESurfaceMapping::describe(SurfaceInfo *out)
{
	*out = surface->info;
	out->pixels = pixels->getAddress();
	out->shared = shared->getAddress();
	out->timestamps = times->getAddress();
	out->seed = __atomic_load_n(&surface->state->seed, __ATOMIC_ACQUIRE);
}

void
PIESurfaceMapping::free()
{
	if (listed) {
		IOLockLock(gListLock);
		PIESurfaceMapping **link = &gMappings;
		while (*link != this) {
			link = &(*link)->next;
		}
		*link = next;
		IOLockUnlock(gListLock);
	}
	OSSafeReleaseNULL(pixels);
	OSSafeReleaseNULL(shared);
	OSSafeReleaseNULL(times);
	if (surface) {
		if (uses) {
			surface->use(-uses);
		}
		surface->release();
	}
	OSObject::free();
}

void
PIESurfaceRight::free()
{
	OSSafeReleaseNULL(surface);
	OSObject::free();
}

// A surface that this task has, or a global one. The caller releases it.
static PIESurface *
copySurface(task_t task, uint32_t id, bool globals)
{
	PIESurface *found = nullptr;
	IOLockLock(gListLock);
	for (PIESurfaceMapping *m = gMappings; m; m = m->next) {
		if (m->surface->info.id == id && (m->owner == task || (globals && m->surface->global))) {
			found = m->surface;
			found->retain();
			break;
		}
	}
	IOLockUnlock(gListLock);
	return found;
}

// ---- the client

bool
IOSurfaceRootUserClient::initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties)
{
	if (!super::initWithTask(task, security, type, properties)) {
		return false;
	}
	owner = task;
	task_reference(owner);
	gate = IOLockAlloc();
	mine = OSArray::withCapacity(16);
	return gate && mine;
}

bool
IOSurfaceRootUserClient::mapGraphicsPage(IOBufferMemoryDescriptor *page)
{
	graphicsPage = page->createMappingInTask(owner, 0, kIOMapAnywhere | kIOMapReadOnly);
	return graphicsPage;
}

IOReturn
IOSurfaceRootUserClient::clientClose()
{
	IOLockLock(gate);
	shut = true;
	mine->flushCollection();
	IOLockUnlock(gate);
	terminate();
	return kIOReturnSuccess;
}

void
IOSurfaceRootUserClient::free()
{
	OSSafeReleaseNULL(graphicsPage);
	OSSafeReleaseNULL(mine);
	if (gate) {
		IOLockFree(gate);
	}
	if (owner) {
		task_deallocate(owner);
	}
	super::free();
}

PIESurfaceMapping *
IOSurfaceRootUserClient::find(uint64_t id, unsigned *index)
{
	for (unsigned i = mine->getCount(); i-- > 0;) {
		auto m = static_cast<PIESurfaceMapping *>(mine->getObject(i));
		if (m->surface->info.id == id) {
			if (index) {
				*index = i;
			}
			return m;
		}
	}
	return nullptr;
}

IOReturn
IOSurfaceRootUserClient::insert(PIESurface *surface, SurfaceInfo *out)
{
	if (PIESurfaceMapping *have = find(surface->info.id)) {
		have->describe(out);
		out->pixels = ~0ull;                    // the framework then uses the object it already has
		return kIOReturnSuccess;
	}
	auto m = OSTypeAlloc(PIESurfaceMapping);
	if (!m) {
		return kIOReturnNoMemory;
	}
	bool ok = m->map(surface, owner) && mine->setObject(m);
	if (ok) {
		m->describe(out);
	}
	m->release();
	return ok ? kIOReturnSuccess : kIOReturnNoMemory;
}

// A call's input bytes, wherever they are. *copy has to be freed when it is set.
static const uint8_t *
input(IOExternalMethodArguments *a, size_t &size, void **copy)
{
	*copy = nullptr;
	if (!a->structureInputDescriptor) {
		size = a->structureInputSize;
		return static_cast<const uint8_t *>(a->structureInput);
	}
	size = a->structureInputDescriptor->getLength();
	if (!size || size > (1u << 20) || !(*copy = IOMallocData(size))) {
		return nullptr;
	}
	if (a->structureInputDescriptor->prepare(kIODirectionOut) != kIOReturnSuccess) {
		return nullptr;
	}
	bool ok = a->structureInputDescriptor->readBytes(0, *copy, size) == size;
	a->structureInputDescriptor->complete(kIODirectionOut);
	return ok ? static_cast<const uint8_t *>(*copy) : nullptr;
}

IOReturn
IOSurfaceRootUserClient::create(IOExternalMethodArguments *args)
{
	size_t size;
	void *copy;
	const uint8_t *in = input(args, size, &copy);
	OSObject *object = in && size ? OSUnserializeXML(reinterpret_cast<const char *>(in), size) : nullptr;
	OSDictionary *properties = OSDynamicCast(OSDictionary, object);
	IOReturn ret = kIOReturnBadArgument;
	if (properties) {
		auto s = OSTypeAlloc(PIESurface);
		if (s && s->allocate(properties)) {
			ret = insert(s, static_cast<SurfaceInfo *>(args->structureOutput));
		} else {
			static uint32_t told;
			if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 16) {
				OSSerialize *xml = OSSerialize::withCapacity(4096);
				if (xml && properties->serialize(xml)) {
					IOLog("PIESurface: pid %d: cannot make this surface:\n", proc_selfpid());
					for (size_t at = 0, end = strlen(xml->text()); at < end; at += 180) {    // the log cuts long lines
						IOLog("  %.180s\n", xml->text() + at);
					}
				}
				OSSafeReleaseNULL(xml);
			}
		}
		OSSafeReleaseNULL(s);
	}
	OSSafeReleaseNULL(object);
	if (copy) {
		IOFreeData(copy, size);
	}
	return ret;
}

// With the surface locked: the values changed.
static uint32_t
newValues(PIESurface *s)
{
	OSSerialize *b = OSSerialize::binaryWithCapacity(1024);
	s->state->valuesSize = b && s->values->serialize(b) ? b->getLength() : 0;
	OSSafeReleaseNULL(b);
	uint32_t seed = (s->state->valuesSeed | 1) + 2;         // as the framework expects
	__atomic_store_n(&s->state->valuesSeed, seed, __ATOMIC_RELEASE);
	return seed;
}

IOReturn
IOSurfaceRootUserClient::setValue(IOExternalMethodArguments *args)      // u32 id, 8 bytes, then (value, key) or (values)
{
	size_t size;
	void *copy;
	const uint8_t *in = input(args, size, &copy);
	IOReturn ret = kIOReturnBadArgument;
	OSObject *object = in && size > 12 ? OSUnserializeXML(reinterpret_cast<const char *>(in + 12), size - 12) : nullptr;
	OSArray *a = OSDynamicCast(OSArray, object);
	if (a && a->getCount() >= 1) {
		uint32_t id;
		bcopy(in, &id, 4);
		PIESurfaceMapping *m = find(id);
		OSString *key = a->getCount() > 1 ? OSDynamicCast(OSString, a->getObject(1)) : nullptr;
		OSDictionary *many = a->getCount() == 1 ? OSDynamicCast(OSDictionary, a->getObject(0)) : nullptr;
		if (!m) {
			ret = kIOReturnNotFound;
		} else if (key || many) {
			PIESurface *s = m->surface;
			IOLockLock(s->lock);
			if (s->values->getCount() < 256 && (key ? s->values->setObject(key, a->getObject(0)) : s->values->merge(many))) {
				*static_cast<uint32_t *>(args->structureOutput) = newValues(s);
				ret = kIOReturnSuccess;
			}
			IOLockUnlock(s->lock);
		}
	}
	OSSafeReleaseNULL(object);
	if (copy) {
		IOFreeData(copy, size);
	}
	return ret;
}

IOReturn
IOSurfaceRootUserClient::copyValues(IOExternalMethodArguments *args)    // u32 id, 8 bytes, key; reply: 12 bytes, the value(s)
{
	auto in = static_cast<const uint8_t *>(args->structureInput);
	if (args->structureInputSize < 13 || in[args->structureInputSize - 1]) {
		return kIOReturnBadArgument;
	}
	uint32_t id;
	bcopy(in, &id, 4);
	PIESurfaceMapping *m = find(id);
	if (!m) {
		return kIOReturnNotFound;
	}
	PIESurface *s = m->surface;
	const char *key = reinterpret_cast<const char *>(in + 12);
	IOReturn ret = kIOReturnNotFound;
	IOLockLock(s->lock);
	OSObject *value = key[0] ? s->values->getObject(key) : s->values;
	OSSerialize *b = OSSerialize::binaryWithCapacity(1024);
	if (value && b && value->serialize(b)) {
		uint32_t head[3] = {id, s->state->valuesSeed, 0}, size = 12 + b->getLength();
		IOMemoryDescriptor *d = args->structureOutputDescriptor;
		if (size > (d ? d->getLength() : args->structureOutputSize)) {
			ret = kIOReturnNoSpace;                 // the framework comes back with more room
		} else if (d) {
			if ((ret = d->prepare(kIODirectionIn)) == kIOReturnSuccess) {
				d->writeBytes(0, head, 12);
				d->writeBytes(12, b->text(), b->getLength());
				d->complete(kIODirectionIn);
				args->structureOutputDescriptorSize = size;
			}
		} else {
			bcopy(head, args->structureOutput, 12);
			bcopy(b->text(), static_cast<uint8_t *>(args->structureOutput) + 12, b->getLength());
			args->structureOutputSize = size;
			ret = kIOReturnSuccess;
		}
	}
	OSSafeReleaseNULL(b);
	IOLockUnlock(s->lock);
	return ret;
}

IOReturn
IOSurfaceRootUserClient::removeValue(IOExternalMethodArguments *args)   // u32 id, 8 bytes, key ("" = all)
{
	auto in = static_cast<const uint8_t *>(args->structureInput);
	if (args->structureInputSize < 13 || in[args->structureInputSize - 1]) {
		return kIOReturnBadArgument;
	}
	uint32_t id;
	bcopy(in, &id, 4);
	PIESurfaceMapping *m = find(id);
	if (!m) {
		return kIOReturnNotFound;
	}
	PIESurface *s = m->surface;
	const char *key = reinterpret_cast<const char *>(in + 12);
	IOLockLock(s->lock);
	if (key[0]) {
		s->values->removeObject(key);
	} else {
		s->values->flushCollection();
	}
	*static_cast<uint32_t *>(args->structureOutput) = newValues(s);
	IOLockUnlock(s->lock);
	return kIOReturnSuccess;
}

IOReturn
IOSurfaceRootUserClient::method(uint32_t selector, IOExternalMethodArguments *args)
{
	auto out = static_cast<SurfaceInfo *>(args->structureOutput);
	const uint64_t *in = args->scalarInput;
	switch (selector) {
	case 0:
		return create(args);
	case 9:
		return setValue(args);
	case 10:
		return copyValues(args);
	case 11:
		return removeValue(args);
	case 13: {
		SurfaceLimits l = {kRowAlign - 1, kUserPage - 1, kMaxBytes / 16, kMaxDimension, kMaxDimension, 0, 1, 0};
		bcopy(&l, args->structureOutput, sizeof(l));
		return kIOReturnSuccess;
	}
	case 32:
		args->scalarOutput[0] = graphicsPage->getAddress();
		return kIOReturnSuccess;
	case 34: {
		OSObject *o = nullptr;
		IOReturn ret = copyObjectForPortNameInTask(owner, mach_port_name_t(in[0]), &o);
		PIESurfaceRight *r = ret == kIOReturnSuccess ? OSDynamicCast(PIESurfaceRight, o) : nullptr;
		ret = r ? insert(r->surface, out) : kIOReturnBadArgument;
		OSSafeReleaseNULL(o);
		return ret;
	}
	case 4: {
		PIESurface *s = copySurface(owner, uint32_t(in[0]), true);
		IOReturn ret = s ? insert(s, out) : kIOReturnNotFound;
		OSSafeReleaseNULL(s);
		return ret;
	}
	case 27: {
		auto b = static_cast<const BulkValues *>(args->structureInput);
		PIESurfaceMapping *m = find(b->id);
		if (!m) {
			return kIOReturnNotFound;
		}
		IOLockLock(m->surface->lock);
		for (unsigned i = 0; i < 22; i++) {
			if (b->mask >> i & 1) {
				bcopy(b->bytes + kBulk[i].offset, m->surface->state->bulk + kBulk[i].offset, kBulk[i].size);
			}
		}
		IOLockUnlock(m->surface->lock);
		return kIOReturnSuccess;
	}
	}
	PIESurfaceMapping *m = find(in[0]);
	if (!m) {
		return kIOReturnNotFound;
	}
	PIESurface *s = m->surface;
	switch (selector) {
	case 5:
		s->state->bulk[0x3a] = uint8_t(in[1]);
		return kIOReturnSuccess;
	case 20:                                        // purgeable: never purged, so it was non-volatile
		args->scalarOutput[0] = 0;
		return kIOReturnSuccess;
	case 21: case 47: case 45: case 12:             // ownership, detach mode, a GPU: nothing to do
		return kIOReturnSuccess;
	case 33:
		if (in[1] >= 4) {
			return kIOReturnBadArgument;
		}
		static_cast<uint64_t *>(s->timeMemory->getBytesNoCopy())[in[1]] = in[2];
		return kIOReturnSuccess;
	case 35: {
		auto r = OSTypeAlloc(PIESurfaceRight);
		mach_port_name_t name = 0;
		if (!r || !r->start()) {
			OSSafeReleaseNULL(r);
			return kIOReturnNoMemory;
		}
		r->surface = s;
		s->retain();
		IOReturn ret = copyPortNameForObjectInTask(owner, r, &name);
		r->release();
		args->scalarOutput[0] = name;
		return ret;
	}
	}
	return kIOReturnUnsupported;
}

IOReturn
IOSurfaceRootUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *,
    OSObject *, void *)
{
	static constexpr uint32_t any = kIOUCVariableStructureSize;
	static constexpr struct { uint32_t selector, in, inSize, out, outSize; } methods[] = {
		{0, 1, any, 0, sizeof(SurfaceInfo)}, {4, 1, 0, 0, sizeof(SurfaceInfo)}, {5, 2, 0, 0, 0},
		{9, 0, any, 0, 4}, {10, 0, any, 0, any}, {11, 0, any, 0, 4}, {12, 3, 0, 0, 0}, {13, 0, 0, 0, sizeof(SurfaceLimits)},
		{20, 2, 0, 1, 0}, {21, 4, 0, 0, 0}, {27, 0, sizeof(BulkValues), 0, 0}, {32, 0, 0, 1, 0}, {33, 3, 0, 0, 0},
		{34, 1, 0, 0, sizeof(SurfaceInfo)}, {35, 2, 0, 1, 0}, {45, 4, 0, 0, 0}, {47, 4, 0, 0, 0},
	};
	IOReturn ret = kIOReturnUnsupported;
	if (current_task() != owner) {
		return kIOReturnNotPermitted;
	}
	for (auto &m : methods) {
		if (m.selector != selector) {
			continue;
		}
		if (args->scalarInputCount != m.in || args->scalarOutputCount < m.out || args->asyncWakePort ||
		    (m.inSize != any && (args->structureInputDescriptor || args->structureInputSize != m.inSize)) ||
		    (m.outSize != any && (args->structureOutputDescriptor || args->structureOutputSize < m.outSize))) {
			ret = kIOReturnBadArgument;
			break;
		}
		IOLockLock(gate);
		ret = shut ? kIOReturnNotOpen : method(selector, args);
		IOLockUnlock(gate);
		break;
	}
	static uint32_t told[64];
	if (ret != kIOReturnSuccess && ret != kIOReturnNoSpace && ret != kIOReturnNotFound && selector < 64 &&
	    __atomic_fetch_add(&told[selector], 1, __ATOMIC_RELAXED) < 3) {
		IOLog("PIESurface: pid %d: call %u (%u numbers, %u bytes; room for %u, %u): 0x%x\n", proc_selfpid(), selector,
		    args->scalarInputCount, args->structureInputSize, args->scalarOutputCount, args->structureOutputSize, ret);
	}
	return ret;
}

// Traps: 0/1 use count up/down, 2/3 lock/unlock(id, options, seed *), 4/5 release, 8/9 remove metadata(id, mask)
IOReturn
IOSurfaceRootUserClient::trapped(uint32_t index, uint64_t id, uint64_t a, uint64_t b, uint64_t)
{
	unsigned at = 0;
	if (current_task() != owner) {
		return kIOReturnNotPermitted;
	}
	IOLockLock(gate);
	PIESurfaceMapping *m = shut ? nullptr : find(uint32_t(id), &at);
	if (!m) {
		IOLockUnlock(gate);
		return kIOReturnNotFound;
	}
	PIESurface *s = m->surface;
	IOReturn ret = kIOReturnSuccess;
	uint32_t seed = 0;
	switch (index) {
	case 0:
		m->uses++;
		s->use(1);
		break;
	case 1:
		if (m->uses > 0) {
			m->uses--;
			s->use(-1);
		} else {
			ret = kIOReturnBadArgument;
		}
		break;
	case 2:
		__atomic_add_fetch(&s->writers, a & 1 ? 0 : 1, __ATOMIC_RELAXED);
		seed = __atomic_load_n(&s->state->seed, __ATOMIC_ACQUIRE);
		break;
	case 3:                                         // bit 0: it was only read
		__atomic_sub_fetch(&s->writers, a & 1 ? 0 : 1, __ATOMIC_RELAXED);
		seed = a & 1 ? __atomic_load_n(&s->state->seed, __ATOMIC_ACQUIRE) :
		    __atomic_add_fetch(&s->state->seed, 1, __ATOMIC_RELEASE);
		break;
	case 4: case 5:
		mine->removeObject(at);
		break;
	case 8: case 9:
		IOLockLock(s->lock);
		for (unsigned i = 0; i < 22; i++) {
			if (a >> i & 1) {
				bzero(s->state->bulk + kBulk[i].offset, kBulk[i].size);
			}
		}
		IOLockUnlock(s->lock);
		break;
	}
	IOLockUnlock(gate);
	if ((index == 2 || index == 3) && b && copyout(&seed, b, 4)) {
		ret = kIOReturnVMError;
	}
	return ret;
}

template <uint32_t N> IOReturn
IOSurfaceRootUserClient::trap(void *id, void *a, void *b, void *c, void *, void *)
{
	return trapped(N, uint64_t(id), uint64_t(a), uint64_t(b), uint64_t(c));
}

IOExternalTrap *
IOSurfaceRootUserClient::getTargetAndTrapForIndex(IOService **target, UInt32 index)
{
#define T(n) { nullptr, (IOTrap)&IOSurfaceRootUserClient::trap<n> }
	static const IOExternalTrap traps[] = { T(0), T(1), T(2), T(3), T(4), T(5), T(6), T(7), T(8), T(9) };
	if (index > 9 || index == 6 || index == 7) {    // shared events, transactions
		static uint32_t told;
		if (__atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) < 8) {
			IOLog("PIESurface: pid %d: trap %u: not implemented\n", proc_selfpid(), index);
		}
		return nullptr;
	}
	*target = this;
	return const_cast<IOExternalTrap *>(&traps[index]);
}

// ---- the service

IOService *
IOSurfaceRoot::probe(IOService *provider, SInt32 *score)
{
	int on = 0;
	return PE_parse_boot_argn("macgfx", &on, sizeof(on)) && on ? IOService::probe(provider, score) : nullptr;
}

bool
IOSurfaceRoot::start(IOService *provider)
{
	if (!IOService::start(provider)) {
		return false;
	}
	gListLock = IOLockAlloc();
	graphicsPage = sharedMemory(kUserPage);
	if (!gListLock || !graphicsPage) {
		return false;
	}
	bzero(graphicsPage->getBytesNoCopy(), kUserPage);
	setName("IOSurfaceRoot");
	registerService();
	IOLog("PIESurface: IOSurfaceRoot for XNU 26.5\n");
	if (!PIEDisplayStart(this)) {
		IOLog("PIESurface: no display\n");
	}
	if (!PIEInputStart(getResourceService())) {     // frameworks open IOService:/IOResources/IOHIDSystem
		IOLog("PIESurface: no input\n");
	}
	return true;
}

IOReturn
IOSurfaceRoot::newUserClient(task_t task, void *security, UInt32 type, OSDictionary *properties, IOUserClient **handler)
{
	auto c = type ? nullptr : OSTypeAlloc(IOSurfaceRootUserClient);
	if (!c) {
		return type ? kIOReturnUnsupported : kIOReturnNoMemory;
	}
	if (!c->initWithTask(task, security, type, properties) || !c->mapGraphicsPage(graphicsPage) || !c->attach(this)) {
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

// ---- for the display

bool
PIESurfaceHold(task_t task, uint32_t id, PIESurfaceView &v)
{
	PIESurface *s = copySurface(task, id, true);
	v = {};
	if (!s) {
		return false;
	}
	const uint8_t *bytes = s->bytes();
	if (!bytes) {
		s->release();
		return false;
	}
	s->use(1);
	v = {s, bytes, s->pixels->getLength(), id, uint32_t(s->info.width),
	     uint32_t(s->info.height), uint32_t(s->info.bytesPerRow), uint32_t(s->info.offset), s->info.bytesPerElement,
	     s->info.format, s->info.planeCount};
	return true;
}

void
PIESurfaceDrop(PIESurfaceView &v)
{
	if (v.object) {
		static_cast<PIESurface *>(v.object)->use(-1);
		v.object->release();
	}
	v = {};
}

OSObject *
PIESurfaceCopy(task_t task, uint32_t id, IOMemoryDescriptor **pixels)
{
	PIESurface *s = copySurface(task, id, true);
	*pixels = s ? s->pixels : nullptr;
	return s;
}

int32_t
PIESurfaceBusy(const PIESurfaceView &v)
{
	return __atomic_load_n(&static_cast<PIESurface *>(v.object)->writers, __ATOMIC_RELAXED);
}

IOReturn
PIESurfacePort(task_t task, const PIESurfaceView &v, mach_port_name_t *name)
{
	auto r = OSTypeAlloc(PIESurfaceRight);
	if (!r || !r->start()) {
		OSSafeReleaseNULL(r);
		return kIOReturnNoMemory;
	}
	r->surface = static_cast<PIESurface *>(v.object);
	r->surface->retain();
	IOReturn ret = IOUserClient::copyPortNameForObjectInTask(task, r, name);
	r->release();
	return ret;
}
