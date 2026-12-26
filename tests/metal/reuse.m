// SPDX-License-Identifier: BSD-2-Clause
// The plug-in uses GPU memory again that a program gave back. What must hold: new memory is empty, for the CPU and for
// the GPU; and what a job that is still under way reads or writes does not change when its owner is gone.
//   reuse            checks, then what making and dropping a picture costs
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <mach/mach_time.h>
#include <string.h>
static id<MTLDevice> d;
static id<MTLCommandQueue> queue;
static id<MTLRenderPipelineState> copy;
static int failed, checks;
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\nstruct V { float4 at [[position]]; };\n"
     "vertex V whole(uint i [[vertex_id]]) { return { float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1) }; }\n"
     "fragment float4 same(V v [[stage_in]], texture2d<float> t [[texture(0)]]) { return t.read(uint2(v.at.xy)); }\n";
static double ms(void) { static mach_timebase_info_data_t t; if (!t.denom) mach_timebase_info(&t); return (double)mach_absolute_time() * t.numer / t.denom / 1e6; }
static void check(int ok, NSString *what) { checks++; if (!ok) { failed++; NSLog(@"FAIL: %@", what); } }
static id<MTLTexture> picture(int w, int h)
{
	MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
	t.storageMode = MTLStorageModeShared;
	t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
	return [d newTextureWithDescriptor:t];
}
static void fill(id<MTLTexture> t, uint32_t colour)
{
	int w = (int)t.width, h = (int)t.height;
	uint32_t *p = malloc(w * h * 4);
	for (int i = 0; i < w * h; i++) p[i] = colour;
	[t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:p bytesPerRow:w * 4];
	free(p);
}
static int wrong(id<MTLTexture> t, uint32_t colour)             // pixels that are not of this colour
{
	int w = (int)t.width, h = (int)t.height, n = 0;
	uint32_t *p = malloc(w * h * 4);
	[t getBytes:p bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
	for (int i = 0; i < w * h; i++) n += p[i] != colour;
	free(p);
	return n;
}
static id<MTLCommandBuffer> draw(id<MTLTexture> from, id<MTLTexture> to)
{
	id<MTLCommandBuffer> c = [queue commandBuffer];
	MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
	p.colorAttachments[0].texture = to;
	p.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	p.colorAttachments[0].storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:p];
	[e setRenderPipelineState:copy];
	[e setFragmentTexture:from atIndex:0];
	[e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[e endEncoding];
	[c commit];
	return c;
}
int main(void)
{
	@autoreleasepool {
		d = MTLCreateSystemDefaultDevice();
		queue = [d newCommandQueue];
		NSError *e = nil;
		id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
		MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
		p.vertexFunction = [lib newFunctionWithName:@"whole"];
		p.fragmentFunction = [lib newFunctionWithName:@"same"];
		p.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
		copy = lib ? [d newRenderPipelineStateWithDescriptor:p error:&e] : nil;
		if (!copy) { NSLog(@"FAIL: %@", e); return 1; }
		static const int sizes[][2] = {{36, 12}, {64, 64}, {100, 37}, {300, 200}, {640, 480}, {1920, 1080}};
		id<MTLTexture> keep[12];
		for (int s = 0; s < 6; s++) for (int round = 0; round < (s == 5 ? 4 : 12); round++) @autoreleasepool {
			const int w = sizes[s][0], h = sizes[s][1];
			const uint32_t colour = 0xff000000u | (uint32_t)(round * 7919 + s * 104729 + 1);
			// new pictures are empty: one read by the CPU, one by the GPU
			id<MTLTexture> a = picture(w, h), b = picture(w, h), seen = picture(w, h);
			check(!wrong(a, 0), [NSString stringWithFormat:@"%dx%d, %d: old pixels for the CPU", w, h, round]);
			[draw(b, seen) waitUntilCompleted];
			check(!wrong(seen, 0), [NSString stringWithFormat:@"%dx%d, %d: old pixels for the GPU", w, h, round]);
			// a picture that is drawn from and dropped at once; others of the same size are made and filled right after
			id<MTLTexture> from = picture(w, h), to = picture(w, h);
			fill(from, colour);
			id<MTLCommandBuffer> c = draw(from, to);
			from = nil;
			for (int i = 0; i < 3; i++) { keep[i] = picture(w, h); fill(keep[i], 0xffffffffu); }
			[c waitUntilCompleted];
			check(!wrong(to, colour), [NSString stringWithFormat:@"%dx%d, %d: the job saw a later picture", w, h, round]);
			for (int i = 0; i < 3; i++) check(!wrong(keep[i], 0xffffffffu), [NSString stringWithFormat:@"%dx%d, %d: a job wrote to a later picture", w, h, round]);
			// one that is drawn to and dropped at once
			fill(b, colour);
			id<MTLTexture> gone = picture(w, h);
			c = draw(b, gone);
			gone = nil;
			id<MTLTexture> next = picture(w, h);
			fill(next, 0xff00ff00u);
			[c waitUntilCompleted];
			check(!wrong(next, 0xff00ff00u), [NSString stringWithFormat:@"%dx%d, %d: a dropped target was still written", w, h, round]);
			for (int i = 0; i < 3; i++) keep[i] = nil;
		}
		// buffers as well
		for (int round = 0; round < 40; round++) @autoreleasepool {
			const NSUInteger n = 4096u << round % 6;
			id<MTLBuffer> b = [d newBufferWithLength:n options:MTLResourceStorageModeShared];
			NSUInteger bad = 0;
			for (NSUInteger i = 0; i < n; i++) bad += ((uint8_t *)b.contents)[i] != 0;
			check(!bad, [NSString stringWithFormat:@"buffer of %lu bytes: %lu old bytes", (unsigned long)n, (unsigned long)bad]);
			memset(b.contents, 0xaa, n);
		}
		for (int s = 0; s < 6; s++) {
			const int n = s == 5 ? 20 : 100;
			double t = ms();
			for (int i = 0; i < n; i++) @autoreleasepool { (void)picture(sizes[s][0], sizes[s][1]); }
			NSLog(@"%4dx%-4d made and dropped: %7.3f ms", sizes[s][0], sizes[s][1], (ms() - t) / n);
		}
		NSLog(@"%@: %d of %d checks failed", failed ? @"FAIL" : @"PASS", failed, checks);
	}
	return failed != 0;
}
