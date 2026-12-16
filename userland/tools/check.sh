#!/usr/bin/env bash
# Build the M8c tools and check every binary links only libSystem.
#   wsl -d Ubuntu-26.04 -u root -- bash userland/tools/check.sh
set -euo pipefail
cd "$(dirname "$0")"
OTOOL=/usr/lib/pietoolchain/toolchain/prefix/bin/aarch64-apple-darwin-otool
make -j"$(nproc)" >/tmp/m8c-build.log 2>&1 || { grep -E 'error|Error' /tmp/m8c-build.log | head -40; exit 1; }
n=0 bad=0
while IFS= read -r f; do
	n=$((n + 1))
	deps=$("$OTOOL" -L "$f" | tail -n +2 | awk '{print $1}' | tr '\n' ' ')
	if [ "$deps" != "/usr/lib/libSystem.B.dylib " ]; then
		echo "FAIL: ${f#obj/root/} links: $deps"; bad=1
	fi
done < <(find obj/root -type f | sort)
echo "$n tools built; $( [ $bad = 0 ] && echo 'all link only libSystem' || echo 'some link more')"
find obj/root -type f | sed 's|obj/root/||' | sort | tr '\n' ' '; echo
exit $bad
