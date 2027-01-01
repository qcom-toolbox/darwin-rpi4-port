#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""stubs.py MALUM OUT: what stands in for Apple's SDK when the Metal plug-in and its tests are linked.
Names only. The plug-in's stub libraries, small headers and Info.plist are the ones ProjectMalum's build_malum_metal.py
(MALUM/build_malum_metal.py) writes on a Mac; the rest is added here."""
import pathlib, sys, types

malum, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
notices = types.ModuleType("notices")                    # it imports this, for a text that is not needed here
notices.RESOURCE, notices.runtime_notices = "", lambda: b""
sys.modules["notices"] = notices
upstream = {"__name__": "upstream", "__file__": str(malum / "build_malum_metal.py")}
exec(compile((malum / "build_malum_metal.py").read_text().replace("\r", ""), "build_malum_metal.py", "exec"), upstream)

F = "/System/Library/Frameworks/%s.framework/Versions/%s/%s"
OBJC, CF = "/usr/lib/libobjc.A.dylib", F % ("CoreFoundation", "A", "CoreFoundation")

def stub(path, library, symbols="", classes=""):
    lists = "".join("    %s: [ %s ]\n" % (k, ", ".join(v.split())) for k, v in (("symbols", symbols), ("objc-classes", classes)) if v)
    path.write_text("--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-macos ]\ninstall-name: '%s'\nexports:\n"
                    "  - targets: [ arm64-macos ]\n%s...\n" % (library, lists))

for d in ("inc", "plugin.tbd", "tests.tbd"):
    (out / d).mkdir(parents=True, exist_ok=True)
(out / "inc/math.h").write_text(upstream["MATH_H"])
(out / "inc/stdio.h").write_text("#pragma once\n")
(out / "inc/string.h").write_text("#pragma once\n#include <stddef.h>\nvoid *memcpy(void *, const void *, size_t);\n"
    "void *memset(void *, int, size_t);\nint strcmp(const char *, const char *);\nsize_t strlen(const char *);\n")
(out / "Info.plist").write_text(upstream["INFO_PLIST"])
for name, body in upstream["TBDS"].items():
    (out / "plugin.tbd" / name).write_text(body)
stub(out / "plugin.tbd/objc-more.tbd", OBJC, "_class_addMethod _class_getInstanceVariable _ivar_getOffset "
     "_method_setImplementation _object_getClass _object_setIvar _sel_registerName")

t = out / "tests.tbd"
stub(t / "objc.tbd", OBJC, "_objc_msgSend _objc_getClass _object_getClassName _objc_alloc _objc_alloc_init _objc_opt_new _objc_retain "
     "_objc_release _objc_autorelease _objc_autoreleaseReturnValue _objc_retainAutoreleaseReturnValue _objc_retainAutorelease "
     "_objc_retainAutoreleasedReturnValue _objc_unsafeClaimAutoreleasedReturnValue _objc_claimAutoreleasedReturnValue "
     "_objc_storeStrong _objc_autoreleasePoolPush _objc_autoreleasePoolPop _objc_retainBlock", "NSObject")
stub(t / "Foundation.tbd", F % ("Foundation", "C", "Foundation"), "_NSLog _NSClassFromString", "NSString NSMutableString NSError NSArray NSURL")
stub(t / "CoreFoundation.tbd", CF, "___CFConstantStringClassReference _CFRelease _CFArrayGetCount _CFArrayGetValueAtIndex")
stub(t / "Metal.tbd", F % ("Metal", "A", "Metal"), "", "MTLTextureDescriptor MTLRenderPipelineDescriptor MTLRenderPassDescriptor "
     "MTLCompileOptions MTLSamplerDescriptor MTLDepthStencilDescriptor MTLStencilDescriptor")
