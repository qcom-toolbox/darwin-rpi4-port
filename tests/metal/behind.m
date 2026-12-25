// SPDX-License-Identifier: BSD-2-Clause
// Programs that use what is behind them, as XNU's translucent text and glass do: reading the pixel they draw onto
// ([[color(0)]]) and copying the picture with a compute program. Every case has one right colour.
//   behind
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>

enum { W = 192, H = 128 };
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\n"
     "struct V { float4 at [[position]]; };\n"
     "vertex V cover(uint i [[vertex_id]]) { return { float4(i == 1 ? 3 : -1, i == 2 ? 3 : -1, 0, 1) }; }\n"
     "fragment float4 plain(constant float4 &c [[buffer(0)]]) { return c; }\n"
     "fragment float4 turn(float4 d [[color(0)]]) { return float4(1 - d.rgb, d.a); }\n"
     "fragment half4 turnhalf(half4 d [[color(0)]]) { return half4(1 - d.rgb, d.a); }\n"
     "fragment float4 turntex(V v [[stage_in]], texture2d<float> t [[texture(0)]]) { float4 d = t.read(uint2(v.at.xy)); return float4(1 - d.rgb, d.a); }\n"
     "fragment float4 show(V v [[stage_in]], texture2d<float> t [[texture(0)]]) { return t.read(uint2(v.at.xy)); }\n"
     "kernel void copy(texture2d<half> a [[texture(0)]], texture2d<half, access::write> b [[texture(1)]], uint2 p [[thread_position_in_grid]]) {\n"
     " half4 d = a.read(p); b.write(half4(1 - d.rgb, d.a), p); }\n";

static id<MTLDevice> d;
static id<MTLCommandQueue> queue;
static id<MTLLibrary> lib;
static id<MTLTexture> seen;

static id<MTLRenderPipelineState> pipeline(NSString *f, NSUInteger format) {
	MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
	p.vertexFunction = [lib newFunctionWithName:@"cover"];
	p.fragmentFunction = [lib newFunctionWithName:f];
	p.colorAttachments[0].pixelFormat = format;
	NSError *e = nil;
	id<MTLRenderPipelineState> s = [d newRenderPipelineStateWithDescriptor:p error:&e];
	if (!s) NSLog(@"FAIL: pipeline %@ for format %lu: %@", f, (unsigned long)format, e);
	return s;
}

static id<MTLTexture> texture(NSUInteger f, MTLStorageMode mode, MTLTextureUsage use) {
	MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:W height:H mipmapped:NO];
	t.storageMode = mode;
	t.usage = use;
	return [d newTextureWithDescriptor:t];
}

static id<MTLRenderCommandEncoder> onto(id<MTLCommandBuffer> cb, id<MTLTexture> t, MTLLoadAction load, MTLClearColor c) {
	MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
	p.colorAttachments[0].texture = t;
	p.colorAttachments[0].loadAction = load;
	p.colorAttachments[0].storeAction = MTLStoreActionStore;
	p.colorAttachments[0].clearColor = c;
	return [cb renderCommandEncoderWithDescriptor:p];
}

static void draw(id<MTLRenderCommandEncoder> r, id<MTLRenderPipelineState> s) {
	[r setRenderPipelineState:s];
	[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
}

// Shows the texture in a plain one and compares: the left half turned (1 - colour), the right half as it was.
static int check(const char *what, id<MTLCommandBuffer> cb, id<MTLTexture> t, const float *c, bool all) {
	bool xr = t.pixelFormat == 554;                 // no program can read this one here: its words, straight
	if (!xr) {
		id<MTLRenderCommandEncoder> r = onto(cb, seen, MTLLoadActionDontCare, MTLClearColorMake(0, 0, 0, 0));
		[r setFragmentTexture:t atIndex:0];
		draw(r, pipeline(@"show", MTLPixelFormatRGBA8Unorm));
		[r endEncoding];
	}
	[cb commit];
	[cb waitUntilCompleted];
	static uint8_t px[H][W][4];
	[xr ? t : seen getBytes:px bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
	for (int y = 0; xr && y < H; y++) for (int x = 0; x < W; x++) {
		uint32_t w;
		memcpy(&w, px[y][x], 4);
		for (int k = 0; k < 3; k++) px[y][x][k] = fminf(fmaxf(((int)(w >> (20 - 10 * k) & 1023) - 384) / 2.f, 0), 255);
	}
	int wrong[2] = {0, 0};
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 3; k++) {
		int left = all || x < W / 2;
		float want = 255 * (left ? 1 - c[k] : c[k]);
		if (px[y][x][k] < want - 4 || px[y][x][k] > want + 4) { wrong[!left]++; break; }
	}
	bool bad = wrong[0] || wrong[1] || cb.status != MTLCommandBufferStatusCompleted;
	printf("%s: %s; left %d %d %d %d, right %d %d %d %d%s\n", bad ? "FAIL" : "PASS", what, px[5][5][0], px[5][5][1], px[5][5][2], px[5][5][3],
		px[5][W - 5][0], px[5][W - 5][1], px[5][W - 5][2], px[5][W - 5][3], cb.status == MTLCommandBufferStatusCompleted ? "" : ", GPU ERROR");
	static int said;
	if (cb.error && said++ < 4) NSLog(@"  %@", cb.error);
	return bad;
}

int main(void) {
	@autoreleasepool {
		d = MTLCreateSystemDefaultDevice();
		queue = [d newCommandQueue];
		NSError *e = nil;
		lib = [d newLibraryWithSource:source options:nil error:&e];
		if (!lib) { NSLog(@"FAIL: library: %@", e); return 1; }
		seen = texture(MTLPixelFormatRGBA8Unorm, MTLStorageModeShared, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
		const NSUInteger formats[] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatBGRA8Unorm_sRGB,
			90 /* RGB10A2 */, MTLPixelFormatRGBA16Float, 554 /* BGR10_XR */};
		const char *names[] = {"RGBA8", "BGRA8", "RGBA8_sRGB", "BGRA8_sRGB", "RGB10A2", "RGBA16F", "BGR10_XR"}, *programs[] = {"turn", "turnhalf", "turntex"};
		const float c[4] = {.2f, .4f, .6f, 1};
		const MTLClearColor clear = {.2, .4, .6, 1}, none = {0, 0, 0, 0};
		int failed = 0, n = 0;
		char what[160];
		for (int f = 0; f < 7; f++) for (int tiled = 0; tiled < (f < 6 ? 2 : 1); tiled++) @autoreleasepool {
			id<MTLTexture> t = texture(formats[f], tiled ? MTLStorageModePrivate : MTLStorageModeShared,
				MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget | (f < 2 ? MTLTextureUsageShaderWrite : 0));
			id<MTLRenderPipelineState> plain = pipeline(@"plain", formats[f]);
			for (int p = 0; p < (f < 6 ? 3 : 2); p++) for (int way = p == 2 ? 2 : 0; way < 3; way++) {
				id<MTLRenderPipelineState> turn = pipeline(@(programs[p]), formats[f]);
				if (!t || !plain || !turn) { failed++; continue; }
				id<MTLCommandBuffer> cb = [queue commandBuffer];
				id<MTLRenderCommandEncoder> r = onto(cb, t, MTLLoadActionClear, way ? none : clear);
				if (way) { [r setFragmentBytes:c length:16 atIndex:0]; draw(r, plain); }
				if (way == 2) { [r endEncoding]; r = onto(cb, t, MTLLoadActionLoad, none); }
				if (p == 2) [r setFragmentTexture:t atIndex:0];
				[r setScissorRect:(MTLScissorRect){0, 0, W / 2, H}];
				draw(r, turn);
				[r endEncoding];
				snprintf(what, sizeof(what), "%s %s, %s, behind it: %s", names[f], tiled ? "private" : "shared", programs[p],
					(const char *[]){"cleared", "drawn", "drawn in the pass before"}[way]);
				failed += check(what, cb, t, c, false);
				n++;
			}
			if (f == 6) continue;
			id<MTLComputePipelineState> copy = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"copy"] error:&e];
			id<MTLTexture> to = texture(MTLPixelFormatRGBA16Float, MTLStorageModePrivate, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
			if (!copy || !to || !plain) { failed++; continue; }
			id<MTLCommandBuffer> cb = [queue commandBuffer];
			id<MTLRenderCommandEncoder> r = onto(cb, t, MTLLoadActionClear, none);
			[r setFragmentBytes:c length:16 atIndex:0];
			draw(r, plain);
			[r endEncoding];
			id<MTLComputeCommandEncoder> k = [cb computeCommandEncoder];
			[k setComputePipelineState:copy];
			[k setTexture:t atIndex:0];
			[k setTexture:to atIndex:1];
			[k dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[k endEncoding];
			snprintf(what, sizeof(what), "%s %s, copied by a compute program", names[f], tiled ? "private" : "shared");
			failed += check(what, cb, to, c, true);
			n++;
		}
		printf("behind: %d cases, %d failed\n", n, failed);
		return failed != 0;
	}
}
