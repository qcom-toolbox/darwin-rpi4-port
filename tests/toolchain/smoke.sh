#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Smoke test for the Darwin cross toolchain (build/darwin-toolchain.sh), run in Ubuntu-26.04:
#   wsl -d Ubuntu-26.04 -u root -- bash tests/toolchain/smoke.sh
# Builds a user-space C program against the SDK's libSystem and checks the Mach-O it gets.
set -euo pipefail
TC=/usr/lib/pietoolchain/toolchain
P=$TC/prefix/bin
export PIE_SDKROOT=$TC/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk   # the wrapper adds -isysroot only when this is set
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

cat >"$T/hello.c" <<'EOF'
#include <stdio.h>
#include <sys/utsname.h>
int main(void)
{
	struct utsname u;
	uname(&u);
	printf("hello from %s %s\n", u.sysname, u.machine);
	return 0;
}
EOF

"$TC/bin/cc" -mcpu=cortex-a72 -O2 -o "$T/hello" "$T/hello.c"
"$P/aarch64-apple-darwin-otool" -hv "$T/hello"
"$P/aarch64-apple-darwin-otool" -L "$T/hello"
"$P/aarch64-apple-darwin-otool" -l "$T/hello" | grep -A4 LC_BUILD_VERSION

fail=0
"$P/aarch64-apple-darwin-otool" -hv "$T/hello" | grep -q 'ARM64 .* EXECUTE' || { echo "FAIL: not an arm64 MH_EXECUTE"; fail=1; }
"$P/aarch64-apple-darwin-otool" -L "$T/hello" | grep -q 'libSystem.B.dylib' || { echo "FAIL: not linked to libSystem"; fail=1; }
if "$P/aarch64-apple-darwin-otool" -tv "$T/hello" | grep -qE '\s(cas|casa|casal|ldadd|ldaddal|swp|ldapr)\s'; then
	echo "FAIL: LSE/RCPC instructions in code built for cortex-a72"; fail=1
fi
[ $fail = 0 ] && echo "PASS: SDK build of a libSystem program"
exit $fail
