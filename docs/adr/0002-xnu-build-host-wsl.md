# ADR 0002: Build XNU on Linux (WSL Ubuntu 26.04) with pietoolchain

Date: 2026-12-16. Status: accepted (decided by the project owner: "Set up WSL toolchain").

## Context

M4 needs XNU built for BCM2711. Apple's normal build needs XNU, Xcode and a
KDK. The project owner works on Windows. Blueberry Pie OS builds
xnu-12377.121.6 for the BCM2711 on Linux with its own BSD-2-Clause toolchain:
- `pietoolchain-host`: clang-21 wrappers, cctools-port (ld64, as, otool…), mig, xnu-make;
- `pietoolchain`: a darwin-arm64 SDK built from Apple's open-source releases.

## Decision

- A dedicated WSL distro, `Ubuntu-26.04`, for Darwin builds (clang-21 is its
  system compiler). The existing `Ubuntu` (24.04; American Pi(e), QEMU) and
  `Arch` distros are unchanged.
- `build/darwin-toolchain.sh` builds both toolchain packages **from source** at
  pinned tags and commits (pietoolchain-host 0.3.4 `52e78d2b`, pietoolchain
  0.3.6 `80a649f0`) and installs the resulting local .debs.
- Only the SDK's architecture-independent package is built (`dpkg-buildpackage -A`).

## Correction (2026-12-16, found while planning M8)

The original text said "No prebuilt Blueberry Pie binaries are downloaded". **That
was wrong.** Even with `-A`, pietoolchain's `userland/debs.mk` downloads **43 prebuilt
darwin-arm64 .debs** (22 libraries plus their -dev packages: bzip2, CoreFoundation,
ICU, IOKitUser, libarchive, OpenBSM, libedit, libiconv, libipsec, lz4, libmd, libsbuf,
libsysmon, libutil, libxml2, libxo, xxhash, ncurses, OpenPAM, openssl, xz, zlib) from
https://blueberrypieos.com/apt. It checks each against a SHA-256 pinned in
`userland/*/debs` and unpacks it into the SDK.

What this affects, as of M7:
- The pietoolchain-host tools (ld64, cctools, mig, wrappers): **not affected**. They
  are built entirely from source.
- The BCM2711 kernel (M4) and the static M7 init: **not affected**. They link none of
  those libraries.
- dyld, libSystem.B.dylib and all 30 of its dependencies: **built from source**
  (checked for M8 with `otool -L`).
- The SDK as installed **does** contain those prebuilt headers and libraries. Anything
  that links ncurses, libedit, zlib, openssl and so on would use the downloaded binaries.

Follow-up: M8 keeps prebuilt ports off the root filesystem (build/rootfs-m8.sh will
check provenance). M8d rebuilds the ports from their source repos so the downloads can
be dropped (docs/M8-plan.md).

## Consequences

- Kernel and kext builds use real ld64 (the linker XNU expects), not ld64.lld.
- Two WSL distros are in play: build in `Ubuntu-26.04`, run QEMU in `Ubuntu`.
  (QEMU can be built in 26.04 later to unify them.)
- The toolchain follows Blueberry Pie's versions; upgrades are explicit pin changes.
