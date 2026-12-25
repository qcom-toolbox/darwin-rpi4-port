// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <objc/objc.h>
@protocol NSObject
- (BOOL)respondsToSelector:(SEL)s;
- (BOOL)isKindOfClass:(Class)c;
@end
__attribute__((objc_root_class)) @interface NSObject <NSObject> {
	Class isa;
}
+ (instancetype)alloc;
+ (instancetype)new;
- (instancetype)init;
- (void)dealloc;
@end
