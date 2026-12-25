// SPDX-License-Identifier: BSD-2-Clause
// A picture with what a desktop needs, through Metal on the Pi's GPU: a texture with mipmaps made by the GPU, cubes with
// depth and light, and a translucent panel with round corners over a blurred copy of what is behind it.
//   picture [FILE.ppm] [FRAMES]      writes the first frame, measures FRAMES more, then each part of it alone
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>

enum { W = 1280, H = 720, T = 256, Cubes = 7 };
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\n"
     "struct V { float4 at [[position]]; float2 uv; float3 normal; float3 tint; };\n"
     "vertex V cover(uint i [[vertex_id]]) { V v; float2 p = float2(i == 1 ? 3 : -1, i == 2 ? 3 : -1);\n"
     " v.at = float4(p, 1, 1); v.uv = float2(p.x, -p.y) * .5 + .5; v.normal = 0; v.tint = 0; return v; }\n"
     "fragment float4 tile(V v [[stage_in]]) { float2 c = v.uv - .5; float r = length(c);\n"
     " float ring = smoothstep(.02, .0, abs(r - .33) - .06), dot = smoothstep(.01, .0, r - .13);\n"
     " float edge = step(.47, max(abs(c.x), abs(c.y)));\n"
     " float3 col = mix(float3(.93, .95, 1.), float3(.77, .07, .29), max(ring, dot)); return float4(mix(col, float3(.2), edge), 1); }\n"
     "fragment float4 sky(V v [[stage_in]]) { float w = sin(v.uv.x * 7 + v.uv.y * 3) * .08;\n"
     " return float4(mix(float3(.16, .33, .78), float3(.98, .55, .32), saturate(v.uv.y + w)), 1); }\n"
     "struct U { float4x4 to[7]; float4 turn[7]; };\n"
     "vertex V cube(uint i [[vertex_id]], uint n [[instance_id]], constant U &u [[buffer(0)]]) {\n"
     " const uint corner[6] = {0, 1, 2, 2, 1, 3}; uint f = i / 6, k = corner[i % 6]; float2 q = float2(k & 1, k >> 1);\n"
     " float3 a = float3(q * 2 - 1, 1), m = float3(0, 0, 1); if (f & 1) { a.xz = -a.xz; m = -m; }\n"
     " if (f / 2 == 1) { a = a.zxy; m = m.zxy; } if (f / 2 == 2) { a = a.yzx; m = m.yzx; }\n"
     " V v; v.at = u.to[n] * float4(a, 1); float s = u.turn[n].x, c = u.turn[n].y;\n"
     " v.normal = float3(c * m.x + s * m.z, m.y, c * m.z - s * m.x); v.uv = q; v.tint = .75 + .25 * cos(float3(0, 2, 4) + n); return v; }\n"
     "fragment float4 lit(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {\n"
     " float l = .3 + .7 * saturate(dot(normalize(v.normal), normalize(float3(-.4, .7, .8)))); return float4(t.sample(s, v.uv).rgb * v.tint * l, 1); }\n"
     "kernel void blur(texture2d<float> from [[texture(0)]], texture2d<float, access::write> to [[texture(1)]],\n"
     " constant int2 &step [[buffer(0)]], uint2 p [[thread_position_in_grid]]) { float4 sum = 0; float all = 0; int2 end = int2(from.get_width(), from.get_height()) - 1;\n"
     " for (int i = -12; i <= 12; i++) { float w = exp(-float(i * i) / 60.); sum += w * from.read(uint2(clamp(int2(p) + step * i, int2(0), end))); all += w; }\n"
     " to.write(sum / all, p); }\n"
     "fragment float4 panel(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) {\n"
     " float2 size = float2(1280, 720), p = v.uv * size - float2(640, 400), q = abs(p) - float2(420, 70) + 34; float d = length(max(q, 0)) - 34;\n"
     " float in = smoothstep(.7, -.7, d), shade = .35 * exp(-max(d, 0.) / 14.); float3 c = mix(t.sample(s, v.uv).rgb, float3(1), .35);\n"
     " c = mix(c, float3(1), .5 * smoothstep(-2.5, -.5, d)); return float4(c * in, max(in, shade * (1 - in) + in)); }\n";

static id<MTLRenderPipelineState> pipeline(id<MTLDevice> d, id<MTLLibrary> lib, NSString *v, NSString *f, bool depth, bool blend) {
	MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
	p.vertexFunction = [lib newFunctionWithName:v];
	p.fragmentFunction = [lib newFunctionWithName:f];
	MTLRenderPipelineColorAttachmentDescriptor *c = p.colorAttachments[0];
	c.pixelFormat = MTLPixelFormatRGBA8Unorm;
	if (depth) p.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
	if (blend) {
		c.blendingEnabled = YES;
		c.sourceRGBBlendFactor = c.sourceAlphaBlendFactor = MTLBlendFactorOne;
		c.destinationRGBBlendFactor = c.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
	}
	NSError *e = nil;
	id<MTLRenderPipelineState> s = [d newRenderPipelineStateWithDescriptor:p error:&e];
	if (!s) NSLog(@"FAIL: pipeline %@: %@", f, e);
	return s;
}

static id<MTLTexture> texture(id<MTLDevice> d, MTLPixelFormat f, NSUInteger w, NSUInteger h, bool mips, MTLStorageMode mode, MTLTextureUsage usage) {
	MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:mips];
	t.storageMode = mode;
	t.usage = usage;
	return [d newTextureWithDescriptor:t];
}

static MTLRenderPassDescriptor *onto(id<MTLTexture> t, MTLLoadAction load) {
	MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
	p.colorAttachments[0].texture = t;
	p.colorAttachments[0].loadAction = load;
	p.colorAttachments[0].storeAction = MTLStoreActionStore;
	return p;
}

struct uniforms { float to[Cubes][16], turn[Cubes][4]; };
static void place(struct uniforms *u, float t) {
	for (int n = 0; n < Cubes; n++) {
		float a = t + n * .8f, s = sinf(a), c = cosf(a), size = .62f, x = (n - 3) * 1.9f, y = .5f + .5f * sinf(n * 1.7f + t), z = -8.f - (n & 1) * 2.f;
		float f = 1.7f, tilt = .35f, st = sinf(tilt), ct = cosf(tilt), near = .5f, far = 40.f;
		float r[3][3] = {{c, 0, s}, {st * s, ct, -st * c}, {-ct * s, st, ct * c}};
		for (int j = 0; j < 4; j++) {              // columns
			float v[4] = {0, 0, 0, j == 3};
			for (int i = 0; i < 3; i++) v[i] = j < 3 ? r[i][j] * size : (float[]){x, y, z}[i];
			float *o = &u->to[n][4 * j];
			o[0] = v[0] * f * H / W, o[1] = v[1] * f, o[2] = (v[2] * far + v[3] * far * near) / (near - far), o[3] = -v[2];
		}
		u->turn[n][0] = s, u->turn[n][1] = c, u->turn[n][2] = u->turn[n][3] = 0;
	}
}

int main(int argc, char **argv) {
	@autoreleasepool {
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		id<MTLCommandQueue> queue = [d newCommandQueue];
		NSError *e = nil;
		uint64_t start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
		if (!lib) { NSLog(@"FAIL: library: %@", e); return 1; }
		printf("library: %.0f ms\n", (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 1e6);
		id<MTLRenderPipelineState> tile = pipeline(d, lib, @"cover", @"tile", false, false), sky = pipeline(d, lib, @"cover", @"sky", true, false),
			lit = pipeline(d, lib, @"cube", @"lit", true, false), panel = pipeline(d, lib, @"cover", @"panel", false, true);
		id<MTLComputePipelineState> blur = [d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"blur"] error:&e];
		if (!tile || !sky || !lit || !panel || !blur) { NSLog(@"FAIL: %@", e); return 1; }
		const MTLTextureUsage use = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
		id<MTLTexture> face = texture(d, MTLPixelFormatRGBA8Unorm, T, T, true, MTLStorageModePrivate, use),
			screen = texture(d, MTLPixelFormatRGBA8Unorm, W, H, false, MTLStorageModeShared, use),
			depth = texture(d, MTLPixelFormatDepth32Float, W, H, false, MTLStorageModePrivate, MTLTextureUsageRenderTarget),
			half1 = texture(d, MTLPixelFormatRGBA8Unorm, W, H, false, MTLStorageModePrivate, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite),
			half2 = texture(d, MTLPixelFormatRGBA8Unorm, W, H, false, MTLStorageModePrivate, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
		MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
		sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear;
		sd.mipFilter = MTLSamplerMipFilterLinear;
		id<MTLSamplerState> smooth = [d newSamplerStateWithDescriptor:sd];
		MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
		dd.depthCompareFunction = MTLCompareFunctionLess;
		dd.depthWriteEnabled = YES;
		id<MTLDepthStencilState> nearest = [d newDepthStencilStateWithDescriptor:dd];
		if (!face || !screen || !depth || !half1 || !half2 || !smooth || !nearest) { puts("FAIL: a texture or state"); return 1; }
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:onto(face, MTLLoadActionDontCare)];
		[r setRenderPipelineState:tile];
		[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[r endEncoding];
		id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
		[b generateMipmapsForTexture:face];
		[b endEncoding];
		[cb commit];
		int frames = argc > 2 ? atoi(argv[2]) : 60, failed = 0;
		uint64_t encode = 0, gpu = 0;
		uint32_t *pixels = malloc(W * H * 4), first = 0;
		id<MTLCommandBuffer> (^part)(int, float) = ^(int which, float t) {      // 1 cubes, 2 blur, 4 panel
			id<MTLCommandBuffer> cb = [queue commandBuffer];
			struct uniforms u;
			place(&u, t);
			if (which & 1) {
				MTLRenderPassDescriptor *p = onto(screen, MTLLoadActionDontCare);
				p.depthAttachment.texture = depth;
				p.depthAttachment.loadAction = MTLLoadActionClear;
				p.depthAttachment.storeAction = MTLStoreActionDontCare;
				p.depthAttachment.clearDepth = 1;
				id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:p];
				[r setRenderPipelineState:sky];
				[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
				[r setRenderPipelineState:lit];
				[r setDepthStencilState:nearest];
				[r setVertexBytes:&u length:sizeof(u) atIndex:0];
				[r setFragmentTexture:face atIndex:0];
				[r setFragmentSamplerState:smooth atIndex:0];
				[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:36 instanceCount:Cubes];
				[r endEncoding];
			}
			for (int k = 0; k < 2 && which & 2; k++) {
				id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
				int32_t step[2] = {!k, k};
				[c setComputePipelineState:blur];
				[c setTexture:k ? half1 : screen atIndex:0];
				[c setTexture:k ? half2 : half1 atIndex:1];
				[c setBytes:step length:8 atIndex:0];
				[c dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[c endEncoding];
			}
			if (which & 4) {
				id<MTLRenderCommandEncoder> r = [cb renderCommandEncoderWithDescriptor:onto(screen, MTLLoadActionLoad)];
				[r setRenderPipelineState:panel];
				[r setFragmentTexture:half2 atIndex:0];
				[r setFragmentSamplerState:smooth atIndex:0];
				[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
				[r endEncoding];
			}
			[cb commit];
			return cb;
		};
		for (int n = 0; n <= frames + 1; n++) @autoreleasepool {
			if (n == 1) start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
			if (n == frames + 1) gpu = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start;
			uint64_t at = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
			cb = part(7, n == frames + 1 ? 0 : n * .02f);  // the last one is the first again: it has to be the same
			if (n && n <= frames) encode += clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - at;
			[cb waitUntilCompleted];
			if (cb.status != MTLCommandBufferStatusCompleted) { NSLog(@"FAIL: frame %d: %@", n, cb.error); return 2; }
			if (n && n != frames + 1) continue;
			[screen getBytes:pixels bytesPerRow:4 * W fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
			uint32_t sum = 0;
			for (int i = 0; i < W * H; i++) sum = sum * 31 + pixels[i];
			if (!n) first = sum; else failed = sum != first;
			if (n || argc < 2) continue;
			FILE *f = fopen(argv[1], "wb");
			if (!f) continue;
			fprintf(f, "P6\n%d %d\n255\n", W, H);
			for (int i = 0; i < W * H; i++) fwrite(&pixels[i], 3, 1, f);
			fclose(f);
		}
		printf("%s, %dx%d: %d frames, %.2f ms each, %.2f ms of that before the wait\n%s: the first picture again, digest %08x\n", d.name.UTF8String,
			W, H, frames, gpu / 1e6 / frames, encode / 1e6 / frames, failed ? "FAIL" : "PASS", first);
		const char *names[] = {"", "cubes", "blur", "", "panel"};
		for (int which = 1; which < 8; which *= 2) {
			start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
			for (int n = 0; n < 10; n++) @autoreleasepool { [part(which, 0) waitUntilCompleted]; }
			printf("  %s: %.2f ms\n", names[which], (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 1e7);
		}
		return failed;
	}
}
