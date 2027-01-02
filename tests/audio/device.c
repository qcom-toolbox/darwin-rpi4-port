// SPDX-License-Identifier: BSD-2-Clause
// What XNU's sound system says about its output devices; changes the default one's volume or mute.
//   device                 lists them
//   device volume 0...1    sets the volume, reads it back
//   device mute 0|1
// CoreAudio is opened while running, so no stub library is needed to build this.
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t selector, scope, element; } Address;
typedef int32_t (*Get)(uint32_t, const Address *, uint32_t, const void *, uint32_t *, void *);
typedef int32_t (*Set)(uint32_t, const Address *, uint32_t, const void *, uint32_t, const void *);
typedef int32_t (*Length)(uint32_t, const Address *, uint32_t, const void *, uint32_t *);

int main(int c, char **v)
{
	void *lib = dlopen("/System/Library/Frameworks/CoreAudio.framework/CoreAudio", RTLD_NOW);
	if (!lib) { puts(dlerror()); return 1; }
	Get get = (Get)dlsym(lib, "AudioObjectGetPropertyData"); Set set = (Set)dlsym(lib, "AudioObjectSetPropertyData"); Length size = (Length)dlsym(lib, "AudioObjectGetPropertyDataSize");
	if (!get || !set || !size) { puts("no functions"); return 1; }
	Address all = {'dev#', 'glob', 0}, standard = {'dOut', 'glob', 0}; uint32_t ids[32], n = sizeof(ids), chosen = 0, four = 4;
	int32_t r = get(1, &all, 0, NULL, &n, ids); n /= 4;
	if (r) { printf("devices: %d\n", r); return 1; }
	r = get(1, &standard, 0, NULL, &four, &chosen); printf("%u devices, output goes to %u (result %d)\n", n, chosen, r);
	for (uint32_t i = 0; i < n; i++) {
		Address name = {'lnam', 'glob', 0}, rate = {'nsrt', 'glob', 0}, out = {'stm#', 'outp', 0}, volume = {'volm', 'outp', 0}, mute = {'mute', 'outp', 0};
		CFStringRef s = NULL; char text[128] = "?"; double hertz = 0; float level = -1; uint32_t quiet = 9, streams = 0, z = sizeof(s);
		if (!get(ids[i], &name, 0, NULL, &z, &s) && s) { CFStringGetCString(s, text, sizeof(text), kCFStringEncodingUTF8); CFRelease(s); }
		z = 8; get(ids[i], &rate, 0, NULL, &z, &hertz); size(ids[i], &out, 0, NULL, &streams);
		if (ids[i] == chosen && c > 2 && !strcmp(v[1], "volume")) { level = (float)atof(v[2]); printf("set volume %.2f: %d\n", level, set(ids[i], &volume, 0, NULL, 4, &level)); }
		if (ids[i] == chosen && c > 2 && !strcmp(v[1], "mute")) { quiet = (uint32_t)atoi(v[2]); printf("set mute %u: %d\n", quiet, set(ids[i], &mute, 0, NULL, 4, &quiet)); }
		level = -1; quiet = 9; z = 4; get(ids[i], &volume, 0, NULL, &z, &level); z = 4; get(ids[i], &mute, 0, NULL, &z, &quiet);
		printf("%u \"%s\", %.0f Hz, %u output streams, volume %.2f, mute %u\n", ids[i], text, hertz, streams / 4, level, quiet);
	}
	return 0;
}
