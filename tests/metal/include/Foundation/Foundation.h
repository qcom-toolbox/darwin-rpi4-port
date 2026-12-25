// SPDX-License-Identifier: BSD-2-Clause
// The few public names of Foundation that the Metal tests use, written for this project (there is no Apple SDK here).
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <stdbool.h>
#include <objc/NSObject.h>
#include <objc/objc.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct { NSUInteger location, length; } NSRange;
static inline NSRange NSMakeRange(NSUInteger at, NSUInteger n) { return (NSRange){at, n}; }

@interface NSString : NSObject
@property(readonly) const char *UTF8String;
@property(readonly) NSUInteger length;
+ (instancetype)stringWithUTF8String:(const char *)s;
+ (instancetype)stringWithFormat:(NSString *)format, ...;
- (BOOL)isEqualToString:(NSString *)other;
- (BOOL)containsString:(NSString *)other;
- (BOOL)hasPrefix:(NSString *)start;
- (BOOL)hasSuffix:(NSString *)end;
@end
@interface NSMutableString : NSString
+ (instancetype)stringWithString:(NSString *)s;
- (void)appendString:(NSString *)s;
- (void)appendFormat:(NSString *)format, ...;
@end
@interface NSError : NSObject
@property(readonly) NSString *localizedDescription, *domain;
@property(readonly) NSInteger code;
@end
@interface NSArray<T> : NSObject
@property(readonly) NSUInteger count;
+ (instancetype)arrayWithObjects:(const T *)objects count:(NSUInteger)n;
- (T)objectAtIndexedSubscript:(NSUInteger)i;
@end
@interface NSURL : NSObject
+ (instancetype)fileURLWithPath:(NSString *)path;
@end
@interface NSBundle : NSObject
@end
extern void NSLog(NSString *format, ...);
extern Class NSClassFromString(NSString *name);
