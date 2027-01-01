// SPDX-License-Identifier: BSD-2-Clause
// The public names of Metal that the tests use, written for this project (there is no Apple SDK here).
// MTLCreateSystemDefaultDevice() here is Metal's own (that needs the boot argument macgpu and the plug-in in its place),
// or with PIE_METAL_PLUGIN=file it loads that plug-in itself, to try one.
#pragma once
#include <Foundation/Foundation.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>

typedef struct { NSUInteger width, height, depth; } MTLSize;
typedef struct { NSUInteger x, y, z; } MTLOrigin;
typedef struct { MTLOrigin origin; MTLSize size; } MTLRegion;
typedef struct { double red, green, blue, alpha; } MTLClearColor;
static inline MTLSize MTLSizeMake(NSUInteger w, NSUInteger h, NSUInteger d) { return (MTLSize){w, h, d}; }
static inline MTLRegion MTLRegionMake2D(NSUInteger x, NSUInteger y, NSUInteger w, NSUInteger h) {
	return (MTLRegion){{x, y, 0}, {w, h, 1}};
}
static inline MTLClearColor MTLClearColorMake(double r, double g, double b, double a) { return (MTLClearColor){r, g, b, a}; }

typedef NS_ENUM(NSUInteger, MTLPixelFormat) {
	MTLPixelFormatInvalid = 0, MTLPixelFormatA8Unorm = 1, MTLPixelFormatR8Unorm = 10, MTLPixelFormatR32Uint = 53,
	MTLPixelFormatR32Float = 55, MTLPixelFormatRGBA8Unorm = 70, MTLPixelFormatRGBA8Unorm_sRGB = 71, MTLPixelFormatBGRA8Unorm = 80,
	MTLPixelFormatBGRA8Unorm_sRGB = 81, MTLPixelFormatRGBA16Float = 115, MTLPixelFormatBC1_RGBA = 130, MTLPixelFormatDepth16Unorm = 250,
	MTLPixelFormatDepth32Float = 252, MTLPixelFormatStencil8 = 253, MTLPixelFormatDepth32Float_Stencil8 = 260,
};
typedef NS_ENUM(NSUInteger, MTLLoadAction) { MTLLoadActionDontCare, MTLLoadActionLoad, MTLLoadActionClear };
typedef NS_ENUM(NSUInteger, MTLStoreAction) { MTLStoreActionDontCare, MTLStoreActionStore, MTLStoreActionMultisampleResolve };
typedef NS_ENUM(NSUInteger, MTLTextureType) { MTLTextureType2D = 2, MTLTextureType2DMultisample = 4 };
typedef NS_ENUM(NSUInteger, MTLStorageMode) { MTLStorageModeShared, MTLStorageModeManaged, MTLStorageModePrivate, MTLStorageModeMemoryless };
typedef NS_ENUM(NSUInteger, MTLPrimitiveType) { MTLPrimitiveTypePoint, MTLPrimitiveTypeLine, MTLPrimitiveTypeLineStrip, MTLPrimitiveTypeTriangle,
	MTLPrimitiveTypeTriangleStrip };
typedef NS_ENUM(NSUInteger, MTLCommandBufferStatus) { MTLCommandBufferStatusNotEnqueued, MTLCommandBufferStatusEnqueued,
	MTLCommandBufferStatusCommitted, MTLCommandBufferStatusScheduled, MTLCommandBufferStatusCompleted, MTLCommandBufferStatusError };
typedef NS_ENUM(NSUInteger, MTLSamplerMinMagFilter) { MTLSamplerMinMagFilterNearest, MTLSamplerMinMagFilterLinear };
typedef NS_ENUM(NSUInteger, MTLSamplerMipFilter) { MTLSamplerMipFilterNotMipmapped, MTLSamplerMipFilterNearest, MTLSamplerMipFilterLinear };
typedef NS_ENUM(NSUInteger, MTLBlendFactor) { MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorSourceColor, MTLBlendFactorOneMinusSourceColor,
	MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha };
typedef NS_ENUM(NSInteger, MTLGPUFamily) { MTLGPUFamilyApple1 = 1001, MTLGPUFamilyMac2 = 2002, MTLGPUFamilyCommon1 = 3001, MTLGPUFamilyCommon3 = 3003 };
typedef NS_ENUM(NSInteger, MTLMathMode) { MTLMathModeSafe, MTLMathModeRelaxed, MTLMathModeFast };
enum { MTLArgumentBuffersTier1 = 0 };
typedef struct { NSUInteger x, y, width, height; } MTLScissorRect;
enum { MTLResourceStorageModeShared = 0, MTLResourceStorageModePrivate = 2 << 4 };
enum { MTLTextureUsageShaderRead = 1, MTLTextureUsageShaderWrite = 2, MTLTextureUsageRenderTarget = 4 };
typedef NSUInteger MTLResourceOptions, MTLTextureUsage;

@protocol MTLDevice, MTLLibrary, MTLCommandQueue, MTLCommandBuffer;
@protocol MTLFunction <NSObject>
@property(readonly) NSString *name;
@end
@protocol MTLLibrary <NSObject>
@property(readonly) NSArray<NSString *> *functionNames;
- (id<MTLFunction>)newFunctionWithName:(NSString *)name;
@end
@protocol MTLBuffer <NSObject>
@property(readonly) NSUInteger length;
@property(readonly) void *contents;
@end
@protocol MTLTexture <NSObject>
@property(readonly) NSUInteger width, height, mipmapLevelCount;
@property(readonly) MTLPixelFormat pixelFormat;
- (void)getBytes:(void *)to bytesPerRow:(NSUInteger)row fromRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level;
- (void)replaceRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level withBytes:(const void *)from bytesPerRow:(NSUInteger)row;
@end
@protocol MTLRenderPipelineState <NSObject>
@end
@protocol MTLSamplerState <NSObject>
@end
@interface MTLSamplerDescriptor : NSObject
@property MTLSamplerMinMagFilter minFilter, magFilter;
@property MTLSamplerMipFilter mipFilter;
@end
@interface MTLCompileOptions : NSObject
@property MTLMathMode mathMode;             // since XNU 15
@property BOOL fastMathEnabled;
@end
@protocol MTLDepthStencilState <NSObject>
@end
typedef NS_ENUM(NSUInteger, MTLCompareFunction) { MTLCompareFunctionNever, MTLCompareFunctionLess, MTLCompareFunctionEqual, MTLCompareFunctionLessEqual,
	MTLCompareFunctionGreater, MTLCompareFunctionNotEqual, MTLCompareFunctionGreaterEqual, MTLCompareFunctionAlways };
typedef NS_ENUM(NSUInteger, MTLStencilOperation) { MTLStencilOperationKeep, MTLStencilOperationZero, MTLStencilOperationReplace, MTLStencilOperationIncrementClamp };
@interface MTLStencilDescriptor : NSObject
@property MTLCompareFunction stencilCompareFunction;
@property MTLStencilOperation stencilFailureOperation, depthFailureOperation, depthStencilPassOperation;
@property uint32_t readMask, writeMask;
@end
@interface MTLDepthStencilDescriptor : NSObject
@property(copy) MTLStencilDescriptor *frontFaceStencil, *backFaceStencil;
@property MTLCompareFunction depthCompareFunction;
@property(getter=isDepthWriteEnabled) BOOL depthWriteEnabled;
@end
@interface MTLArchitecture : NSObject
@property(readonly) NSString *name;
@end
@protocol MTLComputePipelineState <NSObject>
@property(readonly) NSUInteger threadExecutionWidth, maxTotalThreadsPerThreadgroup;
@end

@interface MTLTextureDescriptor : NSObject
+ (instancetype)texture2DDescriptorWithPixelFormat:(MTLPixelFormat)f width:(NSUInteger)w height:(NSUInteger)h mipmapped:(BOOL)m;
@property MTLStorageMode storageMode;
@property MTLTextureUsage usage;
@property MTLPixelFormat pixelFormat;
@property NSUInteger mipmapLevelCount, sampleCount;
@property MTLTextureType textureType;
@end
@interface MTLRenderPipelineColorAttachmentDescriptor : NSObject
@property MTLPixelFormat pixelFormat;
@property(getter=isBlendingEnabled) BOOL blendingEnabled;
@property MTLBlendFactor sourceRGBBlendFactor, destinationRGBBlendFactor, sourceAlphaBlendFactor, destinationAlphaBlendFactor;
@end
@interface MTLRenderPipelineColorAttachmentDescriptorArray : NSObject
- (MTLRenderPipelineColorAttachmentDescriptor *)objectAtIndexedSubscript:(NSUInteger)i;
@end
@interface MTLRenderPipelineDescriptor : NSObject
@property(strong) id<MTLFunction> vertexFunction, fragmentFunction;
@property(readonly) MTLRenderPipelineColorAttachmentDescriptorArray *colorAttachments;
@property MTLPixelFormat depthAttachmentPixelFormat, stencilAttachmentPixelFormat;
@property NSUInteger rasterSampleCount;
@end
@interface MTLRenderPassColorAttachmentDescriptor : NSObject
@property(strong) id<MTLTexture> texture, resolveTexture;
@property NSUInteger level;
@property MTLLoadAction loadAction;
@property MTLStoreAction storeAction;
@property MTLClearColor clearColor;
@end
@interface MTLRenderPassDepthAttachmentDescriptor : NSObject
@property(strong) id<MTLTexture> texture;
@property MTLLoadAction loadAction;
@property MTLStoreAction storeAction;
@property double clearDepth;
@end
@interface MTLRenderPassStencilAttachmentDescriptor : NSObject
@property(strong) id<MTLTexture> texture;
@property MTLLoadAction loadAction;
@property MTLStoreAction storeAction;
@property uint32_t clearStencil;
@end
@interface MTLRenderPassColorAttachmentDescriptorArray : NSObject
- (MTLRenderPassColorAttachmentDescriptor *)objectAtIndexedSubscript:(NSUInteger)i;
@end
@interface MTLRenderPassDescriptor : NSObject
+ (instancetype)renderPassDescriptor;
@property(readonly) MTLRenderPassColorAttachmentDescriptorArray *colorAttachments;
@property(copy) MTLRenderPassDepthAttachmentDescriptor *depthAttachment;
@property(copy) MTLRenderPassStencilAttachmentDescriptor *stencilAttachment;
@end

@protocol MTLCommandEncoder <NSObject>
- (void)endEncoding;
@end
@protocol MTLRenderCommandEncoder <MTLCommandEncoder>
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)p;
- (void)setVertexBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i;
- (void)setVertexBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i;
- (void)setFragmentBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i;
- (void)setFragmentBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i;
- (void)setFragmentTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i;
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i;
- (void)setScissorRect:(MTLScissorRect)r;
- (void)setDepthStencilState:(id<MTLDepthStencilState>)s;
- (void)setStencilReferenceValue:(uint32_t)v;
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n instanceCount:(NSUInteger)i;
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)s vertexCount:(NSUInteger)n;
@end
@protocol MTLComputeCommandEncoder <MTLCommandEncoder>
- (void)setComputePipelineState:(id<MTLComputePipelineState>)p;
- (void)setBuffer:(id<MTLBuffer>)b offset:(NSUInteger)o atIndex:(NSUInteger)i;
- (void)setBytes:(const void *)p length:(NSUInteger)n atIndex:(NSUInteger)i;
- (void)setTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i;
- (void)setSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i;
- (void)dispatchThreadgroupsWithIndirectBuffer:(id<MTLBuffer>)b indirectBufferOffset:(NSUInteger)o threadsPerThreadgroup:(MTLSize)t;
- (void)dispatchThreadgroups:(MTLSize)n threadsPerThreadgroup:(MTLSize)t;
- (void)dispatchThreads:(MTLSize)n threadsPerThreadgroup:(MTLSize)t;
@end
@protocol MTLBlitCommandEncoder <MTLCommandEncoder>
- (void)generateMipmapsForTexture:(id<MTLTexture>)t;
- (void)copyFromBuffer:(id<MTLBuffer>)a sourceOffset:(NSUInteger)o toBuffer:(id<MTLBuffer>)b destinationOffset:(NSUInteger)p size:(NSUInteger)n;
@end
@protocol MTLCommandBuffer <NSObject>
@property(readonly) MTLCommandBufferStatus status;
@property(readonly) NSError *error;
@property(readonly) double GPUStartTime, GPUEndTime;
- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)d;
- (id<MTLComputeCommandEncoder>)computeCommandEncoder;
- (id<MTLBlitCommandEncoder>)blitCommandEncoder;
- (void)commit;
- (void)waitUntilCompleted;
@end
@protocol MTLCommandQueue <NSObject>
- (id<MTLCommandBuffer>)commandBuffer;
@end
@protocol MTLDevice <NSObject>
@property(readonly) NSString *name;
@property(readonly) uint64_t registryID;
@property(readonly) MTLArchitecture *architecture;
@property(readonly) NSUInteger argumentBuffersSupport, maxThreadgroupMemoryLength;
@property(readonly) BOOL supports32BitFloatFiltering, supports32BitMSAA;
@property(readonly) MTLSize maxThreadsPerThreadgroup;
- (BOOL)supportsFamily:(MTLGPUFamily)f;
- (BOOL)supportsTextureSampleCount:(NSUInteger)n;
- (id<MTLBuffer>)newBufferWithBytes:(const void *)p length:(NSUInteger)n options:(MTLResourceOptions)o;
- (id<MTLSamplerState>)newSamplerStateWithDescriptor:(MTLSamplerDescriptor *)d;
- (id<MTLDepthStencilState>)newDepthStencilStateWithDescriptor:(MTLDepthStencilDescriptor *)d;
- (id<MTLCommandQueue>)newCommandQueue;
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)n options:(MTLResourceOptions)o;
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)d;
- (id<MTLLibrary>)newLibraryWithSource:(NSString *)s options:(id)o error:(NSError **)e;
- (id<MTLLibrary>)newLibraryWithURL:(NSURL *)u error:(NSError **)e;
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)d error:(NSError **)e;
- (id<MTLComputePipelineState>)newComputePipelineStateWithFunction:(id<MTLFunction>)f error:(NSError **)e;
@end

@interface NSObject (PIEMetalPlugin)
- (instancetype)initWithAcceleratorPort:(mach_port_t)port;
@end

static inline id<MTLDevice> MTLCreateSystemDefaultDevice(void) {
	const char *path = getenv("PIE_METAL_PLUGIN");
	if (!path) {
		CFArrayRef all = ((CFArrayRef (*)(void))dlsym(RTLD_DEFAULT, "MTLCopyAllDevices"))();
		fprintf(stderr, "Metal knows %ld GPUs\n", all ? (long)CFArrayGetCount(all) : 0L);
		return all && CFArrayGetCount(all) ? (__bridge id<MTLDevice>)CFArrayGetValueAtIndex(all, 0) : nil;
	}
	if (!dlopen(path, RTLD_NOW | RTLD_LOCAL)) {
		fprintf(stderr, "plug-in: %s\n", dlerror());
		return nil;
	}
	Class device = objc_getClass("MalumV3DMTLDevice");
	io_service_t gpu = IOServiceGetMatchingService(0, IOServiceMatching("PIEV3D"));
	fprintf(stderr, "plug-in loaded, class %s, service %s\n", device ? "there" : "MISSING", gpu ? "there" : "MISSING");
	return gpu ? (id<MTLDevice>)[[device alloc] initWithAcceleratorPort:gpu] : nil;
}
