// SPDX-License-Identifier: BSD-2-Clause
// Apple's ready filters (MetalPerformanceShaders) that WindowServer uses: the sum of all pixels above and to the left
// (MPSImageIntegral) and the blur. Compared with what the CPU computes.
// A filter whose program the plug-in cannot compile ends the process: XNU calls abort() there.
//   filters
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <math.h>

@interface NSObject (PIEFilters)
- (id)initWithDevice:(id<MTLDevice>)d;
- (id)initWithDevice:(id<MTLDevice>)d sigma:(float)s;
- (void)setEdgeMode:(NSUInteger)m;
- (void)encodeToCommandBuffer:(id<MTLCommandBuffer>)cb sourceTexture:(id<MTLTexture>)a destinationTexture:(id<MTLTexture>)b;
@end

enum { MAXW = 256, MAXH = 256 };
static id<MTLDevice> d;
static id<MTLCommandQueue> queue;
static uint8_t in[MAXH][MAXW][4];
static _Float16 fine[MAXH][MAXW][4];
static float out[MAXH][MAXW][4], want[MAXH][MAXW][4], tmp[MAXH][MAXW][4];

static id<MTLTexture> texture(NSUInteger f, int w, int h, MTLTextureUsage use) {
	MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
	t.storageMode = MTLStorageModeShared;
	t.usage = use;
	return [d newTextureWithDescriptor:t];
}

static int clampi(int v, int n) { return v < 0 ? 0 : v >= n ? n - 1 : v; }

// Runs the filter on the picture in 'in' ('real': in 'fine') and compares with 'want'; 'rel': the error may grow with the value (sums).
static int run(const char *what, id filter, int w, int h, float limit, bool rel, bool real) {
	id<MTLTexture> a = texture(real ? MTLPixelFormatRGBA16Float : MTLPixelFormatRGBA8Unorm, w, h, MTLTextureUsageShaderRead);
	id<MTLTexture> b = texture(125 /* RGBA32Float */, w, h, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
	if (!filter || !a || !b) { NSLog(@"FAIL: %s: no filter or texture", what); return 1; }
	[a replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:real ? (void *)fine : in bytesPerRow:MAXW * (real ? 8 : 4)];
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	[filter encodeToCommandBuffer:cb sourceTexture:a destinationTexture:b];
	[cb commit];
	[cb waitUntilCompleted];
	memset(out, 0, sizeof out);
	[b getBytes:out bytesPerRow:MAXW * 16 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
	float worst = 0;
	int bad = 0, bx = -1, by = -1, bk = 0;
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < 4; k++) {
		float e = fabsf(out[y][x][k] - want[y][x][k]) / (rel ? fmaxf(want[y][x][k], 1) : 1);
		if (!(e <= limit)) bad++;
		if (!(e <= worst)) { worst = e; bx = x; by = y; bk = k; }
	}
	printf("%s %s %dx%d: worst difference %.6f", bad || cb.error ? "FAIL" : "ok  ", what, w, h, worst);
	if (bx >= 0) printf(" at %d,%d channel %d: %.5f, right %.5f", bx, by, bk, out[by][bx][bk], want[by][bx][bk]);
	printf("\n");
	if (cb.error) NSLog(@"%@", cb.error);
	return bad || cb.error;
}

int main(void) {
	@autoreleasepool {
		if (!dlopen("/System/Library/Frameworks/MetalPerformanceShaders.framework/MetalPerformanceShaders", RTLD_NOW)) { NSLog(@"%s", dlerror()); return 2; }
		d = MTLCreateSystemDefaultDevice();
		queue = [d newCommandQueue];
		BOOL (*supports)(id) = (BOOL (*)(id))dlsym(RTLD_DEFAULT, "MPSSupportsMTLDevice");
		printf("MPSSupportsMTLDevice: %d\n", supports ? supports(d) : -1);
		Class integral = objc_getClass("MPSImageIntegral"), blur = objc_getClass("MPSImageGaussianBlur");
		static const int sizes[][2] = { { 256, 256 }, { 240, 135 }, { 64, 64 }, { 33, 17 } };
		static const float sigmas[] = { 1, 2.5, 8, 20 };
		int failed = 0, n = 0;
		for (int s = 0; s < 4; s++) {
			const int w = sizes[s][0], h = sizes[s][1];
			uint32_t r = 1;
			for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < 4; k++) {
				r = r * 1103515245 + 12345;
				in[y][x][k] = k == 3 ? 255 : (x * (k + 1) * 255 / w / 3 + y * 120 / h + (r >> 16) % 48) & 255;
			}
			for (int y = 0; y < h; y++) for (int k = 0; k < 4; k++) {
				double row = 0;
				for (int x = 0; x < w; x++) {
					row += in[y][x][k] / 255.;
					want[y][x][k] = row + (y ? want[y - 1][x][k] : 0);
				}
			}
			failed += run("sum", [[integral alloc] initWithDevice:d], w, h, 0.0002, true, false), n++;
			for (int q = 0; q < 4; q++) {
				const float sg = sigmas[q];
				const int R = ceilf(sg * 4);
				static double g[200];
				double all = 0;                         // Apple's weights are the curve's area over each pixel
				for (int i = -R; i <= R; i++) all += g[i + R] = erf((i + .5) / (sg * sqrt(2))) - erf((i - .5) / (sg * sqrt(2)));
				for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < 4; k++) {
					double v = 0;
					for (int i = -R; i <= R; i++) v += g[i + R] * in[y][clampi(x + i, w)][k];
					tmp[y][x][k] = v / all / 255;
				}
				for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < 4; k++) {
					double v = 0;
					for (int i = -R; i <= R; i++) v += g[i + R] * tmp[clampi(y + i, h)][x][k];
					want[y][x][k] = v / all;
				}
				id f = [[blur alloc] initWithDevice:d sigma:sg];
				[f setEdgeMode:1];                      // the picture's edge goes on for ever
				char what[32];
				snprintf(what, sizeof what, "blur %.1f", sg);
				failed += run(what, f, w, h, 0.006, false, false), n++;
			}
		}
		// One white pixel: what the blur makes of it is the blur itself. In half floats: the GPU cannot take a mean of 32-bit
		// floats between two pixels, which Apple's blur counts on, so a picture of those comes out moved by some pixels.
		for (int q = 0; q < 4; q++) {
			enum { N = 255, M = 127 };
			const float sg = sigmas[q] * sqrtf(2);
			memset(fine, 0, sizeof fine);
			for (int k = 0; k < 4; k++) fine[M][M][k] = 1;
			for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) for (int k = 0; k < 4; k++)
				want[y][x][k] = (erf((x - M + .5) / sg) - erf((x - M - .5) / sg)) * (erf((y - M + .5) / sg) - erf((y - M - .5) / sg)) / 4;
			id f = [[blur alloc] initWithDevice:d sigma:sigmas[q]];
			[f setEdgeMode:1];
			char what[40];
			snprintf(what, sizeof what, "one pixel, blur %.1f", sigmas[q]);
			failed += run(what, f, N, N, 0.0005, false, true), n++;
		}
		printf("filters: %d cases, %d failed\n", n, failed);
		return failed ? 1 : 0;
	}
}
