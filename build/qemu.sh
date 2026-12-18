#!/usr/bin/env bash
# Build a pinned QEMU with the raspi4b machine (QEMU >= 9.0) for American Pi(e) smoke tests.
# Ubuntu 24.04 ships QEMU 8.2, which has no raspi4b.
#
# Builds in the Linux filesystem (fast) and installs to $PREFIX; nothing in /usr is touched
# apart from the build dependencies installed with apt.
#
# Usage (inside WSL Ubuntu):  build/qemu.sh
set -euo pipefail

QEMU_TAG=v11.1.4
QEMU_COMMIT=d82d183997549b1c62836a19621dad1cb48fbaf5   # v11.1.4^{} (annotated tag object is 1f34a7bb...)
SRC=${QEMU_SRC:-$HOME/build/qemu-$QEMU_TAG}
PREFIX=${QEMU_PREFIX:-$HOME/opt/qemu-$QEMU_TAG}

sudo apt-get install -y -q git build-essential ninja-build pkg-config python3-venv \
    libglib2.0-dev libpixman-1-dev flex bison libslirp-dev

if [ ! -d "$SRC/.git" ]; then
	git clone -q --depth 1 --branch "$QEMU_TAG" https://gitlab.com/qemu-project/qemu.git "$SRC"
fi
test "$(git -C "$SRC" rev-parse HEAD)" = "$QEMU_COMMIT" || { echo "unexpected QEMU commit" >&2; exit 1; }

mkdir -p "$SRC/build"
cd "$SRC/build"
../configure --prefix="$PREFIX" --target-list=aarch64-softmmu \
    --disable-docs --disable-werror --disable-gtk --disable-sdl --disable-vnc --enable-slirp
make -j"$(nproc)"
make install

"$PREFIX/bin/qemu-system-aarch64" --version | head -1
"$PREFIX/bin/qemu-system-aarch64" -M help | grep raspi4b
