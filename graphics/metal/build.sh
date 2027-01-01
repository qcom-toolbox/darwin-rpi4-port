#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M14, G6 and G7: ProjectMalum's Metal plug-in for the Pi 4's GPU (V3D 4.2), built on Linux, and programs that test it.
#   wsl -d Ubuntu-26.04 -u root -- bash graphics/metal/build.sh [llvm|plugin|tests]...      default: plugin tests
# llvm: LLVM's libraries for XNU (3 minutes), once. Before plugin: graphics/build.sh (Mesa for this PC and for XNU).
# One file for XNU 26.5 and 12.6. It has two parts: for ordinary programs (arm64) and for Apple's own, such as WindowServer (arm64e).
# Needs: llvm/llvm-project-23.1.7.src.tar.xz in PIE_WORK (build/local.env.example), ld64.lld and clang 21 of this PC, Blueberry Pie's toolchain.
# Results: $B/metal/MalumV3DMetal.bundle and $B/metal/tests. On the Pi, as root: PIE_METAL_PLUGIN=.../MacOS/MalumV3DMetal ./queue
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo=$here/../..; up=$repo/refs/Cam396_ProjectMalum
B=${BUILD:-/root/build/v3d42}; L=${LLVM_BUILD:-/root/build/llvm23}; P=${METAL_OUT:-$B/metal}; TC=${TC:-/usr/lib/pietoolchain/toolchain}
[ ! -f "$repo/build/local.env" ] || . "$repo/build/local.env"
PIE_WORK=${PIE_WORK:-$repo/out/work}
LLVM_SRC=${LLVM_SRC:-$PIE_WORK/llvm/llvm-project-23.1.7.src.tar.xz}
sum=dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c
export PIE_SDKROOT=${PIE_SDKROOT:-$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk}
mac="-target arm64-apple-macosx15.0 -mcpu=cortex-a72+nocrypto -fno-stack-protector"
link="ld64.lld-21 -arch arm64 -platform_version macos 15.0 15.0 -fixup_chains -adhoc_codesign -S -w -syslibroot $PIE_SDKROOT"
mesa="src/broadcom/libbroadcom_v3d.a src/broadcom/compiler/libbroadcom_compiler.a src/broadcom/qpu/libbroadcom_qpu.a
	src/broadcom/libbroadcom-v42.a src/broadcom/cle/libbroadcom_cle.a src/broadcom/libv3d_neon.a src/compiler/nir/libnir.a
	src/compiler/libcompiler.a src/compiler/spirv/libvtn.a src/util/libmesa_util.a src/util/blake3/libblake3.a
	src/c11/impl/libmesa_util_c11.a"
of() { local p; for p in $mesa; do [ ! -f "$B/$1/$p" ] || echo "$B/$1/$p"; done; }

llvm() {
	local off='' o
	if [ ! -f "$L/src/.ready" ]; then
		echo "$sum  $LLVM_SRC" | sha256sum -c --quiet
		mkdir -p "$L/src"
		tar -xf "$LLVM_SRC" -C "$L/src" --strip-components 1 --wildcards '*/llvm/*' '*/cmake/*' '*/third-party/*' '*/libc/*' '*/LICENSE.TXT' \
			--exclude='*/llvm/test/*' --exclude='*/llvm/unittests/*'
		touch "$L/src/.ready"
	fi
	for o in INCLUDE_TESTS INCLUDE_BENCHMARKS INCLUDE_EXAMPLES INCLUDE_DOCS BUILD_TOOLS BUILD_UTILS ENABLE_ZLIB ENABLE_ZSTD \
		ENABLE_LIBXML2 ENABLE_LIBEDIT ENABLE_PLUGINS ENABLE_BINDINGS ENABLE_RTTI; do off="$off -DLLVM_$o=OFF"; done
	# shellcheck disable=SC2086
	[ -f "$L/mac/build.ninja" ] || cmake -G Ninja -S "$L/src/llvm" -B "$L/mac" -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_SYSTEM_NAME=Darwin -DCMAKE_SYSTEM_PROCESSOR=arm64 -DCMAKE_C_COMPILER="$TC/bin/cc" -DCMAKE_CXX_COMPILER="$TC/bin/c++" \
		-DCMAKE_C_FLAGS="$mac" -DCMAKE_CXX_FLAGS="$mac" -DCMAKE_AR="$(command -v llvm-ar-21)" -DCMAKE_LIBTOOL= \
		-DCMAKE_RANLIB="$(command -v llvm-ranlib-21)" -DCMAKE_OSX_SYSROOT="$PIE_SDKROOT" -DCMAKE_OSX_ARCHITECTURES= \
		-DLLVM_HOST_TRIPLE=arm64-apple-macosx15.0 -DLLVM_DEFAULT_TARGET_TRIPLE=arm64-apple-macosx15.0 -DLLVM_TARGETS_TO_BUILD= \
		$off >"$L/setup.log" 2>&1 || { tail -5 "$L/setup.log"; exit 1; }
	nice ninja -C "$L/mac" -j "${JOBS:-8}" LLVM{Core,BitReader,ipo,InstCombine,ScalarOpts,TransformUtils,Analysis,Target} >"$L/build.log" 2>&1 ||
		{ grep -m9 "error" "$L/build.log"; exit 1; }
	echo "llvm: $(find "$L/mac/lib" -name '*.a' | wc -l) libraries"
}

plugin() {
	local S=$P/src/malum-metal A=$P/src/malum-air2v3d/runtime O=$P/obj I cc f n p pids='' bundle=$P/MalumV3DMetal.bundle/Contents
	mkdir -p "$P/src" "$O" "$P/gen" "$bundle/MacOS"
	(cd "$up" && tar -cf - malum-metal/{v3d,compositor,renderer,shaders,plugin,encoder,freestanding,cle,util} malum-metal/*.[hm] \
		malum-air2v3d/runtime malum-kext/*.h) | tar -C "$P/src" -xf -
	find "$P/src" -type f -exec sed -i 's/\r$//' {} +
	for p in "$here"/../v3d/*.patch; do patch -d "$S/v3d" -p1 -s <"$p"; done
	for p in "$here"/*.patch; do patch -d "$S" -p1 -s <"$p"; done
	for p in "$here"/../air/0002-*.patch "$here"/runtime/*.patch; do patch -d "$A" -p1 -s <"$p"; done
	python3 "$here/stubs.py" "$up/malum-metal" "$P"

	# The fixed programs: compiled for the GPU by a program of this PC. g++ does not take its mixed initializers.
	# shellcheck disable=SC2046
	$(sed -E "s/^gcc /clang++-21 /; s/-std=gnu11/-std=c++20/; s#-I$B/malum/malum-metal/v3d ##" "$B/pc.cc") -I"$S/v3d" "$S/shaders/compile.cpp" \
		-o "$P/compile-fixed" -Wl,--start-group $(of pc) -Wl,--end-group -lz -lpthread -ldl -lm
	"$P/compile-fixed" 2>/dev/null | python3 "$here/programs.py" "$S/shaders" "$P/gen"

	# The layer, the compositor and the translator, for XNU.
	cc=$(sed "s#-I$B/malum/malum-metal/v3d ##" "$B/mac.cc")
	I="-I$S/v3d -I$S/compositor -I$A -I$L/src/llvm/include -I$L/mac/include -D__STDC_CONSTANT_MACROS -D__STDC_FORMAT_MACROS
		-D__STDC_LIMIT_MACROS -D_DARWIN_C_SOURCE -DMALUM_GRAPHICS_DIAGNOSTICS=${DIAGNOSTICS:-0}"
	for f in "$S"/v3d/mfv3d_{device,offline,shader,job,iokit}.c "$S/compositor/mfws.c" "$A"/{air2nir,air_stitch,air_reflect,mfcs,mfcs_zstd_stubs}.c; do
		# shellcheck disable=SC2086
		$cc $I -c "$f" -o "$O/$(basename "$f" .c).o" & pids="$pids $!"
	done
	# shellcheck disable=SC2086
	"$TC/bin/c++" $mac -O2 -std=c++17 -fno-rtti -fno-exceptions -DNDEBUG $I -c "$A/air2nir_passes.cpp" -o "$O/air2nir_passes.o" & pids="$pids $!"
	# shellcheck disable=SC2086
	"$TC/bin/cc" $mac -O2 -c "$here/libcxx12.c" -o "$O/libcxx12.o" & pids="$pids $!"
	# The plug-in itself: one file that includes its parts. It brings its own declarations of Apple's interfaces.
	# shellcheck disable=SC2086
	"$TC/bin/cc" $mac -x objective-c -nostdinc -I "$P/inc" -I "$S" -isystem "$("$TC/bin/cc" -print-resource-dir)/include" \
		-I "$S/freestanding" -I "$P/gen" -I "$B/mac/src/broadcom/cle" -I "$B/mesa/src" -I "$S/compositor" -I "$A" -O2 -w -fno-builtin \
		-DV3D_VERSION=42 -DMALUM_GRAPHICS_DIAGNOSTICS="${DIAGNOSTICS:-0}" -fobjc-runtime=macosx-15.0 -fno-objc-arc -fobjc-weak \
		-c "$S/MalumV3DMetal.m" -o "$O/plugin.o" & pids="$pids $!"
	for p in $pids; do wait "$p"; done
	cp "$P/Info.plist" "$bundle/"
	# shellcheck disable=SC2046,SC2016
	$link -bundle -dead_strip -exported_symbol '_OBJC_CLASS_$_MalumV3DMTLDevice' -o "$P/MalumV3DMetal" "$O"/*.o \
		$(of mac) "$L"/mac/lib/libLLVM*.a "$P"/plugin.tbd/*.tbd -framework IOKit -framework CoreFoundation -lz -lc++ -lSystem
	python3 "$here/universal.py" "$P/MalumV3DMetal" "$P/MalumV3DMetal.both" && mv "$P/MalumV3DMetal.both" "$bundle/MacOS/MalumV3DMetal"
	chmod 755 "$bundle/MacOS/MalumV3DMetal"; ls -la "$bundle/MacOS/MalumV3DMetal"
}

# ProjectMalum's tests for the real GPU and picture.m, with the headers in tests/metal/include in place of Apple's.
tests() {
	local T=$P/tests f n; mkdir -p "$T" "$P/tests.obj"
	for f in "$up"/tests/pi/{queue,arithmetic,capabilities,grid_size,mip_views,pressure,readers}.m "$repo"/tests/metal/*.m; do
		n=$(basename "$f" .m)
		sed 's/\r$//; s#"../../malum-kext/v3d_jobs.h"#"v3d_jobs.h"#; s#"MalumV3DAccelerator"#"PIEV3D"#; s#broadcom_v3d71#broadcom_v3d42#; s#768\([01]\)#(4096+\1)#g
			s#options.mathMode = MTLMathModeSafe;#if ([options respondsToSelector:@selector(setMathMode:)]) options.mathMode = MTLMathModeSafe; else options.fastMathEnabled = NO;#' "$f" >"$P/tests.obj/$n.m"
		# shellcheck disable=SC2086
		"$TC/bin/cc" $mac -O2 -fobjc-arc -Wall -I "$repo/tests/metal/include" -I "$P/src/malum-kext" -c "$P/tests.obj/$n.m" -o "$P/tests.obj/$n.o"
		$link -o "$T/$n" "$P/tests.obj/$n.o" "$P"/tests.tbd/*.tbd -framework IOKit -lSystem
	done
	echo "tests:" $(ls "$T")
}
[ $# -gt 0 ] || set -- plugin tests
for t; do case $t in llvm | plugin | tests) "$t" ;; *) echo "unknown: $t"; exit 1 ;; esac; done
