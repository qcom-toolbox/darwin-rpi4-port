// SPDX-License-Identifier: BSD-2-Clause
// The Pi 4's headphone jack as a sound output of the system: a plug-in of CoreAudio's server (coreaudiod loads it into a helper
// of its own). The kernel's driver (kexts/PIEAudio) has a ring that is played round and round; this writes into it, just
// ahead of where it is being read. Both clocks come from one crystal, so the time of each sample is calculated, not measured.
// Objects: 1 the plug-in, 2 the device, 3 its stream, 4 the volume, 5 the mute switch.
#include <IOKit/IOKitLib.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <syslog.h>
#include <time.h>
#include "../../kexts/PIEAudio/PIEAudio.h"
#include "dsp.h"
#include "halplugin.h"

enum { kPlugin = 1, kDevice, kStream, kVolume, kMute };
enum { kMostFrames = 4096, kSafety = 256 };
#define kUID CFSTR("darwin-rpi4:headphones")
static const float kLeastDecibels = -60;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static HostRef host;
static io_connect_t port;                       // 0: the kernel's driver is not there yet
static struct PIEAudioInfo ring;
static uint32_t *samples, period;               // period: frames in the ring
static unsigned playing;
static uint64_t first;                          // the turn of the ring in which playing began
static int64_t next;
static struct dsp dsp;
static _Atomic float volume = 0.75f;
static _Atomic int mute;
static float gain;
static uint32_t pulses[kMostFrames * DSP_OVER * DSP_CHANNELS];

static float decibels(float v) { return kLeastDecibels * (1 - v); }
static float scalar(float d) { return d <= kLeastDecibels ? 0 : d >= 0 ? 1 : 1 - d / kLeastDecibels; }
static float wanted(void) { float v = volume; return mute || v <= 0 ? 0 : powf(10, decibels(v) / 20); }

static uint64_t turn(uint64_t now) { return (uint64_t)((__uint128_t)(now - ring.start) * ring.per / ring.ticks); }
static uint64_t begins(uint64_t n) { return ring.start + (uint64_t)((__uint128_t)n * ring.ticks / ring.per); }

static void changed(ObjectID object, uint32_t a, uint32_t b)
{
	const Address what[2] = {{a, 'glob', 0}, {b, 'glob', 0}};
	if (host) { host->changed(host, object, b ? 2 : 1, what); }
}

static bool attach(void)
{
	io_service_t service = IOServiceGetMatchingService(0, IOServiceMatching("PIEAudio"));
	if (!service) { return false; }
	io_connect_t c = 0;
	kern_return_t r = IOServiceOpen(service, mach_task_self(), 0, &c);
	IOObjectRelease(service);
	uint32_t n = kPIEAudioInfoCount; mach_vm_address_t at = 0; mach_vm_size_t size = 0;
	if (!r) { r = IOConnectCallScalarMethod(c, kPIEAudioInfo, NULL, 0, (uint64_t *)&ring, &n); }
	if (!r) { r = IOConnectMapMemory64(c, 0, mach_task_self(), &at, &size, kIOMapAnywhere); }
	if (r || size < ring.ringBytes || ring.perFrame != DSP_OVER) {
		syslog(LOG_ERR, "PIEAudioHAL: the driver does not answer: 0x%x", r);
		if (c) { IOServiceClose(c); }
		return false;
	}
	samples = (uint32_t *)at; period = (uint32_t)(ring.ringBytes / (4 * DSP_CHANNELS * DSP_OVER));
	dsp_init(&dsp, (int)ring.range, (int)ring.silence);
	pthread_mutex_lock(&lock); port = c; pthread_mutex_unlock(&lock);
	syslog(LOG_NOTICE, "PIEAudioHAL: headphone jack, %u frames%s", period, ring.dry ? ", dry" : "");
	return true;
}

static void *wait_for_driver(void *unused)
{
	while (!attach()) { nanosleep(&(struct timespec){2, 0}, NULL); }
	changed(kPlugin, 'dev#', 'ownd');
	return unused;
}

static HRESULT query(void *self, REFIID id, LPVOID *out);
static ULONG keep(void *self) { (void)self; return 1; }        // it lives as long as its process

static OSStatus initialize(DriverRef d, HostRef h)
{
	(void)d; host = h;
	CFPropertyListRef v = NULL; float f;
	if (!h->load(h, CFSTR("volume"), &v) && v) {
		if (CFGetTypeID(v) == CFNumberGetTypeID() && CFNumberGetValue(v, kCFNumberFloat32Type, &f) && f >= 0 && f <= 1) { volume = f; }
		CFRelease(v);
	}
	pthread_t t;
	if (!attach() && !pthread_create(&t, NULL, wait_for_driver, NULL)) { pthread_detach(t); }
	return 0;
}

static OSStatus no_create(DriverRef d, CFDictionaryRef a, const Client *c, ObjectID *o) { (void)d; (void)a; (void)c; (void)o; return kNope; }
static OSStatus no_destroy(DriverRef d, ObjectID o) { (void)d; (void)o; return kNope; }
static OSStatus client(DriverRef d, ObjectID o, const Client *c) { (void)d; (void)c; return o == kDevice ? 0 : kBadObject; }
static OSStatus configure(DriverRef d, ObjectID o, uint64_t a, void *i) { (void)d; (void)a; (void)i; return o == kDevice ? 0 : kBadObject; }

// Every property in one place. With out == NULL only its size is wanted. Returns the size, or 0 when there is no such property.
static uint32_t answer(ObjectID object, const Address *a, const void *qualifier, uint32_t room, void *out)
{
	union { uint32_t u[8]; float f; double d; CFStringRef s; Range r; Format format; RangedFormat ranged; Layout layout; } v;
	memset(&v, 0, sizeof(v)); uint32_t size = 4; const bool there = port != 0, output = a->scope != 'inpt';
#define NUMBER(n) do { v.u[0] = (n); } while (0)
#define STRING(x) do { v.s = CFSTR(x); size = sizeof(CFStringRef); } while (0)
	static const Format format = {48000, 'lpcm', 1 | 8, 8, 1, 8, 2, 32, 0};         // floating point, packed
	if (a->selector == 'ownd' && object > kDevice) { return ~0u; }                  // owns nothing: a list without an entry
	switch (object) {
	case kPlugin: switch (a->selector) {
		case 'bcls': NUMBER('aobj'); break;
		case 'clas': NUMBER('aplg'); break;
		case 'stdv': NUMBER(0); break;
		case 'lmak': STRING("darwin-rpi4"); break;
		case 'ownd': case 'dev#': if (!there) { return ~0u; } NUMBER(kDevice); break;
		case 'box#': case 'clk#': return ~0u;
		case 'uidd': NUMBER(there && qualifier && CFEqual(*(const CFStringRef *)qualifier, kUID) ? kDevice : 0); break;
		case 'uidb': NUMBER(0); break;
		case 'rsrc': STRING(""); break;
		default: return 0;
		} break;
	case kDevice: switch (a->selector) {
		case 'bcls': NUMBER('aobj'); break;
		case 'clas': NUMBER('adev'); break;
		case 'stdv': NUMBER(kPlugin); break;
		case 'lnam': STRING("Headphones"); break;
		case 'lmak': STRING("Raspberry Pi"); break;
		case 'uid ': v.s = kUID; size = sizeof(CFStringRef); break;
		case 'muid': STRING("darwin-rpi4:headphones:model"); break;
		case 'tran': NUMBER('bltn'); break;
		case 'ownd': if (!output) { return ~0u; } v.u[0] = kStream; v.u[1] = kVolume; v.u[2] = kMute; size = 12; break;
		case 'akin': NUMBER(kDevice); break;
		case 'clkd': NUMBER(0); break;
		case 'livn': NUMBER(1); break;
		case 'goin': NUMBER(playing != 0); break;
		case 'dflt': case 'sflt': NUMBER(output); break;
		case 'ltnc': NUMBER(DSP_TAPS / 2); break;
		case 'stm#': if (!output) { return ~0u; } NUMBER(kStream); break;
		case 'ctrl': v.u[0] = kVolume; v.u[1] = kMute; size = 8; break;
		case 'saft': NUMBER(output ? kSafety : 0); break;
		case 'nsrt': v.d = 48000; size = 8; break;
		case 'nsr#': v.r = (Range){48000, 48000}; size = sizeof(Range); break;
		case 'hidn': NUMBER(0); break;
		case 'dch2': v.u[0] = 1; v.u[1] = 2; size = 8; break;
		case 'srnd': v.layout.count = 2; v.layout.channel[0].label = 1; v.layout.channel[1].label = 2; size = sizeof(Layout); break;
		case 'ring': NUMBER(period); break;
		case 'clok': NUMBER('raww'); break;
		case 'cstb': NUMBER(1); break;
		default: return 0;
		} break;
	case kStream: switch (a->selector) {
		case 'bcls': NUMBER('aobj'); break;
		case 'clas': NUMBER('astr'); break;
		case 'stdv': NUMBER(kDevice); break;
		case 'sact': NUMBER(1); break;
		case 'sdir': NUMBER(0); break;
		case 'term': NUMBER('hdph'); break;
		case 'schn': NUMBER(1); break;
		case 'ltnc': NUMBER(0); break;
		case 'sfmt': case 'pft ': v.format = format; size = sizeof(Format); break;
		case 'sfma': case 'pfta': v.ranged = (RangedFormat){format, {48000, 48000}}; size = sizeof(RangedFormat); break;
		default: return 0;
		} break;
	case kVolume: switch (a->selector) {
		case 'bcls': NUMBER('levl'); break;
		case 'clas': NUMBER('vlme'); break;
		case 'stdv': NUMBER(kDevice); break;
		case 'cscp': NUMBER('outp'); break;
		case 'celm': NUMBER(0); break;
		case 'lcsv': v.f = volume; break;
		case 'lcdv': v.f = decibels(volume); break;
		case 'lcdr': v.r = (Range){kLeastDecibels, 0}; size = sizeof(Range); break;
		case 'lcsd': v.f = out && room >= 4 ? decibels(*(float *)out) : 0; break;
		case 'lcds': v.f = out && room >= 4 ? scalar(*(float *)out) : 0; break;
		default: return 0;
		} break;
	case kMute: switch (a->selector) {
		case 'bcls': NUMBER('togl'); break;
		case 'clas': NUMBER('mute'); break;
		case 'stdv': NUMBER(kDevice); break;
		case 'cscp': NUMBER('outp'); break;
		case 'celm': NUMBER(0); break;
		case 'bcvl': NUMBER(mute != 0); break;
		default: return 0;
		} break;
	}
	if (out) {
		const bool list = a->selector == 'ownd' || a->selector == 'ctrl';       // of a list, as much as there is room for
		if (room < size && !list) { return size; }
		if (size == sizeof(CFStringRef) && (a->selector == 'lnam' || a->selector == 'lmak' || a->selector == 'uid ' || a->selector == 'muid' || a->selector == 'rsrc')) { CFRetain(v.s); }
		if (room < size) { size = room & ~3u; }
		memcpy(out, &v, size);
	}
	return size;
}

static Boolean has(DriverRef d, ObjectID o, pid_t p, const Address *a) { (void)d; (void)p; return a && o >= kPlugin && o <= kMute && answer(o, a, NULL, 0, NULL) != 0; }

static bool may_set(ObjectID o, uint32_t s)
{
	return (o == kVolume && (s == 'lcsv' || s == 'lcdv')) || (o == kMute && s == 'bcvl') || (o == kDevice && s == 'nsrt') ||
	    (o == kStream && (s == 'sfmt' || s == 'pft ' || s == 'sact'));
}

static OSStatus settable(DriverRef d, ObjectID o, pid_t p, const Address *a, Boolean *out)
{
	if (!has(d, o, p, a)) { return o >= kPlugin && o <= kMute ? kUnknown : kBadObject; }
	*out = may_set(o, a->selector);
	return 0;
}

static OSStatus size_of(DriverRef d, ObjectID o, pid_t p, const Address *a, uint32_t qs, const void *q, uint32_t *out)
{
	(void)d; (void)p; (void)qs; (void)q;
	if (o < kPlugin || o > kMute) { return kBadObject; }
	uint32_t n = answer(o, a, NULL, 0, NULL);
	*out = n == ~0u ? 0 : n;
	return n ? 0 : kUnknown;
}

static OSStatus get(DriverRef d, ObjectID o, pid_t p, const Address *a, uint32_t qs, const void *q, uint32_t room, uint32_t *used, void *out)
{
	(void)d; (void)p;
	if (o < kPlugin || o > kMute) { return kBadObject; }
	uint32_t n = answer(o, a, qs == sizeof(CFStringRef) ? q : NULL, room, out);
	if (!n) { return kUnknown; }
	if (n == ~0u) { *used = 0; return 0; }
	if (n > room) { return kBadSize; }
	*used = n;
	return 0;
}

static OSStatus set(DriverRef d, ObjectID o, pid_t p, const Address *a, uint32_t qs, const void *q, uint32_t n, const void *in)
{
	(void)qs; (void)q;
	if (!has(d, o, p, a)) { return o >= kPlugin && o <= kMute ? kUnknown : kBadObject; }
	if (!may_set(o, a->selector)) { return kNope; }
	if (o == kVolume) {
		if (n != 4) { return kBadSize; }
		float f = *(const float *)in; f = a->selector == 'lcdv' ? scalar(f) : f; f = f >= 0 ? f > 1 ? 1 : f : 0;
		if (f == volume) { return 0; }
		volume = f; changed(kVolume, 'lcsv', 'lcdv');
		CFNumberRef v = CFNumberCreate(NULL, kCFNumberFloat32Type, &f);
		if (v) { host->store(host, CFSTR("volume"), v); CFRelease(v); }
	} else if (o == kMute) {
		if (n != 4) { return kBadSize; }
		int m = *(const uint32_t *)in != 0;
		if (m != mute) { mute = m; changed(kMute, 'bcvl', 0); }
	} else if (a->selector == 'nsrt') {
		return n != 8 ? kBadSize : *(const double *)in == 48000 ? 0 : kNope;
	} else if (a->selector != 'sact') {             // there is one format
		const Format *f = in;
		return n != sizeof(Format) ? kBadSize : f->rate == 48000 && f->format == 'lpcm' && f->channels == 2 && f->bits == 32 ? 0 : (OSStatus)'!dat';
	}
	return 0;
}

static OSStatus start(DriverRef d, ObjectID o, uint32_t c)
{
	(void)d; (void)c;
	if (o != kDevice || !port) { return kBadObject; }
	const uint64_t on = 1; kern_return_t r = 0;
	pthread_mutex_lock(&lock);
	if (!playing) {
		r = IOConnectCallScalarMethod(port, kPIEAudioRun, &on, 1, NULL, NULL);
		first = turn(mach_absolute_time()); next = -1; gain = 0;
	}
	if (!r) { playing++; }
	pthread_mutex_unlock(&lock);
	return r;
}

static OSStatus stop(DriverRef d, ObjectID o, uint32_t c)
{
	(void)d; (void)c;
	if (o != kDevice) { return kBadObject; }
	const uint64_t off = 0;
	pthread_mutex_lock(&lock);
	if (playing && !--playing) { IOConnectCallScalarMethod(port, kPIEAudioRun, &off, 1, NULL, NULL); }
	pthread_mutex_unlock(&lock);
	return 0;
}

static OSStatus zero(DriverRef d, ObjectID o, uint32_t c, double *sample, uint64_t *time, uint64_t *seed)
{
	(void)d; (void)c;
	if (o != kDevice) { return kBadObject; }
	uint64_t n = turn(mach_absolute_time());
	*sample = (double)(n - first) * period; *time = begins(n); *seed = 1;
	return 0;
}

static OSStatus will(DriverRef d, ObjectID o, uint32_t c, uint32_t operation, Boolean *yes, Boolean *in_place)
{
	(void)d; (void)c;
	*yes = operation == 'rite'; *in_place = true;
	return o == kDevice ? 0 : kBadObject;
}

static OSStatus around(DriverRef d, ObjectID o, uint32_t c, uint32_t op, uint32_t n, const Cycle *i) { (void)d; (void)c; (void)op; (void)n; (void)i; return o == kDevice ? 0 : kBadObject; }

static OSStatus operate(DriverRef d, ObjectID o, ObjectID s, uint32_t c, uint32_t operation, uint32_t frames, const Cycle *cycle, void *main, void *second)
{
	(void)d; (void)c; (void)second;
	if (o != kDevice || s != kStream) { return kBadObject; }
	if (operation != 'rite') { return 0; }
	const int64_t at = (int64_t)cycle->output.sample; const float *in = main; const float to = wanted();
	if (at != next) { dsp_reset(&dsp); }
	if (at < 0) { return 0; }
	for (uint32_t done = 0; done < frames; ) {
		uint32_t place = (uint32_t)((at + done) % period), n = frames - done;
		n = n > period - place ? period - place : n; n = n > kMostFrames ? kMostFrames : n;
		dsp_run(&dsp, in + done * DSP_CHANNELS, n, gain, done + n == frames ? to : gain, pulses);
		gain = done + n == frames ? to : gain;
		memcpy(samples + place * DSP_OVER * DSP_CHANNELS, pulses, n * DSP_OVER * DSP_CHANNELS * 4);
		done += n;
	}
	next = at + frames;
	// Silence after it, in case the next piece comes too late: otherwise what was played a third of a second ago would be heard.
	for (uint32_t i = 0, more = 2 * frames < period / 4 ? 2 * frames : period / 4; i < more; ) {
		uint32_t place = (uint32_t)((next + i) % period), n = more - i;
		n = n > period - place ? period - place : n;
		for (uint32_t k = 0; k < n * DSP_OVER * DSP_CHANNELS; k++) { samples[place * DSP_OVER * DSP_CHANNELS + k] = (uint32_t)ring.silence; }
		i += n;
	}
	__asm__ volatile ("dsb ish");
	return 0;
}

static struct Driver driver = {NULL, query, keep, keep, initialize, no_create, no_destroy, client, client, configure, configure,
	has, settable, size_of, get, set, start, stop, zero, will, around, operate, around};
static struct Driver *driver_pointer = &driver;

static HRESULT query(void *self, REFIID id, LPVOID *out)
{
	(void)self;
	CFUUIDRef u = CFUUIDCreateFromUUIDBytes(NULL, id);
	Boolean ok = CFEqual(u, CFUUIDGetConstantUUIDWithBytes(NULL, 0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46)) ||
	    CFEqual(u, CFUUIDGetConstantUUIDWithBytes(NULL, 0xEE, 0xA5, 0x77, 0x3D, 0xCC, 0x43, 0x49, 0xF1, 0x8E, 0x00, 0x8F, 0x96, 0xE7, 0xD2, 0x3B, 0x17));
	CFRelease(u);
	*out = ok ? &driver_pointer : NULL;
	return ok ? 0 : (HRESULT)0x80000004;
}

// CFPlugIn calls this (Info.plist, CFPlugInFactories).
__attribute__((visibility("default"))) void *PIEAudioCreate(CFAllocatorRef allocator, CFUUIDRef type)
{
	(void)allocator;
	return CFEqual(type, CFUUIDGetConstantUUIDWithBytes(NULL, 0x44, 0x3A, 0xBA, 0xB8, 0xE7, 0xB3, 0x49, 0x1A, 0xB9, 0x85, 0xBE, 0xB9, 0x18, 0x70, 0x30, 0xDB)) ? &driver_pointer : NULL;
}
