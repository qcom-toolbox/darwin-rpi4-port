#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# How good is the headphone jack's signal path (userland/audio/dsp.h)? Noise, highest level, the treble, mirror images. On the PC.
set -euo pipefail
cd "$(dirname "$0")"; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
"${CC:-cc}" -O2 -fassociative-math -fno-signed-zeros -fno-trapping-math -Wall -Wextra -I../../userland/audio dsp_test.c -o "$O/t" -lm
"$O/t"
