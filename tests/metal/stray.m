// SPDX-License-Identifier: BSD-2-Clause
// Vertex programs that fetch their vertices themselves, by number, as XNU's window drawing does. The GPU runs 16 vertices
// at a time; with fewer, the places left over may hold numbers of an earlier draw. Their reads can go past the end of the
// buffer. Nobody uses what they read, but the job must not be lost for it.
//   stray
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <string.h>

enum { W = 640, H = 480, SIDE = 40, BYTES = 65536, STEP = 48, ALL = BYTES / STEP };
struct vertex { float at[4], colour[4], more[4]; };
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\n"
     "struct P { float4 at, colour, more; };\nstruct V { float4 at [[position]]; float4 colour; };\n"
     "vertex V fetch(uint i [[vertex_id]], constant P *p [[buffer(0)]]) { return { p[i].at, p[i].colour + p[i].more }; }\n"
     "fragment float4 plain(V v [[stage_in]]) { return v.colour; }\n";

int main(void) {
	@autoreleasepool {
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		id<MTLCommandQueue> queue = [d newCommandQueue];
		NSError *e = nil;
		id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
		MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
		p.vertexFunction = [lib newFunctionWithName:@"fetch"];
		p.fragmentFunction = [lib newFunctionWithName:@"plain"];
		p.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
		id<MTLRenderPipelineState> s = lib ? [d newRenderPipelineStateWithDescriptor:p error:&e] : nil;
		MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
		t.storageMode = MTLStorageModeShared;
		t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
		id<MTLTexture> to = [d newTextureWithDescriptor:t];
		if (!s || !to) { NSLog(@"FAIL: %@", e); return 1; }
		int failed = 0, n = 0;
		for (int many = 0; many < 2; many++) for (int draws = 1; draws <= 64; draws *= 4) for (int left = 6; left <= 30; left += 24) @autoreleasepool {
			// 'left' vertices at the very end of a buffer of their own, before each of these draws perhaps one with very many
			id<MTLBuffer> kept[64];
			id<MTLBuffer> big = [d newBufferWithLength:BYTES options:MTLResourceStorageModeShared];
			memset(big.contents, 0, BYTES);         // triangles without a size: they are run, but draw nothing
			for (int i = 0; i < ALL; i++) ((struct vertex *)big.contents)[i].at[3] = 1;
			id<MTLCommandBuffer> cb = [queue commandBuffer];
			MTLRenderPassDescriptor *r = [MTLRenderPassDescriptor renderPassDescriptor];
			r.colorAttachments[0].texture = to;
			r.colorAttachments[0].loadAction = MTLLoadActionClear;
			r.colorAttachments[0].storeAction = MTLStoreActionStore;
			id<MTLRenderCommandEncoder> c = [cb renderCommandEncoderWithDescriptor:r];
			[c setRenderPipelineState:s];
			for (int k = 0; k < draws; k++) {
				id<MTLBuffer> b = [d newBufferWithLength:BYTES options:MTLResourceStorageModeShared];
				kept[k] = b;
				const NSUInteger from = BYTES - left * STEP;
				struct vertex *v = (struct vertex *)((char *)b.contents + from);
				float x = k % (W / SIDE) * SIDE, y = k / (W / SIDE) * SIDE;
				for (int i = 0; i < left; i++) {
					static const int corner[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
					v[i] = (struct vertex){{(x + corner[i % 6][0] * SIDE) / W * 2 - 1, 1 - (y + corner[i % 6][1] * SIDE) / H * 2, 0, 1},
						{(k % 5 + 1) / 5.f, .2f, (k % 3 + 1) / 3.f, 1}, {0, .4f, 0, 0}};
				}
				if (many) {
					[c setVertexBuffer:big offset:0 atIndex:0];
					[c drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:ALL];
				}
				[c setVertexBuffer:b offset:from atIndex:0];
				[c drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:left];
			}
			[c endEncoding];
			[cb commit];
			[cb waitUntilCompleted];
			static uint8_t px[H][W][4];
			[to getBytes:px bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
			int wrong = 0;
			for (int k = 0; k < draws; k++) {
				const uint8_t *q = px[k / (W / SIDE) * SIDE + SIDE / 2][k % (W / SIDE) * SIDE + SIDE / 2];
				const int want[3] = {255 * (k % 3 + 1) / 3, 153, 255 * (k % 5 + 1) / 5};
				for (int j = 0; j < 3; j++) if (q[j] < want[j] - 3 || q[j] > want[j] + 3) { wrong++; break; }
			}
			bool ok = cb.status == MTLCommandBufferStatusCompleted;
			printf("%s: %d draws of %d vertices at the end of their buffers%s: %d squares wrong%s\n", wrong || !ok ? "FAIL" : "PASS", draws, left,
				many ? ", after draws of 1365" : "", wrong, ok ? "" : ", GPU ERROR");
			static int said;
			if (cb.error && said++ < 3) NSLog(@"  %@", cb.error);
			failed += wrong || !ok;
			n++;
		}
		printf("stray: %d cases, %d failed\n", n, failed);
		return failed != 0;
	}
}
