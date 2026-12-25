// SPDX-License-Identifier: BSD-2-Clause
// M14, G8: does Metal find the GPU by itself? The kernel's service has to name the plug-in, and libsandbox has to agree that
// nobody but the system can have changed it.
#import <Metal/Metal.h>

int main(void) {
	@autoreleasepool {
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		if (!d) {
			puts("device: FAIL, no GPU");
			return 1;
		}
		id<MTLBuffer> b = [[d newCommandQueue] commandBuffer] ? [d newBufferWithLength:65536 options:0] : nil;
		printf("device: %s, %s\n", [[d name] UTF8String], b && b.contents ? "PASS" : "FAIL, no buffer");
		return !b;
	}
}
