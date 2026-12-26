// SPDX-License-Identifier: BSD-2-Clause
// Many small pictures in one pass, each with a texture of its own, as WindowServer draws the texts of a window. The GPU
// needs several jobs for such a pass, because one job can only name 64 buffers. The vertices are written shortly before
// each draw, into a buffer that Metal allocates or into memory of the program's own. At last every draw writes its number
// into such memory: what the first jobs wrote must still be there after the last.
//   labels [passes]
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

@protocol Indexed                                // what our small headers leave out
- (void)drawIndexedPrimitives:(NSUInteger)primitive indexCount:(NSUInteger)count indexType:(NSUInteger)type indexBuffer:(id<MTLBuffer>)b
            indexBufferOffset:(NSUInteger)offset;
- (id<MTLBuffer>)newBufferWithBytesNoCopy:(void *)p length:(NSUInteger)n options:(NSUInteger)o deallocator:(id)d;
- (void)setRasterizationEnabled:(BOOL)yes;
- (void)setVertexTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i;
@end
enum { W = 960, H = 640, CW = 80, CH = 40, TW = 68, TH = 24, MOST = 160 };
struct vertex { float at[4], tex[2], spare[2]; uint16_t colour[4]; uint32_t more[2]; };         // 48 bytes, as QuartzCore's
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\n"
     "struct P { packed_float4 at; packed_float2 tex; packed_float2 spare; packed_half4 colour; packed_uint2 more; };\n"
     "struct V { float4 at [[position]]; float2 tex; half4 colour; };\n"
     "vertex V label(uint i [[vertex_id]], constant float4x4 &m [[buffer(0)]], constant P *p [[buffer(1)]]) { return { m * float4(p[i].at), float2(p[i].tex), half4(p[i].colour) }; }\n"
     "struct K { half4 tint; half4 more[31]; };\n"
     "fragment half4 alpha(V v [[stage_in]], constant K &k [[buffer(0)]], texture2d<half> t [[texture(3)]], sampler s [[sampler(3)]]) { return v.colour * k.tint * t.sample(s, v.tex).r; }\n"
     "vertex void mark(uint i [[vertex_id]], constant uint &n [[buffer(0)]], device uint *seen [[buffer(1)]], texture2d<half> t [[texture(3)]]) {\n"
     " seen[n * 3 + i] = n + uint(t.read(uint2(0)).r * 255 + .5h); }\n";

int main(int argc, char **argv) {
	@autoreleasepool {
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		id<MTLCommandQueue> queue = [d newCommandQueue];
		NSError *e = nil;
		id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
		MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
		p.vertexFunction = [lib newFunctionWithName:@"label"];
		p.fragmentFunction = [lib newFunctionWithName:@"alpha"];
		p.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
		p.colorAttachments[0].blendingEnabled = YES;
		p.colorAttachments[0].sourceRGBBlendFactor = p.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
		p.colorAttachments[0].destinationRGBBlendFactor = p.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		id<MTLRenderPipelineState> s = lib ? [d newRenderPipelineStateWithDescriptor:p error:&e] : nil;
		p.vertexFunction = [lib newFunctionWithName:@"mark"];
		p.fragmentFunction = nil;
		[(id<Indexed>)p setRasterizationEnabled:NO];
		id<MTLRenderPipelineState> marks = s ? [d newRenderPipelineStateWithDescriptor:p error:&e] : nil;
		id<MTLSamplerState> smooth = [d newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
		MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
		t.storageMode = MTLStorageModeShared;
		t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
		id<MTLTexture> to = [d newTextureWithDescriptor:t];
		const NSUInteger page = getpagesize(), room = (MOST * (4 * sizeof(struct vertex) + 12) + page - 1) / page * page;
		void *own = NULL;
		uint32_t *seen = NULL;
		if (posix_memalign(&own, page, room) || posix_memalign((void **)&seen, page, page)) return 1;
		id<MTLBuffer> kinds[2];
		kinds[0] = [d newBufferWithLength:room options:MTLResourceStorageModeShared];
		kinds[1] = [(id<Indexed>)d newBufferWithBytesNoCopy:own length:room options:0 deallocator:nil];
		if (!s || !marks || !to || !kinds[0] || !kinds[1] || sizeof(struct vertex) != 48) { NSLog(@"FAIL: %@", e); return 1; }
		static id<MTLTexture> label[MOST];
		for (int i = 0; i < MOST; i++) {
			MTLTextureDescriptor *l = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:TW height:TH mipmapped:NO];
			l.storageMode = MTLStorageModeShared;
			l.usage = MTLTextureUsageShaderRead;
			label[i] = [d newTextureWithDescriptor:l];
			static uint8_t bytes[TW * TH];
			memset(bytes, 95 + i, sizeof(bytes));
			[label[i] replaceRegion:MTLRegionMake2D(0, 0, TW, TH) mipmapLevel:0 withBytes:bytes bytesPerRow:TW];
		}
		const float m[16] = {2.f / W, 0, 0, 0, 0, -2.f / H, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
		uint16_t values[4 * 32];
		for (int i = 0; i < 128; i++) values[i] = 0x3c00;
		const NSUInteger numbers = MOST * 4 * sizeof(struct vertex);     // the indices are behind the vertices
		int failed = 0, n = 0, passes = argc > 1 ? atoi(argv[1]) : 3;
		const int sizes[] = {8, 24, 40, 56, 64, 72, 96, 128, 160};
		for (int kind = 0; kind < 2; kind++) for (int z = 0; z < 9; z++) for (int again = 0; again < passes; again++) @autoreleasepool {
			const int draws = sizes[z];
			id<MTLBuffer> points = kinds[kind];
			memset(points.contents, 0xc7, room);    // what must not be used: vertex number 51143, far outside
			id<MTLCommandBuffer> cb = [queue commandBuffer];
			MTLRenderPassDescriptor *r = [MTLRenderPassDescriptor renderPassDescriptor];
			r.colorAttachments[0].texture = to;
			r.colorAttachments[0].loadAction = MTLLoadActionClear;
			r.colorAttachments[0].storeAction = MTLStoreActionStore;
			id<MTLRenderCommandEncoder> c = [cb renderCommandEncoderWithDescriptor:r];
			[c setRenderPipelineState:s];
			[c setFragmentSamplerState:smooth atIndex:3];
			[c setVertexBuffer:points offset:0 atIndex:1];
			for (int i = 0; i < draws; i++) {
				struct vertex *v = (struct vertex *)points.contents + i * 4;
				for (int k = 0; k < 4; k++) {
					float right = k == 1 || k == 2, low = k > 1;
					v[k] = (struct vertex){{i % (W / CW) * CW + right * TW, i / (W / CW) * CH + low * TH, 0, 1}, {right, low}, {0, 0},
						{0x3c00, 0x3c00, 0x3c00, 0x3c00}, {0, 0}};
				}
				uint16_t *x = (uint16_t *)((char *)points.contents + numbers + i * 12);
				for (int k = 0; k < 6; k++) x[k] = (uint16_t)(i * 4 + (const int[]){0, 1, 2, 2, 3, 0}[k]);
				[c setVertexBytes:m length:sizeof(m) atIndex:0];
				[c setFragmentBytes:values length:sizeof(values) atIndex:0];
				[c setFragmentTexture:label[i] atIndex:3];
				[(id<Indexed>)c drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:0 /* 16 bits */ indexBuffer:points indexBufferOffset:numbers + i * 12];
			}
			[c endEncoding];
			[cb commit];
			[cb waitUntilCompleted];
			static uint8_t px[H][W][4];
			[to getBytes:px bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
			int wrong = 0;
			for (int i = 0; i < draws; i++) {
				int got = px[i / (W / CW) * CH + TH / 2][i % (W / CW) * CW + TW / 2][1];
				wrong += got < 94 + i || got > 96 + i;
			}
			bool ok = cb.status == MTLCommandBufferStatusCompleted;
			if (wrong || !ok || !again) printf("%s: %d labels in a pass, %s buffer: %d wrong%s\n", wrong || !ok ? "FAIL" : "PASS", draws, kind ? "the program's own" : "Metal's", wrong, ok ? "" : ", GPU ERROR");
			static int said;
			if (cb.error && said++ < 3) NSLog(@"  %@", cb.error);
			failed += wrong || !ok;
			n++;
		}
		memset(seen, 0, page);
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		MTLRenderPassDescriptor *r = [MTLRenderPassDescriptor renderPassDescriptor];
		r.colorAttachments[0].texture = to;
		r.colorAttachments[0].loadAction = MTLLoadActionClear;
		r.colorAttachments[0].storeAction = MTLStoreActionStore;
		id<MTLRenderCommandEncoder> c = [cb renderCommandEncoderWithDescriptor:r];
		[c setRenderPipelineState:marks];
		[c setVertexBuffer:[(id<Indexed>)d newBufferWithBytesNoCopy:seen length:page options:0 deallocator:nil] offset:0 atIndex:1];
		for (uint32_t i = 0; i < MOST; i++) {
			[c setVertexBytes:&i length:4 atIndex:0];
			[(id<Indexed>)c setVertexTexture:label[i] atIndex:3];
			[c drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		}
		[c endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
		int lost = 0;
		for (uint32_t i = 0; i < MOST * 3; i++) lost += seen[i] != i / 3 * 2 + 95;
		bool ok = cb.status == MTLCommandBufferStatusCompleted;
		printf("%s: %d draws that write their numbers: %d of %d lost%s\n", lost || !ok ? "FAIL" : "PASS", MOST, lost, MOST * 3, ok ? "" : ", GPU ERROR");
		if (cb.error) NSLog(@"  %@", cb.error);
		failed += lost || !ok;
		n++;
		printf("labels: %d passes, %d failed\n", n, failed);
		return failed != 0;
	}
}
