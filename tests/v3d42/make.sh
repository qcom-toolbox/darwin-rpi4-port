#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause
# M14: the scripts for the Pi's GPU (scenes.c), made on the PC: tests/v3d42/make.sh SCENES-PROGRAM OUTPUT-DIR
set -e
here=$(cd "$(dirname "$0")" && pwd); t=$(mktemp -d); trap 'rm -r "$t"' EXIT
for s in ${SCENES:-triangle depth texture}; do
	"$1" $s 0x10000 > "$t/1" 2> "$2/$s.log"
	"$1" $s 0x1010000 > "$t/2" 2>> "$2/$s.log"
	python3 "$here/relocate.py" "$t/1" "$t/2" 0x10000 > "$2/$s.gpu"
	wc -c "$2/$s.gpu"
done
