# M8 plan: a minimal dynamic Darwin userland and a shell

Date: 2026-12-16. Status: plan (nothing in M8 built or run yet).
Builds on: M7 (QEMU), in which kernel.development.bcm2711 mounts an HFS+ md0 root and runs our static PID 1.

## Objective

On QEMU raspi4b, and later on the real Pi 4, boot to an **interactive shell on the serial
console**. The shell must be a dynamically linked Darwin program, loaded by **dyld** against
**libSystem**, with every runtime binary on the root built from source.

## What already exists (verified 2026-12-16)

| Piece | Where | Source | Evidence |
|---|---|---|---|
| dyld (dyld-1378, MH_DYLINKER) | `pkgroot/dyld/usr/lib/dyld` in the Ubuntu-26.04 build tree of pietoolchain 0.3.6 | Apple OSS, built from source | `otool -hv`: DYLINKER; 1,247,768 bytes |
| libSystem.B.dylib plus its 30 dependencies (libsystem_c, _kernel, _malloc, _pthread, _platform, libdispatch, libxpc, corecrypto replacement, compiler-rt, libunwind…) | `pkgroot/<project>/usr/lib/...` | **All 30 from source-built projects**; none from the prebuilt ports | `otool -L` closure, each file found in a source-built pkgroot project; total 6.2 MB |
| dyld's AMFI policy shim | `userland/dyld_policy/policy.c` (linked into dyld) | Blueberry Pie, BSD-2 | allows custom/no shared cache and fallback paths |
| Shell sources | blueberrypieos/`shell_cmds` (FreeBSD `sh`), `bash` (Apple bash-3.2), `zsh` | Apple OSS plus Debian packaging | `gh api …/contents` |
| Prebuilt ports in the SDK | 43 .debs for 22 libraries (ncurses, libedit, zlib, openssl, ICU, CF, IOKitUser…) | **Binary**, from blueberrypieos.com/apt, SHA-256-pinned | see ADR 0002 correction |

`pkgroot` = `/root/build/darwin-toolchain/pietoolchain/debian/build/build/pkgroot`.

## Steps (one tested component at a time)

### M8a: dyld plus libSystem plus a dynamic "hello"

- **Files:**
  - `userland/m8-init/init.c`: PID 1 v2, still static. It uses `fork`/`execve`/`wait4` to run a list of programs, then idles. A PID 1 that exits panics the kernel.
  - `userland/hello/hello.c`: dynamic, links libSystem; prints `uname`, `getpid` and an `NSGetExecutablePath`-style check.
  - `build/rootfs-m8.sh`: copies the libSystem closure and dyld from pkgroot into the image. The list is computed with `otool -L`, not hand-written. Also writes `/usr/lib`, `/usr/lib/system`, `/bin`, `/sbin`, `/dev`, `/tmp`, `/etc`.
- **Expected serial output:** `M8: hello from a dynamic Darwin program` from `/bin/hello`, then init's `M8: child exited 0`.
- **Known risks and how to see them:**
  1. *No dyld shared cache.* The XNU dyld usually expects one. The plan is to rely on dyld_policy's "no shared cache, fallback paths" flags. Watch for `dyld[1]: … shared cache` messages; `DYLD_PRINT_*` env vars can be passed by init.
  2. *Code signing / AMFI.* The kernel log showed "trust caches disabled". ld64's ad-hoc signatures should do; watch for `AMFI:` or `cs_invalid_page` lines.
  3. *4 KB kernel pages vs 16 KB user pages.* Blueberry Pie runs this combination on the Pi 4; watch for `mach_loader` errors.

### M8b: an interactive shell on the console

- **Shell choice:** **FreeBSD `sh` from Apple's shell_cmds**, built **without libedit** (`-DNO_HISTORY`). It needs nothing beyond libSystem, so no prebuilt ports end up on the root. bash and zsh would pull in ncurses (and pcre2 for zsh), which today come only as prebuilt ports. They are deferred to M8d.
- **Files:** `userland/sh/` (build recipe pinned to the blueberrypieos/shell_cmds commit; our own Makefile), init v2 runs `/bin/sh -i` with stdin, stdout and stderr on `/dev/console`.
- **Known risk: console input.** The M4 log had no serial input driver loaded (Blueberry Pie's PL011 driver is a kext, and kexts are not loaded yet). tansanrao needed an IOKit interrupt shim for UART RX (SPI 121).
  - First test whether xnu's built-in console (`serial=3`, `bsd/dev/arm/km.c`, which Blueberry Pie patches) already takes polled input.
  - If not, M8b grows a sub-step: load Blueberry Pie's `PIESerial` kext, or add a minimal RX path, documented as its own patch.
- **Test input:** QEMU's serial is stdio, so `run-raspi4b.sh` gets an input mode that feeds a scripted command file (`echo M8_SHELL_OK; uname -a`) into the UART after a delay.
- **Expected output:** the line `M8_SHELL_OK` echoed back by the shell.

### M8c: a few base tools

- `echo`, `uname`, `sleep`, `env` (shell_cmds); `ls`, `mkdir`, `rm` (file_cmds); `cat` (text_cmds).
- Build them only where they need libSystem alone; any tool that needs a port (for example libutil) waits for M8d.
- Expected: `ls -l /usr/lib/system` and `cat /etc/motd` work from the shell.

### M8d (optional): ports from source

- Rebuild the 22 ports from their blueberrypieos source repos with `dpkg-buildpackage -a darwin-arm64`, put them in `PIE_DEB_CACHE`, and rebuild the SDK. Then no downloaded binaries remain.
- This unlocks bash and zsh (ncurses), `ls` colour, and so on.

## Build and test commands (as they will be)

```sh
# Ubuntu-26.04
wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m8.sh            # -> out/m8-root.hfs, out/m8.bundle
# Ubuntu (QEMU)
tests/qemu/run-raspi4b.sh tests/qemu/M8a-expected.txt 60 -- -initrd out/m8.bundle
tests/qemu/run-raspi4b.sh tests/qemu/M8b-expected.txt 60 --input tests/qemu/M8b-input.txt -- -initrd out/m8.bundle
```

## Validation

- Every M8 step has an `Mx-expected.txt` and passes twice from cold boot in QEMU.
- `build/rootfs-m8.sh` prints the provenance of every file it puts on the root (pkgroot project or our own build). It fails if a file comes from a downloaded port.
- Hardware acceptance follows the real Pi 4 M1/M2 run (separate).

## Limits (by design)

- No launchd (Apple's open-source launchd-842 is only used for headers by pietoolchain); our init stays PID 1.
- No dyld shared cache, no kexts, single user, RAM-disk root (read-mostly, lost on reboot).
- This is open-source Darwin 25, not XNU 27 userland (see M0 report §11).
