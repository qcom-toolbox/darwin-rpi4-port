// SPDX-License-Identifier: BSD-2-Clause
// What a plug-in of CoreAudio's server has to look like: the order of its functions, a few structures and four-letter names.
// Declared here because the SDK that this repository builds with has no CoreAudio.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <sys/types.h>

typedef int32_t HRESULT;
typedef uint32_t ULONG;
typedef CFUUIDBytes REFIID;
typedef void *LPVOID;
typedef uint32_t ObjectID;
typedef struct { uint32_t selector, scope, element; } Address;
typedef struct { double rate; uint32_t format, flags, bytesPerPacket, framesPerPacket, bytesPerFrame, channels, bits, reserved; } Format;
typedef struct { double least, most; } Range;
typedef struct { Format format; Range rates; } RangedFormat;
typedef struct { double sample; uint64_t host; double scale; uint64_t word; uint8_t smpte[24]; uint32_t flags, reserved; } Time;
typedef struct { uint64_t count; uint32_t frames; Time now, input, output; double mainTicks, deviceTicks; } Cycle;
typedef struct { uint32_t id; pid_t pid; Boolean native; CFStringRef bundle; } Client;
typedef struct { uint32_t layout, bitmap, count; struct { uint32_t label, flags; float where[3]; } channel[2]; } Layout;

typedef const struct Host *HostRef;
struct Host {
	OSStatus (*changed)(HostRef, ObjectID, uint32_t count, const Address *);
	OSStatus (*load)(HostRef, CFStringRef, CFPropertyListRef *);
	OSStatus (*store)(HostRef, CFStringRef, CFPropertyListRef);
	OSStatus (*forget)(HostRef, CFStringRef);
	OSStatus (*configure)(HostRef, ObjectID, uint64_t, void *);
};
typedef struct Driver **DriverRef;
struct Driver {
	void *reserved;
	HRESULT (*query)(void *, REFIID, LPVOID *);
	ULONG (*retain)(void *);
	ULONG (*release)(void *);
	OSStatus (*initialize)(DriverRef, HostRef);
	OSStatus (*createDevice)(DriverRef, CFDictionaryRef, const Client *, ObjectID *);
	OSStatus (*destroyDevice)(DriverRef, ObjectID);
	OSStatus (*addClient)(DriverRef, ObjectID, const Client *);
	OSStatus (*removeClient)(DriverRef, ObjectID, const Client *);
	OSStatus (*configure)(DriverRef, ObjectID, uint64_t, void *);
	OSStatus (*abort)(DriverRef, ObjectID, uint64_t, void *);
	Boolean (*has)(DriverRef, ObjectID, pid_t, const Address *);
	OSStatus (*settable)(DriverRef, ObjectID, pid_t, const Address *, Boolean *);
	OSStatus (*size)(DriverRef, ObjectID, pid_t, const Address *, uint32_t, const void *, uint32_t *);
	OSStatus (*get)(DriverRef, ObjectID, pid_t, const Address *, uint32_t, const void *, uint32_t, uint32_t *, void *);
	OSStatus (*set)(DriverRef, ObjectID, pid_t, const Address *, uint32_t, const void *, uint32_t, const void *);
	OSStatus (*start)(DriverRef, ObjectID, uint32_t);
	OSStatus (*stop)(DriverRef, ObjectID, uint32_t);
	OSStatus (*zero)(DriverRef, ObjectID, uint32_t, double *, uint64_t *, uint64_t *);
	OSStatus (*will)(DriverRef, ObjectID, uint32_t, uint32_t, Boolean *, Boolean *);
	OSStatus (*begin)(DriverRef, ObjectID, uint32_t, uint32_t, uint32_t, const Cycle *);
	OSStatus (*operate)(DriverRef, ObjectID, ObjectID, uint32_t, uint32_t, uint32_t, const Cycle *, void *, void *);
	OSStatus (*end)(DriverRef, ObjectID, uint32_t, uint32_t, uint32_t, const Cycle *);
};
// Errors, as CoreAudio names them: 'who?' no such property, '!obj' no such object, '!siz' wrong size, 'nope' not possible, 'stop' not running
enum { kUnknown = 'who?', kBadObject = '!obj', kBadSize = '!siz', kNope = 'nope', kStopped = 'stop' };
