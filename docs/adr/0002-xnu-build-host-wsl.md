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
  0.3.6 `80a649f0`) and installs the resulting local .debs. No prebuilt Blueberry
  Pie binaries are downloaded.
- Only the SDK's architecture-independent package is built (`dpkg-buildpackage -A`);
  the darwin-arm64 runtime packages (which pull pinned binary ports from Blueberry
  Pie's apt archive) are not needed for kernel work.

## Consequences

- Kernel and kext builds use real ld64 (the linker XNU expects), not ld64.lld.
- Two WSL distros are in play: build in `Ubuntu-26.04`, run QEMU in `Ubuntu`.
  (QEMU can be built in 26.04 later to unify them.)
- The toolchain follows Blueberry Pie's versions; upgrades are explicit pin changes.
