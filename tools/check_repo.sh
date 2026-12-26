#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Checks the files that git tracks, before a commit or a release: nothing binary (so nothing of Apple's, and no build results),
# no keys, no home folders, an SPDX line in every source file, scripts that parse, links that lead somewhere.
#   bash tools/check_repo.sh          a few seconds; exit status 1 if something is wrong
set -uo pipefail
shopt -s lastpipe      # check() must run in this shell, or its result is lost
cd "$(dirname "$0")/.."
bad=0
check() { # what, then the findings on standard input
	local found; found=$(cat)
	if [ -z "$found" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "$found" | head -20 | sed 's/^/        /'; bad=1; fi
}

git ls-files --eol | awk -F'\t' '$1 ~ /^i\/-text/ && $2 !~ /\.png$/ {print $2}' | check "no binary files except .png"
git ls-files | grep -iE '\.(ipsw|dmg|aea|im4p|kext|dylib|pem|p12|bundle|img|hfs)$' | check "no system images, libraries or keys by name"
git ls-files -s | awk '{print $2}' | git cat-file --batch-check='%(objectsize) %(objectname)' | awk '$1 > 1000000' | check "no file over 1 MB"
git grep -nIE 'BEGIN [A-Z ]*PRIVATE KEY|gh[opsu]_[A-Za-z0-9]{30}|github_pat_[A-Za-z0-9]{20}|AKIA[0-9A-Z]{16}' | cut -c1-120 | check "no private keys or tokens"
git grep -nIiE '(c:[\\/]|/mnt/c/)users[\\/][a-z0-9]|/home/[a-z0-9]+/|/Users/[a-z0-9]+/' -- ':!LICENSES' | grep -v '/Users/Shared/' | cut -c1-120 | check "no home folders of a person"
# dwhdmi.c has NetBSD's licence text instead.
git grep -LI 'SPDX-License-Identifier' -- '*.sh' '*.ps1' '*.py' '*.c' '*.cpp' '*.m' '*.h' '*.s' '*.S' '*.mk' '*Makefile' \
	':!bootloader/american-pie/dwhdmi.c' | check "an SPDX line in every source file"
git grep -lIE '^#!.*[/ ](ba)?sh$' | while read -r f; do bash -n "$f" 2>&1; done | check "shell scripts parse"
if command -v python3 >/dev/null && python3 -c '' 2>/dev/null; then
	git ls-files '*.py' | python3 -c '
import ast, sys
for name in sys.stdin.read().split():
    try: ast.parse(open(name, encoding="utf-8").read(), name)
    except SyntaxError as e: print(e)' | check "Python programs parse"
	python3 -I tools/xnu_patches.py --check | grep ' differs$' | check "the patches in xnu/patches hold the sources in xnu/"
else
	echo "--    Python programs and patches: not checked, no python3 here"
fi
git ls-files '*.md' | while read -r f; do
	grep -oE '\]\([^)#[:space:]]+' "$f" | cut -c3- | grep -vE '^(https?|mailto):' | while read -r l; do
		[ -e "$(dirname "$f")/$l" ] || echo "$f: $l"
	done
done | check "links to files in this repository"
exit $bad
