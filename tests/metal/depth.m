// SPDX-License-Identifier: BSD-2-Clause
// Depth and stencil buffers, as WebGL uses them: every format, with and without four samples, kept or not between passes,
// cleared by the pass, drawn into two times. Each pixel against what it has to be.
//   depth [-v]
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

enum { W = 200, H = 150 };
static NSString *source =
    @"#include <metal_stdlib>\nusing namespace metal;\n"
     "struct V { float4 at [[position]]; };\n"
     "vertex V tri(uint i [[vertex_id]], constant float4 &p [[buffer(0)]]) { V v; float2 q = float2(i == 0 ? -.8 : i == 1 ? .8 : 0, i == 2 ? .8 : -.8);\n"
     " v.at = float4(q * p.y + float2(p.z, 0), p.x, 1); return v; }\n"
     "fragment float4 paint(constant float4 &c [[buffer(0)]]) { return c; }\n";
static bool inside(int x, int y, float size, float shift, float *edge) {       // the triangle of the program; edge: how far from a side
	float px = ((x + .5f) / W * 2 - 1 - shift) / size, py = (1 - (y + .5f) / H * 2) / size;
	float a = py + .8f, b = (.8f - fabsf(px)) * 2 - a;
	*edge = fminf(fabsf(a) * H / 2, fabsf(b) * W / 4) * size;
	return a >= 0 && b >= 0;
}

int main(int argc, char **argv) {
	@autoreleasepool {
		const bool talk = argc > 1;
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		id<MTLCommandQueue> queue = [d newCommandQueue];
		NSError *e = nil;
		id<MTLLibrary> lib = [d newLibraryWithSource:source options:nil error:&e];
		if (!lib) { NSLog(@"FAIL: %@", e); return 1; }
		const struct { MTLPixelFormat format; const char *name; bool depth, stencil; } formats[] = {
			{MTLPixelFormatInvalid, "none", false, false}, {MTLPixelFormatDepth32Float, "depth 32", true, false},
			{MTLPixelFormatDepth16Unorm, "depth 16", true, false}, {MTLPixelFormatStencil8, "stencil 8", false, true},
			{MTLPixelFormatDepth32Float_Stencil8, "depth 32 stencil 8", true, true}};
		static uint8_t p[H][W][4];
		int failed = 0, cases = 0;
		for (int f = 0; f < 5; f++) for (int samples = 1; samples <= 4; samples += 3) for (int mode = 0; mode < 7; mode++) @autoreleasepool {
			// 0: one pass, depth not kept; 1: one pass, depth kept; 2: a second pass goes on with both;
			// 3, 4: the second pass clears depth and loads stencil; 5, 6: clears stencil and loads depth. The second triangle
			// shows the cleared one in 3 and 5 (it covers the first), the loaded one in 4 and 6 (it does not).
			if ((mode && !f) || (mode > 2 && !(formats[f].depth && formats[f].stencil))) continue;
			const bool byStencil = mode == 4 || mode == 5, covers = mode == 3 || mode == 5;
			MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO];
			t.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
			t.storageMode = MTLStorageModeShared;
			id<MTLTexture> color = [d newTextureWithDescriptor:t], many = color, zs = nil;
			t.storageMode = MTLStorageModePrivate;
			if (samples > 1) { t.textureType = MTLTextureType2DMultisample; t.sampleCount = samples; many = [d newTextureWithDescriptor:t]; }
			if (f) { t.pixelFormat = formats[f].format; t.usage = MTLTextureUsageRenderTarget; zs = [d newTextureWithDescriptor:t]; }
			MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
			pd.vertexFunction = [lib newFunctionWithName:@"tri"];
			pd.fragmentFunction = [lib newFunctionWithName:@"paint"];
			pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
			pd.rasterSampleCount = samples;
			if (formats[f].depth) pd.depthAttachmentPixelFormat = formats[f].format;
			if (formats[f].stencil) pd.stencilAttachmentPixelFormat = formats[f].format;
			id<MTLRenderPipelineState> ps = [d newRenderPipelineStateWithDescriptor:pd error:&e];
			MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
			if (formats[f].depth) { dd.depthCompareFunction = byStencil ? MTLCompareFunctionAlways : MTLCompareFunctionLess; dd.depthWriteEnabled = YES; }
			if (formats[f].stencil) {                       // a pixel takes the first thing drawn on it only
				MTLStencilDescriptor *s = [MTLStencilDescriptor new];
				s.stencilCompareFunction = formats[f].depth && !byStencil ? MTLCompareFunctionAlways : MTLCompareFunctionEqual;
				s.depthStencilPassOperation = MTLStencilOperationIncrementClamp;
				dd.frontFaceStencil = dd.backFaceStencil = s;
			}
			id<MTLDepthStencilState> ds = [d newDepthStencilStateWithDescriptor:dd];
			if (!color || !many || (f && !zs) || !ps || !ds) { printf("  %s, %d samples: FAIL, cannot be made\n", formats[f].name, samples); failed++; cases++; continue; }
			id<MTLCommandBuffer> cb = [queue commandBuffer];
			id<MTLRenderCommandEncoder> r = nil;
			for (int n = 0; n < 2; n++) {                   // first red, large, at depth .5; then green, smaller, moved, behind it
				if (!n || mode >= 2) {
					MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
					const bool last = n || mode < 2;
					rp.colorAttachments[0].texture = many;
					rp.colorAttachments[0].loadAction = n ? MTLLoadActionLoad : MTLLoadActionClear;
					rp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, .5, 1);
					rp.colorAttachments[0].storeAction = samples == 1 || !last ? MTLStoreActionStore : MTLStoreActionMultisampleResolve;
					if (samples > 1 && last) rp.colorAttachments[0].resolveTexture = color;
					for (int k = 0; k < 2; k++) {
						if (!(k ? formats[f].stencil : formats[f].depth)) continue;
						MTLRenderPassDepthAttachmentDescriptor *a = k ? (id)rp.stencilAttachment : (id)rp.depthAttachment;
						a.texture = zs;
						a.loadAction = n && !(k ? mode >= 5 : mode == 3 || mode == 4) ? MTLLoadActionLoad : MTLLoadActionClear;
						a.storeAction = mode == 1 || !last ? MTLStoreActionStore : MTLStoreActionDontCare;
					}
					if (formats[f].depth) rp.depthAttachment.clearDepth = n ? .8 : 1;
					if (formats[f].stencil) rp.stencilAttachment.clearStencil = n ? 7 : 0;
					r = [cb renderCommandEncoderWithDescriptor:rp];
					[r setRenderPipelineState:ps];
					[r setDepthStencilState:ds];
					[r setStencilReferenceValue:n && mode == 5 ? 7 : 0];
				}
				const float place[4] = {n ? .75 : .5, n ? .7 : 1, n ? .5 : 0, 0}, paint[4] = {!n, n, 0, 1};
				[r setVertexBytes:place length:16 atIndex:0];
				[r setFragmentBytes:paint length:16 atIndex:0];
				[r drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
				if (n || mode >= 2) [r endEncoding];
			}
			[cb commit];
			[cb waitUntilCompleted];
			cases++;
			int wrong = cb.status != MTLCommandBufferStatusCompleted, seen[3] = {0}, at = -1;
			[color getBytes:p bytesPerRow:4 * W fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
			for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
				float e1, e2;
				const bool one = inside(x, y, 1, 0, &e1), two = inside(x, y, .7, .5, &e2);
				if (e1 < 1.5 || e2 < 1.5) continue;     // a side: depends on the samples
				const int want = two && (!f || !one || covers) ? 2 : one ? 1 : 0, got = p[y][x][1] > 200 ? 2 : p[y][x][2] > 200 ? 1 : 0;
				seen[got]++;
				if (want != got && !wrong++) at = y * W + x;
			}
			failed += !!wrong;
			if (wrong || talk) printf("  %s, %d samples, %s: %s, %d pixels wrong (first %d, %d); background %d, first %d, second %d%s\n", formats[f].name, samples,
			    (const char *[]){"not kept", "kept", "two passes", "depth cleared", "depth cleared, stencil kept", "stencil cleared", "stencil cleared, depth kept"}[mode], wrong ? "FAIL" : "PASS", wrong, at % W, at / W, seen[0], seen[1], seen[2], cb.error ? ", the GPU reports an error" : "");
		}
		printf("depth: %d cases, %d failed\n", cases, failed);
		return failed != 0;
	}
}
