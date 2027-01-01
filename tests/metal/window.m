// SPDX-License-Identifier: BSD-2-Clause
// A program that draws into its own window with Metal (CAMetalLayer), as games do: cubes with a texture, light and depth.
// With kern.macgpu=2 only; needs the session of the user at the screen. Says how many pictures it made per second.
//   window [SECONDS]
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <math.h>

typedef struct { double x, y, w, h; } rect;
typedef struct { double w, h; } size;
@interface NSObject (PIEWindow)
+ (id)sharedApplication;
+ (id)layer;
+ (id)dateWithTimeIntervalSinceNow:(double)s;
- (void)setActivationPolicy:(long)p;
- (void)finishLaunching;
- (void)activateIgnoringOtherApps:(BOOL)y;
- (id)nextEventMatchingMask:(unsigned long long)m untilDate:(id)d inMode:(NSString *)mode dequeue:(BOOL)y;
- (void)sendEvent:(id)e;
- (id)initWithContentRect:(rect)r styleMask:(unsigned long)m backing:(unsigned long)b defer:(BOOL)y;
- (void)setTitle:(NSString *)t;
- (void)center;
- (id)contentView;
- (void)setWantsLayer:(BOOL)y;
- (void)setLayer:(id)l;
- (void)makeKeyAndOrderFront:(id)s;
- (BOOL)isVisible;
- (void)setDevice:(id)d;
- (void)setPixelFormat:(NSUInteger)f;
- (void)setDrawableSize:(size)s;
- (id)nextDrawable;
- (id<MTLTexture>)texture;
- (void)presentDrawable:(id)d;
@end

enum { W = 800, H = 500, Cubes = 5 };
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\n"
     "struct V { float4 at [[position]]; float2 uv; float3 normal; float3 tint; };\n"
     "struct U { float4x4 to[5]; float4 turn[5]; };\n"
     "vertex V cube(uint i [[vertex_id]], uint n [[instance_id]], constant U &u [[buffer(0)]]) {\n"
     " const uint corner[6] = {0, 1, 2, 2, 1, 3}; uint f = i / 6, k = corner[i % 6]; float2 q = float2(k & 1, k >> 1);\n"
     " float3 a = float3(q * 2 - 1, 1), m = float3(0, 0, 1); if (f & 1) { a.xz = -a.xz; m = -m; }\n"
     " if (f / 2 == 1) { a = a.zxy; m = m.zxy; } if (f / 2 == 2) { a = a.yzx; m = m.yzx; }\n"
     " V v; v.at = u.to[n] * float4(a, 1); float s = u.turn[n].x, c = u.turn[n].y;\n"
     " v.normal = float3(c * m.x + s * m.z, m.y, c * m.z - s * m.x); v.uv = q; v.tint = .7 + .3 * cos(float3(0, 2, 4) + n * 1.3); return v; }\n"
     "fragment float4 lit(V v [[stage_in]]) { float2 c = v.uv - .5; float r = length(c);\n"
     " float ring = smoothstep(.02, .0, abs(r - .33) - .06), dot1 = smoothstep(.01, .0, r - .13), edge = step(.47, max(abs(c.x), abs(c.y)));\n"
     " float3 col = mix(mix(float3(.93, .95, 1.), float3(.77, .07, .29), max(ring, dot1)), float3(.2), edge);\n"
     " float l = .3 + .7 * saturate(dot(normalize(v.normal), normalize(float3(-.4, .7, .8)))); return float4(col * v.tint * l, 1); }\n";

struct uniforms { float to[Cubes][16], turn[Cubes][4]; };
static void place(struct uniforms *u, float t) {
	for (int n = 0; n < Cubes; n++) {
		float a = t * 1.3f + n * .8f, s = sinf(a), c = cosf(a), big = .72f, x = (n - 2) * 1.9f, y = .5f * sinf(n * 1.7f + t), z = -7.f - (n & 1) * 2.f;
		float f = 1.7f, st = sinf(.35f), ct = cosf(.35f), near = .5f, far = 40.f;
		float r[3][3] = {{c, 0, s}, {st * s, ct, -st * c}, {-ct * s, st, ct * c}};
		for (int j = 0; j < 4; j++) {              // columns
			float v[4] = {0, 0, 0, j == 3};
			for (int i = 0; i < 3; i++) v[i] = j < 3 ? r[i][j] * big : (float[]){x, y, z}[i];
			float *o = &u->to[n][4 * j];
			o[0] = v[0] * f * H / W, o[1] = v[1] * f, o[2] = (v[2] * far + v[3] * far * near) / (near - far), o[3] = -v[2];
		}
		u->turn[n][0] = s, u->turn[n][1] = c, u->turn[n][2] = u->turn[n][3] = 0;
	}
}
static double now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; }

int main(int argc, char **argv) {
	@autoreleasepool {
		const double seconds = argc > 1 ? atof(argv[1]) : 10;
		if (!dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_NOW) ||
		    !dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW)) { puts(dlerror()); return 1; }
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		if (!d) { puts("window: no GPU for this program"); return 1; }
		NSError *e = nil;
		id<MTLCommandQueue> queue = [d newCommandQueue];
		id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
		MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
		p.vertexFunction = [lib newFunctionWithName:@"cube"];
		p.fragmentFunction = [lib newFunctionWithName:@"lit"];
		p.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
		p.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
		id<MTLRenderPipelineState> lit = [d newRenderPipelineStateWithDescriptor:p error:&e];
		MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
		dd.depthCompareFunction = MTLCompareFunctionLess;
		dd.depthWriteEnabled = YES;
		id<MTLDepthStencilState> nearest = [d newDepthStencilStateWithDescriptor:dd];
		MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:W height:H mipmapped:NO];
		t.storageMode = MTLStorageModePrivate;
		t.usage = MTLTextureUsageRenderTarget;
		id<MTLTexture> depth = [d newTextureWithDescriptor:t];
		if (!lit || !nearest || !depth) { NSLog(@"FAIL: %@", e); return 1; }

		id app = [objc_getClass("NSApplication") sharedApplication];
		[app setActivationPolicy:0];
		[app finishLaunching];
		id win = [[objc_getClass("NSWindow") alloc] initWithContentRect:(rect){0, 0, W, H} styleMask:1 | 2 | 4 backing:2 defer:NO];
		[win setTitle:@"Metal"];
		[win center];
		id layer = [objc_getClass("CAMetalLayer") layer], view = [win contentView];
		[layer setDevice:d];
		[layer setPixelFormat:MTLPixelFormatBGRA8Unorm];
		[layer setDrawableSize:(size){W, H}];
		[view setLayer:layer];
		[view setWantsLayer:YES];
		[win makeKeyAndOrderFront:nil];
		[app activateIgnoringOtherApps:YES];

		const double begin = now();
		double last = begin;
		int frames = 0, none = 0, failed = 0, all = 0;
		id<MTLCommandBuffer> before = nil;
		while (now() - begin < seconds) @autoreleasepool {
			for (id ev; (ev = [app nextEventMatchingMask:~0ull untilDate:nil inMode:@"kCFRunLoopDefaultMode" dequeue:YES]);) [app sendEvent:ev];
			if (![win isVisible]) break;
			id drawable = [layer nextDrawable];
			if (!drawable) { none++; continue; }
			struct uniforms u;
			place(&u, now() - begin);
			MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
			pass.colorAttachments[0].texture = [drawable texture];
			pass.colorAttachments[0].loadAction = MTLLoadActionClear;
			pass.colorAttachments[0].storeAction = MTLStoreActionStore;
			pass.colorAttachments[0].clearColor = MTLClearColorMake(.10, .13, .30, 1);
			pass.depthAttachment.texture = depth;
			pass.depthAttachment.loadAction = MTLLoadActionClear;
			pass.depthAttachment.storeAction = MTLStoreActionDontCare;
			pass.depthAttachment.clearDepth = 1;
			id<MTLCommandBuffer> cb = [queue commandBuffer];
			id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:pass];
			[r setRenderPipelineState:lit];
			[r setDepthStencilState:nearest];
			[r setVertexBytes:&u length:sizeof(u) atIndex:0];
			[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:36 instanceCount:Cubes];
			[r endEncoding];
			[(id)cb presentDrawable:drawable];
			[cb commit];
			if (before && before.status == MTLCommandBufferStatusError) { if (!failed++) NSLog(@"FAIL: %@", before.error); }
			before = cb;
			frames++, all++;
			if (now() - last >= 2) {
				printf("%.1f pictures per second\n", frames / (now() - last));
				fflush(stdout);
				last = now(), frames = 0;
			}
		}
		[before waitUntilCompleted];
		printf("window: %d pictures in %.1f s, %d times no drawable, %d failed\n", all, now() - begin, none, failed);
		return failed || !all;
	}
}
