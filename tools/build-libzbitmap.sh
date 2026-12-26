#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# M12 phase 2: build eafer/libzbitmap (MIT, (c) 2022 Corellium LLC, Ernesto A. Fernández), the
# LZBITMAP decoder that APFS transparent compression type 14 needs (tools/decmpfs.py), as a shared
# library, from source at a pinned commit. Nothing of it is committed to this repository.
#   wsl -d Ubuntu-26.04 -u root -- bash tools/build-libzbitmap.sh     -> /root/build/libzbitmap/libzbitmap.so
set -euo pipefail
COMMIT=2fcb0809f5879697c6f97df8058e9f7b1df96e0d
S=/root/build/libzbitmap
[ -d "$S/.git" ] || git clone -q https://github.com/eafer/libzbitmap "$S"
git -C "$S" checkout -q "$COMMIT"
test "$(git -C "$S" rev-parse HEAD)" = "$COMMIT"
H=$(dirname "$(find "$S" -name libzbitmap.h | head -1)")
cc -O2 -fPIC -shared -I"$H" -o "$S/libzbitmap.so" "$S/libzbitmap.c"
echo "built $S/libzbitmap.so"
