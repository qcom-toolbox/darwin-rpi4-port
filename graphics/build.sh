#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M14: Mesa's shader compiler and ProjectMalum's graphics layer for the Pi 4's GPU (V3D 4.2).
#   wsl -d Ubuntu-26.04 -u root -- bash graphics/build.sh [pc|mac|air]...      default: pc mac
# pc: runs on this PC, for tests (tests/v3d42). mac: static libraries for XNU on the Pi.
# air: the translator from Apple's shader format (AIR) and tests/v3d42/survey.c, on this PC, after pc. Needs LLVM.
# Needs: refs/Cam396_ProjectMalum (MIT); mesa/mesa-26.3.2.tar.xz in PIE_WORK (build/local.env.example), checksum below as in ProjectMalum's
# mesa/build.sh; meson, ninja, python3-mako; for mac Blueberry Pie's toolchain.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); malum=$here/../refs/Cam396_ProjectMalum/malum-metal
B=${BUILD:-/root/build/v3d42}; TC=${TC:-/usr/lib/pietoolchain/toolchain}
[ ! -f "$here/../build/local.env" ] || . "$here/../build/local.env"
PIE_WORK=${PIE_WORK:-$here/../out/work}
MESA=${MESA:-$PIE_WORK/mesa/mesa-26.3.2.tar.xz}
sum=a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d
mkdir -p "$B"

if [ ! -f "$B/mesa/.ready" ]; then
	echo "$sum  $MESA" | sha256sum -c --quiet
	mkdir -p "$B/mesa"; tar -xf "$MESA" -C "$B/mesa" --strip-components 1
	for p in render register-pressure byte-dot nan-clamp; do
		sed 's/\r$//' "$malum/mesa/patches/$p.patch" | patch -d "$B/mesa" -p1 -s
	done
	# Only the compiler is wanted; what talks to Linux's kernel gets the stand-in header of ProjectMalum.
	sed -i 's/^system_has_kms_drm = .*/system_has_kms_drm = false/' "$B/mesa/meson.build"
	touch "$B/mesa/.ready"
fi
# The layer, in the folders where its files look for each other.
mkdir -p "$B/malum/malum-metal/v3d" "$B/malum/malum-kext"
cp "$malum"/v3d/* "$B/malum/malum-metal/v3d/"; cp "$malum/../malum-kext/v3d_jobs.h" "$B/malum/malum-kext/"
sed -i 's/\r$//' "$B"/malum/malum-metal/v3d/* "$B"/malum/malum-kext/*
for p in "$here"/v3d/*.patch; do patch -d "$B/malum/malum-metal/v3d" -p1 -s <"$p"; done
layer=$B/malum/malum-metal/v3d

compat=$malum/mesa/compat/include
flags="'-mcpu=cortex-a72+nocrypto', '-fno-stack-protector', '-target', 'arm64-apple-macosx15.0'"
cat >"$B/mac.cross" <<X
[binaries]
c = '$TC/bin/cc'
cpp = '$TC/bin/c++'
objc = '$TC/bin/cc'
ar = 'llvm-ar-21'
strip = 'llvm-strip-21'
pkg-config = '/usr/bin/false'
[built-in options]
c_args = [$flags, '-I$compat']
cpp_args = [$flags, '-I$compat']
[host_machine]
system = 'darwin'
subsystem = 'macos'
kernel = 'xnu'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
X
parts="src/broadcom/libbroadcom_v3d.a src/broadcom/compiler/libbroadcom_compiler.a src/broadcom/qpu/libbroadcom_qpu.a
	src/broadcom/libbroadcom-v42.a src/broadcom/cle/libbroadcom_cle.a src/broadcom/libv3d_neon.a src/compiler/nir/libnir.a
	src/compiler/libcompiler.a src/compiler/spirv/libvtn.a src/util/libmesa_util.a src/util/blake3/libblake3.a
	src/c11/impl/libmesa_util_c11.a"
# ProjectMalum's own test of the layer, as a program for XNU.
native() {
	T=$here/../tests/v3d42/native libs=
	for p in $parts; do libs="$libs $B/mac/$p"; done
	sed 's/\r$//' "$malum/tools/gpu_test/gpu_test.c" >"$B/gpu_test.c"
	# shellcheck disable=SC2046,SC2086
	$(cat "$B/mac.cc") -include "$T/missing.h" "$B/gpu_test.c" "$T/missing.c" "$B"/mac.o/*.o $libs $libs \
		-framework IOKit -framework CoreFoundation -lz -lc++ -o "$B/v3dtest"
	ls -la "$B/v3dtest"
}
# The survey of compiled shader libraries, for V3D 4.2 and, to compare, for the Pi 5's 7.1: $B/survey42, $B/survey71.
air() {
	local L=${LLVM:-llvm-config-21} run=$B/malum/malum-air2v3d/runtime metal=$B/malum/malum-metal/compositor I libs='' v o f p pids
	mkdir -p "$run" "$metal"
	cp -r "$malum"/../malum-air2v3d/runtime/. "$run/"; cp "$malum"/compositor/*.h "$metal/"
	find "$run" "$metal" -type f -exec sed -i 's/\r$//' {} +
	for p in "$here"/air/*.patch; do patch -d "$run" -p1 -s <"$p"; done
	I="-I$run -I$metal -I$("$L" --includedir) -D__STDC_CONSTANT_MACROS -D__STDC_FORMAT_MACROS -D__STDC_LIMIT_MACROS"
	for p in $parts; do [ ! -f "$B/pc/$p" ] || libs="$libs $B/pc/$p"; done
	# shellcheck disable=SC2086
	g++ -O2 -std=c++17 -fno-rtti -fno-exceptions -DNDEBUG -D_GNU_SOURCE $I -c "$run/air2nir_passes.cpp" -o "$B/air2nir_passes.o"
	for v in 42 71; do
		o=$B/air.o$v pids=; mkdir -p "$o"
		for f in "$layer"/mfv3d_{job,shader,offline,device}.c "$run"/air{2nir,_stitch,_reflect}.c "$here/../tests/v3d42/survey.c"; do
			# shellcheck disable=SC2046,SC2086
			$(sed "s/V3D_VERSION=42/V3D_VERSION=$v/" "$B/pc.cc") $I -c "$f" -o "$o/$(basename "$f" .c).o" & pids="$pids $!"
		done
		for p in $pids; do wait "$p"; done
		# shellcheck disable=SC2046,SC2086
		g++ -o "$B/survey$v" "$o"/*.o "$B/air2nir_passes.o" -Wl,--start-group $libs -Wl,--end-group -L"$("$L" --libdir)" \
			$("$L" --link-static --libs core bitreader ipo instcombine scalaropts transformutils analysis target) \
			-l:libzstd.so.1 -lxml2 -lz -lpthread -ldl -lm
	done
	ls -la "$B"/survey42 "$B"/survey71
}
export PIE_SDKROOT=${PIE_SDKROOT:-$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk}
[ $# -gt 0 ] || set -- pc mac
for t; do
	[ "$t" != air ] || { air; continue; }
	extra=(); export CFLAGS=-I$compat CXXFLAGS=-I$compat
	[ "$t" = pc ] || { extra=(--cross-file "$B/mac.cross"); unset CFLAGS CXXFLAGS; }
	[ -f "$B/$t/build.ninja" ] || meson setup "$B/$t" "$B/mesa" "${extra[@]}" --wrap-mode=nodownload -Dbuildtype=release \
		-Db_ndebug=true -Dvulkan-drivers=broadcom -Dgallium-drivers= -Dllvm=disabled -Dplatforms= -Dglx=disabled \
		-Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dvulkan-layers= -Dtools= \
		-Dzstd=disabled -Dexpat=disabled -Dxmlconfig=disabled -Dlibunwind=disabled -Dlmsensors=disabled \
		-Dvalgrind=disabled -Dbuild-tests=false -Dvideo-codecs= -Dperfetto=false >"$B/$t.setup.log" 2>&1 ||
		{ tail -5 "$B/$t.setup.log"; exit 1; }
	# shellcheck disable=SC2086
	nice ninja -C "$B/$t" -j "${JOBS:-8}" $parts >"$B/$t.log" 2>&1 || { grep -m9 "error" "$B/$t.log"; exit 1; }
	# The layer sees the same HAVE_... as Mesa itself.
	defines=$(ninja -C "$B/$t" -t commands src/broadcom/compiler/libbroadcom_compiler.a | awk '/vir\.c/ && !n++' | tr ' ' '\n' |
		grep '^-D' | sort -u | tr '\n' ' ')
	m=$B/mesa g=$B/$t/src
	includes="-I$layer -I$compat -I$m/include -I$m/src -I$m/src/broadcom -I$m/src/broadcom/cle -I$m/src/compiler
		-I$m/src/compiler/nir -I$m/src/gallium/include -I$m/src/util -I$g -I$g/broadcom -I$g/broadcom/cle -I$g/compiler
		-I$g/compiler/nir -I$g/util"
	cc="gcc -I$here/hostcompat"; [ "$t" = pc ] || cc="$TC/bin/cc -target arm64-apple-macosx15.0 -mcpu=cortex-a72+nocrypto -fno-stack-protector"
	echo "$cc -std=gnu11 -O2 -w -DV3D_VERSION=42 $defines $includes" | tr -s '\t\n' ' ' >"$B/$t.cc"
	mkdir -p "$B/$t.o"
	files="mfv3d_job mfv3d_shader mfv3d_offline mfv3d_device"; [ "$t" = pc ] || files="$files mfv3d_iokit"
	for f in $files; do $(cat "$B/$t.cc") -c "$layer/$f.c" -o "$B/$t.o/$f.o"; done
	[ "$t" = pc ] || native
	echo "$t: $(ls "$B/$t.o" | wc -l) parts of the layer, $(echo "$parts" | wc -w) of Mesa"
done
