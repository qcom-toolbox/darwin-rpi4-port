#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Build the tools and check what every binary links: libSystem, plus (M8d) only port libraries
# that our from-source builds provide in out/ports-root (build/ports.sh, build/ports-root.sh).
#   wsl -d Ubuntu-26.04 -u root -- bash userland/tools/check.sh
set -euo pipefail
cd "$(dirname "$0")"
OTOOL=/usr/lib/pietoolchain/toolchain/prefix/bin/aarch64-apple-darwin-otool
PORTS_ROOT=$(cd ../.. && pwd)/out/ports-root
make -j"$(nproc)" >/tmp/m8c-build.log 2>&1 || { grep -E 'error|Error' /tmp/m8c-build.log | head -40; exit 1; }
n=0 bad=0 withports=0
while IFS= read -r f; do
	n=$((n + 1))
	extra=""
	for d in $("$OTOOL" -L "$f" | tail -n +2 | awk '{print $1}'); do
		[ "$d" = /usr/lib/libSystem.B.dylib ] && continue
		if [ -e "$PORTS_ROOT$d" ]; then extra="$extra ${d##*/}"; else echo "FAIL: ${f#obj/root/} links $d (not libSystem, not a from-source port)"; bad=1; fi
	done
	[ -z "$extra" ] || { withports=$((withports + 1)); echo "${f#obj/root/}:$extra"; }
done < <(find obj/root -type f | sort)
echo "$n tools built; $withports link from-source port libraries; $( [ $bad = 0 ] && echo 'nothing else beyond libSystem' || echo 'SOME LINK MORE')"
exit $bad
