# Development log

What was tried, measured and got wrong, in order of time; the newest entry is at the end. "The owner" is the person who runs the
project. Names such as `raspi4b-20261224T191333.log` or `out/...` are files on the owner's computer, not in the repository.

## 2026-12-16: M0 research, day 1

- Created the project folder and `refs/` with shallow clones: blueberrypieos/pieboot, blueberrypieos/xnu, Cam396/ProjectMalum, HackSucks/HackintARM, Inokinoki/xnu-bcm2837-hackintosh, A64Core/A64CorePkg, steventroughtonsmith/GenericBooter-RPi, apple-oss-distributions/xnu.
- Confirmed: XNU 27 "Golden Gate" is real (announced at WWDC, June 2026).
- Confirmed: no existing project is called "American Pi(e)". It is this project's own bootloader, to be written.
- Newest public XNU source tag: xnu-12377.121.6 (Darwin 25 line). No XNU 27 kernel source is public.
- QEMU Cortex-A72 model: ID_AA64MMFR0 = 0x00001124 (no 16 KB granule), ID_AA64ISAR0 = 0x00011120 (no LSE). To be checked on real silicon in M2.
- Main finding: Blueberry Pie OS (xnu-12377.121.6 plus BCM2711 patches, BSD-2 drivers) and pieboot (BSD-2) already boot XNU on the Pi 4. tansanrao/xnu-on-pi reached zsh on QEMU raspi4b.
- Wrote docs/M0-research-report.md (draft 1).
- Open decisions: D1 (American Pi(e) from scratch vs pieboot fork), D2 (language), D3 (direct kernel8.img vs U-Boot chainload), U4 (XNU build host).
- Nothing has been built or run on hardware yet.

## 2026-12-16: D1 decided, American Pi(e) forked from pieboot

- Decision (project owner): start American Pi(e) from pieboot. Recorded in docs/adr/0001-american-pie-from-pieboot.md.
- Made the project a git repo (LF line endings enforced via .gitattributes, refs/ ignored).
- Imported pieboot tag 0.1.4 (2fde8cd) unchanged with `git subtree add --squash` into bootloader/american-pie/.
- Rebrand: version.h, banner and ADT firmware-version now say `American Pi(e) 0.0.1 (pieboot 0.1.4)`; output file american-pie.bin; debian/ removed; upstream README kept as README.pieboot.md. Protocol names (pieboot,* / pieboot.* / PIEBUNDL) are deliberately unchanged.
- Host tests (WSL Ubuntu 24.04, cc): place-test PASS, vop2ovl-test PASS, **dsipanel-test FAIL** ("no pie,id: parsed"). Unmodified upstream 0.1.4 fails the same case, so it is pre-existing upstream and only affects RK3566 DSI panels, not the Pi 4. rkdsi-test did not run because make stopped at the first failure.
- Not yet done: the firmware build itself. WSL has no clang-20/lld-20/llvm-20, and installing them needs sudo in WSL.

## 2026-12-16: first American Pi(e) build

- Installed clang-20 / lld-20 / llvm-20 (Ubuntu 20.1.2-0ubuntu1~24.04.3) in WSL Ubuntu 24.04.
- `make` in bootloader/american-pie: clean build, no warnings (-Werror). american-pie.bin is 200,680 bytes, sha256 dd40fc0093aab531e90f5869e755d4161ac1d804d899379c0a1eefeef1934b8f (build is not yet checked for reproducibility).
- Static checks: Linux arm64 Image magic "ARMd" at 0x38; image_size field 0x44c8a0; banner "American Pi(e) 0.0.1 (pieboot 0.1.4)" present; 0 LSE/RCPC/PAC instructions in the disassembly (built for cortex-a53+nocrypto, a subset of the A72).
- Not yet run: neither on QEMU raspi4b nor on the real Pi 4. That run is M1.

## 2026-12-16: American Pi(e) boots on QEMU raspi4b

- Rebuilt american-pie.bin: same sha256 dd40fc00…4b8f as the first build, so the build is reproducible on this host.
- Ubuntu 24.04 QEMU is 8.2 (no raspi4b). The Arch WSL package database is stale (404), and fixing it needs a full `pacman -Syu`, so Arch was left alone.
- Added build/qemu.sh: QEMU v11.1.4 (commit d82d1839…) built from source into ~/opt/qemu-v11.1.4 (aarch64-softmmu only). Lists `raspi4b Raspberry Pi 4B (revision 1.5)`.
- Added tests/qemu/fetch-dtb.sh: bcm2711-rpi-4-b.dtb from raspberrypi/firmware @65b6a5a7, sha256 9b572c00…d8fb.
- Added tests/qemu/run-raspi4b.sh plus M1-expected.txt. Result: **4/4 PASS**. UART output:
  `American Pi(e) 0.0.1 (pieboot 0.1.4): boot shim for xnu, EL2, FDT at 0x8000000, Raspberry Pi 4 Model B`
  then framebuffer 640x480x32 at 0x3c100000, `PSCI over HVC for 4 spin-table CPU(s)`, then `fatal: no initrd` (expected: no kernel supplied).
- M1 is **not** accepted yet: that needs the same banner on the real Pi 4 over serial.

## 2026-12-16: M3 in QEMU, a Mach-O payload loaded and entered at EL1

- ld64.lld-20 cannot make a kernel-style Mach-O: it ignores `-static` and `-image_base` and emits LC_MAIN. Apple's ld64 (which links real xnu) does not run on Linux. So the test payload is linked as ELF and wrapped by the new tools/elf2macho.py: one LC_SEGMENT_64 per PT_LOAD, plus LC_UNIXTHREAD with pc = e_entry. Used only for test payloads.
- tests/payloads/m3-hello: start.S plus main.c, linked at 0xfffffe0007004000 with explicit PHDRS, so the output is exactly __TEXT (0xefa bytes) and __DATA (16 KB zero-fill stack). No relocations. Built for cortex-a72+nocrypto.
- QEMU raspi4b run with `-initrd m3-hello.macho`: **8/8 PASS** (tests/qemu/M3-expected.txt). American Pi(e) placed physBase 0x7000000 (virtBase 0xfffffe0007000000), copied both segments, built a 94,900-byte ADT and entered at pa 0x7004000. The payload reported:
  - CurrentEL = EL1, MMU off, x0 = boot_args at 0x7028000;
  - boot_args Revision 2 / Version 2, physBase/virtBase/memSize/topOfKernelData/deviceTreeP consistent;
  - ADT root: 5 properties, 6 children; name "device-tree", compatible "raspberrypi,4-model-b", model "Raspberry Pi 4 Model B".
  - QEMU A72 ID registers: MIDR 0x410fd083, ID_AA64MMFR0 0x1124 (no 16 KB granule), ID_AA64ISAR0 0x11120 (no LSE), ID_AA64ISAR1 0 (no PAC/RCPC). This is QEMU's model; the real BCM2711 values are still to be read in M2 on hardware.
- QEMU differences noticed: timebase 62.5 MHz (the real Pi 4 is 54 MHz); RAM only 0x0-0x3bf80000 (first bank); boot-args carry the DTB's Linux `bootargs` (use `-append` to replace them).
- Payload limitation: the UART address is fixed (0xfe201000) instead of being read from the ADT.
- M3 is accepted in QEMU only. Hardware acceptance still waits for M1/M2 on the real Pi 4.

## 2026-12-16: Darwin cross toolchain in WSL (U4 decided, ADR 0002)

- Decision (project owner): build XNU on Linux in WSL, not on a Mac.
- Installed a separate WSL distro, Ubuntu-26.04 (26.04.1 LTS, 32 CPUs, 15 GB RAM), because pietoolchain needs clang-21 and Ubuntu 24.04 has none.
- build/darwin-toolchain.sh builds from source and installs:
  - pietoolchain-host 0.3.4 (52e78d2b): aarch64-apple-darwin-{ld,as,ar,otool,nm,lipo,strip,…}, mig, clang-21 wrappers, xnu-make. Its package test (toolchain/tests/reproducible.py) passed during the build.
  - pietoolchain-sdk 0.3.6 (80a649f0, `-A` only): MacOSX.sdk under /usr/lib/pietoolchain/toolchain/sdk/…, 6,708 files, including Kernel.framework headers and libSystem.B.dylib.
- ld64 check: the M3 payload linked by ld64 (`-static -pagezero_size 0x0 -image_base 0xfffffe0007004000`, the same flags XNU's makedefs use) has __TEXT/__DATA/__LINKEDIT plus LC_UNIXTHREAD. Without `-pagezero_size 0x0` ld64 adds a 4 GB __PAGEZERO at 0, which American Pi(e) would take as the kernel base. QEMU raspi4b: **8/8 PASS**, entered at 0x7007110. The elf2macho variant still passes 8/8 (M3-expected now matches only the kernel-range prefix).
- tests/toolchain/smoke.sh: a C program built against the SDK is an arm64 MH_EXECUTE linked to /usr/lib/libSystem.B.dylib, with no LSE/RCPC instructions. **PASS**. Note: the cc wrapper needs PIE_SDKROOT, or it uses the Linux host headers.
- Next: M4, build xnu-12377.121.6 for a BCM2711 machine config.

## 2026-12-16: M4 in QEMU, XNU boots on raspi4b through American Pi(e)

- Decision (project owner): M4 starts from Blueberry Pie OS's patches rather than our own minimal series.
- build/xnu-bcm2711.sh plus build/xnu-bcm2711.mk: clone blueberrypieos/xnu tag 12377.121.6+pie17 (7adef19d) with shallow submodules (Apple xnu-12377.121.6 and others), then follow their debian/rules steps limited to BCM2711:
  - patched tree;
  - kernel SDK plus installhdrs;
  - firehose, cckext, pthread, hfs, piecrypto, iostorage and ZFS libraries (all built into this kernel's config);
  - `xnu-make KERNEL_CONFIGS=DEVELOPMENT MACHINE_CONFIGS=BCM2711`.

  No kexts, no other SoCs. The build succeeded first try in WSL Ubuntu-26.04.
- Output out/xnu/kernel.development.bcm2711: arm64 MH_EXECUTE (PIE), 25 load commands, __TEXT at 0xfffffff007004000, sha256 f7a98860e7480e4586bc40242cd03237abfe11377ace29054bc20a6c2be67aae.
- QEMU raspi4b, bare kernel as initrd, `-append "debug=0x8 serial=3 -v"`: **8/8 PASS** (tests/qemu/M4-expected.txt).
  - American Pi(e) placed physBase 0xb000000 / virtBase 0xfffffff007000000 and entered at 0xfffffff0075ee488 (va).
  - The kernel printed `Darwin Kernel Version 25.5.0: Thu Dec 10 04:00:00 UTC 2026; root:/usr/src/pie/obj/DEVELOPMENT_ARM64_BCM2711`, "iBoot version: American Pi(e) 0.0.1 (pieboot 0.1.4)" (from our ADT firmware-version), RPiPlatformExpert PSCI 0.2, RPiGIC 224 interrupts, the MAC framework, BSD networking init, RPiSDHCI (no card), ZFS 2.4.1.
  - It then waits for an Apple_HFS IOMedia root, as expected with no root filesystem.
- Seen but not yet checked:
  - SMP: the log does not show how many CPUs started (M6).
  - `cpu_features0` reports AES/SHA in QEMU's A72 model; the real BCM2711 has no crypto, and the kernel is built +nocrypto.
  - RAM: only the first bank (0x0-0x3bf80000) is described.
  - The watchdog driver detects QEMU and leaves the watchdog unarmed.
- M4 is reached in QEMU only. Next: M5/M7, an HFS+ RAM-disk root so it gets past the root wait, and the real-hardware run for M1/M2.

## 2026-12-16: M7 in QEMU, HFS+ RAM-disk root and our PID 1

- userland/m7-init: a static Darwin arm64 PID 1 installed as /sbin/launchd. Raw BSD syscalls (`svc #0x80`, x16 = number); no dyld, no libSystem. Linked by ld64 with `-static -pie -adhoc_codesign`, so it keeps the hard 4 GB __PAGEZERO that xnu's mach_loader requires of 64-bit programs. Output: MH_EXECUTE PIE plus LC_UNIXTHREAD plus LC_CODE_SIGNATURE.
- build/hfs-tools.sh: hfsprogs (Ubuntu, mkfs.hfsplus) plus mozilla/libdmg-hfsplus @fa1f1561 built from source (`hfsplus` adds files without mounting; WSL has no hfsplus module).
- build/rootfs-m7.sh: 8 MB HFS+ "M7Root" with /dev and /sbin/launchd (755, root). Bundled by American Pi(e)'s mkbundle.py with the BCM2711 kernel and `rd=md0 debug=0x8 serial=3 -v`. Output: out/m7.bundle, 31 MB.
- QEMU raspi4b `-initrd out/m7.bundle`: **7/7 PASS** (tests/qemu/M7-expected.txt). Kernel log:
  - `Added memory device md0/rmd0`;
  - `BSD root: md0, major 3, minor 0`;
  - `hfs: mounted M7Root on device b(3, 0)`;
  - `load_init_program: attempting to load /usr/appleinternal/sbin/launchd.development` (absent), then `/sbin/launchd`.
- PID 1 then printed: /dev/console opened as fd 0, pid 1, ppid 0, and three 1-second `select()` heartbeats.
- Notes:
  - libdmg-hfsplus writes file dates one month early (11/16). This is cosmetic.
  - The DTB's Linux bootargs are still prepended to our boot-args; xnu ignores them.
  - Still QEMU only, single-CPU status unknown (M6), and no dyld/libSystem userland yet (M8).

## 2026-12-16: M8 planned, and a correction to ADR 0002

- **Correction:** the pietoolchain SDK build (`-A`) did download 43 prebuilt darwin-arm64 .debs (22 libraries plus -dev) from blueberrypieos.com/apt, SHA-256-pinned, via userland/debs.mk. ADR 0002 and the toolchain entry above wrongly said no prebuilt binaries were downloaded; ADR 0002 now has a correction section.
  - Nothing booted so far used them: not the kernel, not the static init, not the smoke-test program (which links only source-built libSystem).
- Inventory for M8:
  - dyld-1378 (MH_DYLINKER, 1.2 MB), libSystem.B.dylib and all 30 of its dependencies are in pietoolchain's pkgroot, built from source; the closure is 6.2 MB.
  - Shell sources exist as Blueberry Pie ports of Apple's shell_cmds (FreeBSD sh), bash-3.2 and zsh.
- Wrote docs/M8-plan.md:
  - M8a: dyld plus libSystem plus a dynamic hello, run by a static init v2 (fork/execve/wait4).
  - M8b: FreeBSD sh without libedit as an interactive console shell. Risk: serial input with no kexts loaded.
  - M8c: a few base tools.
  - M8d: rebuild the 22 ports from source.

## 2026-12-16: M8a in QEMU, dyld plus libSystem run a dynamic program

- userland/m8-init: static PID 1 v2. It runs /bin/hello with fork/execve/wait4 on /dev/console (dup2 to fds 0-2) and reports the exit status.
- userland/hello: dynamic program linked against the SDK's libSystem (ad-hoc signed). It exercises stdio, uname, _NSGetExecutablePath, _dyld_image_count, sysctl hw.ncpu, malloc and a pthread.
- build/rootfs-m8.sh: 48 MB HFS+ root.
  - It computes the dylib closure of /bin/hello with otool -L and copies dyld plus the 30 dylibs from pietoolchain's pkgroot.
  - Provenance check: any file from a prebuilt-port project (userland/*/debs) is refused. Result: 33 files, all from source-built projects or our own code; list in out/m8-root.manifest.
- First boot: `execve failed, errno 14` (EFAULT). Cause: clang put init's argv/envp string-pointer tables in __DATA,__const, and a static PIE gets slid by the kernel but has no dyld to apply rebases. otool showed unslid 0x100003f3a/0x100003f53 there.
  - Fix: build the tables at run time from PC-relative addresses.
  - The m8-init Makefile now refuses a binary with a __const section.
- Result: **10/10 PASS** on two cold boots (tests/qemu/M8a-expected.txt).
  - hello runs as pid 2 with uname `Darwin 25.5.0 arm64` and path /bin/hello.
  - 31 dyld images, no dyld shared cache needed.
  - `hw.ncpu = 4`: the kernel knows 4 CPUs; whether all run is still M6.
  - malloc 1 MB ok, pthread ok, exit 0.
- No AMFI/code-signing complaints with ld64's ad-hoc signatures.
- Next: M8b, FreeBSD sh from shell_cmds (no libedit) on the console. Open risk: serial input.

## 2026-12-16: M8b in QEMU, an interactive shell on the serial console

- userland/sh: FreeBSD sh from Apple's shell_cmds (blueberrypieos/shell_cmds @1a96a6fa, our own Makefile derived from their debian/rules), built with -DNO_HISTORY and no libedit. 200 KB, links only /usr/lib/libSystem.B.dylib, so the root still holds no prebuilt-port files (34 entries).
- init v3: runs /bin/hello, then `/bin/sh -i` as a session leader with /dev/console as its controlling terminal (setsid, open, TIOCSCTTY, dup2 to 0-2). PS1 is `darwin-rpi4# `.
- tests/qemu/run-raspi4b.sh: new INPUT / INPUT_DELAY / INPUT_GAP options type lines into the UART (CR-terminated).
- **Console input works with no kexts loaded.** The kernel's built-in console reads the PL011, so the M8 plan's input risk did not happen.
- Findings while getting to PASS:
  1. With 1 s gaps, `exit 3` was lost: it was typed while /bin/hello (started from the shell; dyld under TCG takes several seconds) was running, and it never appeared. With 6 s gaps every line arrives. Typing while a child runs is not reliable yet. Not yet known whether the cause is the PL011 RX FIFO overflowing (16 bytes), polling, or the tty. Hardware will tell; note for M10.
  2. After `exit 3`, init printed nothing. Cause: when the session leader (sh) with a controlling terminal exits, the kernel revokes that terminal, including init's own /dev/console descriptors. init now reopens /dev/console after waiting for a tty child, as init(8)/launchd do. After that, init reports `/bin/sh exited 3`.
- Result: **6/6 PASS** on two cold boots (tests/qemu/M8b-expected.txt): `M8_SHELL_42` (arithmetic), `M8_PWD=/usr/lib/system` (cd), `M8_GLOB=libsystem_kernel.dylib` (readdir and globbing), /bin/hello run from the shell (fork/exec from a dynamic program), `exit 3` reported by init. M8a re-run with init v3: PASS.
- Next: M8c base tools (shell_cmds/file_cmds/text_cmds subsets that need only libSystem).

## 2026-12-16: M8c in QEMU, base tools

- userland/tools: tools.mk includes a Blueberry Pie tool repo's own debian/tools.mk (per-tool SRCS/DIR/FLAGS/LIBS) and builds only the named tools with pietoolchain's tool flags. It **errors out** for a tool with any _LIBS (anything beyond libSystem) or yacc/lex/C++ sources. Pinned: shell_cmds @1a96a6fa, file_cmds @6a87df50, text_cmds @a11b2099.
- 29 tools, all checked by userland/tools/check.sh to link only /usr/lib/libSystem.B.dylib:
  - shell_cmds: uname sleep env pwd echo date hostname printenv true false yes basename dirname which kill
  - file_cmds: mkdir rm cp mv ln chmod touch stat
  - text_cmds: cat head uniq tr cut sed
- Deferred to M8d, because they need prebuilt ports: ls (libutil, curses), tail and du (libutil), wc and df (libxo), grep (bz2/lzma/z). id is left out because it uses OpenBSM headers.
- Bug on the way: the first build made only 3 tools, because make's default goal was the first tool's rule. Fixed with .DEFAULT_GOAL := all.
- Root: tools installed in their own /bin and /usr/bin, plus /etc/motd; 64 manifest entries, still no prebuilt-port files.
- Result: **7/7 PASS** on two cold boots (tests/qemu/M8c-expected.txt). Output checked: `uname -sm | tr` → DARWIN ARM64; `head | cut` on /etc/motd; `cut | sed` → dEf; `stat -f` → /bin/sh 100755; `which sed` → /usr/bin/sed; `date -u -r 0` → Thu Jan 1 00:00:00 UTC 1970; exit 0 reported by init. M8b re-run: PASS.
- Finding: **the md0 root is read-only** (`touch /tmp/m8c` fails, so M8_ROOT_1_RO). xnu mounts root read-only, and on XNU launchd remounts it. Next: init remounts / read-write (mount(2) with MNT_UPDATE), or a tmpfs-like /tmp. Needed before anything writes.

## 2026-12-16: read-write root

- init now remounts / read-write at boot: mount(2) "hfs" on "/" with MNT_UPDATE and no MNT_RDONLY.
  - The argument block is a char *fspec followed by a zeroed struct hfs_mount_args. mount_common copies in and steps over fspec for local filesystems even on an update; hfs_mount asserts the arguments are present.
  - Kernel log: `M8: init: remounted / read-write`.
- QEMU raspi4b, tests/qemu/M8rw-*.txt: **6/6 PASS** (one boot so far). The shell creates, copies (cp), renames (mv), symlinks (ln -s), reads and recursively removes (rm -r) files under /tmp.
- Not yet run: a second cold boot of this test, and an M8a/b/c regression run with the new init.
- Pushed to a private GitHub repo (qcom-toolbox/darwin-rpi4-port) at the project owner's request.

## 2026-12-17: M8 suite, serial console checked for hardware, USB-drive boot notes

- tests/qemu/run-m8-suite.sh runs every M8 check in one go. With init v4 (read-write remount): M8rw 6/6 (its second cold boot), M8a 10/10, M8b 6/6, M8c 7/7. **All PASS.**
- **Serial console on real hardware** (the project owner asked where the UART adapter goes and whether serial is right):
  - Found a real gap. On a stock Pi 4, `serial0` (header pins 8/10) is the mini UART (`brcm,bcm2835-aux-uart`), and the PL011 is wired to Bluetooth.
  - American Pi(e)'s find_console() accepts stdout-path only for PL011/8250 and otherwise falls back to the first PL011. Without `dtoverlay=disable-bt`, all output would have gone to the Bluetooth chip. bootloader/american-pie/README.md's config.txt now has it.
  - fetch-dtb.sh also fetches overlays/disable-bt.dtbo (same pinned firmware commit) and builds bcm2711-rpi-4-b-disable-bt.dtb with fdtoverlay. tests/qemu/check-serial-dtb.sh results:
    - overlaid tree: serial0 = PL011, enabled, stdout-path serial0:115200n8, Bluetooth disabled, **PASS**;
    - stock tree: fails as expected.
  - Pin mux: the overlay empties uart0_pins on purpose, so the firmware (`enable_uart=1`) muxes GPIO14/15.
  - Baud: the firmware's 115200 is kept by American Pi(e) (uart_setup() skips an enabled PL011) and by xnu (pl011_uart_init() never writes the divisors).
  - QEMU with the overlaid tree (`DTB=` option added to run-raspi4b.sh): M8a 10/10.
  - Wiring: pin 6 GND, pin 8 TXD to the adapter's RX, pin 10 RXD to the adapter's TX; 3.3 V adapter; 115200 8N1 (docs/hw/serial-console.md).
- The project owner will boot from an external USB drive. docs/hw/usb-boot.md: the firmware loads everything into RAM, so nothing changes for M1-M8. It covers BOOT_ORDER (check only, never written by this project), power for a spinning HDD, the FAT32 partition contents, config.txt and cmdline.txt. A staging script for that partition is not written yet.

## 2026-12-17: USB boot drive prepared for the first hardware boot

- build/stage-pi-boot.sh assembles the Pi 4 boot partition into out/pi-boot/ (73 MB):
  - firmware from raspberrypi/firmware @65b6a5a7 (start4.elf, fixup4.dat, bcm2711-rpi-4-b.dtb, overlays/disable-bt.dtbo), SHA-256s recorded in build/pi-firmware.sha256; the DTB matches the one already pinned;
  - american-pie.bin (same reproducible hash dd40fc00…);
  - xnu.bundle = out/m8.bundle;
  - config.txt (enable_uart=1, dtoverlay=disable-bt) and cmdline.txt (-v).
- The drive (disk 4, ASMedia ASM1153E, 111.8 GB) held a BananaOS x86 UEFI install plus a 110.8 GB Linux partition. The project owner chose to erase it.
  - build/prepare-pi-usb-drive.ps1 runs elevated (UAC accepted by the owner) and refuses any disk that is not USB, is boot/system, or does not match the expected name and size.
  - Result: an MBR with one active 1 GiB FAT32 partition (type 0x0C, PIBOOT); the rest unallocated.
- Copied out/pi-boot to it; **8/8 files verified by SHA-256** on the drive.
- tests/hw/first-boot-expected.txt lists the serial lines to expect, from M1 through the shell prompt.
- Not yet booted on hardware.

## 2026-12-17: first boot on the real Raspberry Pi 4: M1 PASS, kernel silent after entry

- Hardware: Raspberry Pi 4 Model B **Rev 1.4, 8 GB**; boot from the USB drive (ASM1153E, blue USB 3 port, no SD card); console through a CP2102 adapter on pins 6/8/10.
  - The CP2102 first had no Windows driver (error 28); the owner installed it, and it became COM3.
- tests/hw/serial-read.ps1 records COM3 at 115200 8N1 into tests/hw/logs/ (git-ignored: the captured boot-args hold the board's MAC address) and can type lines (`-Send ENTER,...`).
- **M1 PASS on hardware.** American Pi(e) printed on the PL011, so the `dtoverlay=disable-bt` routing, 115200 and the wiring are confirmed. Lines:
  - `American Pi(e) 0.0.1 (pieboot 0.1.4): boot shim for xnu, EL2, FDT at 0x2aa45e00, Raspberry Pi 4 Model B Rev 1.4`;
  - firmware framebuffer 1184x624x32; PSCI over HVC for 4 spin-table CPUs; display pool 96 MB;
  - RAM 0x0-0x3b300000, 0x40000000-0xfc000000, 0x100000000-0x1fff80000 (all 8 GB, with the VideoCore and peripheral holes);
  - 4 CPUs, timebase **54 MHz** (QEMU: 62.5 MHz);
  - firmware FDT at 0x2aa45e00 and initrd 0x2aa54000-0x2f000000 (the whole 73 MB bundle loaded from USB);
  - physBase 0x7000000, all 10 kernel segments copied, RAM disk 50,331,648 bytes, device tree 99,080 bytes;
  - `entering kernel at 0x75ee488`.
- **Then nothing**, for about 2.5 minutes and also after an Enter. No kernel banner. In QEMU the same bundle prints its banner within a second, so on hardware the kernel stops, or prints elsewhere, before its serial console starts.
- Blueberry Pie's working Pi 4 config.txt (blueberrypieos/rpi-firmware debian/config.txt @ced1b81) matches ours, including `dtoverlay=disable-bt`. Theirs also has `disable_overscan=1` and `dtoverlay=vc4-kms-v3d` (graphics only).
- Candidates to test, cheapest first:
  1. Does the kernel print on HDMI (`-v`: text console on the framebuffer)?
  2. The 8 GB layout: QEMU only had about 1 GB; try `total_mem=1024`.
  3. Firmware version differences.
  4. Real-cache effects that QEMU does not model.
- No HDMI output either (not even pieboot's `-v` text), so the screen gives no information.
- Firmware differs from Blueberry Pie's: they ship raspberrypi/firmware @12eeaa12 (1.20260521, June 2026); start4.elf, fixup4.dat and the DTB all have other hashes than our @65b6a5a7 (2026-12-14).
- Experiment 1 staged: `total_mem=1024` (stage-pi-boot.sh got EXTRA_CONFIG). If the kernel then prints, the 8 GB layout is the cause. If not, experiment 2 is Blueberry Pie's firmware @12eeaa12.

## 2026-12-17: hardware experiment 1 (total_mem=1024): the kernel boots, then an SError in RPiPCIe

- Repeat boot with the original config (8 GB): identical to the first (silent after `entering kernel`). Consistent.
- **With `total_mem=1024` the kernel runs on the real Pi 4.** RAM is reported as 0x0-0x3b280000. Output:
  - `Darwin Kernel Version 25.5.0 … DEVELOPMENT_ARM64_BCM2711`, `RPiPlatformExpert: PSCI 0.2`, `RPiGIC: 256 interrupts` (QEMU: 224), MAC framework, BSD networking;
  - RPiSDHCI finds an SD card (60014 MB, 50 MHz ADMA2). The SDIO Wi-Fi chip enumerates: ID 02d0:a9a6 (CYW43455), 3 functions, 41.666 MHz 4-bit;
  - md0 is root, `hfs: mounted M8Root`, `load_init_program … /sbin/launchd`;
  - **all 4 CPUs booted and active** (panic report CPU event history: CPU_BOOTED 0-3). First hardware evidence for M6;
  - `cpu_features0: 0x10000`: ID_AA64ISAR0_EL1 on the real BCM2711 has CRC32 only, **no AES/SHA** (QEMU's A72 reports 0x11120). This confirms the M0 report's "no crypto extensions" and the kernel's `+nocrypto`.
- So the **8 GB layout is the cause of the silent hang** (the kernel never reached its console). Not fixed, only avoided with total_mem=1024.
- Then, about 16 s in, a panic on CPU 2 (and CPU 1 after the automatic reboot): `Unhandled implementation specific error`. American Pi(e) printed the previous boot's panic log after the reset, as designed.
- tools/symbolize.sh (new; xnu code is in __TEXT_EXEC, so nm types it s/S) with the unstripped kernel:
  - `fleh_serror → sleh_serror+0x204 → panic`: an **SError** (asynchronous external abort);
  - taken during `RPiPCIe::start+0xac ← IOService::startCandidate`, right after the driver's first register read (`rd(PCIE_MISC_REVISION)`);
  - other CPUs were idle or in nd6_timeout.
- QEMU never ran this driver: QEMU's raspi4b disables the PCIe node (the "brcm,bcm2711-pcie has been disabled" warning in every QEMU log).
- Our DTB and Blueberry Pie's (firmware @12eeaa12) are identical for /scb, pcie@7d500000 and memory, so this is not an addressing change from the newer firmware.
- Hypothesis, not verified: after a USB boot the firmware leaves the PCIe controller in a state where its registers fault.
- Experiment 2 staged: `total_mem=1024` plus `dtoverlay=disable-pcie` (new bootloader/overlays/disable-pcie.dts, compiled by stage-pi-boot.sh; fdtoverlay check: pcie disabled, serial0 still PL011).
- Open: the 8 GB hang; the PCIe SError (USB 3 needs PCIe); no init output was seen before the panic.

## 2026-12-17: hardware experiment 2: Darwin boots to a shell on the real Raspberry Pi 4

- config.txt: `total_mem=1024` plus `dtoverlay=disable-pcie` (plus enable_uart=1 and dtoverlay=disable-bt); bundle out/m8.bundle; USB-drive boot.
- **The whole chain runs on the real Pi 4 Rev 1.4**, captured live on COM3:
  - American Pi(e): RAM 0x0-0x3b280000, RAM disk 48 MB, `entering kernel at 0x75ee488`;
  - `Darwin Kernel Version 25.5.0 … DEVELOPMENT_ARM64_BCM2711`, `RPiGIC: 256 interrupts`, `cpu_features0: 0x10000`;
  - no RPiPCIe start, so no SError;
  - `hfs: mounted M8Root`, `/sbin/launchd`; init: `remounted / read-write`;
  - `/bin/hello` (pid 2): `uname: Darwin 25.5.0 arm64`, `dyld images loaded: 31`, `hw.ncpu = 4`, malloc 1 MB ok, pthread ok, `PASS: dyld + libSystem work`, exited 0;
  - `M8: init: running /bin/sh -i`, then the prompt **`darwin-rpi4#`**;
  - `RPiWatchdog: armed by the kernel, 15 s, set again every 1000 ms`; no reset in the 40+ s after the prompt.
- tests/hw/first-boot-expected.txt: 12/13 on the first run. The miss was `RPiGIC: 224 interrupts`, a QEMU value; the hardware reports 256, and the file now says so.
- Milestone status **on hardware**: M1, M3 (the kernel is a Mach-O loaded by American Pi(e)), M4, M5 (stable serial console), M7, M8a reached. M6 partly: 4 CPUs boot and the kernel reports hw.ncpu 4.
- Hardware workarounds in place:
  1. `total_mem=1024`: the 8 GB layout hangs the kernel before its console.
  2. `disable-pcie`: RPiPCIe takes an SError on its first register read after a USB boot.

  Both are open issues to fix properly.
- Not yet checked on hardware: typed input to the shell (M8b), the M8c tools.

## 2026-12-17: M8b/M8c on hardware: typed input and tools work on the real Pi 4

- The project owner typed into the live serial window (tests/hw/serial-live.ps1, CP2102 on COM3) at the `darwin-rpi4#` prompt. Results:
  - `uname -a` → `Darwin  25.5.0 Darwin Kernel Version 25.5.0: Thu Dec 10 04:00:00 UTC 2026; root:/usr/src/pie/obj/DEVELOPMENT_ARM64_BCM2711 arm64`;
  - `cat /etc/motd` → `M8c motd: welcome to Darwin on the Raspberry Pi 4 (RAM-disk root)`;
  - `echo /usr/lib/system/*` → the 29 libSystem sub-libraries on the RAM disk;
  - `date -u -r 0` → `Thu Jan  1 00:00:00 UTC 1970`.
- So serial **input** works on hardware through the kernel's built-in console, with no kexts, and the dynamic tools run. M8b and M8c reached on hardware, with the same two workarounds (total_mem=1024, disable-pcie).
- Cosmetic: the node name in uname is empty; nothing sets a hostname yet (init could call sethostname).
- Open, in priority order:
  1. the 8 GB silent hang (total_mem workaround);
  2. the RPiPCIe SError after a USB boot (disable-pcie workaround; also blocks USB 3 / VL805);
  3. M6: SMP beyond "4 CPUs booted" (scheduling on all cores);
  4. M8d: ports from source;
  5. M9: persistent root, now possible on the SD card (RPiSDHCI found it on hardware) or on USB once PCIe works.

## 2026-12-17: the 8 GB hang found and fixed (our first XNU patch)

- Reproduced off the Pi:
  - QEMU raspi4b with `pieboot.addmem=0x40000000,0x40000000` (two RAM ranges with a hole, as on the Pi): M8a 10/10, so holes are not the cause.
  - New tests/qemu/run-virt.sh (QEMU `virt`, Cortex-A72, GICv2, more than 2 GB possible): 2/4/5/6/7 GB boot to init; **8 GB goes silent after `entering kernel`**, exactly as on the 8 GB Pi 4.
- New tests/qemu/hang-backtrace.sh stops the hung QEMU, reads CPU 0's registers through the monitor and walks the frame-pointer chain. Symbolized with tools/symbolize.sh: `panic_spin_forever ← panic_trap_to_debugger ← panic ← arm_vm_init+0x11d0 ← arm_init`.
- Disassembly at the call site, plus the strings it loads: `"BOOTSTRAP_TABLE_SIZE too small for memory config @%s:%d"`, arm_vm_init.c line 1952. It is the DEVELOPMENT sanity check that the static bootstrap page tables can map kernel plus physmap: pages_used = 2 × (L1 entries + 1), with 1 GB per L1 entry at 4K pages.
  - Blueberry Pie had raised the table from 8 to 20 pages (enough for about 8 GB mapped). An 8 GB Pi 4 (RAM span 0-0x1fff80000) plus the kernel and physmap slop needs more.
  - The panic comes before the console exists, so the boot looked like a hang.
- **Fix:** xnu/patches/0001-bootstrap-table-8gb.patch sets BOOTSTRAP_TABLE_SIZE (non-ARM_LARGE_MEMORY) to 34 pages, the ARM_LARGE_MEMORY value (up to about 15 GB). Cost: 56 KB of kernel data. This is our first patch on top of Blueberry Pie's series; build/xnu-bcm2711.mk applies xnu/patches/*.patch idempotently after theirs (stamp-ours).
- Patched kernel sha256 0b125d6d…; bundle 3c2f4b6f…. QEMU virt **8 GB and 12 GB now boot to init** (M8: PASS: dyld + libSystem work).
- Pi boot staged without total_mem (dtoverlay=disable-pcie still set). Hardware test pending.
- **Hardware confirmation (real Pi 4, 8 GB, no total_mem):**
  - American Pi(e) lists RAM 0x0-0x3b300000, 0x40000000-0xfc000000, 0x100000000-0x1fff80000;
  - the patched kernel is entered at 0x75fe488;
  - `vm_page_bootstrap: 1977875 free pages, 90477 wired pages`, about 7.5 GB usable (with total_mem=1024 it was 191228 free, about 0.73 GB);
  - root mounted, init, read-write remount, `PASS: dyld + libSystem work`, hw.ncpu 4, the `darwin-rpi4#` prompt.

  **The 8 GB hang is fixed.** tests/hw/first-boot-expected.txt now requires the 0x100000000-0x1fff80000 range.
- Remaining hardware workaround: dtoverlay=disable-pcie (RPiPCIe SError after a USB boot).
- Tooling note: tests/hw/serial-live.ps1 windows may live in Windows Terminal, where the process has no window title. Find them by command line (Win32_Process … serial-live) instead.

## 2026-12-17: PCIe SError: patch 0002 (reset the BCM2711 bridge before the first MISC read)

- QEMU regression with patch 0001 (8 GB fix): M8rw 6/6, M8a 10/10, M8b 6/6, M8c 7/7, **all PASS**.
- Harness fix in tests/qemu/run-raspi4b.sh: with INPUT, QEMU's UART input now comes from a FIFO fed in the background. Before, a pipeline made every input run also wait out feed()'s final sleep (M8c took about 240 s instead of 140 s). M8b now takes about 105 s and still passes 6/6.
- Analysis:
  - RPiPCIe::start() (Blueberry Pie) reads PCIE_MISC_REVISION before bringUp(), which runs the bridge reset sequence: RGR1_SW_INIT_1 INIT/PERST set then INIT cleared, SerDes out of IDDQ, MISC_CTRL, …
  - Linux pcie-brcmstb reads the revision only after its setup, whose first access is RGR1_SW_INIT_1. This is from memory of the Linux source and is not verified here.
  - Hypothesis: after a USB mass-storage boot the firmware leaves the bridge in reset, and MISC registers fault while RGR1 stays accessible. Blueberry Pie's users boot from SD.
- xnu/patches/0002-rpipcie-bcm2711-reset-before-misc.patch, BCM2711 path only (BCM2712 unchanged): log `RPiPCIe: at handover RGR1_SW_INIT_1 = …`, run bringUp(), then read the revision and scan the bus.
- Kernel 639ac4e9…, bundle 7887a4a3…. QEMU M8b 6/6; the full M8 suite is running (QEMU has no PCIe, so this only checks that nothing else changed).
- Hardware test staged **without dtoverlay=disable-pcie** (config.txt has only enable_uart=1 and disable-bt).
- Expected on hardware: the RGR1 line, then `revision … link up` (or `link down`), then the VL805 xHCI on bus 1.
- **Hardware result (real Pi 4, 8 GB, plain config.txt, no workarounds): FIXED.**
  - `RPiPCIe: at handover RGR1_SW_INIT_1 = 0x00000003 (bridge reset asserted, PERST asserted)`: the hypothesis is confirmed. After a USB boot the firmware hands over with the bridge in reset, and MISC registers fault in that state.
  - After bringUp(): `revision 0x304, link up; window PCI 0xc0000000 = CPU 0x600000000, 1024 MB`; VL805 firmware 000138c0; `01:00.0 1106:3483 class 0c0330`.
  - `XHCI: xHCI 1.00, 32 slots, 5 ports`; the VL805 hub 2109:3431 (high speed); `port 3: 174c:55aa … super speed`; `USB storage: asmedia ASM1153E … 114472 MB` (the boot drive itself).
  - Then init, dyld/libSystem PASS and the `darwin-rpi4#` prompt; no panic.
- Both hardware workarounds are now gone: no total_mem, no disable-pcie. tests/hw/first-boot-expected.txt requires the PCIe/xHCI/USB-storage lines.
- QEMU regression with patch 0002: M8rw/M8a/M8b PASS so far (M8c still running).

## 2026-12-17: M9 in QEMU: a persistent HFS+ disk root

- Root selection: with no `rd=` the kernel waits for an IOMedia with Content `Apple_HFS` (IOKitBSDInit.cpp). The kernel's built-in IOFDiskPartitionScheme personality (KernelConfigTables.cpp) maps MBR type **0xAF → Apple_HFS**. So an MBR partition of type 0xAF holding HFS+ is found as root with no boot-arg. The Pi's SD card has no such partition.
- build/rootfs-m8.sh: new ROOT_ON=disk mode (IMG/SIZE/LABEL). It builds the same root as a partition image and a bundle **without** a RAM disk (no rd=md0).
- tests/qemu/mk-m9-sd.sh: out/m9-root.hfs (64 MB, M9Root) inside a 128 MiB SD image (MBR, partition 1 type af at 1 MiB).
- In QEMU raspi4b the SD card sits on the mmcnr host, so `pie_sdio=0` (a Blueberry Pie boot-arg) gives it to the SD driver. Kernel log: `RPiSDHCI: XY QEMU! … 128 MB`, `Waiting on … Content Apple_HFS`, `Got boot device = …/IOFDiskPartitionScheme/Untitled 1@1`, `BSD root: disk0s1`, `hfs: mounted M9Root`.
- init changes:
  1. The read-write remount failed with ENOENT on the disk root. mount_common() namei()s any non-NULL device path, even with MNT_UPDATE. `/dev/md0` only worked because the RAM disk node exists; the root mount's f_mntfromname is the placeholder `root_device`. init now passes fspec = NULL (no lookup) and prints f_mntfromname (statfs64) as a diagnostic.
  2. sync() after the shell ends, then every 30 s.
- Two boots from the same SD image: boot 1 writes `/m9.txt` (**7/7 PASS**), boot 2 reads `M9_PERSIST_42` back (**3/3 PASS**). Persistence works in QEMU.
- The M8 RAM-disk regression with the new init is running.
- M8 RAM-disk regression with the M9 init (NULL fspec remount, sync): M8rw 6/6, M8a 10/10, M8b 6/6, M8c 7/7, **all PASS**.

## 2026-12-17: M9 hardware drive prepared

- build/prepare-m9-partition.ps1 (elevated, UAC accepted by the owner) on disk 4 (ASM1153E): created MBR **partition 2**, 2048 MiB, type 0xAF (175), offset 1074790400, after PIBOOT; wrote out/m9-hw-root.hfs (2 GiB HFS+ M9Root) raw.
- The first run's read-back verification crashed (my bug: [math]::Min(int, long) took the Int32 overload and overflowed at 2 GiB). It was fixed, and a -VerifyOnly mode was added. The verify-only run: **SHA-256 4edfcf6d… on disk = image**.
- PIBOOT now holds:
  - xnu.bundle = out/m9-hw.bundle (kernel only, 22.8 MB, no RAM disk);
  - xnu-fallback.bundle = the M8 RAM-disk bundle (to roll back, set `initramfs xnu-fallback.bundle followkernel` in config.txt).
- All 10 files verified; 926 MB free. tests/hw/m9-expected.txt lists the hardware check, including the persistence step.
- First M9 hardware boot (its boot log was lost, because the old console window's read loop had died while its process stayed open):
  - asked over serial, `stat -f '%Sd' /` printed **`root=disk1s2`**, partition 2 of the USB drive, so the kernel mounted the 0xAF partition as root through PCIe → VL805 xHCI → USB storage, with no RAM disk;
  - `/m9-hw.txt` did not exist yet. I sent the write and `exit 0` through serial-read.ps1, but the echo came back cut off;
  - sh then exited. Our init does not respawn the shell, so the console only echoed typed characters (`cat` showed no output). init keeps syncing every 30 s.
- tests/hw/serial-live.ps1: Ctrl+C now goes to the Pi (TreatControlCAsInput) instead of killing the console; Ctrl+] closes it.
- Note: serial-read.ps1 -Send with several commands through `-File` arrives as one comma-joined string, so send them one per call.
- Next: power-cycle, then `cat /m9-hw.txt` in boot 2. Later: init should respawn the shell (getty-like).
- Correction to the entry above: the shell had **not** exited. At 21:33 the owner had typed a bare `cat`, which then echoed stdin; a Ctrl+C (sent to the Pi by the fixed console) ended it. My write at 21:32:06 was cut off. The owner wrote /m9-hw.txt at about 21:32:50 and read it back as M9_HW_42 in the **same** boot, so that read proved writing, not persistence.
- The M9 boot log (21:30:49): `Got boot device = …/RPiPCIe/pci1106,3483@1,0,0/XHCIController/PIEUSBInterface@0/PIEUSBMassStorage/IOBlockStorageDriver/asmedia ASM1153E Media/IOFDiskPartitionScheme/Untitled 2@2`, `BSD root: disk1s2`, `hfs: mounted M9Root on device b(1, 7)`, `remounted / read-write`.
- **Power-cycle test (21:36):** a fresh boot from disk1s2 again (full log captured). `cat /m9-hw.txt` printed **nothing and no error**: the file exists after the reboot, but its content did not come back. To check next: size 0 (data not written or flushed) vs. size 9 with zero/stale blocks (suspect non-coherent DMA in the USB mass-storage write path; QEMU cannot show that).
- A pasted `stat …` line reached the Pi truncated (`/m9-`). It is the same input loss seen in M8b: xnu's console polls the PL011 and its RX FIFO is small. serial-live.ps1 now paces sent characters at 10 ms each.

## 2026-12-17: M9 persistence bug found and fixed (init never synced while the shell ran)

- Hardware: `stat -f 'size=%z blocks=%b' /m9-hw.txt` after the power-cycle gave **size=0 blocks=0**. The file's catalog entry reached the disk, but its data and size did not.
- Cause (my bug): init only began its sync loop after the shell **exited**. While the shell ran, init sat in wait4() and nothing called sync(). xnu does not flush dirty file data periodically by itself (on XNU userland does). My earlier "init syncs every 30 s" was only true after the shell exited.
- Reproduced in QEMU: tests/qemu/M9-nosync-* writes a file, keeps the shell open and lets the harness kill QEMU (like a power cut). The next boot gave size=0, like the Pi.
- Fix in userland/m8-init/init.c:
  - `start_update()` forks an **update** child that calls sync() every 30 s for the whole uptime (as BSD update(8) did);
  - init **respawns /bin/sh** when it exits, like getty (`M8: init: shell ended; synced; starting a new one`), so the console never ends up merely echoing input.
- QEMU after the fix: the power-cut file comes back as `M9_KEEP_42`, size **11** (`M9_KEEP_42\n`; the first expectation of 9 was my miscount).
- New tests/qemu/run-m9-suite.sh: write plus clean exit plus reboot, and write plus power cut plus reboot.
- Hardware root image rebuilt: out/m9-hw-root.hfs cea3119c… (2 GiB). build/prepare-m9-partition.ps1 gets `-Rewrite`: it overwrites only the existing 0xAF partition 2 with a same-size image and refuses otherwise.
- Staged PIBOOT: xnu.bundle unchanged (8a33154a…), xnu-fallback.bundle = the new M8 bundle 671d4418….
- **M9 reached on the real Raspberry Pi 4 (2026-12-17, about 21:56-21:59).** Partition 2 was rewritten with the fixed image (-Rewrite; the read-back SHA-256 cea3119c… equals the image). PIBOOT has 10/10 files verified.
  - Boot 1: `BSD root: disk1s2`, `M8: init: update started (sync every 30 s), pid 2`; `echo M9_HW_$((6*7)) > /m9-hw.txt` gave M9_HW_42; the shell was left open; then a power-cycle.
  - Boot 2 (a fresh American Pi(e) banner, root disk1s2 again): `stat -f 'size=%z' /m9-hw.txt` gave **size=9**, `cat` gave **M9_HW_42**.
  - So data written on the USB disk root survives a real power cut.
- QEMU: run-m9-suite.sh **all M9 checks passed** (exit-boot1 7/7, exit-boot2 3/3, cut-boot1 2/2, cut-boot2 2/2). M8 regression with the new init: M8rw/M8a/M8b PASS (M8c still running at the time of writing).
- tests/hw/m9-expected.txt updated: update line, wait-then-power-cycle procedure, size=9, M9_HW_42.
- Known limits:
  - HFS+ without a journal: a power cut within 30 s of a write can still lose it, and there is no fsck_hfs on the root yet.
  - The 2 GiB partition uses about 2% of the free space.
  - The root image is rebuilt and rewritten from the PC; there is no in-place update yet.
- M8 regression with the update-daemon init: M8c 7/7 too, so **all M8 checks passed**.

## 2026-12-18: M6 SMP test (QEMU done, hardware pending)

- userland/smptest (/bin/smptest, libSystem only):
  - reports hw.ncpu and hw.activecpu;
  - times a pure-ALU xorshift loop (60M iterations) with 1 thread and then with N = activecpu threads; speedup = N·t1/tN, PASS needs ≥ 0.75·N by default;
  - N threads each add 1M to a shared atomic counter (compiled to ldxr/stxr, no LSE: otool shows 0 LSE instructions) and 1M under a pthread mutex; both totals must be exact.
- In both root images (rootfs-m8.sh).
- QEMU raspi4b -smp 4: `hw.ncpu = 4, hw.activecpu = 4`; `1 thread: 79 ms; 4 threads: 115 ms; speedup 2.77`; `atomic counter 4000000 / 4000000, mutex counter 4000000 / 4000000`.
  - The program's own verdict is FAIL (2.77 < 3.0), but under TCG the speed depends on the host. tests/qemu/M6-expected.txt therefore checks only the CPU count and exact counters: **PASS**.
  - The speedup above 1 still shows the threads ran on several vCPUs at once.
- Hardware root image rebuilt with smptest: out/m9-hw-root.hfs 688646d9…; PIBOOT fallback bundle 52dfe098…. To be written with prepare-m9-partition.ps1 -Rewrite.
- **M6 reached on the real Raspberry Pi 4 (2026-12-18).** Partition 2 was rewritten with the smptest root (-Rewrite; read-back SHA-256 688646d9… = image); PIBOOT 10/10 verified. At the shell, `/bin/smptest` gave:
  - `hw.ncpu = 4, hw.activecpu = 4, threads = 4`;
  - `1 thread: 240 ms; 4 threads: 241 ms; speedup 3.99 (ideal 4)`;
  - `atomic counter 4000000 / 4000000, mutex counter 4000000 / 4000000`;
  - `M6: PASS`.
- So the scheduler runs work on all four Cortex-A72 cores in parallel, and LL/SC atomics, mutexes and cache coherency are correct across cores on the real BCM2711. tests/hw/m6-expected.txt was added.
- Console note: a console window closed with Ctrl+] leaves an empty PowerShell window; starting a fresh console replaces it.

## 2026-12-18: M10 Ethernet, part 1: kexts, a CF-free kext loader, network tools

- How Blueberry Pie loads kexts (debian/changelog, blueberrypieos/kext-tools @0c023f0): /etc/rc runs their kextload/kextd. kextload sends an **mkext 2** archive to `kext_request()`: the kext, its library kexts, and the running kernel's interface kexts from System.kext. The kernel links them with kxld, starts them, and matches their personalities.
  - Their tools link CoreFoundation and IOKit.framework, which are prebuilt ports in our SDK. But they only use CF/IOKit to edit and serialize the plist.
- build/xnu-bcm2711.mk `kexts` target (from their debian/rules, BCM2711 only), run by `KEXTS=1 build/xnu-bcm2711.sh`, into out/kexts:
  - System.kext (mksystemkext.sh: KPI pseudo-kexts with symbol sets, including PIE.kext = com.blueberrypieos.kpi.platform);
  - IONetworkingFamily.kext (3.4);
  - PIEEthernet.kext (com.blueberrypieos.driver.Ethernet: RPiGENET `brcm,bcm2711-genet-v5`, RPiGEM, VirtioMMIONet `virtio,mmio`).
- userland/kextload: **our own CF-free kextload** (libSystem only, 51 KB). It writes the mkext 2 header, file entries and XML plist as text (each Info.plist's top-level dict plus the _MKEXT keys), sends a Load request with matching, and prints the kernel log and the result. The format is from their BSD-2 mkext.c and kext.h, cited in the source.
- userland/net: ifconfig, ping, route from blueberrypieos/network_cmds @22e2d044 with its Debian patch series; network_cmds_lib built from source. All link only libSystem.
- Root (rootfs-m8.sh): /sbin/{kextload,ifconfig,ping,route}, /etc/net-up (loads the 7 interface kexts plus IONetworkingFamily plus PIEEthernet, then ifconfig -a), /System/Library/Extensions/{System,IONetworkingFamily,PIEEthernet}.kext. 73 manifest entries, no prebuilt ports.
- tests/qemu/run-virt.sh: INPUT typing, expected-line checks, NET=1 (virtio-net on QEMU user networking).
  - The first run failed: our QEMU had no `user` network backend. build/qemu.sh now installs libslirp-dev and configures with --enable-slirp; QEMU is being rebuilt.

## 2026-12-18: M10 Ethernet, part 2: works in QEMU (virtio-net), DHCP added

- QEMU's build lacked user-mode networking ("network backend 'user' is not compiled into this binary"). build/qemu.sh: libslirp-dev plus --enable-slirp; QEMU rebuilt.
- First run: our kextload loaded everything. The kernel log reported dependencies resolved, IONetworkingFamily linked by kxld (91 pages) and started, PIEEthernet linked (26 pages), 3 personalities sent and matching started, result 0x0.
  - But VirtioMMIONet refused QEMU's legacy virtio-mmio. run-virt.sh now passes `-global virtio-mmio.force-legacy=false`.
- Then en0 appeared (`ether 52:54:00:12:34:56`); a static address plus route plus `ping -c 3 10.0.2.2` gave **3/3, 0% loss**.
- userland/dhcpc: Blueberry Pie's DHCP client @0818ded0, libSystem only. /etc/net-up = kextload + `dhcpc -1 -t 30 en0` + `ifconfig en0`. The root has /var/run/dhcpc and /var/db.
- kextload: the kernel log (a serialized OSArray) is printed as `kernel: …` lines, and only with -v or on failure.
  - The first net-up piped kextload into `tail`, which is not on the root (it needs libutil, so it waits for M8d), so its output went nowhere; the pipe was removed.
  - A Python edit of mine first aborted on its own uniqueness check (the usage string occurs twice) and nothing was changed; it was redone.
- tests/qemu/M10net-virt-*: QEMU virt NET=1, `sh /etc/net-up` then `ping -c 3 10.0.2.2`: **4/4 PASS** (loaded, ether, inet 10.0.2.15 by DHCP, 3/3 ping).
- Hardware root image rebuilt with the network stack (2 GiB); M8 regression running.
- M8 regression with the network-enabled root: M8rw 6/6, M8a 10/10, M8b 6/6, M8c 7/7, **all PASS**. Partition 2 rewritten with it (SHA-256 d8db4d0e… verified); PIBOOT 10/10.

## 2026-12-18: M10 Ethernet works on the real Raspberry Pi 4

- Cable from the Pi to the owner's router; partition 2 = the network root (d8db4d0e…); `sh /etc/net-up`.
- `kextload: com.blueberrypieos.driver.Ethernet: result 0x0 (loaded)`, then `RPiGENET: PHY 600d:84a2 at MDIO address 1` (the BCM54213PE) and `RPiGENET: GENET v5, <the Pi's MAC>, rgmii-rxid`; en0 attached.
- First attempt: `dhcpc: en0: link down` and `no DHCP lease`. The PHY's autonegotiation outlasted dhcpc's own 10 s wait for the link. The owner then saw no switch light, and the ping gave `No route to host`. Later the log showed `RPiGENET: link up, 1000 Mb/s, full duplex`.
- `/sbin/dhcpc -1 -t 30 en0` run again: `en0: 192.168.x.100/24, router 192.168.x.1, 2 name server(s), lease 86400 s`. `ping -c 3 192.168.x.1`: **3/3, 0% loss, 0.94-2.16 ms**. Gigabit Ethernet with DHCP works on hardware.
- Fix: /etc/net-up now brings en0 up and waits up to 60 s for `status: active` in ifconfig's output (shell `case`, since there is no grep on the root) before dhcpc. QEMU virt: `net-up: en0 link up after 0 s`, 5/5 PASS.
  - The hardware image with it is built (out/m9-hw-root.hfs), but **not yet on the drive** and not yet re-tested on hardware.
- Not yet known: why the link took that long. It may have been the owner re-seating the cable; no timestamps.
- tests/hw/m10-ethernet-expected.txt added.

## 2026-12-18: M10 video, part 1: no picture on HDMI0, even from the firmware

- The owner's monitor is on HDMI0 (next to USB-C), the right port. They have never seen a picture there, not even the firmware's.
- Framebuffer per hardware boot, from the logs:
  - 17 Dec boots: mostly `pieboot: framebuffer … 1824x984` (1920x1080 minus overscan), some 640x480 and 1184x624. Even then the owner saw nothing.
  - All boots since about 20:30 on 17 Dec, including today: `bcm2708_fb.fbwidth=0 fbheight=0`; the firmware detected no display at power-on, and American Pi(e) got no framebuffer.
- Because the firmware itself shows nothing, the first suspect is the HDMI link or settings, not our code. Experiment staged (EXTRA_CONFIG): `hdmi_force_hotplug=1`, `hdmi_drive=2` (HDMI, not DVI), `hdmi_group=1` + `hdmi_mode=16` (CEA 1080p60), `disable_overscan=1`.
- If this works, the firmware's rainbow square appears at power-on, then American Pi(e)'s `-v` text, then the kernel's console.
- **Result: video out works.** The owner reports a picture. Serial log: firmware `bcm2708_fb.fbwidth=1920 bcm2708_fb.fbheight=1080`; `pieboot: framebuffer 0x3e2fe000, 1920x1080, 7680 bytes/row, 32 bpp`; the kernel boots to the prompt. With `-v`, American Pi(e)'s text and then xnu's text console draw into that framebuffer.
- The HDMI settings are now part of the default config.txt (build/stage-pi-boot.sh), no longer an experiment. Which of the four settings was decisive was not isolated; force-hotplug plus HDMI mode is the likely pair.
- tests/hw/m10-video-expected.txt added. Still to check: what exactly is on screen (American Pi(e)'s text, the kernel console, the shell?) and whether typed output reaches the screen.
- Owner's observation on the screen: **the kernel's boot text and the `darwin-rpi4#` prompt** appear on HDMI. xnu's text console (video console, `-v`) works on the 1080p framebuffer, and the shell on /dev/console reaches the screen as well as the serial line. Input still comes only over serial (no USB keyboard yet).

## 2026-12-18: M10 USB keyboard works on the real Raspberry Pi 4 (no new code)

- The path already exists in the BCM2711 kernel:
  - PIEUSBHID (Blueberry Pie, built in) parses HID reports into **evdev** (their port of FreeBSD's input events);
  - `bsd/dev/evdev/evdev_console.c` (built under config_rpi) maps keys (US layout; Shift, Ctrl, Alt, Caps Lock with LED) to characters and feeds the console tty through `cons_cinput()`;
  - every device with keyboard keys is a console keyboard (`ev_console` set at attach).
- Hardware test: the owner plugged an Apple USB keyboard into the running Pi.
  - Log: `XHCI: port 1 route 4: 05ac:1006 … hub, 3 ports` (the keyboard's built-in hub), `port 1 route 24: 05ac:0250 … low speed`, `USB HID on interface 0/1: Apple Inc. Apple Keyboard, /dev/input/event0/1`.
  - Typing on it: the owner reports it works. The log shows the typed `wwwwww` (`/bin/sh: wwwwww: not found`) and `uname -a` with its output, echoed on the console.
- With Ethernet, the 1080p HDMI console and the USB keyboard all working, the Pi runs as a standalone Darwin machine (keyboard + monitor + network); the serial cable is no longer needed for use, only for logs.
- tests/hw/m10-keyboard-expected.txt added.

## 2026-12-18: M8d phase A: six ports rebuilt from source, identical to the downloads; ls/grep/tail/wc/du/df

- build/ports.sh builds a Blueberry Pie port from source at the exact version pietoolchain pins (git tag `blueberry-pie-os/<version>`, debian/patches applied with quilt; `PIE_FULL_SOURCE=1 dpkg-buildpackage -a darwin-arm64 -b -us -uc -d`). It then unpacks ours and the downloaded .deb and compares every file's SHA-256.
- **All 12 packages of phase A are byte-for-byte IDENTICAL to the downloads:**
  - libutil 73+ds1-2 (2 + 5 files), ncurses 79+ds1-1 (2543 + 13), libxo 1.7.5+ds1-1 (32 + 3), zlib 1.2.12+ds1-2 (2 + 5), bzip2 49+ds1-1 (11 + 2), xz 5.8.1+ds2-1 (14 + 16).
  - So Blueberry Pie's builds are reproducible, and these downloads are independently verified.
- build/ports-root.sh unpacks our builds into out/ports-root.
- userland/tools: an ALLOWED_LIBS/PORTS_ROOT mode links against out/ports-root, never the SDK's copies. Built: ls (libutil, ncurses), df (libxo, libutil), du, tail (libutil), wc (libxo), grep (zlib, bzip2, xz). check.sh: 35 tools; 6 link from-source port libraries; nothing else beyond libSystem.
- rootfs-m8.sh resolve(): port libraries come from out/ports-root, recorded in the manifest as "built from source". The prebuilt-port refusal stays for pkgroot. 88 manifest entries.
- QEMU raspi4b tests/qemu/M8d-*: `ls -l`, `ls | grep -c dylib` (29), `wc -w` (3), `tail`, `du -s`, `df /` (root_device): **7/7 PASS**.
  - First run: 3 FAILs were my expectations (ls shows owners as `0 0` because there is no /etc/passwd; df names the root `root_device`).
  - A duplicated FAIL line came from my own `grep -A2`, not from the harness, which exits 1 on any FAIL.
- Phase B (the other 16 ports) is building; libipsec is built from the `ipsec` repo.

## 2026-12-18: M8d phase B: all 22 ports rebuilt from source

- The other 16 ports, built with build/ports.sh in this order: xxhash, lz4, libmd, libsbuf, libsysmon, libiconv, libxml2, libedit, OpenBSM, OpenPAM, libipsec (repo `ipsec`), openssl, libarchive, ICU, CF, IOKitUser.
  - A first loop launched from PowerShell built nothing (my quoting); run from a script file it worked.
- **31 of their 32 packages are byte-for-byte identical to the downloads**, including openssl 3.5.9 (146 + 67 files), ICU 76142.5.1.200 (211 + 3), CoreFoundation 1153.18 (3 + 60) and IOKitUser 100231.120.3 (3 + 12).
- The exception is libiconv 115.120.2+ds2-1 (runtime package):
  - all 689 files it shares with the download are identical, libiconv.2.dylib included;
  - our build has **42 extra** i18n data files (csmapper/esdb tables for the Mac Arabic, Celtic, Devanagari, Farsi, Gaelic, Gujarati, Gurmukhi, Hebrew, Inuit, Keyboard, Symbol and Thai encodings, GB12345 and DEC MCS);
  - none are missing. Why their build lacks them is not investigated.
- So all 22 prebuilt ports that pietoolchain downloads are now reproduced from source (out/ports/*.deb), and 43 of their 44 packages are verified identical.
- Hardware: partition 2 rewritten with the M8d root (out/m9-hw-root.hfs 481a2500…, SHA-256 verified after writing); it also has the link-waiting net-up. PIBOOT is unchanged (same kernel bundle 8a33154a…). tests/hw/m8d-expected.txt added.
- M8 regression on the M8d root: M8rw 6/6, M8a 10/10, M8b 6/6, M8c 7/7, all PASS.

## 2026-12-18: M8d works on the real Raspberry Pi 4; net-up gets a lease first time

- Booted from the USB drive with the M8d root (481a2500…). The owner pasted the test commands in one go, so the console echo interleaves with the output; every result is correct:
  - `ls -l` printed `-rwxr-xr-x  1 0  0  932480 Dec 18  2026 …/libsystem_c.dylib`;
  - `ls | grep -c dylib` printed 29;
  - `wc -w` printed 3;
  - `du -s /usr/lib/system` printed 12168;
  - `df /` printed `root_device 4194304 512-blocks, 100752 used, 3%`, mounted on /.
- `sh /etc/net-up`: `RPiGENET: link up, 1000 Mb/s, full duplex`, then `net-up: en0 link up after 4 s`, then the DHCP lease 192.168.x.100/24 from 192.168.x.1 on the **first attempt** (earlier, dhcpc had started before the link was up). The link-wait fix is confirmed on hardware.
- tests/hw/m8d-expected.txt: all lines found in the log.

## 2026-12-18: M11 investigation: a Wayland desktop is feasible with Blueberry Pie's stack

- Written result: docs/M11-graphics-investigation.md. Nothing built yet.
- Found in github.com/blueberrypieos (157 repos):
  - piegfx (PIEGfx.kext, BCM2711 supported) and pieosurface (IOSurface.kext) in the kernel;
  - piedisplay (the pie-gpud daemon);
  - piegpu (the Linux DRM core, vc4 and V3D running in user space inside pie-gpud);
  - Mesa, Vulkan only (V3DV);
  - Weston with a `pie` backend and the pixman renderer;
  - pie-login;
  - their init, which is also a bootstrap server.
- Checked against our system: 16 KiB process pages on 4 KiB hardware (PAGE_RATIO), kernel ≥ +pie17, pie-console-copy-abi 2, pietoolchain 0.3.6: all met.
  - Gap: pie-gpud publishes Mach services, so PID 1 must be a bootstrap server. Plan: switch to Blueberry Pie's init (G1).
- Staged plan G1–G6: init → kexts → pie-gpud+vc4 → Weston+terminal → V3D Vulkan → login.
  - [HYP] QEMU raspi4b emulates neither HVS nor V3D, so G3, G5 and G6 are hardware-only.
- The retail-binary census track stays deferred: it needs Apple's binaries.

## 2026-12-18: G1: Blueberry Pie's init is PID 1 (QEMU all PASS; boots on the real Pi)

- Built from source: blueberrypieos/init tag blueberry-pie-os/8 (`build/ports.sh init=8`; ports.sh got a PORT=VERSION mode for packages pietoolchain does not pin). /sbin/launchd and /bin/launchctl link libSystem and libbsm.0.dylib (OpenBSM, rebuilt in M8d).
- It is a small init that is also the **bootstrap server**: services check in and are looked up by name, and it runs launchd jobs and launchctl. pie-gpud needs this (M11).
- Our boot moved into files the init uses:
  - /etc/rc runs hello and sets the hostname darwin-rpi4;
  - /etc/rc.shutdown syncs;
  - /etc/profile sets PS1 (init's fallback console shell is a login `-sh`, since there is no getty/login);
  - /System/Library/LaunchDaemons/local.update.plist syncs every 30 s, replacing our init's update child;
  - /bin/sync is Apple's system_cmds sync.c (userland/sync, pinned to @5617d9cb).
- build/rootfs-m8.sh: `INIT=pie` (default) or `INIT=m8` (our old static init, kept as a fallback). The root also gets /var/root (init's ROOT_HOME) and /System/Library/LaunchDaemons.
- init's own HFS+ remount passes the root's /dev name (devname). It worked on md0 and on the USB disk (`rc: root: /dev/disk1s2`); our M8 init had used fspec NULL.
- A job's stdout goes to /dev/null unless its plist names a path, so the job's own "update:" line never reached the console. That was my first G1 FAIL; the test now checks `launchctl list` instead.
- The M8/M9 tests looked for our init's messages. Each such line was replaced by an equivalent check:
  - init's start line;
  - `rc: done` after hello;
  - the /dev root name (which only a successful read-write remount gives);
  - a line typed after `exit`, which runs in the shell init starts again.
- QEMU: G1 9/9, M8rw 6/6, M8a 9/9, M8b 6/6, M8c 7/7, M9 exit 6/6+3/3 and power cut 2/2+2/2: **all PASS**.
- Hardware: partition 2 = out/m9-hw-root.hfs e081bb6b… (verified). Boot log:
  - `BSD root: disk1s2`, then `init: Blueberry Pie OS init starting`;
  - `rc: root: /dev/disk1s2`, `M8: PASS: dyld + libSystem work`, `rc: done`;
  - the `darwin-rpi4#` prompt.
- Hardware commands (pasted at once, so the echo interleaves):
  - `launchctl list` shows `10 - local.update`;
  - `hostname` prints darwin-rpi4;
  - `echo g1 > /g1-hw.txt`, then `exit`: a new prompt at once (the respawned console shell);
  - `cat /g1-hw.txt` prints g1.
- **G1 passes on the real Pi 4.** tests/hw/g1-expected.txt: all lines found.

## 2026-12-18: G2: IOSurface.kext and PIEGfx.kext built against our kernel; they load in QEMU

- build/kernel-dev.sh assembles out/kernel-dev, the kernel development root that Blueberry Pie's blueberry-pie-os-kernel-dev package holds, from **our** kernel build (the same steps as the end of their xnu debian/rules):
  - the PIE private headers;
  - `debian/sdk-delta.sh` (the kernel SDK minus pietoolchain's SDK);
  - System.kext for bcm2711.
  - 309 files.
- build/g2.sh: pieosurface tag 2 → IOSurface.kext; piegfx tag 3 → PIEGfx.kext + piegfxctl. KEXT_SOCS=bcm2711.
  - It builds in /root/build/g2: the kext SDK copy failed on /mnt/c, where root cannot overwrite the SDK's read-only (444) headers.
  - pietoolchain's kextcheck.py, run against our System.kext:
    - IOSurface: 93 kernel symbols, all exported (bsd, iokit, libkern, mach, unsupported, kpi.platform);
    - PIEGfx: 143, all exported (the same plus IOSurface);
    - the relocations fit kxld.
  - **M11 open question 1 answered: PIEGfx links against our kernel unchanged.**
- Root: both kexts, /usr/sbin/piegfxctl, /etc/gfx-up (kextload -b PIEGfx with IOSurface in the archive, then `piegfxctl info`).
  - piegfxctl's closure brings IOKit.framework, CoreFoundation and libicucore (all from our M8d builds).
  - rootfs-m8.sh now creates parent directories: hfsplus `add` does not, so the first run had no IOKit.framework, and dyld said so.
- QEMU raspi4b (normal device tree): `IOSurface: started: scan-out mask 0x3fffffff, limits 375 MB`, `kextload: com.blueberrypieos.driver.PIEGfx: result 0x0 (loaded)`, `IOSurface: display pool: 96 MB at 0x800000` (American Pi(e)'s pool). **G2 QEMU 1/1 PASS.**
  - `piegfxctl info` printed `PIEGfx service not found`: PIEGfxController matches the device-tree node `brcm,bcm2711-vc5` (/gpu). In the stock Pi 4 tree that node, hvs and v3d are `status = "disabled"`.
- Blueberry Pie's Pi 4 config.txt has `dtoverlay=vc4-kms-v3d` (rpi-firmware debian/config.txt). The pinned firmware's overlays/vc4-kms-v3d-pi4.dtbo was added to build/stage-pi-boot.sh (SHA-256 recorded) and to tests/qemu/fetch-dtb.sh (bcm2711-rpi-4-b-kms.dtb). In config.txt it is opt-in for now, through EXTRA_CONFIG.
- QEMU with the KMS tree: the **kernel panics at boot**, `Unhandled implementation specific error` in `RPiL2InterruptController::start` (symbolized).
  - The overlay enables the HDMI block's L2 interrupt controller (`brcm,bcm2711-l2-intc` @7ef00100), which QEMU's raspi4b does not emulate. So it is a QEMU limit, not a kernel bug; Blueberry Pie ships this overlay with this kernel on the Pi 4.
  - PIEGfx finding the GPU is therefore hardware-only, as the M11 report expected (§4).

## 2026-12-18: G2 on the real Pi 4: kexts load, PIEGfx does not attach; ioreg added to find out why

- Drive: partition 2 = G2 root 2b070b6d… (verified). PIBOOT: 11 files, verified by hash; config.txt with `dtoverlay=vc4-kms-v3d` (EXTRA_CONFIG) and the overlay file.
- Pi, `sh /etc/gfx-up` (twice: once at a prompt from before the serial window opened, once after a power cycle):
  - `IOSurface: started: scan-out mask 0x3fffffff, limits 4039 MB in all, 2019 MB a process`;
  - `kextload: com.blueberrypieos.driver.PIEGfx: result 0x0 (loaded)`;
  - `IOSurface: display pool: 96 MB at 0x800000`;
  - `PIEGfx service not found`.
  - PIEGfxController never started: it logs `PIEGfx: SoC=…` or `device discovery failed` at start, and neither appeared.
- Clues, which conflict:
  - American Pi(e)'s framebuffer was 1824x984 (1920x1080 minus overscan), where the HDMI-config boots without the overlay had 1920x1080. So the firmware's display set-up changed.
  - But the FDT handed over had exactly the same extent as before (end 0x2da43fca; 99028 bytes after conversion), and the boot-args carry no `snd_bcm2835.enable_hdmi=0` (the overlay's addition, seen in QEMU's merged tree).
  - Whether the firmware applied the overlay is therefore not established.
- American Pi(e) converts every FDT node to the ADT, disabled ones included, and copies `status` (main.c convert_device). pieboot 0.1.4 is still pieboot's newest release.
- To see it directly:
  - **ioreg**: Apple IOKitTools-125 via blueberrypieos/iokittools tag 125+ds1-1 (@dd1343b1), built from source with `build/ports.sh iokittools=125+ds1-1`.
    - The compile and link succeed. Their packaging then fails at `pie-cdhash` (called with no files, for their trust cache), so the built binary is taken (out/g2/ioreg c052f2bf…).
    - It links IOKit, CoreFoundation, ncurses and libSystem.
    - QEMU (normal tree): `ioreg -p IODeviceTree -n gpu -l` shows `"compatible" = <"brcm,bcm2711-vc5">` and `"status" = <"disabled">`. tests/qemu/G2ioreg-*: 2/2 PASS.
  - `uart_2ndstage=1`: the firmware logs its own steps, including overlays, on the serial port.
- Staged for the next hardware boot: root b4ef9a1f… (with ioreg); PIBOOT config.txt with uart_2ndstage=1 and dtoverlay=vc4-kms-v3d.

## 2026-12-18: G2: why PIEGfx did not attach: the KMS overlay was never loaded

- Drive: root b4ef9a1f… (with ioreg); PIBOOT with uart_2ndstage=1 and dtoverlay=vc4-kms-v3d (11 files verified).
- Firmware's own UART log:
  - `Loaded overlay 'disable-bt'`;
  - then `brfs: File read: /mfs/sd/overlays/vc4-kms-v3d.dtbo`, and **no** `Loaded overlay` line for it.
  - We shipped only vc4-kms-v3d-pi4.dtbo. The firmware picks the -pi4 variant through overlays/overlay_map.dtb, which we did not ship either, so it looked for the plain name, did not find it, and booted without the overlay.
- `ioreg -p IODeviceTree -n gpu -l` on the Pi: the gpu node has `"status" = <"disabled">`. That confirms it: the kernel never offered PIEGfxController a match.
- This boot's framebuffer was 1920x1080 again. The earlier 1824x984 boot is not explained by the overlay (which never loaded); cause unknown.
- Fix: build/stage-pi-boot.sh also ships the pinned firmware's overlays/overlay_map.dtb (SHA-256 2d4617de… recorded). Its entry is `vc4-kms-v3d { bcm2711 = "vc4-kms-v3d-pi4"; … }`. Staged: PIBOOT with the map. Not yet on the drive.

## 2026-12-18: G2 passes on the real Pi 4: PIEGfx finds the HVS display and the V3D GPU

- PIBOOT with overlay_map.dtb (12 files verified). Firmware log: `Loaded overlay 'disable-bt'`, `Loaded overlay 'vc4-kms-v3d-pi4'`.
  - The boot-args now carry the overlay's `snd_bcm2835.enable_hdmi=0 video=HDMI-A-1:1920x1080M@60D`.
  - American Pi(e) still got a 1920x1080 framebuffer.
- The kernel's `RPiL2: interrupt-controller 1A00100, latched, 32 interrupts` starts on the Pi. It is the same driver whose start faults on QEMU raspi4b, which lacks the block.
- `sh /etc/gfx-up`:
  - IOSurface and PIEGfx load;
  - **`PIEGfx: saved boot display state, 1 channels, 9 words`** and **`PIEGfx: SoC=2711, 33 regions, 19 interrupts`**;
  - `piegfxctl info` prints `ABI 1 SoC 2711 regions 33 interrupts 19 conditions 0x1`.
- Targets (include/PIEGfx.h):
  - **target 0 = V3D**: roles 0x4 (GPU client), DMA mask 0x3fffffff, flags 0x3 (available, retirement ready);
  - **target 2 = HVS**: roles 0x2 (display client), DMA 0xffffffff, flags 0x7 (available, retirement ready, reach verified);
  - condition 0x1: console recovery available.
- Regions: hvs 0xfe400000, pixelvalves 0–4, the dvp clock, hdmi0/hdmi1 (10 reg blocks each), both HDMI i2c, and v3d 0xfec00000 and 0xfec04000. Interrupts: hvs, 5 pixelvalves, 6 per HDMI port, v3d.
- 21 `PIEGfx: refusing … 16K window overlaps …` lines: a deliberate check (PIEGfxDevices.cpp). A region whose 16 KiB user mapping would also expose a neighbouring device (spi, a uart, dpi, the HDMI L2 interrupt controller) loses kPIEGfxRegionMappable. These are listed with flags 0.
- **M11 G2 passes on hardware.** tests/hw/g2-expected.txt: all lines found.
- Not yet known: what the HDMI screen showed with KMS (the owner did not report it). Whether vc4-kms-v3d becomes the default config is to be decided after that; for now it is EXTRA_CONFIG.
- The owner reports the boot text visible on HDMI with the KMS overlay. `dtoverlay=vc4-kms-v3d` is now in the default config.txt (build/stage-pi-boot.sh); uart_2ndstage=1 stays an EXTRA_CONFIG option for diagnosis.

## 2026-12-18: G3, part 1: pie-gpud and the vc4 driver built from source; pie-gpud runs as a launchd job

- Cross-root: pietoolchain's package builds read darwin-arm64 build dependencies from PIE_CROSS_ROOT, which pie-cross-deps normally fills with packages **downloaded** from Blueberry Pie's repository.
  - build/cross-root.sh assembles /root/build/cross-root from our own builds only: the G2 dev root (our kernel-dev root, plus the IOSurface and PIEGfx installs; g2.sh now also installs piegfx-dev there) and every out/ports package.
  - build/ports.sh CROSS=1 builds against it.
- Built from source (`CROSS=1 build/ports.sh …`, the cross-root refreshed between them):
  - pieosurfaceframework 2 (IOSurface.framework, iosurfacectl);
  - piedisplay 2 (pie-gpud, pie-gpuctl, the launchd job; piedisplay-tests: pie-gpud-displaytest, gputest, gpud-planes and test scripts);
  - piegpu 2 (piegpu-core: libpiegpu-core.dylib, the Linux DRM core under linuxkpi; piegpu-vc4, piegpu-v3d and piegpu-panfrost bundles).
  - piegpu is GPL-2.0-only as a whole (Linux drivers); its own files are BSD-2.
- Root (rootfs-m8.sh):
  - the packages, unpacked whole: pieosurfaceframework, piedisplay, piedisplay-tests, piegpu-core, piegpu-vc4. Not V3D: GPU acceleration is the owner's Priority 3.
  - The job file goes to /etc/gpud, not /System/Library/LaunchDaemons, so that init does not start pie-gpud at boot before the kexts. My first build also put it at the package path (through the dependency resolver's pre-seed), and init started it at boot; fixed.
  - New: /etc/passwd, /etc/master.passwd, /etc/group (root, nobody, daemon; wheel…staff, video 93). init looks a job's UserName and GroupName up with getpwnam/getgrnam, and `ls -l` now shows `root wheel`.
  - Also /var/log and /var/empty.
- /etc/gfx-up: kexts, `piegfxctl info | head -3`, `launchctl load /etc/gpud/com.blueberrypieos.system.gpud.plist`, `launchctl list`, then /var/log/pie-gpud.log.
- QEMU raspi4b (no display hardware for PIEGfx): `launchctl list` shows com.blueberrypieos.system.gpud running.
  - Its log, from the first run (when init had started it before the kexts): `PIEGfx not published after waited_ms=10000`, `exiting for service restart` (status 69), restarted by KeepAlive.
  - tests/qemu/G3-*: 2/2 PASS.

## 2026-12-18: G3 on the real Pi 4: pie-gpud's vc4 driver takes the HDMI console over

- Drive: root 582c2532… (verified), PIBOOT default config with vc4-kms-v3d (12 files verified). Before writing: M8 4/4 and G1 9/9 PASS on the G3 root.
- `sh /etc/gfx-up` on the Pi; pie-gpud was started by `launchctl load` (PID 21). /var/log/pie-gpud.log:
  - `native role=1 targets=1 regions=31 interrupts=18` (display), `native role=2 targets=1 regions=2 interrupts=1` (GPU);
  - `display driver piegpu-vc4 loaded from /usr/lib/pie-gpud/drivers/piegpu-vc4.bundle`; `gpu driver none loaded … no driver accepted this role` (V3D bundle not installed, by choice);
  - vc4 bound hvs@F00000, hdmi@1A00700, hdmi@1A05700 and the 5 pixelvalves; `[drm] Initialized vc4 0.0.0 for gpu on minor 0`; `vc4: start result=0 elapsed_us=177761`;
  - `display service checked in name=com.blueberrypieos.system.gpud.display` (the bootstrap service of Blueberry Pie's init);
  - `GPU backend unavailable result=-19 … display service remains enabled`; `GPU service checked in … target_available=0`;
  - `[drm] HPD HDMI-A-1 … connected=1`, HDMI-A-2 not connected;
  - console: `CRTC=83 mode=1920x1080 1920x1080@60`, `SetConsoleMode 1920x1080 result=0` (8 MB from the 96 MB display pool, bus 0xc0800000), `stop unclaimed incoming HVS channel=1`, `ConsoleShown result=0`, `console: setup 1920x1080 result=0`. The console set-up ran three times.
- **pie-gpud now draws the console through vc4 itself**, instead of the firmware's framebuffer.
- `/usr/libexec/pie-gpud/pie-gpud-displaytest info`: `Hello version=1 available=1 recovery=1 capabilities=879`, `output=35 name=HDMI-A-1 modes=50`.
- `flip 10` did not run: it was typed while gfx-up was still running, and only the `info` line reached the shell. To be run again.
- `pie-gpud-displaytest flip 10`, run twice by the owner:
  - `gpud-planes: seconds=10 commits=595 EBUSY=0 missed_sequences=1 result=0` (59.5 commits/s at 1080p60);
  - `display underflows=0 missed_windows=0 spurious_interrupts=0 retiring=0`;
  - `PIEGfx: close role=2 result=0`.
  - **The owner saw a colour on the HDMI screen**: the test planes, drawn through vc4.
  - Two `PIEGfx: active call … waited_ns≈17–38 ms … last_active=16 ReleaseMemoryBatch` lines: register calls waited behind a memory release.
- **M11 G3 passes on hardware**: pie-gpud with vc4, from source, drives HDMI. tests/hw/g3-expected.txt: all lines found.

## 2026-12-18: G4, part 1: Weston 16 and its closure built from source; Weston runs in QEMU

- build/g4.sh builds 23 packages in dependency order (computed from the repos' Build-Depends, `:native` build tools left out), each against the cross-root of everything before it:
  - libffi, wayland, wayland-protocols, pie-wayland-protocols, libxkbcommon, pixman, libudev, libevdev, mtdev, epoll-shim, libinput, seatd;
  - libdisplay-info, libpng, freetype, libexpat, fontconfig, cairo, vulkan-headers, vulkan-loader, **weston 16.0.1+ds1-3**;
  - run time only: xkeyboard-config, fonts-dejavu.
  - The first run stopped at wayland: `meson: not found`. ports.sh builds with `-d` (dependencies not checked), and the build machine lacked the `:native` tools. Installed from Ubuntu's archive into Ubuntu-26.04 (build-machine tools; nothing goes onto the Pi): autoconf automake bison cmake gcc g++ glslang-tools gperf hwdata libexpat1-dev libtool libwayland-bin meson ninja-build perl pkgconf python3 scdoc. Then all 23 built.
- Root (rootfs-m8.sh):
  - the run-time packages unpacked whole (24, pie-session's weston.ini included; docs and manuals left out); RAM-disk root now 160M (58 MB used).
  - Packages use XNU's layout (`/private/etc`, `/private/var`), and our root has real /etc and /var, so the builder maps them. The first run had no /etc/fonts, and weston-terminal said `Fontconfig error: Cannot load default config file`.
  - Symlinks are still left out (fontconfig's conf.d links included).
- /etc/weston-up [pie|headless]: XDG_RUNTIME_DIR=/var/run/weston (0700), `seatd -g video`, then `weston --backend=… --renderer=pixman --shell=kiosk-shell.so`; when the socket appears, weston-terminal.
- QEMU raspi4b, headless:
  - `weston 16.0.1`, `OS: Darwin, 25.5.0`, `Using config file '/etc/xdg/weston/weston.ini'`, `Using Pixman renderer`, `Output 'headless' enabled`, `Loading module '/usr/lib/weston/kiosk-shell.so'`.
  - weston-terminal connects and only reports missing dnd cursors (no cursor theme).
  - `iosurface: timeline creation failed. pie_iosurface_v1 is off` (the kexts were not loaded in this test).
  - tests/qemu/G4-*: PASS.
- The owner asked why Wayland, if the goal is XNU. The answer, recorded:
  - Apple publishes XNU and the low-level userland, but not WindowServer, Quartz, Metal or AppKit;
  - retail XNU binaries cannot run on the A72 (M0);
  - so an open stack such as Weston is the only graphical layer possible on this Darwin.
  - The owner chose to carry on with G4.

## 2026-12-18: G4, part 2: Weston on the Pi stops at seatd; where to continue

- Pi (drive: root a420bc9b…, PIBOOT 12 files verified): `sh /etc/gfx-up`, then `sh /etc/weston-up`.
  - Weston 16 loads the **pie backend** and IOSurface works (`accepting IOSurface buffers … in 11 formats`); pixman renderer.
  - Then `Could not connect to socket /var/run/seatd.sock`, `libseat: could not open seat`, `fatal: failed to create compositor backend`.
  - (One attempt was mistyped: `sh /etc/weston-upsh`.)
- Causes found in QEMU (the headless backend never opens a seat, which is why the first QEMU test missed this):
  1. Blueberry Pie's seatd needs `-p PID`: "Serve one connection from this PID. Required on PIE." (seatd.c:189).
     - Fixed: /etc/weston-up starts the process that becomes Weston first (`sh -c "sleep 1; exec weston …" &`), then `seatd -p $! -g video`.
  2. seatd then said `Refusing socket path /var/run/seatd.sock: Permission denied`. debian/src/pie.c pie_enter_socket_dir() requires every directory on the path to be owned by uid 0 and not group/other-writable.
     - `ls -ld /` showed **uid 99**: mkfs.hfsplus leaves the volume's root folder without an owner, and libdmg-hfsplus has no chown.
     - /etc/rc now runs `chown root:wheel / && chmod 755 /`, but the root had **no chown**. Added chown to userland/tools (file_cmds).
  - QEMU re-run with chown (36 tools built): `ls -ld /` shows `root wheel`; seatd.log `Created seat seat0`, `seatd started`. Weston then stops only at the display (`pie: display protocol 1 needs planes…`), as expected without display hardware. **Both seatd fixes are verified in QEMU**; step 1 below is done for the RAM-disk root.
- In QEMU, the pie backend fails later anyway (`pie: display protocol 1 needs planes, surfaces, timelines and atomic or copy presentation`): pie-gpud has no display there. So the next real Weston test is on the Pi.

### To continue (next session)

1. `wsl -d Ubuntu-26.04 -u root -- bash userland/tools/check.sh` (chown built), then rebuild the RAM-disk root (`bash build/rootfs-m8.sh`).
   In QEMU, check that `ls -ld /` shows `root wheel` after boot and that seatd.log no longer refuses the socket path. Use `sh /etc/gfx-up >/dev/null; sh /etc/weston-up`: Weston should get past libseat and stop only at the display.
2. M8 suite (`wsl -d Ubuntu -- bash tests/qemu/run-m8-suite.sh`); then the hardware root:
   `ROOT_ON=disk IMG=$PWD/out/m9-hw-root.hfs BUNDLE=$PWD/out/m9-hw.bundle MANIFEST=$PWD/out/m9-hw-root.manifest LABEL=M9Root SIZE=2G bash build/rootfs-m8.sh`;
   PIBOOT: `FALLBACK_BUNDLE=out/m8.bundle bash build/stage-pi-boot.sh out/m9-hw.bundle`.
3. Drive on the PC: `build/prepare-m9-partition.ps1 -DiskNumber 4 -ExpectName ASM1153E -ExpectSizeGB 111.8 -Image out\m9-hw-root.hfs -Rewrite` (elevated), copy out/pi-boot/* to PIBOOT, verify against out/pi-boot.manifest.
4. Pi: `sh /etc/gfx-up`, wait for the prompt, `sh /etc/weston-up`. Expect a full-screen weston-terminal on HDMI, typed into with the USB keyboard (tests/hw/g4-expected.txt).
- Open items: the root keeps no symlinks from packages (fontconfig conf.d links, framework Current links); /tmp is 755, not 1777; the XNU `/private` layout is mapped, not reproduced.
- Owner's priorities: Wi-Fi, Bluetooth, audio and V3D GPU acceleration (G5) come after the main goal.

## 2026-12-21: PIBOOT corrupted by an Android boot; reformatted and restored

- Resumed G4: hardware root e7524b12… (with chown and the seatd fixes); M8 4/4 PASS; drive written (partition 2 verified, PIBOOT 12 files verified).
- The Pi did not boot it. The EEPROM screen showed `Trying boot mode USB-MSD`, then `Failed to open partition 2…5` (partitions 3/4 `sectors 0 type 04`). The serial log then showed **Android** (Linux 5.15, `androidboot.hardware=rpi4`) booting from an SD card that had been in the Pi all along. Earlier boots came from USB because the EEPROM tried USB first.
- The owner removed the SD card. On the PC, PIBOOT was then damaged: health Warning, every boot file "damaged and unreadable", xnu-fallback.bundle shown as 190 MB (90 MB written), and an Android `LOST.DIR`. **Android mounted the drive's FAT partition and changed it.**
- Why the USB boot failed before Android ran is not established. With the SD card in, a USB failure falls back to Android, and Android then touches the drive; the SD card stays out while working on this project.
- Partition 2: `prepare-m9-partition.ps1 -VerifyOnly` → `OK: verified SHA-256 e7524b12…`. Untouched.
- With the owner's go-ahead: partition 1 reformatted (Format-Volume FAT32 PIBOOT, after checking disk 4 ASM1153E, partition 1 = F:, 1024 MB; MBR type stays 0x0C), out/pi-boot copied back: **12/12 verified**, health Healthy.

## 2026-12-21: G4 on the Pi: seat and keyboard work; the keymap needed the package symlinks

- Boot without the SD card: `BSD root: disk0s2` (the USB drive is disk 0 now), `rc: done`; `sh /etc/gfx-up`: vc4, console at 1080p60.
- `sh /etc/weston-up` (once more mistyped as `weston-upsh` on the serial line; typed by hand the second time):
  - seatd: `New client connected (pid: 33, uid: 0, gid: 0)`, `Opened client 1 on seat0`. Weston: `Seat opened with backend 'seatd'`, `libseat: session control granted`. **The -p PID and root-ownership fixes work on hardware.**
  - `pie-input: opened path=/dev/input/event0 … owner=libinput`, `Apple Inc. Apple Keyboard: device is a keyboard` (event0 and event1).
  - Then xkbcommon: `Failed to add any default include path (system path: /usr/share/X11/xkb)`, `failed to compile global XKB keymap`, `Failed to create a device`; no Wayland socket.
- Cause: xkeyboard-config installs /usr/share/xkeyboard-config-2, and **/usr/share/X11/xkb is a symlink** to it. rootfs-m8.sh left all package symlinks out.
- Fix: every package symlink now goes onto the root as a link (53). libdmg-hfsplus has no symlink command, but `addall` with `-s clone_link` clones a link (checked on a scratch image: mode 120644).
  - QEMU: /usr/share/X11/xkb/rules/evdev resolves; IOSurface.framework/IOSurface -> Versions/Current/IOSurface; /etc/fonts/conf.d has 29 entries. M8 4/4 PASS.
  - Hardware root 6383785c… built, PIBOOT staged; not yet written to the drive.

## 2026-12-21: G4 passes on the real Pi 4: a Weston terminal on HDMI

- Drive: root 6383785c… (with the package symlinks), PIBOOT 12 files verified; the Android SD card is out.
  - The first write attempt found no disk 4 (the drive was not connected to the PC); the partition script refused and nothing was written. After re-plugging: disk 4 again, written and verified.
- `sh /etc/gfx-up`, then `sh /etc/weston-up` (run twice in this boot). Weston's log, first run:
  - `Loading module … pie-backend.so`; `iosurface: accepting IOSurface buffers … in 11 formats`; `Using Pixman renderer`;
  - `Seat opened with backend 'seatd'`, `libseat: session control granted`; `pie-input: opened path=/dev/input/event0/1 … owner=libinput`, `Apple Inc. Apple Keyboard: device is a keyboard`;
  - **`pie: connected to display protocol 1, 1 outputs`**, **`pie: display acquired session=…`**, **`pie: output HDMI-A-1, 1920x1080 at 60000 mHz, primary plane 72`**, `Output 'HDMI-A-1' enabled`;
  - `Loading module '/usr/lib/weston/kiosk-shell.so'`;
  - weston-terminal connected (only: no dnd cursors, `couldn't find a Compose file for locale "C"`).
  - The second run failed with `unable to lock lockfile /var/run/weston/wayland-0.lock, maybe another compositor is running`: the first Weston kept running, so it was harmless.
- **The owner sees the terminal on the HDMI screen, and typing on the Apple keyboard works in it. M11 G4 passes on hardware.**
- To look into:
  - `Warning: time until next presentation for output [HDMI-A-1] is abnormal: -4649 msec`: Weston's presentation clock and pie-gpud's timestamps disagree by about 4.6 s.
  - weston-up should refuse to start a second Weston.
  - No cursor theme; no Compose table for the C locale.

## 2026-12-21: M12 census, phase 1: XNU 27.3 kernelcaches vs the A72

- Re-scoped on the owner's objection ("we are porting XNU 27, not making Darwin usable"): G6 stopped. The owner chose the M12 census.
- Image: UniversalMac_27.3_26C62_Restore.ipsw (signed) on Apple's CDN, 25.97 GB. tools/remote_zip.py read its table of contents (743 KB fetched) and, with the owner's approval, two kernelcaches by range requests: vma2 (23.3 MB) and mac16g (33.9 MB). Kept in git-ignored out/m12.
- tools/m12_census.py:
  - IM4P → LZFSE (`lzfse`, from Ubuntu) → Mach-O fileset → every code section;
  - two LLVM 21 disassembly passes (`--mattr=+all` against `--mcpu=cortex-a72 -aes,-sha2`); what only the first decodes is UNDEFINED on the A72.
  - Checked on known encodings first.
  - My first run disassembled nothing (I passed an invalid llvm-objdump option, and the script did not stop). The script now fails loudly on that.
- **Results:**
  - vma2: 565,166 of 10.7 M words are UNDEFINED on the A72 (5.3 %), in all 218 entries. 539,332 are non-hint PAuth (blraa, autda, retab, braa…), in every entry. 21,442 LSE (19,028 in the kernel itself). Plus crypto (corecrypto), RCPC, SME, Apple-private registers and 0x00201xxx encodings.
  - mac16g: 872,310 of 15.5 M (5.6 %), all 363 entries.
  - Hint-space PAC/BTI (NOPs on the A72): about 280–430 k.
- Report: docs/M12-census.md. Verdict:
  - non-hint PAC (about 0.9 M sites, nearly every call and return) is the decisive obstacle, ahead of LSE (about 22 k);
  - with the 16 KiB page size and Apple-private hardware on top, retail XNU 27 on the Pi 4 is confirmed unrealistic, now with numbers.
- Phase 2 (userland dyld shared cache) is not started: the OS images are partly AEA-encrypted; to be established.

## 2026-12-21: M12 phase 2 scoping: where the userland is, and how it is encrypted

- BuildManifest.plist (3.9 MB fetched by range; 198 build identities) maps the IPSW's images:
  - Cryptex1,SystemOS: 141-78703-088.dmg.aea (2.48 GB) and 141-78712-088.dmg.aea (2.42 GB);
  - OS: 141-78788-086.dmg.aea (11.3 GB); BaseSystem: 022-22616-088.dmg.aea; Ap,ExclaveOS: 141-78567-089.dmg.aea;
  - Cryptex1,RosettaOS: 141-78745-087.dmg (plain); Cryptex1,AppOS: 141-78526-089.dmg (plain); RestoreRamDisk ×2 (plain).
  - The dyld shared cache is expected in the SystemOS cryptex [HYP: public descriptions of XNU 13+ layout, not checked here].
- tools/remote_zip.py got a `head` command. The first 64 KB of 141-78703-088.dmg.aea (874 KB fetched in all, with the table of contents):
  - `AEA1`, profile 1, auth data 2,631 bytes, with `com.apple.wkms.url` = https://wkms.sd.apple.com, `com.apple.wkms.fcs-response` (enc-request, wrapped-key) and `com.apple.wkms.fcs-key-url` = https://wkms-public.apple.com/fcs-keys/….
  - So the image key is unwrapped with a key Apple serves publicly for restores.
- Phase 2 would mean decrypting Apple's encrypted image (AEA, my own implementation), then APFS extraction, then the census.
  - That goes further than phase 1, which read only unencrypted files; the legal position of decrypting is the owner's call.
  - My recommendation: stop at phase 1, which already settles feasibility. Asked the owner.

## 2026-12-21: M12 phase 2 (owner approved): SystemOS cryptex decrypted; shared cache found, LZBITMAP-compressed

- The owner has the full IPSW locally (Downloads). It matches the CDN copy: same size (25,967,679,363 bytes), the same 1,801-entry table of contents, the same first 64 KB of 141-78703-088.dmg.aea.
- an AEA decryption tool (not included in this repository): my implementation of AEA1 profile 1 decryption.
  - The algorithm was read from blacktop/ipsw pkg/aea (MIT), not copied or run; HPKE written out from RFC 9180 (P-256, HKDF-SHA256, AES-256-GCM).
  - The fcs-key-url (wkms-public.apple.com) answers with a 301 to fcs-keys-pub-prod.cdn-apple.com (Apple). My first fetch saved the redirect page, because curl did not follow it. Fetched again following the redirect (https only): a 241-byte P-256 PEM key, kept in git-ignored out/m12.
  - The HPKE unwrap gave a 32-byte archive key, and the **root header HMAC verified**.
  - Root header: file size 2,929,721,344; 1 MiB segments, 256 per cluster; LZFSE; SHA-256 checksums.
  - Full decryption (in /root/build/m12): 2,929,721,344 bytes, **every segment's HMAC and SHA-256 verified**, 13 s.
- 7-Zip 26.00 (Ubuntu) reads the APFS image (8,174 entries). **System/Library/dyld/dyld_shared_cache_arm64e** and 74 numbered subcaches are there. Confirmed: the shared cache is in the SystemOS cryptex, and it is arm64e.
- The cache files use APFS transparent compression: decmpfs `fpmc` **type 14 (LZBITMAP)**, data in the resource fork (64 KiB chunks).
  - 7-Zip extracts them as empty files plus `:com.apple.decmpfs` / `:com.apple.ResourceFork`, without decompressing.
  - Ubuntu's liblzfse has no LZBITMAP. The open-source decoder is eafer/libzbitmap (MIT, © 2022 Corellium LLC).
  - **Building and running it here was blocked by the session's permission checks**, so the census of the shared cache waits for the owner's decision on that step.
- tools/m12_census.py now has a `--dsc` mode (executable mappings of each cache file, images attributed by their Mach-O headers); the kernel mode is refactored onto the same census function. Not yet run on the shared cache.

## 2026-12-21: M12 phase 2 done: XNU 27.3's whole userland measured against the A72

- The owner approved building eafer/libzbitmap (MIT, Corellium) for one run: tools/build-libzbitmap.sh (pinned 2fcb0809, built in WSL, nothing committed) and tools/decmpfs.py.
  - The test run decoded dyld_shared_cache_arm64e and .01 (131,465,216 bytes), both starting `dyld_v1  arm64e`.
  - The other 82 compressed files decoded in 30 s: 80 caches, the .map and the .atlas.
- Census (tools/m12_census.py --dsc), first run: whole executable mappings, 1.18 G words in 35 min.
  - Rejected: 120 M words decoded under neither pass, and SVE/FP16/MTE "instructions" showed up in every image. In the cache, __TEXT mappings also hold data.
  - Re-run on code sections only (section addresses mapped to file offsets), 28.5 min: words neither decodes fell to 600,626. The non-hint PAC counts were the same in both runs (blraa 7,797,580 against 7,798,157), so they are code.
- **Results:**
  - 4,015 images, 3.75 GB, 937 M instructions; **33,871,130 UNDEFINED on the A72 (3.6 %)**.
  - Non-hint PAuth 32,283,159 in 3,966 images; LSE 931,558 in 863; RCPC 199,771; FP16 135,998; SME/streaming SVE about 200 k (Accelerate); 398,613 words in Apple's private 0x00201xxx range [HYP: AMX].
  - Hint-space PAC (NOP on the A72): about 13.9 M.
- docs/M12-census.md §5. With the kernel: about 33 M PAC sites. Retail XNU 27 on the Pi 4 is confirmed out of reach, for the userland as well.
- Apple's material (decrypted image, cache, key, disassembly) stays in git-ignored out/m12 and /root/build/m12.

## 2026-12-21: other projects checked (ProjectMalum, HackintARM, pectin, darwin-on-arm, Darm64)

- docs/M12-other-projects.md.
- ProjectMalum and pectin boot retail XNU 27.2.1 on the **Pi 5**. ProjectMalum handles PAC by rewriting the kernelcache ahead of time, plus userland rewriting and traps.
- HackintARM (EL2 hypervisor, per-page PAC patching, 16K→4K shadow page tables) runs XNU 27 **under QEMU only**; its 4K-only path is "planned; no physical board yet".
- darwin-on-arm (2016) and Darm64 (2020) are old open-source XNU ports.
- For the A72 nobody has done LSE translation (about 0.95 M sites), the crypto/FP16 handling or a hardware-validated 16K→4K layer. No Metal driver exists for V3D 4.2.
- ProjectMalum's porting guide calls the A72 "ARMv8.2-A" and 16K-capable. Our hardware contradicts ARMv8.2: ID_AA64ISAR0 = 0x10000, no LSE.
  - **ID_AA64MMFR0 (TGran16) has never been read on the real Pi 4**, only on QEMU's model. That is the first fact to settle.

## 2026-12-21: M12: XNU 26.5 userland track started (plan)

- The owner chose: Apple's XNU 26.5 (25F71) userland on our xnu-12377.121.6 kernel (the matching release), knowing it is outside Apple's licence.
- 25F71 on Apple's CDN: 19,769,944,180 bytes. Its table of contents and BuildManifest were read by range (1.1 + 3.2 MB):
  - Cryptex1,SystemOS 094-56679-089.dmg.aea 5.75 GiB;
  - OS 094-56453-087.dmg.aea 9.62 GiB.
  - C: has only 25 GB free (WSL's disk lives there); 26.5 work goes to D: (286 GB free). The owner is getting the IPSW.
- starbite's series-12377 read (on Apple's plain xnu-12377.121.6, APSL-2.0):
  - 0319: arm64e by EL0 trap-and-emulate (PAC as no-op, RETA* as RET…);
  - 0342–0344: LSE/LDAPR emulation; other gaps pin the thread to an A55;
  - 0350–0355: DIT/LRCPC2, FHM, SHA3/512/SB, DotProd;
  - 0320/0321/0334/0417: dyld pager and shared-cache slide for 16K caches on 4K pages.
  - The Pi 4 has no other core type, so everything must be emulated.
- Plan: docs/M12-macos26-plan.md, stages U0–U5:
  - kernel emulation as the fallback;
  - build-time rewriting of the user's own shared cache for PAC/LSE/FP16 (refract's technique, GPL-3.0, reimplemented rather than copied);
  - first goal a shell from Apple's userland; graphics out of scope (no Metal for V3D 4.2).

## 2026-12-21: M12 U1 passes in QEMU: arm64e + LSE emulation on our kernel; U0 images decrypted

- The owner's XNU 26.5 IPSW (Downloads) matches Apple's: 19,769,944,180 bytes, an identical 1,527-entry table of contents, BuildManifest 26.5 25F71.
- U0, on D:\darwin-rpi4-work\macos-26.5 (outside the repository):
  - SystemOS 094-56679-089 → 7,096,762,368 bytes;
  - OS 094-56453-087 → 13,071,548,416 bytes.
  - Both AEA images decrypted with every segment's HMAC and SHA-256 verified; both use the same public fcs key.
- U1 test program: userland/a64etest, our own static arm64e program (our libSystem has no arm64e slice, so raw syscalls). It contains BLRAAZ, RETAB, PACIBSP×2 (hint), LDADDAL and CASAL. Baseline on our kernel: `Bad CPU type in executable`.
- xnu/patches/0003-a72-arm64e-userland.patch:
  - starbite's emulator (MIT; 0319, 0333, 0342–0344, 0350–0352, 0355, reconstructed by applying those patches in order) as osfmk/arm64/a72_a64e.c and a72_a64e_fp.s, BCM2711 guard;
  - the M3 path dropped: half-precision FCADD is not emulated yet (it would need FP16 at EL1);
  - the arm64e grading (8, below arm64) in ml_grade_binary's ARM64_V8 host branch (the anchor appears twice in our tree; the script refused the ambiguous one);
  - the sleh.c hook before the GDB-breakpoint check;
  - the copyio CAS helpers (APSL-2.0).
- First build: the test **panicked**, `Kernel data abort` in __sweet_cas64 (ESR 0x9600004f: a write permission fault on the test's copy-on-write data page).
  - I had appended the assembly at the end of machine_routines_asm.s, after `COPYIO_RECOVER_TABLE_SYM copyio_recover_table_end` (line 2204). Its COPYIO_RECOVER_RANGE entries lay outside the table, so the fault was not recovered.
  - starbite puts it right after _copyin_atomic64 (line ~840); moved there.
  - The regeneration also had a bug of mine (copyio.c opened for writing before reading, which truncated it); caught by the per-file line count before building.
- **QEMU: `a64etest: fp(39) = 42, counter = 2007 (expect 2007), cas ok` / `a64etest: PASS`, exit 0.** tests/qemu/U1-*.

## 2026-12-21: M12 U0: XNU 26.5 shared cache census; M8 regression passes on the U1 kernel

- M8 regression on the kernel with xnu/patches/0003: M8rw 6/6, M8a 9/9, M8b 6/6, M8c 7/7, all PASS.
- 26.5 cache extraction:
  - 7-Zip on D: (NTFS) failed: its decmpfs side files have `:` in their names. Moved to WSL's filesystem, after deleting my 27.3 intermediates in /root/build/m12 (15 GB → 461 MB; the 27.3 results are kept in out/m12).
  - 7-Zip 26.00 then exits non-zero with "Unsupported Method" for the 31 LZBITMAP files of 26.5, but writes their headers and resource forks (27.3's files were extracted without that error). tools/decmpfs.py decoded them in 1 min 43 s.
- Census (22 min): 3,528 images, 734.9 M instructions, **28,166,807 A72-undefined (3.8 %)**; PAC 26.86 M, LSE 0.79 M, RCPC 0.13 M, FP16 ~0.12 M, SME/SVE ~0.17 M (Accelerate), AES 7,315, FCMLA 8,808.
- Against what patch 0003 covers: still missing are FP16 arithmetic, FCMLA, AES and FCADD (H). Table in docs/M12-macos26-plan.md §5.

## 2026-12-21: M12 U1b: AES, FP16, FCMLA emulation, identical to a native reference on 113 instructions

- New: xnu/a72/a72_ext.c and a72_ext_fp.s (BSD-2, ours), included by the patch generator in xnu/patches/0003.
  - **AES** (AESE/AESD/AESMC/AESIMC) in software from FIPS-197.
  - **FP16 arithmetic**: vector three-same, scalar three-same, by element, two-register misc, and scalar data processing with ftype 11 (2-/3-/1-source, compare, FMOV #imm, FCSEL, FCCMP, int↔half).
    - NaNs, compares and max/min are exact integer code.
    - Rounding operations run in double precision under round-toward-zero with the inexact flag OR-ed into the last bit (round to odd), then are rounded once to half under the user's FPCR. That is correct for all operations, FMA included.
  - **FCMLA** (vector H/S/D) and **FCADD (H)**.
  - Unemulated EL0 instructions are logged (first 64 distinct words, with pid and pc).
- Verification: userland/u1btest. 113 instructions × 1,500 inputs (random and special: ±0, ±inf, qNaN, sNaN, subnormals, max), all four rounding modes, FPCR.DN in a third of the runs. The hash covers results, integer outputs, NZCV and FPSR flags.
  - Reference: the same source as a static Linux ELF under `qemu-aarch64 -cpu max` (Ubuntu's qemu-user 10.2.1).
  - Our kernel did not reach init on QEMU virt with `-cpu max` or `neoverse-v1` (it stops after load_init_program). That is not investigated; noted as an open item.
  - First run: 95/113 identical. The 18 differences were traced with a DUMP build (per-iteration diff) to:
    1. exact zero sums: round-to-odd runs in round-toward-zero and loses the -0 of round-toward-minus-infinity. Fix: redo zero results in the user's mode.
    2. starbite's FCADD S/D computed n - m; ARM defines FPAdd(n, FPNeg(m)), so the NaN sign differs. Fixed in our copy.
    3. FRECPS/FRSQRTS negate op1 before NaN processing.
  - **Final: all 113 identical to the reference** (u1btest: all 52848dbb804fd417).
- Regression on the U1b kernel: M8 4/4, U1 (a64etest) 3/3 PASS.
- Housekeeping: the U1 commit had included the a64etest binary. It is now untracked, and test binaries are git-ignored.
- Drive written for the hardware run: root 6f5371de…, PIBOOT 12/12 (kernel bundle 80b86323…). A first UAC prompt was cancelled; nothing was written then; the retry succeeded.

## 2026-12-21: U1 on the real Pi 4: SIGBUS; diagnosis prepared (stopped for the night)

- Pi, booted from the drive with the U1b kernel (root 6f5371de…, kernel bundle 80b86323…): `BSD root: disk0s2`, init, `rc: done`. Then:
  - `/bin/a64etest` → `Failed to send exception EXC_CORPSE_NOTIFY. error code: 5 for pid 14` / `Bus error: 10`;
  - `/bin/u1btest` (plain arm64, no PAC) → the same, with no output first;
  - `uname -a` works.
- Not the emulator, and not disk roots in general: QEMU raspi4b with the same root as an M9-style SD disk root (`BSD root: disk0s1`) gives `a64etest: PASS` and `u1btest: all 52848dbb804fd417`, identical to the reference.
  - tests/qemu/mk-m9-sd.sh now sizes the SD image to the next power of two that holds the root (was a fixed 128M).
- So it is specific to the real hardware. Both failing programs are **static non-PIE** Mach-O executables, the first such programs run on the Pi (init is static PIE; everything else is dynamic). Their layout looks ordinary (4 GB __PAGEZERO, 16 KiB-aligned __TEXT/__DATA, LC_UNIXTHREAD, ad-hoc signature).
- Hypotheses, not checked:
  - (a) how the kernel maps and pages in static non-PIE executables from the USB disk on hardware;
  - (b) an access the real A72 faults on and QEMU's model does not (alignment, memory type).
- Prepared, not yet run: userland/hwdiag:
  - `s-nopie` (static non-PIE, prints only);
  - `s-pie` (the same as static PIE);
  - `u1bprog` (u1btest printing each test name before running it).
  - build/rootfs-m8.sh adds them as /bin/s-nopie, /bin/s-pie, /bin/u1bprog.
  - The hardware root build was stopped before it finished; out/m9-hw-root.hfs must be rebuilt.

### To continue

1. `wsl -d Ubuntu-26.04 -u root -- bash -c 'cd /mnt/c/.../darwin-rpi4-port && make -C userland/hwdiag'`, then the hardware root:
   `ROOT_ON=disk IMG=$PWD/out/m9-hw-root.hfs BUNDLE=$PWD/out/m9-hw.bundle MANIFEST=$PWD/out/m9-hw-root.manifest LABEL=M9Root SIZE=2G bash build/rootfs-m8.sh`;
   PIBOOT: `FALLBACK_BUNDLE=out/m8.bundle bash build/stage-pi-boot.sh out/m9-hw.bundle`.
2. Write the drive (prepare-m9-partition.ps1 -Rewrite, elevated; copy out/pi-boot, verify the manifest). Keep the Android SD card out of the Pi.
3. On the Pi: `/bin/s-nopie`, `/bin/s-pie`, `/bin/u1bprog`.
   - s-nopie failing and s-pie working → (a): look at exec of non-PIE static images on hardware (or just build tests as PIE).
   - Both working, u1bprog stopping at one test → (b) for that instruction class.
4. Then U1 on hardware (tests/hw/u1-expected.txt), and U2: the first Apple program from XNU 26.5 on our kernel.
- XNU 26.5 material: D:\darwin-rpi4-work\macos-26.5 (decrypted SystemOS and OS images, keys); the extracted, decompressed shared cache in WSL at /root/build/m12/dsc265. Outside the repository.

## 2026-12-22: SIGBUS diagnosis: the kernel logs unresolved user faults; hardware image ready

- xnu/patches/0004: handle_user_abort logs the first 64 user faults that become an exception (`a72: user fault pid … pc … far … esr … type … code …`; code = the vm_fault result). On Darwin, SIGBUS also covers KERN_PROTECTION_FAILURE, so the signal alone did not tell which fault it was.
- QEMU raspi4b: `s-fault` (a deliberate store to 0x10) logs `far 0x10 esr 0x92000045 type 0x3 code 0x1`; `s-nopie`, `s-pie` and `u1bprog` pass (`u1btest: all 52848dbb804fd417`).
- M8 regression on this kernel: 4/4 PASS. The suite now runs its four tests concurrently (same checks and timings; log names carry the PID).
- Hardware root 07172e01…, kernel bundle e7672cdd…, PIBOOT staged; not yet on the drive.

### 2026-12-22, Pi run: probable cause of the SIGBUS is a misaligned initial SP

- Pi (root 07172e01…, bundle e7672cdd…; tests/hw/logs/live-20261222T175128.log): `s-nopie` and `s-pie` print `hwdiag: hello`; `a64etest` and `u1bprog` → `Bus error: 10`, with **no** `a72: user fault` line and no test name printed.
  - Static non-PIE loading therefore works: hypothesis (a) of 2026-12-21 is ruled out.
  - The fault did not reach the logged part of handle_user_abort.
- The failing programs' first memory access is `stp x29, x30, [sp, #-0x10]!`; the hello programs never touch the stack. exec_copyout_strings starts a static program at argc, which is only guaranteed 8-byte aligned. handle_sp_align reports EXC_BAD_ACCESS/EXC_ARM_SP_ALIGN, which fits SIGBUS.
- Inference, **not yet confirmed on the Pi**: a misaligned SP, which the real A72 traps and QEMU does not check. QEMU half confirmed: `s-spmis` (a deliberate store through SP-8) runs without a fault there.
- Fix, in our test programs only: `_start` aligns SP to 16 before any C code. The kernel's stack layout is unchanged.
- Patch 0004 now also logs SP alignment faults (`a72: user SP alignment fault pc … sp …`).
- QEMU raspi4b: `a64etest: PASS`, `u1btest: all 52848dbb804fd417`, M8 4/4 PASS.
- Next Pi image: root 58a9d7a7…, bundle 2d744667…. Expected there: `s-spmis` → the SP alignment line and `Bus error: 10`; `a64etest` and `u1btest` pass.

### 2026-12-22: U1/U1b pass on the real Pi 4

- Pi, root 58a9d7a7…, bundle 2d744667…; tests/hw/logs/live-20261222T182828.log (git-ignored).
- `s-spmis` → `a72: user SP alignment fault pc 0x100003fbc sp 0x16fdffcf8`, `Bus error: 10`. The pc is the store through the misaligned SP. So the A72 traps it, by the path that leaves no `user fault` line, as in the earlier failures.
- `a64etest: PASS`. `u1btest`: all 113 test hashes and the total (52848dbb804fd417) are identical to the qemu-aarch64 `-cpu max` reference.
- SIGBUS cause confirmed: aligning SP was the only change to the failing programs, and they now pass.
- Scope: this covers the instruction forms in the two tests. Not covered: FRECPE/FRSQRTE, the remaining FP16 forms, and speed (U5).
- Next: U2 (docs/M12-macos26-plan.md), Apple's 26.5 shared cache and a small Apple program on our kernel, in QEMU first.

## 2026-12-22: M12 U2 in QEMU: Apple's XNU 26.5 programs run on our kernel

- **Result** (raspi4b, kernel 67a54b76…, tests/qemu/logs/raspi4b-20261222T184216Z-766.log): Apple's `/usr/bin/true`, `/bin/echo`, `/usr/bin/uname -a` and `/bin/ls -la` (arm64e, 25F71) each exit 0, with Apple's dyld and Apple's arm64e shared cache. uname prints our kernel (`DEVELOPMENT_ARM64_BCM2711`). Not yet run on the Pi.
- **Test root** (tests/qemu/mk-u2-sd.sh, run-u2.sh, u2-share.sh): an 8 GB SD with our static PID 1 (m8-init, U2 flavour), Apple's dyld, 13 arm64e cache files (5.6 GB) and the four programs. No Blueberry Pie library is on it. The image lives in WSL /root/build/u2, outside the repository.
- **The cache:** segments 0x180000000–0x2e5110000, inside XNU's 6 GB arm64 region; slide info v5; 16 KiB signature pages.
- **Page size, corrected:** the kernel's PAGE_SHIFT is 12. Only user maps and the shared-region submap are 16 KiB. The plan said PAGE_RATIO; that was wrong.
- **Blockers, in the order they appeared:**
  1. libdmg-hfsplus multiplied block numbers in 32 bits: past 4 GB it overwrote the start of the volume (`BTree inconsistent!`). Fixed: build/patches/libdmg-hfsplus-64bit-offsets.patch; fsck.hfsplus says OK. Our earlier images (2 GB at most) are not affected.
  2. `disallowing unsupported code signature page shift: 14`. Fixed in patch 0005.
  3. `vnode is not SIP-protected`: the image had lost the SF_RESTRICTED flag that Apple's files carry. Restored by tools/hfs_restrict.py; the kernel check is unchanged.
- **Kernel patches:**
  - 0005: 16 KiB signatures accepted (ours); 16 KiB slide pages slid correctly per 4 KiB page, authenticated pointers stored plain (starbite 0321, 0334).
  - 0006: madvise aligned to the hardware page; map_with_linking_np and the dyld pager with 16 KiB fixup pages (starbite 0310, 0320, 0417).
  - The four programs already passed with 0005 alone. 0006 shows no regression, but this test does not prove that its paths are used.
- **Known gap, security:** page hashes of files signed in 16 KiB units (the shared cache) are **not checked**, and the kernel says so once in its log. Files signed in 4 KiB units are still checked.
- **Test mistakes fixed:** the first expected lines matched text that our init or the kernel prints itself (the echo string, `arm64`). The test now relies on exit statuses and on `ls` output.
- Seen, not investigated: `triggered unnest of range … of DYLD shared region` for every program (more memory per process); `vfs_xattr: doubleagentd port not valid` from ls; `/` has mode 000 (made by our image tool).
- Regression on this kernel: M8 4/4 PASS; `a64etest: PASS`; `u1btest: all 52848dbb804fd417`.

### 2026-12-22: U2 prepared for the real Pi (nothing written to the drive yet)

- Plan: a new partition 3 (type 0xAF, offset 3222274048, 6000 MiB) in the drive's unused space; partitions 1 (PIBOOT) and 2 (Darwin root) stay. build/add-u2-partition.ps1 has a `-Plan` mode; its dry run on the real drive passed. A real run hashes partition 2 before and after.
- Root image c0ee8a20… (D:\darwin-rpi4-work\macos-26.5\u2\root.hfs, outside the repository).
- Two Apple_HFS partitions make "the first IOMedia with Content Apple_HFS" ambiguous, so both boots name their root: `rd=disk0s3` (xnu-u2.bundle, 04ce9301…) and `rd=disk0s2` (xnu.bundle, 453594d9…). This needs the SD slot empty: earlier logs show the drive as disk1 with a card in, disk0 without.
- QEMU, on a card with the drive's exact three-partition layout (mk-u2-sd.sh PI=1): U2 bundle → `BSD root: disk0s3`, 5/5 PASS; normal bundle → `BSD root: disk0s2`, `rc: done`.
- PIBOOT staged with three bundles; config.txt boots xnu-u2.bundle. To go back: its `initramfs` line, `xnu.bundle`.
- Expected on the Pi: tests/hw/u2-expected.txt.

### 2026-12-22: U2 on the Pi, first run: SIGILL on SHA-256; fixed in QEMU

- Drive written: partition 3 verified (c0ee8a20…), partition 2 unchanged (ce409fc8…), PIBOOT 13/13. It took 918 s: 8 USB resets (UASPStor 129) during reads on the PC, all recovered.
- **Pi** (tests/hw/logs/live-20261222T182828.log): `BSD root: disk0s3`; Apple's dyld maps the shared cache; then all four programs are killed by signal 4. `a72: unemulated EL0 instruction 5e282820 at 0x18db68898` = SHA256SU0.
- **Why QEMU passed:** its cortex-a72 has AES, SHA and PMULL; the BCM2711 has none. So earlier raspi4b runs executed AES natively: the AES emulation had only been tested on the Pi (2026-12-22, U1).
- **My mistake:** the census had SHA-1/SHA-256 (1,008 sites) and PMULL (1,064 sites) as undefined on the A72. I left both out of the plan's coverage table.
- **Fixes:**
  - xnu/a72/a72_ext.c: SHA-1 and SHA-256 (all 10 instructions) and PMULL/PMULL2 .1Q; patch 0003 regenerated.
  - build/qemu.sh builds a second binary, qemu-system-aarch64-pi4, whose A72 has ID_AA64ISAR0 = 0x10000 like the Pi. run-raspi4b.sh uses it by default.
- **Control:** the old kernel on the new QEMU dies exactly as on the Pi (5e282820, page offset 0x898, four programs).
- **Fixed kernel** (8f76bbdc…), same QEMU: U2 5/5 PASS on the drive's three-partition layout; u1btest, now 125 tests, identical to qemu-aarch64 `-cpu max` (all f9ada58b278295bb; the first 113 hashes unchanged); `a64etest: PASS`; M8 4/4 PASS.
- Next: new boot files on PIBOOT only (partition 3 is unchanged), then the Pi again.

### 2026-12-22: U2 passes on the real Pi 4

- Kernel 8f76bbdc…, xnu-u2.bundle 525bca70…, root partition 3 c0ee8a20… (tests/hw/logs/live-20261222T182828.log, second U2 boot).
- Apple's `/usr/bin/true`, `/bin/echo`, `/usr/bin/uname -a` and `/bin/ls -la` (XNU 26.5, arm64e) each exit 0 on the Cortex-A72, with Apple's dyld and shared cache: 7/7 lines of tests/hw/u2-expected.txt. No unemulated instruction, user fault or panic line in this boot.
- Seen: the keyboard's USB hub disconnected and came back twice during the first program. Not investigated.
- Not measured: how long each program takes, and how many instructions are emulated (U5).
- Next: U3, Apple's launchd and shell, in QEMU first (its -pi4 binary).

### 2026-12-22: M12 U3 in QEMU: Apple's shell, then Apple's launchd as process 1

No kernel change: kernel 8f76bbdc… as for U2, on qemu-system-aarch64-pi4 (A72 without crypto).

- **Image** (tests/qemu/mk-u3-sd.sh): all of Apple's /bin, /sbin, /usr/{bin,sbin,libexec,lib}, the LaunchDaemons and Filesystems folders, and /private from Apple's own Data-volume template. From the owner's 26.5 image:
  `7z x -snl -snld 094-56453-087.dmg etc var tmp bin sbin usr/bin usr/sbin usr/libexec usr/lib usr/share/{terminfo,zsh,zoneinfo.default} System/Library/{Templates,LaunchDaemons,Filesystems,Sandbox,xpc} System/Library/CoreServices/SystemVersion*.plist`
- One image, two first processes: `launchdsuffix=pie` (an XNU development-kernel argument) starts our init, which runs Apple's /bin/sh; without it Apple's /sbin/launchd starts.
- **Step 1, Apple's shell: 8/8** (U3-shell-expected.txt): bash 3.2.57, zsh 5.9, awk, ls, wc, id, sw_vers (26.5, 25F71).
- **Step 2, Apple's launchd, single-user (`-s`): 9/9** (U3-launchd-expected.txt): "Entering single-user mode", then a root shell; `/sbin/mount -uw /` and a file written and read back.
- **Normal boot:** launchd's boot tasks run one after another: fsck, both mount phases, data protection, boot mode, swap, FIPS, EndpointSecurity, tzinit, dirhelper, rootless-init, systemstats.
- Apple's FIPS self-test (cc_fips_test) passes every item, among them AES, SHA-based HMAC/HKDF/PBKDF, RSA, ECDSA, ML-KEM and ML-DSA. That is an independent check of the crypto emulation in xnu/a72.

Stops on the way, and their causes:

| Stop | Cause | Fix |
|---|---|---|
| "Unrecognized shell referenced in /private/var/select/sh" | 7z puts its output folder in front of absolute link targets (49 links) | the builder undoes it |
| dyld: ignition error 25, then "no dyld cache" | dyld's boot stage wants an APFS Preboot volume; its fallback is /System/Library/dyld | link that path to the cache folder. The ignition error remains and is harmless here |
| fsck: "Filesystem cannot be checked" | /sbin/fsck_hfs and System/Library/Filesystems missing | added |
| fsck_hfs: "could not freeze volume" | the HFS+ driver freezes only journaled volumes (hfs_readwrite.c, F_FREEZE_FS) | mkfs.hfsplus -J |

- `dyld_flags=0x8` (skipIgnition in the public dyld source) had no visible effect: ignition still ran.
- mkfs.hfsplus -J images always get one "Volume header needs minor repair" from the Linux checker, even when empty and after a repair. The builder accepts that line only.
- applekeystored aborts ("sandbox initialization failed: Policy not found"): not investigated; launchd does not require it.
- Not done: the services after the boot tasks, and the Pi.

### 2026-12-22: Apple's launchd, normal boot in QEMU: the system services start (15-minute run)

- Every boot task is passed; at 5:43 guest time: "Early boot complete. Continuing system boot." (raspi4b-20261222T202331Z-749.log).
- After that 28 different programs were seen running besides xpcproxy, among them logd, configd, opendirectoryd, securityd, diskarbitrationd, UserEventAgent, amfid, sandboxd and watchdogd. This says that they started, not that they work: at least 10 processes crashed (EXC_CORPSE_NOTIFY lines).
- No unemulated instruction in the whole boot.
- No login prompt or console shell in this mode within 15 minutes.
- Seen, not investigated:
  - "No task-access server configured! The system will not get very far."
  - kernelmanagerd: "Failed to enter sandbox: Failed to initialize cache directory: 5".
  - Two NULL-pointer faults (pc 0x188feceb4 far 0x50; pc 0x1893318b4 far 0x8).
  - Missing executables, because the image lacks /System/Library/{CoreServices,Frameworks,PrivateFrameworks}: powerd, apsd, mds, ManagedClient and others.
- **Speed:** the first program that loads Foundation takes 42 s (41 s of it in the kernel), the next one 3.4 s; `true` takes 1.5 s. QEMU figures; to be measured on the Pi.
- U2 again after the run-u2.sh change: 5/5 PASS. M8 4/4 PASS.

### 2026-12-22: U3 prepared for the real Pi

- New: tests/qemu/mk-u3-pi.sh (four-partition card, root image, u3-hw.bundle with `-s rd=disk0s4`); build/add-u2-partition.ps1 `-Number 4`; build/stage-pi-boot.sh `U3_BUNDLE=`; tests/hw/u3-expected.txt.
- QEMU on the drive's exact four-partition layout: U3 from disk0s4 10/10; U2 from disk0s3 still 7/7.
- Root image for partition 4: 8000 MiB, SHA-256 6cfc37d0…, offset 9513730048 (9073 MiB).
- PIBOOT: config.txt boots xnu-u3.bundle (7c27490e…); xnu-u2.bundle, xnu.bundle and xnu-fallback.bundle stay for the other boots.
- Drive written (22:20): partition 4 verified (6cfc37d0…), partition 2 unchanged (ce409fc8…), first and last 256 MiB of partition 3 unchanged, PIBOOT 14/14. It took about 30 minutes, with 20 USB resets (UASPStor) on the PC, more than for partition 3 (8). All recovered.

### 2026-12-22: U3 passes on the real Pi 4: Apple's launchd is process 1

- Kernel 8f76bbdc…, xnu-u3.bundle 7c27490e…, root partition 4 (tests/hw/logs/live-20261222T182828.log from line 969). tests/hw/u3-expected.txt: 10/10.
- Apple's launchd (XNU 26.5) starts in single-user mode and gives a root shell (`localhost:/ root#`); commands typed by the owner over serial. `/sbin/mount -uw /` works, and a file was written and read back.
- No unemulated instruction, user fault or panic line in this boot.
- Speed: launchd's hello at 10 s and the shell at 16 s on the kernel's clock. QEMU needed about 34 s and 78 s for the same.
- Not tested on the Pi: the normal boot (`exit` from this shell, or without `-s`).

### 2026-12-23: M12 U3, normal boot in QEMU: Apple's login prompt (stopped for the night)

**Result:** launchd's normal boot reaches getty's banner `Darwin/BSD (localhost) (console)` and login's prompt `login: ` on the serial console, about 2 minutes after start. Only on the -fast QEMU, which is not for acceptance. Boot arguments: `panic_on_crash_disabled=1` (applekeystored always crashes: no keystore hardware). **Nobody can log in yet:** the automatic root login ends in "Login incorrect", and root has no password on XNU.

What stopped it, in this order:

- All 72 services hung in exec: a program without CS_SIGNED waits for taskgated, taskgated too. Patch 0009: signed files of root's with the SIP flag on the root volume count as signed, and their entitlements are honoured. It protects against users, not against root.
- The disk was filled by a core dump of the shared cache. Core dumps are off by default (0008).
- /System/Library/{OpenDirectory,UserEventPlugins,...} (121 small folders) and /usr/share were missing from the image. Without /usr/share/icu CFNumberFormatterCreate gives NULL and opendirectoryd dies.
- cfprefsd exits when Quarantine's call 0x57 fails; powerd, then opendirectoryd, then login wait for it. Patch 0007 now has a "Quarantine" policy that accepts process states and marks no file.
- gethostuuid() waited for a UUID: American Pi(e) now gives /chosen unique-chip-id (the board's serial number; 0 in QEMU) and chip-id.
- 65 services are left out (tests/qemu/u3-services-off.txt, with reasons; tools/launchd_off.py). launchd ignores "Disabled" for protected ones.

New debugging aids (patch 0010, off by default): `a72_errs=NAME` (failing system calls, `+NAME` for all), `a72_stacks=NAME,NAME` with `a72_stacks_every=SECONDS` (stacks of all threads).

Open:

- Why login is refused. Lead: cfprefsd used 76 % of a CPU for 118 s, and login's stack shows it repeating a preferences request after error replies. The diagnostic shell in place of login had shown no prompt when the run was stopped.
- opendirectoryd's first start aborted in several runs ("connection != NULL" in PlistFile), not in the last ones. Cause unknown.
- logind crashes once (XPC API misuse), then restarts and stays. init_featureflags aborts. libLaunchServicesSupport.dylib is LZBITMAP-compressed.

**NOT tested:** the regressions (U1b, U2, U3 single-user, M8) with this kernel (cc4f91e6...), this bootloader (52c3a952...) and the -pi4 QEMU; mk-u3-sd.sh after its last changes (the test image was changed step by step instead); nothing of this on the Pi. The drive is unchanged.

### 2026-12-23, later: the login works: root's shell in Apple's normal boot (QEMU)

- **Cause of "Login incorrect":** cfprefsd's libxpc dropped every connection ("Bogus check-in attempt. Ignoring.", sent to syslog only), and login repeated its preferences request about 520 times in 230 s. libxpc asks `mach_port_is_connection_for_service()` about each new connection and accepts only KERN_SUCCESS or KERN_INVALID_CAPABILITY. The kernel answers KERN_NOT_SUPPORTED as long as no message filter is registered, which Apple's Sandbox kext does.
- **Fix** (patch 0007): without a filter no port has a filter label, so the answer is the function's own "nothing to check": policy 0, KERN_SUCCESS. Only for the BCM2711 board.
- Result, kernel e6fe197a...: `login` gives `Unknown:~ root#` on the console; 65 processes; launchctl shows configd, opendirectoryd, securityd, logd, cfprefsd and others running.
- New test: tests/qemu/U3-login-expected.txt and -input.txt (run-u2.sh with SD=u3-full.img EXTRA=panic_on_crash_disabled=1 INPUT_WAIT='root#').
- InstallerProgress is off too (graphical, restarted for ever).
- Crashes left in each boot: applekeystored; init_featureflags (abort in CarbonCore _FSNode_VolumeMounted, cause unknown); logind once (libxpc's API check, on the clean-up path of SOStartSessionWithOptions), then it runs.

Regressions with this kernel, bootloader 52c3a952... and qemu-system-aarch64-pi4: M8 4/4, U1b (total f9ada58b278295bb), U2 5/5, U3 shell 8/8, U3 launchd -s 9/9, the same from the drive's four-partition layout 9/9. (The U3 shell run first failed because of a wrong INPUT_WAIT pattern; use 'rpi4#'.)

- Image rebuilt from scratch with `FULL=1 mk-u3-sd.sh` (about 20 minutes): U3-login 12/12 on the -fast QEMU (raspi4b-20261223T110611Z-14954.log).
- On the -pi4 QEMU (the acceptance one) the same boot gets to getty's banner after about 10 minutes, but no shell in 20: U3-login 1/12 in two runs (raspi4b-20261223T110452Z-14288.log, -T110613Z-15009.log). In the second, "Login timed out after 300 seconds", which is login's own limit. Longer runs follow.

### 2026-12-23: normal boot prepared for the real Pi (drive not written yet)

- FULL=1 tests/qemu/mk-u3-pi.sh: root of 12000 MiB, SHA-256 a4e56fe6...; the copy on D: was made by a pipe, because dd to /mnt/d failed ("Cannot allocate memory") and the script hid it. The script now checks each copy; that version has NOT been run.
- build/add-u2-partition.ps1 -Replace: deletes partition 4 (8000 MiB) and makes it again at the same offset with 12000 MiB. Only the -Plan run is tested.
- build/stage-pi-boot.sh U3S_BUNDLE: xnu-u3s.bundle, single-user mode, named in config.txt.
- QEMU on the four-partition layout, root disk0s4: U3-login 12/12 (-fast), U3 single-user 9/9 (-pi4).
- Still no login on -pi4: a third run also ended its first attempt with login's 300 s limit.
- **Later: U3-login 12/12 on the -pi4 QEMU** in a run of up to 55 minutes (raspi4b-20261223T112641Z-278539.log). login timed out twice (300 s each); getty restarted it and the third attempt gave the shell. So it is slow there, not stuck: in a sampled run login waited for root's record while opendirectoryd was computing.

### 2026-12-23: drive written for the normal boot on the Pi

- Partition 4 deleted and made again (offset 9513730048, 12000 MiB); written and read back: a4e56fe6...; partition 2 and both ends of partition 3 unchanged. (-Replace now tested for real.)
- PIBOOT: american-pie.bin 52c3a952... (new), xnu-u3.bundle 824fd07b... (normal boot, what config.txt starts), xnu-u3s.bundle 11248e38... (single-user). The versions before: american-pie-old.bin, xnu-u3-old.bundle, config-old.txt.
- Not booted on the Pi yet.

### 2026-12-23: the normal boot logs in on the real Pi 4

- Logs: tests/hw/logs/live-20261223T124454.log, -T124529.log, -T124715.log (one boot; the serial window was reopened twice, a few lines are missing between them). Kernel e6fe197a..., bundle 824fd07b..., root disk0s4.
- "Early boot complete" at 85 s of the kernel's clock, then getty's banner, then `Unknown:~ root#` about 4 minutes after the start, on login's first attempt (no 300 s timeout). `uname -a`, typed by the owner: Darwin 25.5.0 DEVELOPMENT_ARM64_BCM2711.
- logind died once, as in QEMU.
- Problem: the Pi received Page Up about 30 times a second from early boot until its USB keyboard was unplugged (the stream went on while the PC sent nothing). A stuck key or our evdev_console's key repeat: not known. The Pi answered with a bell per key once the tty queue was full; serial-live.ps1 no longer shows bells.
- **U3-login on the real Pi: 12/12** (11 in run-20261223T125603.log, typed by the new tests/hw/serial-run.ps1; the banner in live-20261223T124529.log).
- Open, seen on the Pi:
  - lsd uses a whole core (5:49 of CPU time 12 minutes after the start); nehelper and logd_helper about 4 minutes each. Cause unknown.
  - cryptexd (same crash address as kmutil: libimage4, no chip data) is restarted for ever: candidate for u3-services-off.txt. perl lacks /System/Library/Perl.
  - xpcproxy died once: assertion with errno 103 (ENOPOLICY): a MAC policy call that we do not answer.
  - The clock starts in 1970 (the Pi has no battery-backed clock).
  - Soon after the login `id` gave root only the group wheel; minutes later all of them, as in QEMU.

### 2026-12-23: the busy services: causes and fixes

On the Pi, first boot of the image: lsd used a whole core for more than 32 minutes (18:58 of CPU time, more than half of it in the kernel, which emulates PAC, LSE ... there), logd_helper and nehelper about 4 minutes each. After 21 minutes only lsd was still busy. Apple's `sample` works on the Pi and named the code.

- **lsd: first-start work, not a loop.** LSDatabaseBuilder registers every app and plug-in and checks each signature. New: tests/qemu/mk-u3-firstboot.sh does the first boot in QEMU (-fast), written into the image: 9:07 of CPU time, then `halt`; the database is /private/var/folders/zz/*/0/com.apple.LaunchServices.dv.
- **logd_helper:** scanned the whole shared cache (dyld_for_each_installed_shared_cache, scavengeCache) because mk-u3-sd.sh had left out dyld_shared_cache_arm64e.atlas. Now included.
- cryptexd: left out (libimage4, as kmutil).
- xpcproxy's abort: responsibility_init(), Quarantine call 0xb5. The set calls (0xb5, 0xb7, 0xb8, 0xba, 0xbb) are now accepted and not recorded; asking still gives ENOPOLICY.
- **Result, next boot in the -fast QEMU:** lsd 0:06.7 instead of 9:07, nehelper 0:27, logd_helper not in the list; within about 2 minutes of the login no service uses more than about 5 % of a core. logind did not crash in this boot.
- Regressions with kernel e5df2fec...: M8 4/4, U1b f9ada58b278295bb, U2 5/5, U3 shell 8/8, U3 launchd -s 9/9.
- `halt` works (QEMU resets instead of stopping: -no-reboot in the script, that change has not been run).
- mk-u3-pi.sh with checked copies: ran, root 63e3c28d...
- Not done: /System/Library/Perl is still missing (one Apple service runs a perl script).
- On the four-partition layout: U3-login 12/12 on -fast and on -pi4 (second login attempt; raspi4b-20261223T141251Z-2208648.log), U3 single-user 9/9. PIBOOT staged: xnu-u3.bundle 956d7101..., xnu-u3s.bundle 0ba7e470.... The drive has NOT been written with this yet.
- Drive written (16:07): partition 4 63e3c28d... verified, partition 2 and both ends of 3 unchanged; PIBOOT xnu-u3.bundle 956d7101..., xnu-u3s.bundle 0ba7e470..., the version before as xnu-u3-prev.bundle. Not booted on the Pi yet.

### 2026-12-23: the quiet-services image on the real Pi 4

- Login test 12/12, root login at the first attempt, no panic (run-20261223T151333.log and the live log of this boot).
- **lsd: 0:20 of CPU time and quiet 7 minutes after the start** (before: more than 18:58 and still busy after 32 minutes). logd_helper 0:05 (before: about 4 minutes).
- **nehelper is NOT fixed:** a whole core until about 14 minutes after the start, 9:07 of CPU time, then quiet (0:27 in the -fast QEMU, which has the instructions that the A72 lacks). `sample`: queue "Initialize tracking domain info", many -[NSString commonPrefixWithString:options:] calls. The kernel's "caught burning CPU" report: 38.6 s user, 51.5 s system. It ran in the boot before too, so probably at every boot; whether its result is stored is not known.
- com.apple.Kerberos.digest-service: runs about 6 s at up to a whole core, exits with 1, is started again after a pause; 33 log lines with SPAWNED after 10 minutes. Cause not known. Added to u3-services-off.txt; NOT yet in an image, so not tested.
- 14 minutes after the start: load 1.17 and falling, no service above about 1.5 % in the last listing (digest-service can still come back in between).

### 2026-12-23: M13: Apple's WindowServer draws in QEMU (software compositor)

Design and findings: docs/M13-macos-gui.md. Everything here ran in the -fast QEMU only (not the acceptance QEMU, not the Pi), boot argument `macgfx=1`.

- New: kernel stand-ins for IOSurfaceRoot, IOMobileFramebuffer and IOHIDSystem (xnu/graphics, patch 0011), PRIV_WORK_INTERVAL by entitlement and one AMFI answer (kern_nosandbox.c), userland/wsnogpu, userland/gfxtest, tools/hfs_grow.py, tests/qemu/screenshots.py. tools/decmpfs.py now has its own LZBITMAP decoder: byte-identical with libzbitmap's output on three cache files.
- gfxtest (Apple's IOSurface and IOMobileFramebuffer frameworks against the drivers): PASSED-42.
- WindowServer, in the order of the obstacles: display count from the device tree; IOHIDSystem missing; crash in work_interval_instance_alloc (privilege); waited for itself in NXClickTime (IOHIDSystem was not a direct child of IOResources, no default HID parameters); abort after 30 s without a Metal device (wsnogpu); its screen buffers refused (memory region "PurpleGfxMem").
- **Result: WindowServer stays alive, reaches its server loop and shows its mouse pointer on a black screen** (raspi4b-20261223T164859Z-556241.log); two-layer frames without errors after the last fix (raspi4b-20261223T170201Z-589572.log).
- loginwindow connects to it and starts "Language Chooser", the first step of a new Mac's setup. That aborts: "required built-in appearance SystemAppearance not found". The image lacks XNU's pictures, nib files and translations (left out for the text-only boot).
- An image booted with writes keeps a journal that the next boot replays, also over later offline edits. The first-boot image had 5 block lists left; replaying them changes 10 bytes, so u3-full.img (and the drive) are consistent. Edit images only after tools/hfs_grow.py IMAGE.
- Regression with this kernel (0 or no macgfx, stock QEMU): M8 4/4, U1b, U2 5/5, U3 shell 8/8, U3 launchd 9/9. Login test: not yet repeated.

### 2026-12-24: M13: XNU 26.5's desktop in QEMU: login, menu bar, Dock, a Finder window

Findings and reasons: docs/M13-macos-gui.md. All GUI results are from the -fast QEMU with 4 GB, not from the acceptance QEMU or the Pi.

- **Reached, in this order:** login window with the Tahoe wallpaper; login with the test account; Setup Assistant ("Software Update Complete"); after its flags were set, the desktop: Finder's menu bar, clock, Spotlight and Control Center symbols, the Dock with icons, a dialog that was closed with the mouse, the Dock's menu, and a Finder window ("Recents").
- **All earlier GUI runs had only 960 MB:** QEMU's device tree leaves out the memory above 1 GB. With `pieboot.addmem` hw.memsize is 4160225280, no swap, login window after 407 s instead of 897 s. The Pi was never affected.
- Causes found and fixed: display layers kept per connection (black strips); extensions without a container path (PlugInKit); AMFI call 0x66 (Dock and Spotlight aborted in libxpc): new kern_pie_lwcr.c, tests/lwcr PASS (48 requirements, 200000 damaged ones); display size as whole numbers instead of floats (ControlCenter: a whole core and 2.4 GB); biometrickitd left out (coreauthd in a loop).
- init_featureflags' crash at every boot: CarbonCore registers "/" and /System/Volumes/Preboot as two volumes, and the image has that path as a folder. Folder removed from the image scripts; NOT yet tested.
- Crossed-out Dock icons: the image had only the language folders of the apps. All of /System/Applications (1.4 GB) is now in tests/qemu/mk-u3-gui.sh.
- nehelper and digest-service do not run (checked twice with ps in the desktop session).
- Open: the desktop's wallpaper (WallpaperAgent gives up after seconds while a dozen extensions start: white), grey 128/128/128 areas in Finder's sidebar (a glass effect that the software compositor cannot draw), iconservicesagent renders every icon with the CPU (29 minutes and not finished).
- Regressions with this kernel (39419b075cf01378...): M8 4/4, U1b f9ada58b278295bb, U2 5/5, U3 shell 8/8, U3 launchd 9/9. Login test on -pi4: not yet repeated.

### 2026-12-24, end of the session: complete GUI image; where to go on

- tests/qemu/mk-u3-gui.sh ran for the first time (57 minutes, most of it copying small files): u3-gui.img, 28000 MiB, 22.4 GB used, file system check clean. It has all apps, dictionaries and manual pages.
- First start of it (-fast QEMU, 4 GB, written into the image): no new crashes; login window after 780 s (first-start work of lsd); password accepted. **The first login was not finished** when the session was stopped, about 14 minutes later: UserAccountUpdater was still running. So it is not yet known whether a fresh account skips Setup Assistant, whether the Dock's icons are right, or what a second start looks like.
- **init_featureflags works without /System/Volumes/Preboot:** started by hand it ended with 0. At the next boot it should work by itself: to be checked.
- mk-u3-gui.sh, changed after that image was built, not run yet: no Preboot folder, Safari from the app cryptex (094-56385-096.dmg, not encrypted; its 1390 LZBITMAP files unpacked with tools/decmpfs.py), `reduceTransparency` for the user. In the image itself Preboot was removed and the setting written by hand; Safari is missing.
- audio.coreaudiod is no longer left out (u3-services-off.txt): audiomxd, systemsoundserverd and universalaccessd ask for it several times a second. Not in an image yet, not tested.
- mk-u3-pi.sh has GUI=1 (28000 MiB root, u3-gui-hw.bundle with macgfx=1). Not run. **The Pi's drive has not been changed.**

Next steps:
1. Start u3-gui.img again, finish the first login, look at the Dock's icons, the wallpaper and the grey areas in the sidebar. A copy from before the first start is u3-gui-clean.img.
2. Wallpaper: WallpaperAgent stops waiting after a few seconds. See whether the working feature flag table is enough; else set a picture with NSWorkspace after the login. Grey areas: if reduceTransparency does not help, try the feature flag SwiftUI/Solarium in /Library/Preferences/FeatureFlags/Domain.
3. Add Safari and coreaudiod to the image; login test on -fast and -pi4 (r9), then the GUI on -pi4 (acceptance).
4. GUI=1 mk-u3-pi.sh, then ask the owner before the drive is written: partition 4 (12000 MiB, the text system) would be replaced by the 28000 MiB one.

## 2026-12-24, later: the retry loop behind the slow login

Second start of the complete GUI image (`u3-gui.img`, -fast, 4 GB), with Safari's cryptex and coreaudiod added offline.

- init_featureflags no longer dies at boot (no /System/Volumes/Preboot on the image). Verified in the log.
- Login window after 455 s (780 s at the first start).
- launchd used 61 % and coreaudiod 36 % of a core without end. `sample` on coreaudiod: Apple's BTAudioHALPlugin makes a new connection to `com.apple.BTAudioHALPlugin.xpc` as soon as the old one fails, with no pause. That service belongs to bluetoothd, which our list left out. launchd's log had about 5000 lines in 30 s, most of them failed lookups.
- With bluetoothd's property list back (`launchctl bootstrap` in the running system): launchd 0.8 %, coreaudiod 0 %, no failed lookup in 20 s; bluetoothd itself idles without Bluetooth hardware. `bluetoothd` is off the list in tests/qemu/u3-services-off.txt.
- `sample PID 1 -file F` works in the guest and names Apple's functions: the best tool so far for "what is it doing".
- The first login waits for lsd, which builds the app database (`createAndSeedLocalDatabase`). That is needed once per image.
- Login test with the current kernel: 12/12 on -fast.

## 2026-12-24, later: complete desktop; instructions replaced in place (U4, first step)

**Desktop** (`u3-gui.img`, -fast QEMU, 4 GB, kernel 39419b07):
- After the first login had finished (about 3680 s after the start, most of it lsd's app database and icon rendering, both needed once per image): wallpaper, full menu bar, all icons in the Dock, calendar icon with the date, no Setup Assistant, no "disk not readable" dialog. The white wallpaper of the previous image went away by itself.
- The mouse works in it: a click on the wallpaper shows the desktop and XNU's hint for it; a click on Finder opens a window.
- Spotlight.app used 1 to 2.7 cores and up to 1 GB without end. `sample`: it sends one analytics event per round of a loop of its own. The first guess was analyticsd missing; with analyticsd started by hand the loop went on, so that looked wrong. (Corrected in the next section: after a start with analyticsd there from the beginning, Spotlight stops after about 100 s of CPU time.) Spotlight is now on the list of agents that are left out.
- Grey areas in Finder's sidebar: neither `reduceTransparency` (was already set) nor `com.apple.SwiftUI.FailSolariumHardwareCheck` changes them. Next: feature flag SwiftUI/Solarium (it works, see the next section).
- tests/qemu/screenshots.py ended with "Cannot allocate memory" when the PC was short of memory, which looked like a frozen desktop. It goes on after such an error now.

**Replacement instead of emulation** (xnu/a72/a72_patch.c, a72_equivalent.h, patch 0013). Until now every pointer authentication instruction outside the hint space trapped into the kernel each time it ran.
- At the first trap in the shared cache the kernel now writes an instruction of the same size that does the same on this chip: RETAB to RET, BLRAA to BLR, BRAA to BR, AUT/PAC/XPAC to NOP, LDRAA to LDR, LDAPR to LDAR, and a few more. Atomic operations (LDADD, CAS, SWP) have no such equivalent and are still emulated.
- Boot argument `a72_patch`: 0 = emulate everything, 1 = shared cache (default), 2 = everywhere (tests). `sysctl kern.a72` shows counters.
- tests/a72patch: 10199 instructions, 6650 with a replacement, none wrong; it found one error (all BLRA* became BR) before the first boot.
- Apple's cc_fips_test compares libcorecrypto's code with a checksum at boot: with the first version it reported FAILED (fipspost_post_integrity: -74). So that library is left alone until this program has ended. Now "all tests PASSED".
- **Login test on the QEMU that matches the chip (-pi4): 12/12 in 12.6 minutes. Before: about 45 minutes, with two login attempts that timed out.** (raspi4b-20261224T104832Z-563315.log)
- Also with this kernel: instruction tests a64etest and u1btest in all three modes, M8 4/4, U1b f9ada58b278295bb. U2 5/5 in modes 0 and 1 (before the change for cc_fips_test).
- After the change for cc_fips_test: U2 5/5, U3 shell 8/8, U3 launchd 9/9.

**QEMU stopped for good during a start of the GUI** (all processor threads asleep, monitor dead). A processor thread that waits for the SD card also runs pending monitor commands; tests/qemu/screenshots.py sends "screendump"; that redraws the screen and waits for every processor (`tcg_log_global_after_sync`), while another one waits for this one (`exclusive_cond`). Seen from the addresses the threads slept at. build/qemu.sh: that function no longer waits when a processor thread calls it. Earlier unexplained stops may have been this too [HYP].
- New variant `-pi4f`: the chip's instructions like `-pi4`, with the fast SD card and counter of `-fast`. For the GUI.
- userland/rc.server switches off the kernel's "triggered unnest of range" message (one for every new process, about 20 ms each on the Pi's serial line).

## 2026-12-24, afternoon: classic look; the instructions that were still missing

**Grey areas gone.** `/Library/Preferences/FeatureFlags/Domain/SwiftUI.plist` with `Solarium: {Enabled: false}`, read at boot, switches XNU 26's glass look off: Finder's sidebar is light, menus have a background, the menu bar is 24 pixels high. The software compositor cannot draw the glass effect. In tests/qemu/mk-u3-gui.sh.

**Spotlight, corrected:** started together with analyticsd at boot, it used about 98 s of CPU time and was then idle (0 %, 77 MB). The endless loop needs analyticsd to be missing at some point. It stays left out: without an index it finds nothing, and it costs those 100 s at every login.

**GUI with the chip's own instruction set (-pi4f QEMU, 4 GB, kernel with replacement), first time:** cc_fips_test passed, login window after about 1017 s, password accepted, Dock with all icons after 1428 s, menu bar after about 2200 s. Two things came up:
- `iconservicesagent` died at an instruction that nothing emulated: 0x5f309001, FMUL H1, H0, V0.H[3].
- Kernel panic after about 2380 s, "Ticket spinlock timeout ... current owner: 0": the lock was free, so probably a virtual CPU of the busy PC had stood still (a kernel was being compiled at the same time) [HYP]. tests/qemu/run-u2.sh now lengthens that limit for -pi4f as it did for -fast.

**Which instructions are missing altogether?** tools/dsc_gaps.py (new) searches all code of the shared cache (3525 MB, 3646 images) for the groups that came after ARMv8.0. Not emulated until now, and used by XNU 26.5's libraries:
- FP16: by element (scalar), scalar pairwise, across lanes, FCVTN/P/M/A, fixed point, reciprocal estimates, FMOV with an immediate, the scalar forms of the two-register group;
- FCMLA by element; SQRDMLAH and SQRDMLSH; FRINT32/64; CFINV, AXFLAG, XAFLAG, RMIF, SETF8/16.

All of them are now in xnu/a72/a72_ext.c (patch 0003). Left out: I8MM, BF16 and WFxT, which the M1 does not have either.
- Verification: userland/u1btest has 288 tests now (163 new), 1500 inputs each. **All 288 identical to the reference**, qemu-aarch64 `-cpu max`: total acf7b43e7f504cfe on the -pi4 QEMU. The first run found one mistake of mine: a comparison with a mask that was too wide had hidden SCVTF from a general register.
- The files that patches touch were made anew from the originals and compared with the kernel tree: 177 files, no difference.
- Also in patch 0013: if the instruction word could not be read because the page had gone in the meantime, the instruction is tried again instead of ending the program with SIGILL.
- Regression: M8 4/4 with this kernel (8fcb686f...).

Known and open:
- `analyticsd` dies now and then in `_xpc_api_misuse`, called from its own message handler, on -fast and on -pi4f; launchd starts it again. Not caused by the replaced instructions (-fast has the real ones).
- Surfaces over a program's own memory (`IOSurfaceAddress`) are refused by xnu/graphics/PIEMacSurface.cpp; CoreImage asks for a few and goes on without.

## 2026-12-24, evening: clean power-off, surfaces in a program's own memory, idle desktop, icons

**Power-off.** `shutdown -h now` ended 30 s after "CPU halted" in `panic: Halt/Restart Timed Out`. XNU was right: PSCI SYSTEM_OFF in American Pi(e) only parked the calling CPU. It now writes partition 63 (0x555) into PM_RSTS and lets the watchdog reset the chip, which the Pi's firmware takes as "stay off" (the same as Linux's bcm2835 power-off). QEMU: file system unmounted, "CPU halted", QEMU ends by itself (raspi4b-20261224T125754Z-2953635.log, and in each GUI session since). Not yet seen on the real Pi.

**Surfaces (corrects the last point of the section above).** `IOSurfaceAddress` (a surface over memory that the program already has) is accepted now, and new surfaces are pageable, without a kernel mapping, until the display needs one. Reason: `sips` made a black picture from Apple's 6016x6016 wallpaper. With the change it is right.

**Smaller framebuffer.** Boot-arg `pieboot.fbsize=WIDTH,HEIGHT`: the CPU draws every pixel, so the Pi's GUI bundle asks for 1280x720 and the firmware scales it to the 1080p mode. QEMU: "framebuffer ..., 1280x720", and WindowServer's screen has that size. The scaling itself can only be seen on the Pi.

**What kept the desktop busy.** WindowServer used about 110 % of a core for as long as Finder's window "Recents" said "Loading...": it waits for Spotlight's index, which does not exist, and its spinner is redrawn all the time. After closing it: WindowServer 1.3 %, the whole system nearly idle. New Finder windows show the home folder now. The screen saver is off (it is drawn by the CPU as well).

**Icons.**
- iconservicesd could not create `/Library/Caches/com.apple.iconservices.store` (it runs as its own user; 402 errors in one session), so every icon was drawn again each time: 13 minutes of CPU time. userland/rc.server makes the folder; it fills.
- The 7 folders with a symbol on them (Desktop, Documents, ...) had no icon, plain folders did. CoreUI draws the symbol with CoreImage, and `-[CIContext initWithOptions:]` returns nothing without Metal unless the caller asks for the CPU renderer. `userland/wsnogpu/cisw.dylib`, loaded into iconservicesagent only, makes CoreImage choose it. The kernel's answer about DYLD_INSERT_LIBRARIES now covers this second program, by name and entitlement. All seven folders show their symbols (g20).

**Mouse and keyboard in the desktop** (test input): Finder's menu opens, windows open and close with the red button, Cmd-Option-W closes all windows.

**Black screen after the login at 1280x720.** First session with that size (raspi4b-20261224T135148Z-3104757.log): login window right, password accepted, then WindowServer died with a write fault and again about 50 s after each of its restarts (13 times in all).
- `user fault ... pc = _platform_memset_pattern16`, called from `CA::OGL::SW::scanline`: the software compositor fills a line directly in the target buffer, at addresses with nothing behind them.
- `/Library/Preferences/com.apple.windowserver.displays.plist` still said 1024x768, from the sessions before. Deleted (with WindowServer and cfprefsd stopped, otherwise it comes back): login window, login, complete desktop, no further crash; XNU then stored 1280x720 itself.
- userland/rc.server deletes the file at each boot. On the Pi the size can change with the monitor or `pieboot.fbsize`.
- Assumed, not checked: that the drawing area is computed from the stored size and the buffer from the real one. A Mac's own screen never changes its size, so Apple's code may never meet this.

**White desktop.** The picture is drawn by an "extension" (a program of its own). WallpaperAgent's log: all eleven installed ones are asked, then the request is given up ("timedout"; first explained with a limit of 5 s, but see the next point). Ten were removed from the image. LaunchServices went on listing them until its database was deleted (`lsregister -delete` and a restart); it is built anew at the next login.

**The wrong clock (the most important find of the day).** Swift programs' timeouts struck after milliseconds instead of seconds.
- Found through WallpaperAgent: `WallpaperExtensionError.timedout` 2 to 900 ms after the request, although the code asks for 5 s (5e18 attoseconds).
- `_swift_dispatchEnqueueWithDeadline` in libswift_Concurrency.dylib: ticks = nanoseconds * 3 / 125, a fixed factor for 24 MHz. The Pi's counter runs at 54 MHz, plain QEMU's at 62.5 MHz (`hw.tbfrequency: 62500000`). A deadline is counted from the start of the system, so it is always in the past.
- Test, same image and kernel, -fast QEMU, only the counter at 24 MHz (`-global cortex-a72-arm-cpu.cntfrq=24000000`; raspi4b-20261224T144459Z-3127469.log):

| | 62.5 MHz | 24 MHz |
|---|---|---|
| login window | 707 s | **342 s** |

  (One run each; other work ran on the PC in both.) WallpaperAgent's limit now strikes after 32 s on the overloaded guest, not after milliseconds.
- The desktop picture came in that session after one restart of WallpaperAgent by hand, once the guest was less busy. It had also come at 62.5 MHz in the morning, so the clock is not the only thing that decides; it is a race between the extension's start and the limit.
- For the Pi: `bootloader/american-pie/timer.c` sets ARM_LOCAL's prescaler (0xff800008) to 2^31 * 24/54 = 0x38e38e39 and measures the result with the 1 MHz system timer; if it is wrong, the old value comes back. Sources: raspberrypi/tools armstubs/armstub8.S (writes 0x80000000 there, "divide-by (0x80000000 / register_val)"), rsta2/circle lib/sysinit.cpp ("generate 1 MHz clock for timer from 54 MHz oscillator", 39768216, on the Pi 4). **Not yet seen on the real Pi.**
- Assumed, not checked: that Spotlight's endless loop of the afternoon and other busy programs had the same cause.

**Half-written pairs.** TextEdit's helper `com.apple.appkit.xpc.openAndSave` died with pc = 0, called from `[invocation selector]`, an ordinary message.
- `_objc_msgSend`: `ldp x17, x9, [x13], #-0x10`, compares x9 (selector), then `brab x17`. `cache_t::insert`: `stp x16, x19, [x9]`, nothing else. Both halves at once is FEAT_LSE2 (ARMv8.4); the Cortex-A72 is ARMv8.0.
- New: `userland/pairtest`. QEMU (-pi4, 4 processors): of 344 to 453 million reads of an aligned pair 0.7 to 2.5 million were half old, half new. The same instructions as objc_msgSend against a writer like cache_t::insert: dead after 24, 529, 1265 lookups (three runs), with the same fault as TextEdit's helper.
- Fix in xnu/a72/a72_patch.c and a72_equivalent.h (patch 0013): together with the BRAB, the first of the two EORs before it (only the key's modifier) becomes `CBZ x17` back to the start of the lookup. Same test: 46674964 hits, alive. tests/a72patch checks the encoding and that nothing else is taken for it. `sysctl kern.a72` counts the places ("msgsend").
- Only with replacement in the shared cache; the -fast QEMU has the PAC instructions itself, so nothing is replaced there and the fault stays possible.
- Not known: whether the real A72 does it. pairtest is in the M8 bundle and goes into the GUI image, to be run on the Pi.

**The text cursor** fades in and out in XNU 26: WindowServer 12.12 s of CPU time in 10 s with a TextEdit window in front, 0.18 s after quitting it. With `PrefersNonBlinkingCursorIndicator` in /Library/Preferences/com.apple.Accessibility.plist: 0.54 s, cursor visible. The login window's password field has the same cursor.

**What works in the desktop** (g20): Finder with all folder icons and the desktop picture at 1280x720, Calculator, TextEdit: typing, automatic capitals, spell check, the accent menu of a key held down, the Window menu, and after a killall TextEdit brings the unsaved text back.

**iconservicesagent** used 100 to 200 % for more than an hour after the login, still busy with 22 requests. `sample` of the process that asks (secinitd): `synthesizeDataContainerPersonality` -> `icnsWithIcon:`. For each app's container (572 of them in this home folder) XNU draws the app's icon in ten sizes, once, only for Finder's view of ~/Library/Containers. AppSandbox asks `hasLSDataContainerPersonalityInfo` first: 20 containers had that entry (`true`) in `.com.apple.containermanagerd.metadata.plist`. Set for the others with plutil; userland/rc.server does it at each boot for up to 40 new ones.

**build/qemu.sh** gives the three variants the BCM2711's counter: 54 MHz with ARM_LOCAL's prescaler. American Pi(e) there: "CPU counter: 555179 ticks in 10 ms, with prescaler 0x38e38e39 (was 0x80000000) 243730: 24 MHz". Plain QEMU with 54 MHz and no prescaler: "not 24 MHz, set back", timebase 54000000, M8 passes. Plain QEMU as it is (62.5 MHz): not touched.

**Regression** with kernel 79a61552... and this bootloader: M8a 9, M8b 6, M8rw 6, M8c 7, U1b 288 tests acf7b43e7f504cfe, pairtest alive with a72_patch=2 (42409953 hits) and dead with 0, U2 5/5, U3 shell 8/8, launchd 9/9, single-user 9/9, login 12/12 on -fast and on -pi4.

## 2026-12-24, night — M13: rehearsal on QEMU with the Pi's instruction set, two kernel faults, the desktop picture

**Rehearsal** p20 (raspi4b-20261224T160400Z-3731510.log; -pi4f QEMU: the Cortex-A72's instructions only, 1280x720, new bootloader, kernel 79a61552..., the finished image, nothing done by hand until the desktop stood). The PC was busy with other work (load 9 to 32), so the times are upper limits.

| | seconds after the start |
|---|---|
| WindowServer draws (pointer on black) | 470 |
| login window with its picture | about 860 |
| Dock | 1310 |
| menu bar and Finder window, all icons right | about 2010 |
| load average back below 6 | about 2500 |

- No WindowServer fault, no panic. Afterwards the load fell to 1.9; the screen stayed on for the rest of the session (more than 20 minutes without input).
- Calculator by `open -a`: window after about 2.5 minutes, takes keys, calculates. Pointer and clicks arrive. (Digits came doubled: the test holds a key for as long as `sysctl` takes to start, and XNU repeats it.)
- `sysctl kern.a72`: replaced 290830, late 110, gone 0, msgsend 2.

**A word read while it is being replaced.** `com.apple.dock.extra` died of an illegal instruction: `d61f0211`, which is in no file.
- The place holds `braa x16, x17` (d71f0a11), replaced with `br x16` (d61f0200). Bytes in memory: 11 0a 1f d7 -> 00 02 1f d6; reported: 11 02 1f d6, a mixture.
- `handle_uncategorized` reads the instruction with COPYIN; for 4 bytes `_bcopyin` copies byte by byte. Meanwhile another CPU replaced it. The CPU itself fetches and stores whole words, only this read is in pieces.
- Fix (patch 0013): read it again with `copyin_atomic32`. The only case in all logs so far.

**A signal is not an illegal instruction.** `casa` (88e87e89) was reported as not emulated, once, for a process that was just being terminated, and again (c8b57dd4) at shutdown. If the emulated access has to wait for a page and a signal or thread_abort() interrupts that, the access fails, and the emulator's caller made an illegal instruction of it. `handle_user_abort` in XNU handles the same (KERN_ABORTED) by running the instruction again.
- Fix (patch 0003, a72_a64e.c): with AST_BSD or AST_APC pending the emulator returns without advancing the pc. The AST is handled on the way out, then the instruction runs again. If it really cannot be emulated, it is reported then.
- More likely on the Pi than here, because its pages come from a USB drive.

**The desktop picture did not come by itself.** WallpaperAgent asked the extension at 18:40:04 (guest time) and gave up at 18:40:37; the extension reported at 18:49:54. Nothing asks again. WallpaperAgent started anew on the quiet system: picture after about 45 s.
- `userland/wallpaper-again`, a launchd agent of ours, does that once for each login, when the load average has been below 6 three times in a row.
- In the rush VTDecoderXPCService used 164 s of processor time: WallpaperAgent decoded XNU's default picture, 3840x2160 in HEVC, by CPU. The image now has a small one under that name.

**A rare panic, probably of the test PC, not of the port:** `Ticket spinlock[...] timeout after 3009660 ticks` in `sched_clutch_thread_update_scan`, waiting for the scheduler's lock (`pset_array`), whose ticket had been handed to a CPU that did not run on. In 5 of all QEMU logs, the first from 2026-12-22, so older than the 24 MHz; each time several QEMUs ran at once. WSL had 2 GB of 16 swapped out then, and a QEMU thread that waits for a swapped page is a CPU that stands still, which no real one does [HYP]. The limit is a fixed 3000000 ticks (TLockTimeOut): 48 ms at 62.5 MHz, 55 ms on the Pi until now, 125 ms at 24 MHz.

**Regression** with kernel 13eeef62... (both fixes): M8a 9, M8b 6, M8rw 6, M8c 7, U1b acf7b43e7f504cfe, pairtest alive with a72_patch=2 (45641686 hits) and dead with 0, U2 5/5, U3 shell 8/8, launchd 9/9, single-user 9/9 (second start, after the panic above), login 12/12 on -fast and on -pi4.

**Second rehearsal** p21 (raspi4b-20261224T170613Z-918559.log; -pi4f QEMU, kernel 13eeef62..., the updated image; the complete regression ran beside it for the first 1400 s). From the start to the desktop without any help, only the password typed:

| | seconds after the start |
|---|---|
| login window | 998 |
| Dock | 1574 |
| desktop picture (the small default one) | 1813 |
| menu bar, Finder window, icons | about 2130 |
| wallpaper-again starts WallpaperAgent anew (load 5.5) | 2463 |
| the chosen picture | 2503 |

- com.apple.dock.extra stays alive; no "unemulated" line in the whole log.
- wallpaper-again ends with 0 after its one restart; the desktop is grey for 40 s in between.

**For the Pi** (staged): root image 28000 MiB, SHA-256 as the image in WSL; out/pi-boot with the new american-pie.bin, the one of 2026-12-23 beside it as american-pie-old.bin (new: OLD_LOADER in build/stage-pi-boot.sh), xnu-u3.bundle = GUI, xnu-u3s.bundle = single-user, xnu-u2, xnu (M9) and xnu-fallback (RAM disk with /bin/pairtest).
- Never tried on the real Pi yet: the 24 MHz prescaler, macgfx on the firmware's framebuffer with 1280x720, USB keyboard and mouse through PIEMacInput into XNU (QEMU has no such USB controller), and whether the A72 tears pairs.

**Written to the Pi's drive** (2026-12-24, 20:12, with the owner's go-ahead; not yet started on the Pi):
- `build/add-u2-partition.ps1 -Number 4 -Replace`: the text-only XNU (12000 MiB) deleted, 28000 MiB made in its place at offset 9513730048, the image written and read back: SHA-256 d1fd833ca148a0940f3f1ef1a4c9673778f715d5e6f33c9d4e53f8261ea6f18f, as the file. Partition 2 and both ends of partition 3 hash the same before and after.
- PIBOOT: the 16 files of out/pi-boot, checked with sha256sum. The files that were there before are saved on the PC.
- Way back without the PC's help: none on the Pi itself; with the drive in a PC, `kernel=american-pie-old.bin` in config.txt, or another bundle name.

## 2026-12-24: M13 on the real Raspberry Pi 4: the complete XNU 26.5 desktop

First start of the drive written above, without any change on the way (live-20261224T191333.log and the ones after it; times are the kernel's, seconds after the start):

| | seconds |
|---|---|
| WindowServer opens the display | 70 |
| first frame | 123 |
| SecurityAgent draws the login window | 180 to 210 |
| USB mouse 062a:0000 plugged in | 377 |
| Apple keyboard 05ac:0250 behind its hub 05ac:1006 plugged in | 420 |

- **Result:** the owner logged in with the USB keyboard and opened About This Mac; their screenshot shows the window over the desktop picture. That was at most 7 minutes after logging in; QEMU needs about 19 minutes from the login window to the menu bar.
- What had never run on the Pi and works: the 24 MHz counter (`hw.tbfrequency` 24000000; 10 s by `date` are 9.6 s on the PC, measured with the serial line's delay), macgfx on the firmware's framebuffer, USB keyboard and mouse through PIEMacInput, plugged in while XNU runs.
- No panic, no "unemulated" line. Died: kmutil (2x) and analyticsd (2x), as in QEMU. Load average 1.0 at the login window, WindowServer 2.4 % of a CPU.
- `sysctl kern.a72` at the login window: replaced 126055, late 40, gone 0, msgsend 2; emulated afterwards: cas 29.7 million, ldop 9.2 million, pacga 2.7 million, crypto 9.0 million, fp16 0.65 million, ret 7.6 million, call 8.0 million.
- Not seen: the bootloader's own output (the serial adapter was plugged in 30 s after the start), and pairtest has not run on the Pi yet.

**About This Mac said "Unknown"** for model and chip, no serial number, and 7.86 GB. Where it looks (disassembly of AppleSystemInfo, libMobileGestalt and System Information; only names here):
- model: AppleSystemInfo looks up MobileGestalt's `ProductTypeDescForAnalytics` = `sub-product-type` of the device tree's /product in its table of Macs; without that property it says Unknown, for one that is not in the table it shows `marketing-name` = `product-name` of /product
- chip: MobileGestalt `marketing-soc-name` = `product-soc-name` of /product; xnu's own machdep.cpu.brand_string reads the same
- serial number: `IOPlatformSerialNumber`, which xnu makes from the root's `serial-number`
- memory: `hw.memsize` = boot_args.memSizeActual
- cores (System Information): `p-core-count`, `e-core-count` of /cpus
- American Pi(e) now fills these in from what the Pi's firmware says: `model` without the revision, `compatible` (raspberrypi,4-model-b as the identifier, brcm,bcm2711 as the chip), `serial-number`, the number of CPUs, and the RAM size in the board's revision code (mailbox tag 0x00010002). Nothing is made up: what the firmware does not say stays out.
- Two properties were still missing after the first try (`Model Identifier: Unknown`, `Total Number of Cores: 0` in System Information): `sub-product-type` and `p-core-count`.
- **QEMU** (raspi4b-20261224T204500Z-1579359.log, bootloader 687c4260..., -pi4f with 4 GB and a made-up serial number in its device tree), `system_profiler SPHardwareDataType`: Model Name Raspberry Pi 4 Model B, Model Identifier raspberrypi,4-model-b, Chip Broadcom BCM2711, Total Number of Cores 4 (4 Performance), Memory 4 GB, Serial Number 10000000cafe2711. The window About This Mac shows the same: "Raspberry Pi 4 Model B", Chip Broadcom BCM2711, Memory 4 GB, the serial number, XNU 26.5. On the real Pi still to be seen; it has 8 GB.

## 2026-12-24: M14 begins: the GPU (V3D 4.2) for Metal

The owner's choice after the desktop: GPU first, then Ethernet and Wi-Fi. Plan, comparison with the Pi 5 and sources: docs/M14-gpu.md.

- ProjectMalum's Metal driver for the Pi 5 (f216287, 81,000 lines with its tests) is the model. It is written for V3D 7.1 throughout; the shader compiler below it, Mesa's, has 4.2 as well.
- **Kernel driver `xnu/graphics/PIEV3D.cpp` (patch 0014):** power, address translation, buffers, the three kinds of job (copy, render, compute) and calls for programs in ProjectMalum's numbering. Status bits are polled, no interrupt yet.
- `userland/gpurun` runs a GPU job from a text script, `tests/hw/serial-put.ps1` sends a file to the Pi through the serial console (gpurun is 4 KB packed). So new GPU tests need no drive swap.
- A trap in the build: `build/xnu-bcm2711.mk` finds out whether a patch is applied by reversing it on trial. A new patch whose lines stand next to those of an older one makes the older one look unapplied, and it is applied twice. Patch 0014 keeps its lines away from 0011's.

**Rehearsal in QEMU** (raspi4b-20261224T210823Z-1627780.log, kernel 29cb5037..., -pi4f, the desktop's root image started without macgfx, `v3d@7ec04000` switched on in the device tree, `v3d=2`: plain memory stands in for the registers). This shows that the driver's own steps and calls work; it says **nothing about the GPU**, which QEMU does not have:
- The driver matches the node, says "the GPU itself is not touched yet" and leaves it at that until asked.
- Registers mapped at 0xfe100000 (PM), 0xfec11000 (rpivid_asb), 0xfec00000 (hub), 0xfec04000 (core): the addresses of the Pi 4's device tree. They are mapped but not read here.
- Power sequence: reset released, both bridges started; after a failed job both stopped, reset, and started again.
- `kern.v3dtest=1` PASS; `=9` FAIL as expected: the copy has no one to do it, runs into its limit of 200 ms, is reported with all status registers, and the reset follows. No panic.
- gpurun, sent through the console as text (gzip, base64; the checksum is right): opens the driver, buffers arrive in the program (0xdeadbeef from `fill` is read back), the job fails in the same way, 49 differences counted. A second run works, so the first one's buffers were cleaned up. As user `pi`: refused, 0xe00002c1.
- Found while reading the code again, before any run: `info` would have read registers of a GPU that did not come back after a reset; it now answers "not ready".

**Regression** with kernel 29cb5037... (without the GPU in the device tree): M8a 9, M8b 6, M8rw 6, M8c 7, U1b acf7b43e7f504cfe, U2 5/5, U3 shell 8/8, launchd 9/9, single-user 9/9, login 12/12 on -fast. pairtest and login on -pi4 not repeated.

**Staged for the Pi** (out/pi-boot, not written yet): american-pie.bin 687c4260..., xnu-u3.bundle 7661e38c... with this kernel and the same boot arguments as before (no `v3d`: the GPU stays off until the first test). The proven pair stays beside them as american-pie-old.bin and xnu-u3-old.bundle. Commands for the test: tests/hw/M14-G1-input.txt.

**Scrolling crashed programs on the real Pi.** At the end of live-20261224T202202.log Finder (4 times), System Settings and AboutExtension died: "Failed to create performance regulator work interval (error 1)".
- The stack is AppKit's: `-[NSView scrollWheel:]` ... `_NSUpdateCyclePerfSectionRegulationTrigger`, `_PerfRegulatorStart`. It asks once in each program, at the first scrolling with the wheel, for a work interval of the kind CA_CLIENT (flags 0x30000000), and ends the program when that fails.
- XNU asks the policies for PRIV_WORK_INTERVAL first. `sb_priv_grant` in kern_nosandbox.c granted it only with the entitlement com.apple.private.kernel.work-interval, which WindowServer has. XNU's own comment (work_interval.c) says that these intervals are "created by UIKit or AppKit", one for each application: ordinary programs are meant to have them. How Apple's policy decides is not known here; ours now grants it to everybody. It is a hint for the scheduler.
- Reproduced in QEMU with a test program that makes the same two calls: kernel 29cb5037 as root ok, as user 501 "Operation not permitted".
- Not seen before because the GUI sessions in QEMU had only keys, movements and clicks. `sysctl kern.macinput="w LINES"` turns the wheel now.
- With the fix (kernel 344c1fb7...): user 501 "create 0 (ok), instance ok". Regression again: M8a 9, M8b 6, M8rw 6, M8c 7, U1b acf7b43e7f504cfe, U2 5/5, U3 shell 8/8, launchd 9/9 (repeated alone: the first time QEMU could not open its device tree file, with a dozen QEMUs starting at once), single-user 9/9, login 12/12 on -fast.
- Desktop in QEMU (raspi4b-20261224T213517Z-1648023.log, kernel 344c1fb7..., the GPU in the device tree, -fast): login, Dock, menu bar, Finder window. Pointer over Finder's sidebar, `w 3` five times: the list moves (with XNU's natural direction a positive number scrolls down), Finder keeps its process number 292, no "regulator" line, no panic. `w -2` at the top end does nothing.
- The same on -pi4f with the kernel before the fix (29cb5037): login and Dock, no panic; ended there.

**Written to the Pi's drive** (2026-12-24, 22:55, with the owner's go-ahead; only PIBOOT, not yet started on the Pi): american-pie.bin 687c4260..., xnu-u3.bundle 7541f30c... (kernel 344c1fb7...), config.txt 59735aa5... replaced; american-pie-m13.bin and xnu-u3-m13.bundle added: the pair that ran the desktop today. The new names because PIBOOT already had older files called american-pie-old.bin and xnu-u3-old.bundle. All 17 files checked, the five new ones also read without Windows' cache. What was there before is saved on the PC.
- Windows resets the USB adapter (ASM1153E, UASP) now and then under load: 4 times during this write and check, 118 times since 2026-12-17. Every read-back so far was right.

## 2026-12-25: M15 begins: automatic login, Ethernet, SSH and Wi-Fi for the XNU desktop

The new files start on the Pi (the owner: "it works"); its serial line has carried only noise since about 23:20 on the 24th, so the GPU tests wait for SSH. Wishes: automatic login, Ethernet, Wi-Fi. Plan and sources: docs/M15-network.md. Everything below ran in QEMU, **not yet on the Pi**.

**QEMU's Pi has a network card now:** build/qemu.sh `net_slot` (virtio-mmio at 0xfd590000, SPI 160), device tree by tests/qemu/net-dtb.sh. The driver class is VirtioMMIONet, from the same kext as the Pi's RPiGENET; loading, naming, addresses and everything above are what the Pi will run.
- Our kextload, started by launchd in XNU 26.5: "result 0x0 (loaded)", en0 appears (raspi4b-20261224T230829Z-2033765.log).
- **XNU leaves the card switched off, because nothing makes a network service for it.** `networksetup -detectnewhardware`, Apple's own tool, makes one ("Ethernet Adapter (en0)", DHCP). `pie-netservice` does this at boot, only when the interface has none.
- **After that, all by itself at boot** (raspi4b-20261225T070941Z-1580.log and raspi4b-20261225T073126Z-2781.log): address 10.0.2.15 and DNS by DHCP, IPv6, ping, http and https (200, XNU's own curl), `sshd` switched on in launchd's disabled.plist, login as `pi` with a key made for this test only.

**Automatic login** (tools/mac_autologin.py): the Dock starts with nothing typed (raspi4b-20261224T230829Z-2033765.log, raspi4b-20261225T070941Z-1580.log; in the second also its picture, and Dock and Finder running as `pi`; raspi4b-20261225T073126Z-2781.log, with the final update folder: Dock, wallpaper, both start-up jobs, after 12 minutes on the busy PC). The password file is 0600 root; `pi` cannot read it. It is scrambled, not encrypted: whoever has the drive can read it.

**Wi-Fi driver** (build/wifi.sh: Blueberry Pie's piewifi 8c78e18f, 40 files of OpenBSD, firmware; about 3 MB, downloaded with the owner's go-ahead, all pinned and compared):
- Builds for our kernel; all kernel symbols found. Its own tests against a simulated chip pass on the PC.
- Loads in XNU 26.5 on our kernel: PIE80211Family and PIEbwfm "result 0x0 (loaded)", personality for SDIO 02d0:a9a6, the number the real Pi's chip gave (raspi4b-20261225T072749Z-1173.log).
- `pie-wifi` uses XNU's PBKDF2 instead of OpenSSL's (userland/wifi/openssl/evp.h). Test vector of IEEE 802.11 (SSID "IEEE", passphrase "password"): f42c6fc5...a12e, right.
- **QEMU has no such chip. Nothing is known yet about whether it connects;** only the Pi can show that.

**Update for the Pi's XNU partition** without writing it anew (build/pi-root-update.ps1, tests/qemu/pi-root-update.sh, userland/update/install.sh): rehearsed from end to end on a copy of the root.
- XNU in single-user mode installs on an overlay and shuts down ("CPU halted"); 57 places, 7.1 MB changed. The first try ended QEMU before the shutdown was through: `INPUT_END` in run-raspi4b.sh now waits for it.
- `-Write` on a copy: all places written and read back; the copy is then identical to the overlay (qemu-img compare). A second `-Write` is refused, because the drive is no longer what the copy was.
- Linux's fsck.hfsplus says "Volume header needs minor repair" of the result, and exactly the same of the untouched root, which XNU's own fsck calls OK. Journal empty, unmounted cleanly, catalogue and block map without complaint.

**The PC was full.** A large build of the owner's ran in the same WSL memory (16 GB) at the same time.
- Four emulated processors on a host with all cores taken hold each other up at the kernel's ticket locks (all four in hw_lck_ticket_contended). `cpus=1` or `cpus=2` avoids that.
- At 00:16:58 Linux ended a java process of that build when memory ran out; this QEMU had 1.6 GB and 1.2 GB of swap then. run-raspi4b.sh now does not start with less than MEM_START (4000 MB), ends itself below MEM_STOP (2000 MB), and is the first one Linux ends. It did stop itself once on the 25th, in time.
- WSL restarted overnight and emptied /tmp. The device trees for these tests are now in out/qemu-dtb. The one made anew has another checksum than the one of the 24th (06a9fa2c, not 86ab1b73); the old file is gone, so the difference is not known.

**Known and unchanged:** applekeystored, kmutil and analyticsd die at the start; opendirectoryd died once in one run and was started again (first seen on the 23rd).

**Regression** with the rebuilt QEMUs (network slot) and the changed run-raspi4b.sh: M1, M8a 9, M8rw 6, M8c 7; M8b 6 when run alone. Before that M8b and M8a each panicked once with a "Ticket spinlock timeout" whose lock was already free: the overloaded PC, known since M13. run-m8-suite.sh now runs in pairs when less than 11 GB of memory is free. The kernel is the same as on the 24th, so U2, U3 and pairtest were not repeated.

**Written to the Pi's drive (2026-12-25, 09:46; the owner's go-ahead).** Not started on the Pi yet.
- Behind a USB hub at USB 2 speed the drive's adapter (ASM1153E) dropped out 27 times in 25 minutes and the copy ran at a few MB/s. Reading in 512 KB steps did not help (change taken back). Plugged in again it came up at USB 3 speed: 28000 MiB in 82 s, no dropouts.
- The Pi had been switched off without shutting down: XNU replayed the journal on the copy, fsck_hfs then said "appears to be OK". install.sh: DONE, clean halt (raspi4b-20261225T082807Z-950.log).
- That state started in QEMU before the write (raspi4b-20261225T083351Z-916.log): desktop without typing after about 10 minutes, SSH login with the Pi's own new key, en0 with an address, https 200, both kexts loaded.
- First start of that run: panic, "exec of /sbin/launchd failed, errno 2". The copy has two HFS+ partitions and the kernel had taken PiUpdate as its root. Only in the test: the Pi's bundle says rd=disk0s4. Noted in pi-root-update.sh.
- `-Write`: 56 places, 7,471,104 bytes; the drive was as copied, all places written and read back.

**On the real Pi (2026-12-25, from 09:50).** The serial line works again.
- Automatic login: Dock and Finder run as `pi` with nothing typed.
- Ethernet: 1000baseT full-duplex, address by DHCP, https 200, clock set from the network. The network service came late, about 6 minutes after the start: two `networksetup -detectnewhardware` calls hung for 4 minutes under a load of 47 to 71 and then ended by themselves.
- SSH: login with the PC's key.
- Wi-Fi: PIE80211Family and PIEbwfm "result 0x0 (loaded)", the chip answers with its address, interface en1 is there. **No network joined yet.**
- **`sudo` does not work on this system:** "must be owned by uid 0 and have the setuid bit set"; its mode is r-x--x--x. su, login, ps and top lack the bit too. So `sudo pie-wifi join`, as M15-network.md said, cannot have worked. How the bits got lost is not known yet; copying the system out of Apple's image is the likely place.

## 2026-12-25: M14 on the real Pi: the GPU works; why Safari shows no pages

**GPU tests G1 and G2** (kernel 344c1fb7..., over the serial line, run-20261225T085817.log and run-20261225T085838.log): `kern.v3dtest` 1, 2 and 3 pass. V3D 4.2.14, 1 core, 8 QPUs, 500 MHz.
- A 64x4 copy is exact. 8 copies of 1024x768: every pixel arrived, at 156 and 229 MB/s, which is slow (the Pi was busy).
- A forbidden access is stopped and reported, the reset works, and copies work again after it.

**G3, first part: the GPU renders** (run-20261225T092143.log). userland/gpurun/mkrender.py writes the command lists for 4.2 after Mesa's description of the packets; gpurun runs them from the root shell. No triangle and no shader yet. All right at the first try:

| Job | Checked | Time |
|---|---|---|
| clear 256x256 | every pixel, and the page behind the picture is untouched | 123 us |
| clear one 64x64 tile of it | that tile, and everything around it unchanged | 14 us |
| copy 256x256 through the tile memory | equal, page behind untouched | 235 us |
| clear 1280x720 | every pixel | 2.7 ms (1.4 GB/s) |
| copy 1280x720 through the tile memory | equal, a numbered picture | 3.8 ms (960 MB/s) |

One run each, on a quiet Pi. The copy through the tile memory is four to six times as fast as the copy unit was on the busy one, so it is the way to go for whole screens. A compute program is still missing from G3: it needs Mesa's compiler, like G4.

**Safari** starts on the real Pi, with its network and GPU processes, but the process for the page dies at once. Two causes so far, both in the kernel and not in the missing Metal:
1. *Address space.* JavaScriptCore reserves 128 GB of addresses in one piece ("Gigacage") and stops itself if it does not get them. XNU keeps 384 GB of the 512 free for the GPU of Apple's own chips ("GPU Carveout"), and the largest free piece was 64 GB (measured). Patch 0015 leaves that reservation out on the BCM2711.
2. *Written code.* With WebKit's own switch against the first problem (`GIGACAGE_ENABLED=no`) the process dies with an illegal instruction at 0xd503237f, which is a valid one. XNU's `sys_icache_invalidate` only drops lines from the instruction cache (IC IVAU). Apple's CPUs see new data there by themselves; the Cortex-A72 needs it written out first (DC CVAU). userland/jittest on the Pi: of 64,000 calls to freshly written functions **57,873 ran the old code and 680 died**; with the data cache written out first, none. Patch 0016 lets those instructions trap and the kernel does both steps, a whole range at a time.
3. *Time.* Safari ends its graphics process ("GPUProcess ... became unresponsive, terminating it") when it takes longer than 3 seconds to answer, and gives up on the page after three times. On the real Pi the start alone took 3.6 s under load; its first one spent 3.3 s looking for sound devices.

**The first page on the real Pi** (kernel 344c1fb7..., WebKit's switches against the first two problems: `GIGACAGE_ENABLED=no`, `JSC_useJIT=0`): https://example.com was loaded to the end ("didFinishLoadForFrame", 01:52:00 Pi time) and nothing crashed. **It was not drawn**, because of number 3. The same in QEMU with the new kernel and no switches: Safari's window with the page's address, all its processes alive for minutes, no picture for the same reason.

**The processor runs at 597 MHz, not 1500** (userland/cpubench on the Pi, a chain of additions; 441 to 456 MHz with four at once beside other programs). So everything so far took two and a half times as long as it has to.
- The Pi's documentation gives 1500 MHz as `arm_freq` of the Pi 4B and 600 as `arm_freq_min` (https://www.raspberrypi.com/documentation/computers/config_txt.html). Linux asks the firmware for more when there is work; our kernel does not. `force_turbo=1` in config.txt keeps it at the full clock. Not tried yet.
- Also measured there: first cache 4 cycles, second 21 to 26, memory 280 to 326 ns, copying 0.8 to 1.3 GB/s; a system call 2.6 us, one byte through a pipe 19 us, the first touch of 4 KB 36 us, `/usr/bin/true` 0.21 s. The last three are slow even for that clock.
- Activity Monitor, open on the desktop, used 100 to 130 % of a processor all the time.

**To find out where the kernel's time goes:** patch 0017, a sampling profiler, off unless asked for (`sysctl kern.pieprof=500`); tools/pieprof.py evaluates its notes on the PC.

**New files for the boot partition over the network:** our kernel has no FAT driver, but root can read and write /dev/rdisk0s1. userland/fatput replaces a file there: new contents into free clusters, read back, then one sector of the folder changes over to them. 20 checks on images made with mtools (three cluster sizes), read back with mtools and an independent checker. On the Pi only read so far: xnu-u3.bundle came out as 7541f30c34b3f078..., what was written on the 24th. A rehearsal with the files for the next start passes.

**`sudo`:** the unpacked system has no file with a setuid or setgid bit; 7-Zip dropped them. Apple's image has 20. Not repaired yet: it is a security setting, the owner decides.

**Kernel 6f4179fd... (patches 0015, 0016, 0017):** M8a 9, M8rw 6, M8b 6, M8c 7 pass; before it, b2092e6b... (without the profiler) passed the same. Desktop in QEMU: login, Dock, SSH, Safari's window; userland/jittest right in both ways, through the kernel now; the address space from 0x1000000000 on is free. Profiler: 16384 notes in the busy desktop, evaluated on the PC. **Not on the Pi yet.**

## 2026-12-25, evening: the first triangle; half a billion missing instructions

**Boot files over the network** (the owner's go-ahead for this one write): kernel 6f4179fd..., config.txt with `force_turbo=1`, the previous system as fallback. userland/fatput wrote them on the running Pi and read them back; restart, back after 2 minutes. `sudo` repaired with the owner's go-ahead: 20 files have the mode of Apple's image again.

**On the Pi with that kernel** (19:04 to 19:15):

| | before | now |
|---|---|---|
| processor clock (cpubench) | 597 MHz | 1495 MHz |
| system call | 2.62 us | 1.07 us |
| `/usr/bin/true` | 0.21 to 0.25 s | 0.07 to 0.11 s |
| jittest, 64,000 calls to new code | 57,873 ran old code, 680 died | all right |
| render jobs of gpurun | 123, 14, 235 us, 2.7, 3.8 ms | 54, 10, 102 us, 1.45, 1.44 ms |

Safari starts without any switches; its processes stay alive, and at 10:10:46 to 10:11:29 Pi time it reports the graphics process connected, the first non-empty layout and didFinishLoadForFrame for example.com. Whether the page is to be seen has not been looked at yet.

**Why the start is so slow:** a profile of it (kern.pieprof, 6 s, no idle time) has 64 % in the kernel, and nearly all of that below the handler for missing instructions. `sysctl kern.a72` after 8 minutes: compare-and-swap 249 million, atomic addition and the like 63 million, authenticated calls and returns 88 million, PACIA and PACGA 46 million, cryptography 41 million. Each is a trap of about a microsecond. XNU 26 uses the atomic instructions of ARMv8.1 everywhere, in malloc, in the locks, in retain and release; the Cortex-A72 is an ARMv8.0.

**Atomics in the program** (patch 0018, xnu/a72/a72_lse.c, a72_stub.h). An atomic instruction has no single replacement, it needs a loop. There is room for the loops: between the 3646 libraries of the shared cache are 7.5 MB of zeros, 3595 gaps within reach. At the first trap of an address the kernel writes the loop into the nearest gap and puts a branch to it in the instruction's place.
- The scratch registers are saved below the 128 bytes that a program may use under its stack pointer.
- A thread that is interrupted in a restartable part of the program is not affected: those parts are left alone.
- Only the shared cache whose identity is known, no other program, nothing in DriverKit. `a72_lse=0` in the boot arguments turns it off.
- PACGA became `LSL Xd, Xn, #32`; the kernel's own version of it had to become the same, for values made by one and checked by the other.
- tests/a72stub: 20,000 random cases against QEMU's own atomics, all kinds, sizes and orderings: the same. Eight threads on one counter: 480,000 of 480,000.
- **Kernel 85e97b27...**: M8a 9, M8rw 6, M8b 6, M8c 7 pass, on the exact A72 of QEMU. XNU 26.5 there after 11 minutes, WindowServer and loginwindow running: 2088 traps for compare-and-swap, 52,100 for additions, 2193 loops written, none without room (raspi4b-20261225T182415Z-983.log). That run ended there: QEMU made room for the owner's build. **Not on the Pi yet.**
- What is left: calls and returns with authentication, 7 million each in those 11 minutes, in programs outside the shared cache, and cryptography.

**A picture of the Pi's screen over the network** (patch 0019, `sysctl kern.piescreen`, root only; tools/piescreen.py). `screencapture` does not work without Metal. Not tried yet.

**The first triangle (G4).** graphics/v3d/0001-v3d-4.2.patch changes ProjectMalum's graphics layer (MIT), which was written for the Pi 5's V3D 7.1, so that it also builds for the Pi 4's 4.2, after Mesa's Vulkan driver, which knows both. The differences: how the size of a tile is told, one packet for all colour targets instead of one each, clear colours apart, clearing the tile memory, red and blue swapped in the texture's description, inputs and outputs of vertex programs, default values of attributes in memory, 256ths instead of 64ths of a pixel, the copy unit. Not there on 4.2: depth clamp, depth bounds, 16-bit arithmetic, more than 4 colour targets.

tests/v3d42 compiles shaders with Mesa 26.3.2 on the PC, writes the command lists, and makes scripts for gpurun of them. On the Pi, each at the first try, compared with pictures worked out pixel by pixel:

| Picture, 128x128 | Pixels that differ | Time |
|---|---|---|
| triangle, colours running between the corners | 0 of 16384 | 27 us |
| two triangles through each other, depth buffer | 0 of 16384 | 30 us |
| tiled texture, every pixel another value, magnified | 0 of 16384 | 38 us |

**Mesa's shader compiler builds for XNU** on this PC (Blueberry Pie's toolchain and headers, 428 of 428 parts; graphics/build.sh). Not run yet.

## 2026-12-25, night: programs of the GPU compiled on the Pi, the desktop's own shaders, a job queue

**ProjectMalum's test of its graphics layer, built for XNU, on the real Pi** (kernel 6f4179fd..., as root, tests/hw/logs/run-20261225T184651.log): 12 of 13 tests pass, one is skipped (it needs a file made on a Mac). Mesa's compiler runs there, inside XNU. Every pixel and value is compared by the test. First compute programs on this GPU.

| Test | Time |
|---|---|
| clear, 1920x1080 | 1569 us |
| rectangle; one colour; texture coordinates; texture, 1920x1080 | 2.83 to 2.84 ms |
| depth buffer; index list with hidden sides | 85, 70 us |
| two passes with stored depth; shadow map | 116 + 190, 63 + 117 us |
| compute: sum of two lists, 4096 threads; shared memory with a barrier | 18, 13 us |

So filling the whole screen once takes a sixth of the 16.7 ms of a picture at 60 Hz. The wall time is 0.3 to 1 ms longer than the job: the driver looks for the end by polling, and cleans caches.

**XNU's own shaders for this GPU** (tests/v3d42/survey.c, on the PC). Metal's libraries hold LLVM bitcode ("AIR"). ProjectMalum's translator and Mesa's compiler make a program for V3D of each function; nothing is run. `graphics/build.sh air` builds the tool, for 4.2 and, to compare, for the Pi 5's 7.1. With one set of guessed bindings and without function constants, so a real pipeline can differ:

| Library | Compile for 4.2 | for 7.1 | Reasons on both |
|---|---|---|---|
| SkyLight (WindowServer) | 31 of 31 | 31 | |
| QuartzCore (Core Animation) | 166 of 180 | 170 | 8 read formats of the guessed bindings, 2 write textures from fragment functions |
| RenderBox (SwiftUI) | 54 of 60 | 54 | 4 need a linked function, 2 write textures |
| MPSImage | 1817 of 1837 | 1832 | |

- Only 4.2 fails at QuartzCore's compute_apl_fast, tile_average_luma_quad, tile_downsample_4 and _8 and at 12 of MPSImage: they use SHUFFLE or BALLOT, which cannot be encoded for 4.2 (looked at for the 12 and for two of the 4). 3 more of MPSImage ran out of the 20 s given to each. Not solved.
- Programs are 7 to 20 % longer on 4.2.
- LLVM 21 is enough for the translator (graphics/air/0001-llvm-21.patch); ProjectMalum uses 23.

**The job queue (G5)** in xnu/graphics/PIEV3D.cpp, after ProjectMalum's v3d_jobs.h:
- A thread of the driver runs up to 256 waiting jobs, one after the other. Programs queue a job (calls 12, 13, 22 and their quiet twins 28 to 31), get its number, and wait for it (14) or ask (15), also why it failed.
- The end of a job comes by interrupt (SPI 74). For the first 40 us the driver looks itself, then it sleeps, and looks once a millisecond should no interrupt come.
- 16,383 buffers instead of 256, of up to 512 MB, without an address in the kernel (which has room for 96 MB). A buffer that is given back stays until the last job sent before is over.
- A surface of XNU can be the GPU's memory (8), so it can draw into what the display shows.
- When binning needs more memory than the job brought, it gets up to 8 MB from the driver.
- Found by reading before the first run: the thread looked buffers up by number while their program could already have given them back, which would have crashed the kernel; and the interrupt was on before the GPU's own mask was set, which could have kept a processor in the handler for ever.
- `v3d=3` is a new dry run in which every job is done at once, so that the queue can be tested in QEMU.
- Still only for root: all programs share one address space on the GPU.

**In QEMU, without a GPU** (`v3d=3`, a device tree with the v3d node on, tests/qemu/G5-input.txt; kernel 7cfde8a2..., raspi4b-20261225T192232Z-938.log). This tests the queue's own logic and the calls, nothing about the GPU or its interrupt:
- The driver's own test (`kern.v3dtest=4`), twice: 200 jobs, one of them bad; each with the result it should have; a buffer given back early stays until the last job; a job taken back does not run. PASS.
- userland/gpuqueue: 21 checks, 0 failed: 1024 copies, waiting, wrong numbers, a job that fails and why, a render and a compute job, 3000 buffers twice, one of 200 MB, four threads, a program that ends with its jobs still waiting. Surfaces were skipped, that small system has no service for them.
- `kern.v3dtest=2` fails there as it must: nobody copies the pixels, and the test sees it.
- M8a 9, M8b 6, M8rw 6, M8c 7 pass with kernel 7cfde8a2.... After that only the time limits changed (all 2 s: the copy unit needs up to 0.4 s for a texture of 64 MB, the limit was 0.2 s): kernel ef51af9c....

**XNU 26.5 with the atomics kernel** (85e97b27..., raspi4b-20261225T183956Z-977.log, exact A72, two processors, 38 minutes): the desktop with Dock, menu bar and widgets, then Safari with its start page. No panic, no new crash (applekeystored, kmutil and analyticsd die as before).
- Compare-and-swap: 11,987 traps in 38 minutes; the real Pi with the old kernel counts 649 million in 82. 15,179 loops written. 4158 times there was no gap with room within reach; those places trap as before.
- `kern.piescreen` gives 3,145,744 bytes there, 1024x768 pixels and a header.
- SSH did not answer within 25 s, at a load of 90 to 160 on two emulated processors.

**Kernel ef51af9c..., the one meant for the Pi** (bundle f4671357...): M8a 9, M8rw 6, M8b 6, M8c 7 pass; gpuqueue 21 of 21 on the small system. XNU 26.5 in single-user mode with `macgfx=1 v3d=3` (raspi4b-20261225T194544Z-2669.log): gpuqueue 25 of 25, now with a surface of XNU as the GPU's memory, `kern.v3dtest=4` PASS, no panic. M8b, M8c and the XNU run had to be repeated: the memory guard had ended them in favour of the owner's build.
- Not tested: that a user other than root is still refused. `su` does not work in single-user mode. To be done on the Pi over SSH.
- Not tested with this kernel: the whole desktop. It ran with 85e97b27..., from which this one differs only in the GPU driver and one added function of the surface driver.
- **Not on the Pi yet.** The interrupt and real jobs in the queue can only be tested there.

## 2026-12-25, late: the job queue on the real Pi, and Metal on its GPU

**Kernel ef51af9c... is on the Pi** (bundle f4671357... as xnu-u3.bundle, kernel 6f4179fd... stays as xnu-u3-prev.bundle; written over the network with the owner's OK, read back). It starts in about 2 minutes to the desktop. Safari shows a page.
- `kern.v3dtest` 1 to 4 pass (tests/hw/logs/run-20261225T204135.log): 200 jobs in 50.5 ms with 141 interrupts, so **the interrupt works**. Copies now 2303 MB/s; 156 to 229 were measured before.
- ProjectMalum's test of its layer passes over the queue, 0 jobs failed. Its times are about the same as before.
- A user other than root is refused (0xe00002c1), over SSH.
- **One check of gpuqueue fails, only on the real Pi:** after 16 copies into a surface of XNU 1456 to 1568 pixels are wrong, all of them 0. These are zeros that were still in the CPU's cache and were written to memory on top of the GPU's pixels. With the caches cleaned before the first job it passes, 3 of 3. So `import()` now does that: kernel **3deca0cd...**. QEMU has no caches, so **the correction itself is not tested yet**; it needs that kernel on the Pi.
- Kernel 3deca0cd... in QEMU: M8a 9, M8rw 6, M8b 6, M8c 7, gpuqueue 21 of 21; XNU single-user 25 of 25, no panic.

**Metal works on the Pi 4's GPU.** ProjectMalum's plug-in, changed for V3D 4.2 (graphics/metal/*.patch) and built on this PC with LLVM 23.1.7 (graphics/metal/build.sh). The test programs load it themselves, as root. Metal source is compiled by Apple's compiler service on the Pi, then by the plug-in for the GPU. Each test compares all values.

| Test of ProjectMalum (`tests/pi`) | Result on the Pi |
|---|---|
| queue: 4 pictures of 512x512 and 2 compute jobs in each round | 0 wrong, 5.4 ms a round |
| grid_size: what a compute program is told about its grid | 12 of 12 |
| mip_views: one texture through two samplers | 0 wrong |
| pressure: 192 values alive at once | 0 wrong; 2.2 to 4.7 s for the first, 1.3 ms for the second picture |
| readers: many passes that share a texture or a buffer | 0 wrong |
| capabilities, with the Pi 4's name and limit of 4096 | 5 of 5 |
| arithmetic | **fails**: "ballot" cannot be encoded for 4.2, as for some of XNU's shaders before |

`tests/metal/picture.m`, 1280x720: sky, seven cubes with texture, mipmaps, depth and light, a blur, and a translucent panel over it. It looks right (docs/images/metal-on-the-pi4.png), and the first picture comes out the same again after 40 others.

| Part | Time |
|---|---|
| sky and cubes | 5.8 ms |
| blur of the whole picture, 25 texels in each direction | 130 ms |
| panel | 7.0 ms |
| all | 147 ms |

- The blur reads 46 million texels, about 350 million a second. That this is the texture unit's limit is a guess, not measured. A desktop has to blur smaller copies. How XNU does it here will be seen in G8.
- `commit` returns only when the GPU is done: for programs the plug-in works that way (its own comments say so).
- Apple's compiler service needs 30 s for this program's source. XNU's own programs bring theirs translated already.
- The plug-in uses the checksums of its 29 fixed programs; those for 4.2 are in graphics/metal/programs.sha256.

**Not done:** XNU does not use the plug-in yet, so the desktop and Safari still draw with the CPU. For that the kernel has to announce the GPU to Metal, the plug-in needs a second half for arm64e programs, and the display has to take the finished pictures (G8). The queue is still only for root.

**The Pi's clock was 42 hours behind after the restart.** It has no battery clock, and XNU's time service had not set it 24 minutes after the start, though `sntp time.apple.com` gets an answer. Not solved. Websites' certificates can fail because of it.

## 2026-12-25, night: WindowServer starts on the GPU driver (in QEMU)

G8, prepared. docs/M14-gpu.md describes how XNU gets to the GPU and the way back. New:
- **Kernel dbee9722...:** the GPU's service is an `IOAccelerator` and names the plug-in with `macgpu=1`; WindowServer may open it; calls 19 (finished pictures go to the display driver) and 20 (a buffer with the picture in the screen's format); the display driver shows what the GPU drew, after dropping the CPU's caches; the question whether a plug-in's folder is protected is answered; copies to plain rows, which V3D 4.2 cannot do, are refused. Without `macgpu` everything stays as it was.
- **Plug-in:** a second part for arm64e programs (graphics/metal/universal.py: 10,426 pointers in the other format, new signature), patch 0003 against plain copies.
- **`userland/wsnogpu`** asks the kernel instead of always choosing the software compositor.
- xnu/patches 0007, 0011 and 0014 held older versions of our own files; a new tree would have been built from those. They are up to date again, and all 19 patches count as applied.

**In QEMU** (the exact A72; the GPU driver's dry run, in which every job is done at once and nothing is drawn):

| Test | Result |
|---|---|
| M8a, M8rw, M8b, M8c, gpuqueue | 9, 6, 6, 7, 21 pass |
| Metal finds the GPU by itself, XNU single-user (tests/metal/device.m) | "Metal knows 1 GPUs", "Broadcom VideoCore VI (V3D 4.2.14)", PASS |
| `sysctl kern.macgpu`: 7 / 0 / 1 | refused / taken / taken |
| the same program as user `pi` / as root, with `macgpu=1` | no GPU / GPU |
| WindowServer with `macgpu=1` (kernel 565d3596...) | up for 20 minutes, through the automatic login to the Dock; black picture with the pointer, as it must be when nothing draws (raspi4b-20261225T213706Z-14504.log) |
| WindowServer killed three times, about a minute after each start (same kernel) | started again with the GPU twice, **the fourth start draws with the CPU**, and between 2 and 3 minutes later the login window is there (raspi4b-20261225T215806Z-27402.log) |
| `sysctl kern.macgpu=0; killall -HUP WindowServer` (kernel dbee9722...) | WindowServer had started with the GPU; it ends within 15 seconds and the next one draws with the CPU (raspi4b-20261225T220834Z-32551.log). Without `-HUP` it was still running 100 seconds later |
| the same files without `macgpu` (same kernel) | the desktop with Dock and menu bar after 15 minutes, drawn by the CPU as before (raspi4b-20261225T214358Z-18788.log) |

dbee9722... differs from 565d3596... in one condition: a converted picture is used only for a surface of half floats, so that a reused surface number cannot bring up an old picture. The first line of the table and the switch by hand are from dbee9722....

**Not tested: whether the pictures are right.** QEMU has no V3D. That needs the Pi.

- When WindowServer ends, the login session ends with it, and the automatic login does not come again: the password has to be typed, or the Pi restarted.
- With the GPU, QuartzCore asks the surface driver for something new, call 61 (a surface's list of GPU events to wait for). We refuse it; from the code of the caller, that means an empty list. It will matter when a second program draws on the GPU (G9).

Two mistakes on the way: the dry run said nothing in its identity registers, so first the plug-in refused the GPU (revision 0), then Mesa ("V3D 0.0 not supported"). It now has the numbers of a real Pi 4.

**Before, on the real Pi** (kernel ef51af9c..., the CPU draws; processor time of WindowServer for the same steps, started over SSH):

| Step | Processor time | in |
|---|---|---|
| idle | 0.22 s | 10.9 s |
| Calculator and TextEdit open | 12.28 s | 14.4 s |
| idle with both | 0.93 s | 11.0 s |
| ten times from one to the other | 5.93 s | 16.4 s |
| both closed | 2.37 s | 5.4 s |

## 2026-12-25, 23:35 to 24:00: The GPU draws XNU's login screen on the real Pi, with black boxes

**Written to the Pi** over the network, with the owner's OK, all read back: kernel dbee9722... (bundle d3022559... as xnu-u3.bundle; f4671357... is now xnu-u3-prev.bundle), the plug-in (ab39fd48...) and `wsnogpu.dylib`. The boot arguments are as before, so the CPU draws.

**First start:** the desktop came, but the Dock only started about 4 1/2 minutes after the start, not after 2. WindowServer and loginwindow were waiting with little processor time. Cause not known; the kernel extensions' folder had changed, which may be it. The next start will tell.

**Tests with the installed plug-in, before the switch:** gpuqueue, queue and device pass, picture has its digest 1429ac7e again. Metal finds "Broadcom VideoCore VI (V3D 4.2.14)" by itself.

**`sysctl kern.macgpu=1; killall -HUP WindowServer`:** WindowServer started with the GPU and stayed up for the 9 minutes until it was switched back. No fault from the GPU driver. The login screen has the desktop picture, user icon, name and menu bar items in the right places and colours. **Wrong:** clock, date, password field and the line below it stand in black boxes, the text in dark grey.

**Cause (measured with tests/metal/behind.m, new):** these elements are translucent, their programs read the pixel they draw onto (`[[color(0)]]`, from the tile memory). The plug-in reads 8-bit targets as 32-bit floats, which is made for V3D 7.1. V3D 4.2 hands over the raw bytes instead, so the program works with garbage and writes it back, also where there is no text. With the installed plug-in 24 of 102 cases fail: all 24 that read 8-bit targets (RGBA8, BGRA8) from the tile memory. sRGB, RGB10A2, RGBA16F, BGR10_XR, reading as a texture and compute copies are right.

**Fix:** graphics/v3d/0003-read-8-bit-targets-as-half-v3d-4.2.patch: programs that read such a target, or blend in the program, use half floats. Plug-in 4917aa49..., tried from /tmp: **102 of 102 cases pass**; queue, grid_size, mip_views, readers, pressure and picture as before.

**Not tested:** that this makes the login screen right. That needs the corrected plug-in in its place on the drive. From the picture drawn by the CPU, the boxes are exactly the translucent elements.

**Back to the CPU:** `sysctl kern.macgpu=0; killall -HUP WindowServer` works on the Pi, its login screen is right. The Pi was left like this; `macgpu=1` is not in cmdline.txt.

WindowServer's processor time with the CPU drawing, kernel dbee9722..., when the Pi had calmed down after the login: idle 0.42 s in 11.0 s, two apps opened 12.37 s in 14.6 s, idle with them 1.36 s in 10.9 s, to and fro 6.45 s in 17.9 s, closed 2.53 s in 5.4 s. That is about the same as with the kernel before. With the GPU only the login screen at rest was measured: 0.10 s in 10 s.

The clock was right this time, without help.

## 2026-12-26, 00:01 to 00:20: The GPU's login screen is the same as the CPU's

**The corrected plug-in (4917aa49...) in its place on the Pi's drive**, with the owner's OK: the black boxes are gone, translucent text is right. Still wrong: faintly darker rectangles around clock, date and message (3.5 to 6 %), and the whole picture about 4 % too bright at the bottom left, about 10 % too dark at the top right.

**Cause,** from the plug-in's own log of every draw:

- WindowServer redraws only what changed. The first full picture was drawn while programs were still being compiled; until then the plug-in draws with approximations of its own. Those leave out or darken some blend modes ("darken", "lighten", a colour matrix over the background). The clock's rectangle was drawn again later and was then different from what is around it. It was the surroundings that were wrong. With Apple's own programs everywhere, only the rectangles matched the CPU's picture (clock: +0.3, +0.6, -0.6 of 255 on average), the rest did not until it was drawn anew.
- Pictures below 64x64 that WindowServer draws into had no memory on the GPU. The shadows of short texts are that small (36x12), and their blur was left out.

**Fix:** graphics/metal/0004-windowserver-with-apples-programs.patch. Apple's programs for everything, always wait for them, and GPU memory for every picture that is drawn into. The price is one wait: 70 programs in the first half minute, 3.4 s in all, 29 ms in the middle, the longest 904 ms.

**Result on the real Pi** (the same build with logging, 08bd593d...): no draw refused, none by approximation. Compared with the CPU's picture: 98.5 % of the pixels are at most 3 of 255 apart; everything that is more than 8 apart lies in the clock, the date and the message, and the time was a different one.

| Area, average red, green, blue | GPU before | GPU now | CPU |
|---|---|---|---|
| sky, top right | 114.4, 83.9, 176.7 | 126.6, 93.0, 196.4 | 126.1, 92.4, 195.8 |
| green, bottom left | 131.4, 172.7, 33.8 | 126.5, 166.1, 33.0 | 126.2, 165.9, 32.2 |

The release version (2e9067a3...), run from /tmp: behind 102 of 102, queue, grid_size, mip_views, readers, pressure without a mismatch, picture with its digest 1429ac7e.

## 2026-12-26, 00:29 to 01:05: The whole desktop by the GPU; draws were lost when a pass was split

**First full desktop drawn by the GPU on the real Pi** (plug-in 08bd593d..., after a login with the password): desktop picture, menu bar, Dock, windows with round corners and shadows, About This Mac, Activity Monitor, Terminal, System Settings. **Wrong:** rows of Activity Monitor and System Settings missing, column headings missing.

**What the kernel saw:** jobs stopped for a forbidden memory access while binning, about two per second with Activity Monitor open, more than 1000 in 20 minutes. The GPU was reset each time (50 ms) and all draws of the job were lost. The smallest pass that failed had 29 draws.

**Cause:**

- A job can name 64 buffers. Each text needs two, so a pass with more than about 30 texts is run as several jobs.
- WindowServer's buffers are in the CPU's memory and are copied to the GPU's. At the first split they were copied and then counted as done. The vertices and vertex numbers for the later draws, which WindowServer writes into the same buffers, were never copied.
- So the GPU took old bytes as 16-bit vertex numbers. That fits the 762 different addresses: they lie in three ranges of about 3 MB, and 65536 vertices of 48 bytes are 3 MB.

The mistake is also there on a Pi 5, but ProjectMalum's kernel driver lets a job go on after a forbidden read, as Linux does. Ours stops it. That is why it was found here.

**Ruled out first:** the dummy input of programs without inputs (its step is 0), and vertex numbers left over in unused places of the GPU's vectors (tests/metal/stray.m, 16 of 16 right).

**Test without WindowServer:** tests/metal/labels.m draws 8 to 160 texts in a pass and writes the vertices just before each draw. With a buffer of Metal's all are right. With memory of the program's own, the first 33 were right and all others wrong.

**Fix:** graphics/metal/0005-buffers-after-a-split.patch: at a split only what the draws so far read is copied, then the list starts over. Buffers that the GPU itself writes are still copied only once, or its results would be lost (last case of labels.m).

| | Plug-in before | Plug-in now (91bf2033...) |
|---|---|---|
| labels | 7 of 19 passes wrong | 55 of 55 right |
| behind | 102 of 102 | 102 of 102 |
| queue, grid_size, mip_views, readers, pressure | no mismatch | no mismatch |
| picture | digest 1429ac7e | digest 1429ac7e |

**Known limit:** a job made at a split runs while the program is still writing its pass. A program that fills a buffer only after the draw that uses it, which Metal allows until the commit, would still get old data. WindowServer does not seem to do that: see below.

**The normal plug-in (91bf2033...) in its place on the Pi's drive**, with the owner's OK, and a new login: all rows, headings and windows are there, also with several windows over one another. **No failed job** in the 6 minutes after WindowServer's start, with Activity Monitor and Safari open and during the measurement below; before it were two per second. Safari shows example.com; its own drawing does not use the GPU yet (macgpu=2, G9).

**Not a fault of the GPU:** the drives M9Root and U2Root have a name but no icon. The kernel names `External.icns` of IOStorageFamily.kext, and that file is not in the folder on the drive. The desktop's widgets are empty placeholders; not looked into.

**Speed: about the same processor time as with the CPU drawing, not less.** The two columns are not quite comparable: with the GPU, Activity Monitor and Safari had open windows and the Pi was in use.

| WindowServer's processor time | Drawn by the CPU (25 December) | Drawn by the GPU |
|---|---|---|
| idle | 0.42 s in 11.0 s | 0.59 s in 10.9 s |
| two apps opened | 12.37 s in 14.6 s | 9.23 s in 17.3 s |
| idle with both | 1.36 s in 10.9 s | 2.64 s in 11.0 s |
| ten times from one to the other | 6.45 s in 17.9 s | 7.80 s in 18.9 s |
| both closed | 2.53 s in 5.4 s | 1.28 s in 5.2 s |

So what is left is mostly not the painting of pixels. Where it goes has to be measured before anything is made faster.

**The GPU from the start:** cmdline.txt on PIBOOT is now `-v macgpu=1` (was `-v`), read back. A start with it has not been tried yet. The automatic way back to the CPU after more than three failed starts in a row stays on.

## 2026-12-26, 01:05 to 01:45: The Pi's system partition enlarged; first start with the GPU

**Why the disk was full:** the partition had 28.7 GB, XNU needs 24.2 GB of them (/System 21.3 GB, of which about 11.3 GB are the shared program cache; /usr 1.2; /private 0.5; /Library 0.5; /Users 0.2). The drive is not a 128 GB one: it has 234439535 sectors, 120.0 GB, and 81.2 GB behind the partition were unused.

**The tool:** userland/growfs. `growfs table` makes the last entry of the partition table longer, nothing else, and keeps the old first sector in a file. `growfs volume` asks the kernel's HFS driver to use the new room (HFSIOC_RESIZE_VOLUME), while the system runs. Test of the table part on the PC: 12 of 12 (`make test`).

**Rehearsal in QEMU** on a copy of the Pi's system, 120 GB: 29.4 to 120.0 GB without a restart; after a restart the size is kept and 700 files have the same checksums; fsck_hfs -fn: "appears to be OK".

**On the Pi:**

| | Before | After |
|---|---|---|
| partition 4 | sector 18581504 to 75925504, 29.4 GB | sector 18581504 to 234438656, 110.5 GB |
| free (df) | 4.7 GB | 80 GiB |

The kernel took the new length at once. 110.5 GB is the most that is possible behind the other partitions; M9Root and U2Root, 8.4 GB in front of it, are old test systems. fsck_hfs -fl on the running system: "The volume U3Root appears to be OK". The old first sector is in /private/var/root/mbr-before-growing on the Pi and in out/ here.

**A trap: `fsck_hfs -l` stops all writing to the drive while it runs.** The first time its output went to a file on that same drive: it waited for itself for three minutes, until it was killed. The second time it printed its result and then hung again, probably at its own log file, and could not be killed any more. The Pi was restarted without saving (`reboot -nq`). The journal was replayed: "Removed 1 orphaned / unlinked files and 56 directories". So: do not use `-l` on the running system's drive.

**The start with `macgpu=1` works:** "WindowServer's start 1: it draws with the GPU", 62 s after the kernel's start. Login screen right, no failed job.

## 2026-12-26, 02:14 to 02:38: A login that hung for 20 minutes; 104 files had the wrong owner

**What was seen:** after a restart of WindowServer the login stayed black with a loading ring. New starts of WindowServer did not help, and after the fourth one it drew with the CPU, as intended.

**Cause, step by step:**

- `loginwindow` waited for an answer while writing a log message. The receiver is not syslogd but analyticsd ("message tracer").
- analyticsd wrote "Home directory is not setup. Waiting to see if it gets repaired..." ten times, once every 10 s, and ended. It had done that 17 times since the start.
- launchd waits longer and longer before it starts such a service again: at first nothing, after 10 starts 1 minute, then 3.5, then about 10. Who sends it a message meanwhile has to wait. That is why logins soon after a start worked, and this one did not.
- analyticsd's home, /private/var/db/analyticsd, belonged to root. The images were unpacked from the owner's own XNU as root, and that lost all owners.

**Extent:** in Apple's image 114 entries of the data template belong to a service or group. On the Pi 104 of them belonged to root. So no service with a folder of its own could save anything in it.

**Repair, with the owner's OK:** tools/mac_owners.py makes the list from the image and sets owner and group, nothing else. Now 114 of 114 are right. analyticsd runs for the first time and has written 8.8 MB, and the hanging login went on by itself. The owners from before are in /private/var/root/owners-before-20261226.txt on the Pi.

**To do for new images:** run `mac_owners.py repair` on them too. The QEMU images still have the mistake. Outside of the data template 13 of 36 entries differ from Apple's image (the uucp programs, the group of launchd's lists, the mode of /Applications and /cores); they were left as they are.

## 2026-12-26, 02:40 to 02:55: The new plug-in measured; direct display begun

**The plug-in 591b85ba (patches 0001 to 0008, runtime/0001) is on the Pi.** Login screen and desktop look right, no job failed since it is in use.

**WindowServer's processor time in seconds, same steps (bench.sh).** The old plug-in was measured on a calm desktop, the new one 2 and 3 minutes after a login (load 34 and 12), so the columns can only be compared roughly:

| Step | Old plug-in | New, first run | New, second run |
|---|---|---|---|
| idle, 11 s | 0.59 | 3.74 | 1.48 |
| two apps open | 8.96 | 11.13 | 12.15 |
| idle with the apps | 2.11 | 1.18 | 0.95 |
| windows to and fro | 7.71 | 5.36 | 5.63 |
| apps closed | 1.30 | 2.54 | 2.54 |

Changing between windows takes about 30 % less. The other rows say nothing yet: to be repeated on a calm desktop.

**Frames per second (fps.sh, tests/metal/anim.m), new plug-in only; there are no numbers for the old one:**

| Animation | Frames per second | WindowServer |
|---|---|---|
| small, 100 lines | 30.0 | 12 % of a processor |
| big, 400 lines | 30.0 | 17 % |
| glass, 400 lines | 30.0 | 13 % |
| fade, 700 lines | 20.0 | 17 % |

30 and 20 are 60 divided by 2 and by 3. **Why is open.** WindowServer's main thread waits for its timer 58 % of the time (sample, small animation); that it waits for the GPU is not shown.

**Profile during the small animation:** 39 % of WindowServer's processor time is our display driver's swap, although only 100 lines change. Each frame compares the whole picture of 8 MB with a kept copy.

**Direct display, begun:** the GPU writes the finished picture where the display hardware (HVS) reads it, and the pointer becomes a layer of the hardware. The plug-in can do that already (MALUM_DIRECT_SCANOUT, from the Pi 5); our kernel does not answer those calls. On the Pi, American Pi(e)'s 96 MB for the display at 0x800000 are there and unused, and so is the node hvs@F00000.

xnu/graphics/PIEMacScanout.cpp is a first version. **It is not in the build and was never compiled or run.** Still missing:

1. PIEV3D.cpp: call 9 (size of the display), call 21 (take, give, give up, which display), memory types 0xFB00 to 0xFB02 mapped write-combined, buffers that need no cache cleaning, PIEScanoutJobDone after each job, PIEScanoutForget in call 20, PIEScanoutLeave.
2. PIEMacDisplay.cpp: PIEScanoutInit at the start, swap() without a copy if PIEScanoutSwap says so, pointer to PIEScanoutPointer, show() without the pointer then, sysctl and boot argument kern.macflip.
3. kern.piescreen has to read PIEScanoutPicture(), otherwise screenshots show an old picture.
4. The file in files.arm64 (a new patch 0020), patches 0011 and 0014 made anew.
5. QEMU has no HVS: `macflipdry=1` tries the code there. Then on the Pi: first only read `kern.macflip_info`, then kern.macflip=2 (pointer), then 1.

A new kernel on the Pi and the restart for it need the owner's OK.

## 2026-12-26, 03:05: The repository made ready for a later public release

It stays private for now. New: README.md, LICENSE (BSD-2-Clause), THIRD_PARTY_NOTICES.md with the licence texts, CONTRIBUTING.md,
docs/README.md, docs/BUILDING.md, xnu/patches/README.md, tools/check_repo.sh.

**Looked for in all tracked files and in the whole history:** files of Apple, keys, tokens, e-mail addresses: none. The history's only binary
files are two pictures, two overlays of Raspberry Pi's firmware and five programs of our own.

**Found and corrected:** three binary files were tracked (`userland/sync/sync`, the two overlays); 55 scripts had no SPDX line; paths of
one PC were in three scripts; `tests/qemu/fetch-dtb.sh` ended with an error on Ubuntu 24.04, because dtc 1.7.0 cannot apply the KMS overlay
(1.7.2 can). The build guide says 24.04 there, so everybody would have met it.

**Tested:** the quick start of the README from a fresh clone (QEMU itself was there already): 4 of 4 PASS, the same bootloader as on the Pi
(687c4260...), nothing changed in the working tree afterwards. tests/lwcr and tests/a72patch pass; of the bootloader's four unit tests three
pass, `dsipanel-test` fails as in the original. `check_repo.sh` was also tried on files with five planted mistakes: all five found.

**Not tested:** docs/BUILDING.md from an empty system to the end. Kernel, Darwin root and Metal plug-in were not built again; in their scripts
only comments and the default paths changed.

## 2026-12-26, evening: Direct display connected to the GPU driver and the display driver; tried in QEMU only

**Nothing of this has run on the Pi.** It needs a new kernel there and a restart.

**What it is:** the GPU writes WindowServer's finished picture into memory that the display hardware (HVS) reads by itself, and the pointer is a
second layer of that hardware. Until now each frame was compared with a kept copy and copied into the firmware's framebuffer (39 % of
WindowServer's processor time in the small animation).

- `xnu/graphics/PIEMacScanout.cpp`: three pictures and four pointers in American Pi(e)'s 96 MB at 0x800000, and our own display lists from word
  3584 of the list memory. The firmware's list and framebuffer stay as they are; switching off puts its list back in use. A picture is
  shown only when the GPU has finished it, and handed out again only when no list in use names it. The registers were compared with Linux's
  vc4 driver.
- `PIEV3D.cpp`: the calls of the Metal plug-in for this (9 and 21, memory types 0xFB00 to 0xFB02), for WindowServer and root only.
- `PIEMacDisplay.cpp`: no copy if the frame is one whole picture and the pointer; everything else goes the old way.
- `kern.macflip`, also a boot argument: 0 nothing (as before, the default), 1 pictures and pointer, 2 only the pointer. `kern.macflip_info`
  (root) shows the registers and lists. `macflipdry=1`: plain memory in place of the registers, for QEMU, which has no HVS.
- `kern.piescreen` reads what the list in use names, as the hardware does, so that screenshots stay true.
- `tools/xnu_patches.py` puts the sources in `xnu/` into the patches again; `tools/check_repo.sh` compares them.

**Test on the PC, `tests/scanout/run.sh`: PASS.** PIEMacScanout.cpp with a made-up GPU, display and WindowServer in random order: 217141 frames,
90044 pictures without a copy, 3031 failed jobs, 36001 changes of the pointer. Checked in each frame: no torn picture, nothing changed while
it is on the screen, the picture that was asked for; also the dark screen, the firmware taking the screen back, and switching off. Eleven
mistakes planted on purpose were all found.

**In QEMU** (no HVS and no V3D there: the registers are plain memory, GPU jobs are done at once and draw nothing):

| Test | Result |
|---|---|
| kernel 006e1ae1..., the one meant for the Pi: M8a, M8rw, M8b, M8c | 9, 6, 6, 7 pass |
| the same, small system: `gpuqueue screens`, new (tests/qemu/G9-input.txt, G9-expected.txt): take a picture, see it, 256 copies into it, give it back; wrong size, wrong number, wrong job refused; `kern.macflip` 0, 1, 2, 7 | 10 of 10 (raspi4b-20261226T195048Z-90658.log) |
| the same, XNU, the CPU draws, switch off | the desktop with Dock after 16 minutes, as before (raspi4b-20261226T195417Z-91818.log) |
| the same desktop, `kern.macflip=2` | what `kern.piescreen` puts together from our list differs from the framebuffer in 281 pixels in the part compared: the pointer, nothing else |
| then 1, then 0 | no panic; the pointer is in the framebuffer again, the widgets are complete |
| XNU, the CPU draws, `macflip=2` (kernel 744b8a3b...) | the pointer is in our list and not in the framebuffer; after `kern.macflip=0` it is in the framebuffer again (raspi4b-20261226T184037Z-3862.log) |
| XNU, dry GPU, `macflip=1` (kernel d3ba0f91...) | 24 minutes through the login to Dock and Finder, no panic, but **not one picture went the direct way**: the five whole pictures right after switching on were still copied, and no others came (raspi4b-20261226T185338Z-21645.log) |

Why no picture goes the direct way there (kernel 006e1ae1..., which prints the first calls about the display;
raspi4b-20261226T193714Z-83559.log): the plug-in asks for the display's size, gets it and maps the memory. After that it neither asks for a
direct picture (call 21) nor hands over a converted one (call 20). I took this for an effect of the GPU that draws nothing. **That was wrong:
it is the same on the Pi, see the next entry.** **That WindowServer's pictures reach the screen this way can only be tested on the Pi.**

Found by these runs and corrected: `macflip=1` after `macflip=0` was refused in the dry mode; the boot argument was only obeyed at
WindowServer's first frame, now when it opens the display; `kern.macflip_info` counts pictures handed out and given back.

**For the Pi** (out/pi-boot-next4): bundle 62e8197e... with kernel 006e1ae1... as xnu-u3.bundle, the kernel that runs now (dbee9722..., bundle
d3022559...) as xnu-u3-prev.bundle. Copied to /tmp there and compared: the boot partition holds what write.sh expects. **Not written.** No boot
argument changes, so the Pi would start as before, with the switch off. Then: read `kern.macflip_info`; `kern.macflip=2`; `kern.macflip=1`.

**A cube on the Pi** (kernel dbee9722..., as before; asked for by the owner): tests/metal/cube.m, six Core Animation layers in space, in a
window. WindowServer turns and draws them, so the GPU does; the program itself has nothing to do. Right in the two pictures of the screen
that show it, no failed job. **21.2 frames per second** over 3.1 s, longest gap 170 ms, WindowServer 72 % of a processor; the owner was moving windows at
the time. A comparison for direct display later.

## 2026-12-26, night: Direct display on the Pi: the hardware takes our lists and shows the pointer; the pictures do not come that way

With the owner's OK the new kernel (006e1ae1...) was written to the boot partition, read back, and the Pi restarted. xnu-u3-prev.bundle is
the kernel from before (dbee9722...). It starts as before, with the switch off, and draws with the GPU.

**The registers are as assumed** (`kern.macflip_info`, read before anything was switched on): output 1 is in use, 1920x1080, with one layer,
not scaled, that reads the firmware's framebuffer: `4800d807 00000000 4000fff0 04380780 ........ fe2fe000 ........ 00001e00`, list at word 1636.
Our place from word 3584 was not empty (256 of 256 words). The firmware's list did not move in five looks over 10 seconds; the driver
keeps the old words and puts them back.

| Switch | Result on the Pi |
|---|---|
| `kern.macflip=2`, the pointer | the display goes over to our list at once (3584). The list has two layers, the framebuffer and the pointer. 668 changes of the pointer while the owner logged in and worked, none late, none failed. `kern.piescreen` shows the desktop and the pointer |
| 0, 2, 0, 2 ... | our list was taken 8 times and given back 8 times, no error |
| `kern.macflip=1`, pictures too | the desktop stays right, but **no picture is handed out** (0): every frame is still copied |

What the screen itself shows cannot be read back; `kern.piescreen` puts together what the list names. Only the owner sees the screen.

**Why no picture comes that way: a wrong assumption of mine.** The plug-in asks for display memory only when it converts a picture of half floats.
WindowServer on the Pi has two buffers of 8112 KB (`vmmap`), which is 1920x1080 with 4 bytes per pixel, and none of the 16208 KB that half
floats would need. It draws in a size the display can read, so there is nothing to convert, and calls 20 and 21 never came. docs/M14-gpu.md
said half floats; corrected. Which of the 4-byte formats it is has not been looked at.

**Measured with the cube** (kernel 006e1ae1..., calm desktop, only frames with a new picture counted, 3 s each):

| `kern.macflip` | Frames per second | Longest gap | WindowServer |
|---|---|---|---|
| 0 | 22.6 | 149 ms | 64 % of a processor |
| 2 | 21.8 | 179 ms | 62 % |
| 0 | 21.3 | 154 ms | 63 % |
| 2 | 22.7 | 184 ms | 64 % |

No difference with the pointer at rest, as expected. How it feels when the pointer moves was not measured.

**What there is to gain** (`kern.pieprof`, 4 s with the cube): **54 % of WindowServer's processor time is our display driver** (comparing with
the kept copy, copying, writing the framebuffer). The four cores together were idle for 58 % of the time, so it is open whether the frame rate rises too.

**Next:** the display should read WindowServer's own two buffers. PIEMacSurface.cpp allocates them, so it can take them from the memory
that the HVS reaches (American Pi(e)'s 96 MB). Then a swap only names the other buffer in the list. To solve: the picture may be shown only
when the GPU is done with it, and WindowServer may get the old buffer back only when the display has left it. The switch stays off until then.

## 2026-12-26, late: XNU 12 next to XNU 26? First its programs in QEMU

The owner asked for a second system, XNU 12 Monterey, chosen by a menu in American Pi(e) and installed over SSH. Before anything is built for
that: do Monterey's own programs run on this kernel (xnu-12377.121.6) at all? Nothing of this is on the Pi.

**Source:** UniversalMac_12.6_21G115_Restore.ipsw from updates.cdn-apple.com. Only its system image was fetched (078-70950-018.dmg, 12,513,842,166 bytes,
the checksum in the archive's index matches). It is not encrypted. The APFS volume in it has 367,099 files, 16.0 GB. Apple's files stay outside the repository.

**What differs from XNU 26.5, by looking:**

| | XNU 26.5 | XNU 12.6 |
|---|---|---|
| arm64e shared cache | 13 files, 5.6 GB, in a cryptex | 2 files, 2.9 GB, in /System/Library/dyld |
| BSD calls of its own kernel source that ours lacks | none | 2: `__old_semwait_signal` (370), `shared_region_map_and_slide_np` (438) |
| mach traps of its own kernel source that ours lacks | none | none of 128 |

(Counted in the public sources, xnu-8020.140.41 against xnu-12377.121.6. A call with the same number can still behave differently.)

**What stopped the first programs,** one after the other (tests/qemu/mk-u2-sd.sh and run-u2.sh, on 4 KB pages, A72 without crypto):

| Stop | Cause | Change |
|---|---|---|
| all four killed, `EXC_GUARD` invalid options, message 200 | since XNU 13 the kernel ends Apple's own programs when they use `mach_msg_trap()`. Monterey's libsystem_kernel has only that | boot argument `macos12=1` (patch 0021): no program gets the stricter rules |
| all four abort in libcorecrypto, "DIT not enabled" | it switches DIT on without asking whether the processor has it, reads it back and aborts. Ours always read 0 | with `macos12=1` it reads as on. The timing does not become independent of the data |

`macos12` is off unless given: XNU 26 starts by the rules it had.

**What runs now:**

| Test | Result |
|---|---|
| `/usr/bin/true`, `/bin/echo`, `/usr/bin/uname`, `/bin/ls` (run-u2.sh) | 5/5 |
| Apple's shell and tools: bash, zsh, awk, `sw_vers` says 21G115 (U3-shell-12-expected.txt) | 8/8 |
| Apple's `launchd` 7.0.0 as process 1, single-user (U3-launchd-12-expected.txt) | 9/9 |
| Normal boot, 106 s | fsck, both mount phases, swap, all 21 FIPS self-tests, feature flags; at the EndpointSecurity task the time was up |

`launchd` first ended with "could not set up inheritance port". `mach_ports_register()` and `mach_ports_lookup()` kept their numbers (3403, 3404) but
changed their messages: one list of ports in XNU 12, three single ports now. With `macos12=1` ipc_kobject.c translates the old form.

**So that the next such stop does not come as a surprise,** all interfaces were compared in the sources: of the 333 message routines in Monterey's .defs
files 290 are identical, and these two are the only ones still in use whose messages differ. (Some send-only routines of removed subsystems are gone, and
the path length in vfs_nspace.defs grew.) No BSD call has another number of arguments. What the calls *do* was not compared.

**Without the switch nothing changed:** M8 suite 9 + 6 + 6 + 7 checks pass; tests/a72patch passes; XNU 26.5's shell 8/8 and launchd 9/9.
(A first try of these two, side by side on a busy PC, was too slow and ended once in a spinlock timeout with the lock already free, the known
effect in the emulator. Repeated one after the other with `ml-timeout-global-scale=20`.)

**On the way:** a disk image on a Windows drive, mounted in WSL through a loop device, lost data under memory pressure ("I/O error", dev loop0). At least seven
unpacked files were damaged. The system was unpacked again on WSL's own disk and compared; the tests above except the first use that copy.

**What this says about two systems on one drive:** the kernel is no obstacle, one kernel serves both with a boot argument. Not shown yet: Monterey's
services after the boot tasks, and its desktop. The desktop is the larger part: PIEMacSurface, PIEMacDisplay, PIEMacInput, userland/wsnogpu and the Metal
plug-in are made for 26.5. After that come the menu in American Pi(e), which has no input yet, and room on the drive (all four MBR slots are in use).

Kernel 387de44f... Not on the Pi.

## 2026-12-26 (night): XNU 12.6 reaches its login window in QEMU; the desktop is not shown yet

In the emulator only (QEMU raspi4b, 4 GB, `macos12=1 macgfx=1`). Nothing of this is on the Pi.

**Seen:** the complete Monterey (tests/qemu/mk-mac12-sd.sh) does all its boot tasks, starts its services, and WindowServer shows the login window with
the pointer. The password typed through `kern.macinput` was accepted. **Then a grey screen with a turning wheel, still there about two minutes after the
login, when the run was ended.** Not known: whether it is only slow (first login of a new user) or stuck.

**What stood in the way, in this order:**

| Seen | Cause | Change |
|---|---|---|
| launchd panics after 30 s, boot task EndpointSecurity | the task must succeed and needs Apple's kext | in the image, endpointsecurityd is a link to /usr/bin/true |
| securityd, remoted, timed, mDNSResponder killed (EXC_GUARD, flavor 10) | this kernel wants reply ports of a new kind for messages to services; Monterey's programs use ordinary ones | not asked for with `macos12=1` (0021) |
| tccd stops: "confstr failed to get directory"; runningboardd exits with 1 | dirhelper gets no answer to sandbox request 260; it is 261 in XNU 26 | 260 answered like 261 with `macos12=1`. Both programs run since |
| log full of "neither clean nor assertion-less" | Monterey's launchd starts everything in the idle band | not printed with `macos12=1` (0021) |
| WindowServer aborts at its first picture | `WSCompositeDestinationCreateWithIOSurface` refuses the pixel format | `CAEnableIOSurfaceCompression` and `CAEnableFramebufferCompression` off in the global preferences: the next WindowServer drew |

That the refused format was a compressed one is concluded from the last line; the format itself was not read. Both settings were changed together.

New for Monterey in the drivers: the layouts of IOSurface's replies and its calls (PIEMacSurface.cpp), the shorter SwapEnd (PIEMacDisplay.cpp), SkyLight's
addresses (userland/wsnogpu).

**The image tool is ten times faster:** hfsplus did a seek and a read for each step in the catalogue. The volume is now mapped into memory
(build/patches/libdmg-hfsplus-mapped-volume.patch). 172461 files in 3.6 minutes. A small test volume differs from the old tool's in as many bytes as two
runs of the old tool differ from each other (12440); that these are only dates was not checked byte by byte.

**Open:** the wheel after the login. analyticsd stops (libxpc API misuse, `xpc_connection_send_message`). perl is left out of the image and one job asks for it.
**Not repeated with this kernel: XNU 26.5 (shell, launchd, desktop) and the M8 suite.** The drivers were changed for both systems, so that comes before
this kernel goes anywhere near the Pi.

Kernel 659f325d... Not on the Pi.

## 2026-12-27 (night): XNU 12.6's desktop in QEMU

In the emulator only (QEMU raspi4b, 4 GB, `macos12=1 macgfx=1`, drawn by the processor). Nothing of this is on the Pi.

**Seen:** after the login Monterey shows its desktop: menu bar, Dock, Finder with the Applications folder, TextEdit, Calculator and System Preferences,
all at once.

**The grey screen with the wheel** was neither stuck nor an error. It is `UserAccountUpdater 0 12.6 0 21G115 standard notmigrated`, the update that XNU
does for a user it does not know a version for: about 40 plug-ins, of which DockUpdater and WidgetsUpdater took almost two minutes each, waiting for lsd to
index the programs. About 8 minutes at the first login. The versions are then kept in the user's `loginwindow.plist` (BuildVersionStampAsNumber and
others).

**Black patches after the display has slept, and leftovers of old pictures.** WindowServer draws by turns into two buffers, into each only what changed;
PIEMacDisplay copies the changed lines into the other one, and knows up to four buffers for that. After each sleep WindowServer makes two new ones. From the
second sleep on the list is full, and a new buffer took the *last* place: each of the two in use drove out the other, and nothing was copied any more.
Seen in the frame log: known buffers "1 2 39 43", one frame later "1 2 39 44". Now the oldest one goes.
XNU 26.5 never came to that: it goes on with the same two buffers after a sleep (frame log: 1 and 2 before and after two sleeps).

**The pointer** only jumped to the edges. A movement event holds x, y and z as 64-bit floating-point numbers in XNU 26.5, but as 32-bit fixed-point
numbers (16.16) in 12.6. Read the old way, 40.0 to the right is 0 to the right and 16452 down. Keys, buttons and scrolling have the same form in both
(compared with 12.6's IOKit: IOHIDEventCreate... and its table of sizes). PIEMacInput sends the old form with `macos12=1`.

**Also seen:** Finder says at each login that iCloud Drive may not work ("Couldn't communicate with a helper application"). CalendarAgent stops with an
exception of its own in EventKit's birthday listener, analyticsd with a libxpc API misuse; neither is needed for the desktop. The updater ran at the first
two logins and not at the third, because the note was missing after the first session; why is not known. (On the Pi's XNU 26.5 the note of
2026-12-23 is still there.) Until XNU has settled after the login, every reaction takes seconds in the emulator.

**Tests with this kernel** (* = one build earlier, without the change for the pointer and with an extra step for new buffers that turned out not to be
needed and was taken out; the list of buffers is the same)

| Test | Result |
|---|---|
| Monterey: login, Finder, pointer, Calculator (click, menu), System Preferences | works |
| Monterey: typing in TextEdit * | works |
| Monterey: display off and on twice, then unlocked * | buffers "2 38 39 40", then "39 40 44 45", no black, no leftovers |
| M8 suite | 9 + 6 + 6 + 7 checks pass |
| XNU 26.5: launchd, shell | 9/9, 8/8 |
| tests/a72patch | pass |
| XNU 26.5: desktop | a copy of the Pi's system, drawn by the processor: automatic login, wallpaper, Dock, widgets, two display sleeps, unlocking with the keyboard, pointer, Finder's File menu |

**Not tried in Monterey:** network, sound, the GPU. ProjectMalum's Metal plug-in is built for 26.5; on the Pi Monterey would first draw with the processor.

**For the menu in American Pi(e):** both systems use the same kernel and differ only in boot arguments (`rd=`, `macos12=1`).

Kernel 41d79ee9... Not on the Pi.

## 2026-12-27: a menu in American Pi(e) for two systems on one drive

XNU 26.5 and 12.6 run on the same kernel and differ only in boot arguments. So the bundle now can hold a table of systems (name, title, boot
arguments), and American Pi(e) 0.0.2 asks which one to start: on the HDMI screen and the serial console, with a countdown to the default one. Format, keys
and `cmdline.txt` arguments: [bootloader/american-pie/README.md](../bootloader/american-pie/README.md).

**Decisions**

- The bundle's `bootargs` entry stays and holds the default system's arguments. An older American Pi(e) ignores the new entry and starts that system, and so
  does the new one if the table is damaged. Bundles without systems come out byte for byte as before.
- xnu's `PE_parse_boot_argn` takes the first of two arguments with the same name. The firmware's and `cmdline.txt`'s used to come first; a chosen system's
  now come before them, or a `rd=` in `cmdline.txt` would beat the menu.
- The menu never waits for ever, and only known keys count, so an open serial line cannot stop an unattended start. While it waits it renews the watchdog of a
  fallback boot (16 s on the Pi).
- Keys come from the serial console only. A USB keyboard would need drivers for PCIe, xHCI, hubs and HID in the bootloader; QEMU's raspi4b has none of these
  to test with.

**Found on the way**

- Characters that arrive just before the question counted as an answer. Now there must be 0.1 s of silence first.
- The Pi's firmware may set up the UART for output only. Not known, and QEMU does not show it; the bootloader switches the receiver on if it is off.

**Tests in QEMU**

| Test | Result |
|---|---|
| `make test`: table and keys | 35 checks pass |
| `tests/qemu/menu-test.py` | 17 of 17 |
| Pictures: 640x480, 1024x768, 1920x1080, nine systems, after the menu with and without `-v` | right |
| One drive with both systems (`tests/qemu/dual-disk.sh`), no key pressed | after 10 s XNU 26.5 from disk0s1, up to its desktop's Dock |
| The same drive, `2` pressed | XNU 12.6 (21G115) from disk0s2, its shell, login and desktop; so far it had only started from a first partition |
| American Pi(e) 0.0.1 with a bundle that has systems | starts the default one, no menu |
| M1, M3, M7, M8 suite with American Pi(e) 0.0.2 | 4 + 8 + 7, and 9 + 6 + 6 + 7 checks pass |

`dsipanel-test` in `make test` fails ("no pie,id: parsed"), and already did before this change: pieboot accepts a panel without an ID, its test expects a refusal.
Only displays of other boards.

**Not tested:** the real Pi (its counter, its serial input, the watchdog during the menu). Nothing was written to its drive.

## 2026-12-27, 11:00 to 16:00: A Monterey image for the Pi, and the room for it, rehearsed on the PC

The owner's go-ahead: build the image and prepare the drive plan, without writing anything to the Pi. Plan with all steps and ways back: docs/M16-two-systems.md.

**The image** (tests/qemu/mk-mac12-sd.sh, new: `UPDATE`, `ALL`, `IMAGE`)

- Has now what the Pi's 26.5 got on 2026-12-25: Ethernet driver and its job, remote login with the same key, automatic login. **In QEMU, 12.6 loads the driver
  ("result 0x0"), gets its address by DHCP, and `sw_vers` over SSH says 12.6 (21G115)** (raspi4b-20261227T102057Z-23791.log).
- Owners: unpacking made everything root's, as with 26.5. `tools/hfs_owners.py` writes the 93 owners of Apple's image into the catalog.
- **The root folder "/" had no owner** (99; `mkfs.hfsplus` leaves it so). XNU shows such a file as belonging to whoever looks, and treats it so. The same is
  true of the Pi's 26.5. My first repair in the tool did nothing: `/` has no mode either, and then XNU ignores the stored owner (`getbsdattr`, hfs_catalog.c:3862).
  Seen only when the image ran. The tool sets both now, and `/` was the only such entry among 558514. On the Pi, `chown 0:0 /` is part of the plan.
- The first image lacked what had been left out for the emulator: other languages, dictionaries, voices, perl, manual pages; the Pi's 26.5 has all but the last three.
  `ALL=.../full` has them: 435470 files, 20000 MiB, 8.1 GB compressed.
- **The first login does not end within 55 minutes in QEMU, twice.** `sample` names the reason: lsd, `createAndSeedLocalDatabase`, `gatherLocalizedStringsForCFBundle`. It
  registers every program in all 40 languages, for root and again for the user, and the login waits for it. This is what 26.5 did on the real Pi on 2026-12-23
  (more than 32 minutes of a whole core); I had forgotten it. After a session that was cut off, it started from the beginning. So the first start and the first login
  happen on the PC, written into the image: `tests/qemu/mk-mac12-first.sh`, in the -fast QEMU and without a network card (XNU writes down which card is en0; the Pi's
  would become en1). **There the full image shows its desktop after 22 minutes: menu bar, Finder, Dock** (raspi4b-20261227T145222Z-220269.log). The memory guard then ended
  that session before its shutdown. The script's check still said "clean": fsck looks at the structure only. It reads the "unmounted" bit of the volume header now.
- After the cut-off session the journal was replayed at the next start and the volume mounted.
- A mistake of mine: the first build overwrote mac12.img, the base of last night's overlay m1.qcow2, which is lost. Its full copy mac12-used.img is there.

**The drive.** userland/growfs can shrink now (`volume ... shrink`, `table ... split`, `table ... back`); 25 checks on the PC. Rehearsal on a drive image with
the Pi's table, the copy of its system of 2026-12-25 enlarged to the Pi's 110.5 GB, and the kernel the Pi runs:

| Step | Result |
|---|---|
| 2102 test files (0.8 GB) placed behind the cut, up to 91.5 GB | `far`, with `F_LOG2PHYS` |
| File system from 110.5 to 70.5 GB while the desktop runs | 3 min 14 s; "Relocated 76801 blocks from 2 files"; logins over SSH had to wait meanwhile |
| All files before and after, read from outside (`tools/hfs_sums.py`) | 188557 the same, among them all test files; 22 changed, 7 gone, 20 new: logs, settings, caches of the running desktop |
| Table split: entry 4 ends at sector 156207104, entry 3 is the 40.1 GB behind it | written, old sector kept |
| Clean shutdown, `fsck` | extents, catalog and block map in order; the "minor repair" of the volume header is reported for every such image |
| Start from the new table through the new menu | 26.5 from disk0s4 |
| `putimage` over SSH and a pipe, 136 MB into entry 3 of the running 26.5 | written, read back; the same bytes seen from outside. A connection that breaks: "the stream ends too early". A partition in use: refused |
| The whole image as a stream (17.3 GB without its 3.7 GB of zeros), on the PC | the same as the image, byte for byte |
| 12.6 started from entry 3 through the menu, key 2 | root on disk0s3; the partition of 26.5 is not mounted |
| `growfs volume / grow` in the running 12.6 | from 21.0 to 40.1 GB in 4 s |
| 26.5 started again with 12.6 behind it | does not mount it; asked to (`diskutil mount`), it refuses because the journal is not empty, and changes nothing |
| A backup, `tar` through a pipe and SSH | works, keeps owners and flags |
| **The way back**: `make-room.sh ... back`, restart, `growfs volume / grow` | the old table, 26.5 at 105399 MiB again, U2Root mounts and is clean; all 2102 test files and 188353 of 188599 files as before |

**Why `putimage` instead of `gunzip` and `dd`.** The first script used Apple's tools and got nowhere in QEMU, so they were measured on the Pi itself: `gunzip` 5 MB/s,
`shasum -a 256` 10, `openssl dgst -sha256` 1, `cksum` 100. The likely reason: they are built for instructions the Cortex-A72 lacks, which the kernel then has
to stand in for. SHA-256 in plain C, built for the A72, does 76 MB/s there. The network brings 34 MB/s. So the image goes uncompressed, without its zeros.

**Small things the rehearsal showed:** a copy from Windows loses the mark that makes a program executable (both scripts set it now); XNU empties /tmp at every
start, so the tools go to /private/var/root; the memory guard of `run-raspi4b.sh` stopped one session because another project needed the memory, as it should.

**If a new boot file does not start:** config.txt can choose by a wire, `[gpio5=0]` (pins 29 and 30). Rehearsed so far: writing the files. The choice itself is
the firmware's, so only the Pi can show it.

| Other checks | Result |
|---|---|
| `make test` in userland/growfs (table changes against sfdisk, broken input, `putimage` with every kind of broken stream) | 35 of 35 |
| Boot files for both steps written into a FAT32 image with the Pi's own files | right, also when run twice |
| The third menu entry, our own text system from disk0s2, with the current kernel | its prompt |
| Read-only on the Pi: 105399 MiB volume, 23259 in use, only disk0s4 mounted, `/` without an owner, no /etc/fstab | as the plan assumes |

**Not tested:** everything that needs the Pi: keys over its serial line in the menu, the wire on GPIO 5, 12.6 on the hardware and its network there, the new kernel
with the GPU. Nothing was written to the Pi's drive.

## 2027-01-01: M16, steps 0 and 1 on the real Pi: a backup, and a second set of boot files

With the owner's OK for these two steps.

| Step | Result |
|---|---|
| 0: /Users, /Library, /private through a pipe and SSH, `tar` as root | 1.19 GB, 49791 entries, `tar` ended without an error; only sockets are left out. Read again on the PC: whole |
| 0: first 1025 MiB of the drive (table and boot partition) | 1.07 GB; all five boot files that steps 1 and 5 replace are the expected ones |
| 1: `put-files.sh`, check only | three files as expected, nothing written |
| 1: `put-files.sh write` | american-pie-m13.bin (now loader 0.0.1 of today), xnu-u3-prev.bundle (now the bundle of 2026-12-26), then config.txt; each read back |
| The partition read again and looked at with other tools (`check.py`, mtools) | tables and chains right; exactly these three of 23 files differ, the first MiB with the partition table does not |

The backup holds private files and is on the owner's PC only, outside the repository.

**Restart without the wire** (the owner's OK, tests/hw/logs/m16-restart-nowire-20270101.log): loader 0.0.1, kernel, 26.5 from disk0s4, SSH one minute after the kernel's
start. So the firmware accepts the new config.txt. applekeystored, kmutil and analyticsd die at the start, as before.

**Not shown by this:** which of the two sections the firmware took. Both sets of files are equal now, and the firmware says nothing on the serial line. Prepared for the
test with the wire: one more line in config.txt, `uart_2ndstage=1`, which should make it write down the files that it loads (Raspberry Pi's documentation: "enable debug logging to the UART").

**That line is on the Pi now** (the owner's OK; put-files.sh: config.txt 4e8ddd83..., read back). Then shut down with `shutdown -h now`: / unmounted, "CPU halted". The next start is the test
with the wire, and also the first with this line: no start with it has been seen yet.

**Start with the wire between pins 29 and 30** (tests/hw/logs/live-20270101T150051.log, 16:07). The firmware's own lines, which `uart_2ndstage=1` brought:

    brfs: File read: /mfs/sd/xnu-u3-prev.bundle
    Loaded 'xnu-u3-prev.bundle' to 0x0 size 0x15f8000
    Loaded 'american-pie-m13.bin' to 0x200000 size 0x31a38

So `[gpio5=0]` works as documented, and the second set of files starts: 26.5 from disk0s4, Ethernet 1000 Mb/s, SSH. The way back for step 5 is there.

**Still open:** the restart without the wire was before the line `uart_2ndstage=1`. That the firmware takes american-pie.bin without the wire is expected, and has not been read on the
serial line yet; the next start without the wire shows it.

**Step 2 on the Pi: 26.5's file system is 70.5 GB long** (the owner's OK; started from the second set of boot files, nobody logged in on the screen).

| Check | Result |
|---|---|
| Files with blocks behind the cut, before (`userland/growfs/beyond.pl`, F_LOG2PHYS_EXT over all 157845 files, 3 minutes) | 89, up to 87.5 GB: caches, a few databases |
| `make-room.sh 67200 3 shrink` | 45 s; the kernel: "Relocated 954 blocks from 89 files", 17203200 blocks; 46.3 GB free |
| `cksum` of 2120 files before and after (the 89, /Users, settings; the cache emptied with `purge` in between) | all 2120 the same |
| The 89 files afterwards | none behind the cut |
| `chown 0:0 /` | done, mode 0755 as before |

`purge` holds the Pi up for some seconds, and a login over SSH timed out meanwhile. Not done: a comparison of all files of the system (about 130 files a second on this
drive, so more than 20 minutes each way), and `fsck_hfs`, which must not run on the mounted system. The partition is still 110.5 GB long; the table has not been touched.

**Step 3 on the Pi: the new partition table** (the owner's OK, tests/hw/logs/live-20270101T152654.log).

- Before: the first sector on the Pi was the one in the backup. `make-room.sh 67200 3 split`: 12 bytes of it changed, the numbers are those of the rehearsal (entry 4 ends at sector
  156207104, entry 3 is the 40.1 GB behind it). Old and new sector are kept next to the backup on the PC; the old one also as /private/var/root/mbr-one-system.
- /etc/fstab did not exist; it has one line now: `LABEL=Monterey none hfs ro,noauto`.
- After the restart: 26.5 from disk0s4, partition and file system both 70.5 GB; disk0s3 40054554624 bytes, mounted by nothing; WindowServer draws with the GPU; SSH about two
  and a half minutes after the command. The wire was still in place, so this was the second set of boot files again.

**Monterey's first login on the PC** (`tests/qemu/mk-mac12-first.sh`, raspi4b-20270101T150150Z-31749.log): desktop after 27 minutes, lsd and the icon programs idle after 33, then
`shutdown -h now`, "CPU halted", the volume is clean. The try before it was ended by the memory guard (1775 MB left).

- **A mistake in the script:** it did not set `INPUT_END='CPU halted'`, so run-raspi4b.sh would have ended QEMU one second after the shutdown command: the trap noted under U3, again. This run was
  saved by stopping the process that feeds the input while the guest shut down. Fixed.
- **A mistake in reading:** the first "LOGIN DONE" in the log was the echo of the typed command, 30 minutes before the real one.

The finished image as a stream: 17714405632 bytes, sha256 278e506f..., written into a partition of the Pi's size on the PC and compared: the same as the image, byte for byte. Started once more
from a snapshot (raspi4b-20270101T153622Z-59684.log): the desktop was there after about 6 minutes. In both runs Finder says that iCloud Drive may not work (no network in this QEMU).

**Step 4 on the Pi: Monterey is in entry 3** (the owner's OK). `putimage disk0s3 write` while 26.5 ran: 21.0 GB written, 3.3 of them zeros, sent in 26 minutes; read back in 20, the same.

**Step 5 on the Pi: the files are written, not started yet** (the owner's OK). `put-files.sh write` in 2-menu: xnu-u3.bundle 5602124a... (kernel 41d79ee9, three systems), american-pie.bin
c7ae19e7... (0.0.2, with the menu), both read back. config.txt and the second set of files read once more: unchanged. Then "CPU halted". The wire has to come off before the next start.

**First start with the menu on the Pi** (without the wire, tests/hw/logs/live-20270101T163843.log). The firmware loads xnu-u3.bundle and american-pie.bin, so `[gpio5=1]` is taken without the
wire: the open point from above is settled. The menu shows its three systems, counts down and starts 26.5; the new kernel comes up, WindowServer draws with the GPU, Ethernet and SSH work.

**Three starts, not one.** The first broke off right after the menu's "in 10 s", the second after the loader's line "4 CPU(s), timebase", and each time the firmware began again. The third went
through. Not explained. The loader arms no watchdog without `pieboot.fallback`, and a hang alone does not restart a Pi, so the supply of power (the plug was being put in) is the likely cause, not
a proven one. To watch at the next starts.

**Step 6: XNU 12.6 runs on the Pi** (the owner's OK, tests/hw/logs/m16-monterey-first-20270101.log).

| What | Result |
|---|---|
| Menu, key `2` over the serial line | taken at once; root on disk0s3; one start, no reset |
| Desktop | WindowServer, Dock, Finder within two minutes of the start; drawn by the processor (`macgpu=0`) |
| Hardware | 8 GB, 4 processors, Ethernet 1000 Mb/s, https 200 |
| `growfs volume / grow` while it ran | 21.0 to 40.1 GB, 22.3 GB free |
| 26.5's volume, its header read from 12.6 | "unmounted" bit set, not mounted |
| Died | CalendarAgent, 5 times (also in QEMU) |

**The network came only after five minutes.** `networksetup -detectnewhardware`, which pie-netservice calls, stood in `__wait_for_IOKit_to_quiesce`. Apple's source (configd-1163.140.3, ifnamer.c): configd
names a *new* interface only when IOKit is quiet, or after 300 s without an IONetworkStack object, which our IONetworkingFamily does not make. IOKit does not get quiet here: `ioreg` shows "busy 1" on the
platform device itself, from the start on. After 300 s (`*TIMEOUT*` in `Plugin:InterfaceNamer`) both cards came up. An interface that is in configd's list already does not wait (ifnamer.c:3202),
so the next start should be quick. Not tested yet. Open: what keeps the platform device busy.

Not checked: what the HDMI screen shows (the capture over SSH has the menu bar and the wallpaper, no Dock), keyboard and mouse, sound.

**12.6 started a second time on the Pi** (the owner's OK, tests/hw/logs/m16-monterey-second-20270101.log): key `2` at 18:02:11, Ethernet link at 18:03:09, SSH at 18:03:15. So the five minutes were
only the first start's, as read from ifnamer.c: en0 is in configd's list now. One start, no reset.

**Open: the clock of 12.6 is five days behind** (27 December, the time of its last shutdown; the Pi has no clock of its own). `timed` runs and "Network Time" is on, but `systemsetup -getnetworktimeserver`
says "(null)". `sntp time.apple.com` gets an answer: +454864 s. To try: name the server with `systemsetup -setnetworktimeserver`.

**The clock is right, for now** (the owner's OK): `systemsetup -setnetworktimeserver time.apple.com` wrote /etc/ntp.conf, which did not exist, but the clock stayed. timed's log: "We want time and don't have
network! Keeping timed alive until network comes up", then "Could not SCNetworkReachabilitySetDispatchQueue ... Invalid argument": it starts before the Ethernet driver is loaded and seems to miss its arrival.
`sntp -sS time.apple.com` set the clock once (1 January, 09:07 PST). Not known: whether timed sets it by itself at the next start, now that the server is named.

The time zone of 12.6 is the owner's now (`systemsetup -settimezone`, the owner's OK); it was US/Pacific, as in 26.5.

## 2027-01-01, evening: Metal on the Pi's GPU in XNU 12.6

The owner wants 12.6 drawn by the GPU as well. ProjectMalum's plug-in is written for XNU 27 and ran here in 26.5. What 12.6 lacks was compared on the PC before anything ran:

| Compared | Result |
|---|---|
| 371 functions that the plug-in takes from Apple's libraries | 2 are missing in 12.6, both of libc++ (`__hash_memory`, `__libcpp_verbose_abort`): now the plug-in's own, graphics/metal/libcxx12.c |
| What QuartzCore, SkyLight and CoreDisplay of 12.6 ask a driver's objects for | `_MTLDevice` has all that is asked of the device; a texture, a sampler, a depth state and the compiler lacked seven small methods: graphics/metal/0009-macos-12.patch |
| The shaders of QuartzCore, SkyLight and CoreDisplay of 12.6, compiled for V3D 4.2 (`graphics/build.sh air`) | 173 of 177; the other 4 read a second target that the survey does not give them |
| Kernel, `wsnogpu` | know 12.6 already |

My first list of missing methods was too long: selectors in 12.6's method lists count from a common start (the "magic" selector), which my reader took wrongly.

**On the Pi, in 12.6, from /tmp as root** (one file for both systems, ece4af0c...): queue, grid_size, mip_views, readers, pressure, reuse (488 checks), stray (16), behind (102), labels (55), picture pass. `arithmetic` fails as in 26.5: V3D 4.2
lacks instructions it needs. The picture of `picture.m` (the build before, 4ea9a390...) against the one from 26.5: 3 of 921600 pixels differ, by 1 of 255.

**Two aborts in `pressure`** (explained in the last section) in its first two runs (4ea9a390...): malloc found "Incorrect checksum for freed object ... Corrupt value: 0x0" while shaders were compiled. Not seen again: 75 runs of `pressure` since then, alone, in parallel,
with an empty and with no shader cache, with a new copy of the plug-in each time, 28 of them with malloc's checks on. On the PC, the same shader and QuartzCore's 119 through the compiler with AddressSanitizer: nothing; `pressure` with ThreadSanitizer: one
race, in `v3d_qpu_instr_pack`, on a global variable, not on the heap. So the cause is not known, and it may also be in the kernel or in 12.6's malloc.

**The screen went dark** while this ran: 12.6 had put the display to sleep after 10 minutes (`pmset -g log`). `caffeinate -u` woke it.

Both build steps were repaired on the way: `graphics/build.sh air` did not copy a folder that ProjectMalum has added since.

Not done yet: the plug-in is not installed in 12.6, WindowServer still draws with the processor there. `macgpu=0` in the menu's line for 12.6 has no effect: cmdline.txt comes after it and says `macgpu=1`. So 12.6 would draw with the GPU as soon as the plug-in is there.

## 2027-01-01, night: the GPU draws in 12.6, and the desktop falls after 15 seconds

With the owner's OK the plug-in (ece4af0c...) went into 12.6's /System/Library/Extensions; `device` there: "Metal knows 1 GPUs". Then a restart into 12.6 (recording: tests/hw/logs/m16-monterey-gpu-20270101.log, not in the repo):

- "WindowServer's start 1: it draws with the GPU". The login screen and the first pictures of the desktop were drawn without a failed job; Finder and Dock ran.
- About 15 seconds after its first picture WindowServer ended with signal 6 and XNU went back to the login screen; no second automatic login. I set `kern.macgpu=0`, so that the next WindowServer draws with the processor.

**Cause:** for an effect of the desktop's window SkyLight runs one of Apple's ready filters (MetalPerformanceShaders), which sums up rows and columns of a picture. Its program was refused: "unsupported constant of type i2". A filter whose
program does not compile makes XNU call abort(). Apple's compiler shrinks what a `switch` looks at to the bits that matter: 2, 13, 14, 15 or 31 bits; the translator knows 8, 16, 32 and 64. My check on the PC the same evening did not find it, because
it had only the shaders of QuartzCore, SkyLight and CoreDisplay, not those of this library.

**Fix:** graphics/air/0002-odd-switches.patch widens such switches before the translation, and knows `thread_execution_width`, an older name for the SIMD width. Programs that compile for V3D 4.2, before and after:

| Library of 12.6 | Before | After |
|---|---|---|
| MPSImage | 1761 of 1824 | 1809 |
| MPSCore | 24 of 56 | 52 |
| MPSMatrix | 131 of 159 | 134 |

SkyLight names three of these filters (the sum, the blur, a measurement of the screen), QuartzCore two of them; the programs of the sum and of the measurement compile now.

**New test, tests/metal/filters.m:** the sum and the blur against what the CPU computes. In 12.6 on the Pi, from /tmp: with the installed plug-in it ends with the same message as WindowServer; with the new one (7bd0ad4b...) 24 of 24 cases pass,
and the other tests give the same results as before. My first version of the test called a fine blur wrong: Apple's weights are the curve's area over each pixel, not its height in the middle.
The measurement of the screen was not run.

**A limit found on the way:** Apple's blur of a picture in 32-bit floats comes out moved by 1 to 6 pixels. The GPU cannot take a mean between pixels of that format (the plug-in says so in `supports32BitFloatFiltering`), and in half floats the same blur is right.
The pictures that WindowServer gave to the filter here had 8 bits.

**Clock:** the named time server did not help at this start: 12.6 began with 27 December again.

Not done yet: the new plug-in is not installed; no start of the desktop with it.

## 2027-01-01, night: 12.6 stays up with the GPU

The new plug-in (7bd0ad4b...) replaced the old one in 12.6 with the owner's OK, then a restart into 12.6 (recording: tests/hw/logs/m16-monterey-gpu2-20270101.log, not in the repo).

| Checked | Result |
|---|---|
| WindowServer | its first start, drawn by the GPU, still running after 10 minutes; before, it fell after 15 seconds |
| The filter that had failed | its library was loaded at 11:42:53 (the Pi's clock), no message after it |
| The plug-in's messages since the start | no program refused, no failed job |
| `screencapture` of the desktop, against the one drawn by the processor in the start before | 0 of 2073600 pixels differ. Through SSH it shows only the desktop picture and the menus, not the windows of other programs |
| `kern.piescreen`, what really goes to the screen | the lock screen, complete: text with shadows, round picture, translucent field, pointer |

**The unlocked desktop** (`kern.piescreen`, 20 minutes after the start, after the owner had typed the password at the Pi): desktop picture, menus with the clock, Dock with all its icons and the pointer, all complete. Still WindowServer's first
start. Keyboard and mouse work. Calendar's icon in the Dock has no date on it.

**A black screen, explained** (loginwindow's messages): 12.6 was locked when it was restarted. It remembers that and locks again right after the automatic login; at the lock screen it turns the display off after 30 seconds without a key or the mouse. The desktop
counts on 10 minutes before that. This is probably also what the owner saw earlier in the evening.

**What wakes the display at the lock screen** (`pmset -g log`): the owner's key did, at once ("Pi 4 USB keyboard", then "Display is turned on"). Moving the mouse did not, twice, with `kern.macinput`. The event reaches WindowServer, but its
"UserIsActive" from the movement before is still valid then. That the one is the reason for the other is a guess. A mouse button was not tried.

During the first two minutes the load goes up to 36: WindowServer compiles its programs and XNU starts all its widgets. `screencapture` and SSH can fail then.

CalendarAgent still ends with signal 6 again and again, as without the GPU.

**Does the GPU really do it?** The owner asked. New: tests/metal/gpuload.m reads the kernel's count of finished jobs. In 12.6, 25 minutes after the start, at the desktop:

| Measured | Result |
|---|---|
| Jobs since the start | 27232 render, 14 compute, 22950 copy; 0 failed |
| Nothing moves on the screen | 0 jobs, WindowServer 0 % of a processor |
| `anim big` | about 63 render and 33 copy jobs per second, about 29 frames per second, WindowServer 65 % of one of four processors |
| `anim glass` | 59 render and 29 copy jobs per second, WindowServer 59 % |
| Files that WindowServer has open | the plug-in, and the compiled shaders of QuartzCore, SkyLight and MPSImage |
| `device` as root / as the user `pi` | "Metal knows 1 GPUs" / "Metal knows 0 GPUs" |

So the desktop is drawn through Metal by the GPU, but the user's own programs get no Metal: `macgpu=1` lets only root and WindowServer in, because all programs share one address space of the GPU. There is no number from the processor to compare with in 12.6.

**Metal for every program in 12.6** (`sysctl kern.macgpu=2`, with the owner's OK, until the next restart; nothing written to the drive). As the user `pi`: `device`, `queue`, `readers`, `behind` 102, `stray` 16, `filters` 24 pass. New: tests/metal/window.m, a program that draws into its own window (CAMetalLayer), as games do. Seen on the real screen: five cubes, right; 666 pictures in 18 s, about 39 per second, 0 failed; WindowServer 71 % and the program 14 % of one processor.

**Safari 15 with Metal:** its page processes open the GPU, example.com is shown. get.webgl.org says that WebGL works, and the GPU gets 150 render jobs per second, but the cube is not to be seen: open. A page of my own that also copies a WebGL picture into a 2D canvas stops there: that needs Safari's separate graphics process, which answers later than Safari's limit of 3 seconds and is ended by it ("became unresponsive, terminating it"), as in 26.5 before.

**"The system looks like a virtual machine without acceleration"** (the owner). True for the look: Dock, menu bar and windows are plain grey. Cause: `reduceTransparency` and `reduceMotion`, which tests/qemu/mk-mac12-sd.sh put into the image when the processor did all the drawing, for the user and for the whole system. XNU itself counts the display as accelerated (`CGDisplayUsesOpenGLAcceleration` is 1). Changed later, see the last section.

**Also seen** (explained in the last section): in System Preferences, General, the switched-on boxes and round buttons and the blue arrows of the menus are missing; those that are switched off are there.

## 2027-01-01, late: 12.6 with all its effects; an error in Apple's malloc; WebGL's missing cube

**Transparency and animations are on.** The owner wanted them. `reduceTransparency` and `reduceMotion` are 0 now, for the user and for the system. Seen on the real screen: menu bar, Dock and the sidebar of Finder let the picture behind them through.

**The missing ticks:** Monterey draws everything that has the accent colour (ticks, round buttons, the arrows of menus, sliders) through Metal in the program itself, and draws nothing when there is no GPU for it. With `kern.macgpu=2` they are
there, in programs started after that; seen in a window of my own and in System Preferences. So with `macos12=1` the kernel takes `macgpu=1` as 2 from now on. The price is the known one: all programs share one address space of the GPU.

**WindowServer ended with signal 6** at 12:30:36 (the Pi's clock) and took the owner's session with it: "Incorrect checksum for freed object ... Corrupt value: 0x0", the message of the two aborts in `pressure`. Cause, from Apple's published source:

- libmalloc-374 (XNU 12), `small_free_scan_madvise_free`: free memory is counted in pages of the kernel (`vm_kernel_page_shift`) and the count turned into addresses with pages of the program (`vm_page_quanta_shift`). On a Mac both are 16 KiB. Here
  the kernel has 4 KiB and programs 16 KiB, so the memory given back starts up to four times too far up, where there is live data.
- A page given back keeps its content until memory runs short, so this would be rare. But a development kernel empties every second one at once (`vm.madvise_free_debug_sometimes`), to find such errors.
- libmalloc-792 (XNU 26) has it right.

New: tests/hw/mallocs.c, threads that take and give back blocks. On the Pi with the aid on 7 of 9 runs abort, with it off 0 of 6. Fix: xnu/patches/0022. With `macos12=1` the request (MADV_FREE_REUSABLE) does nothing; and the aid is off on this board.

**WebGL's missing cube is a fault of the GPU.** A test page with 15 pictures: right without the depth test, with it only 4096 of 9600 pixels or none. A small program that uses Apple's own WebGL library (ANGLE) and prints its calls shows the same and why:
each picture clears depth and keeps stencil. V3D 4.2 can lose such a clear; Broadcom's number for it is GFXH-1461, and Mesa clears by drawing then. ProjectMalum's plug-in is made for the Pi 5, which does not have the fault. Fix: the job loads both, the
"cleared" one from memory filled with its value (graphics/v3d/0004, graphics/metal/runtime/0002). Also new: depth buffers of 16 bits, which WebGL 1 pages ask for (graphics/metal/0010).

| On the Pi, as root, from /tmp | Installed plug-in (7bd0ad4b...) | New one (d365a954...) |
|---|---|---|
| tests/metal/depth.m (new) | 10 of 34 cases wrong | all 34 right |
| Apple's WebGL library, triangle with depth | 0 of 9600 pixels | 9600 |
| device, queue, readers, behind, stray, filters, labels, reuse, picture, grid_size, mip_views | pass | pass |
| `arithmetic`, `capabilities` | fail | fail the same way |

Not done yet: the new plug-in is not installed, so Safari itself has not shown the cube. Safari's own graphics process is still too slow (2D canvases).

**The new kernel in the emulator** (dfce40e4..., with 0022; before it 41d79ee9...):

| QEMU raspi4b | Kernel before | New kernel |
|---|---|---|
| The four base checks (M8rw, M8a, M8b, M8c) | | all pass |
| 12.6: `vm.madvise_free_debug_sometimes` at the start | 1 | 0 |
| 12.6: `mallocs 2 4`, as the kernel starts | 2 of 6 abort | 0 of 6 |
| 12.6: the same after switching the aid on | 1 of 6 aborts | 0 of 6 |
| 12.6, single-user, aid on, one kernel after the other | 3 of 30 abort | 0 of 30 |
| 12.6 with `macgpu=1`, single-user, device tree with the GPU: `kern.macgpu` | | 2 |
| 12.6 to the desktop, drawn by the processor | | WindowServer, Dock and Finder run, the Dock is drawn; the run ended before the desktop picture was there |

Together 6 of 42 runs abort with the kernel before and 0 of 42 with the new one. The emulator shows the error much more rarely than the Pi (7 of 9), so the test has to be repeated there. 26.5 starts with the new kernel as far as
the shell and WindowServer's first pictures; the run ended after 9 1/2 minutes, before the desktop. The Pi still has the kernel before.

## 2027-01-01, night: kernel and plug-in installed on the Pi; WebGL works in Safari

With the owner's OK: `xnu-u3.bundle` 6509ba6a... on the boot partition (5602124a... with only the kernel exchanged, dfce40e4...), the Metal plug-in d365a954... in 12.6,
window animations on for the whole system. All read back.

**The serial line is silent from the Pi to the PC** since 22:21, long before the new kernel; typing towards the Pi still works. Probably the wire from pin 8. So the menu was not seen, no key was sent, and the Pi started 26.5 by itself. That showed two things
that were open: 26.5 starts from the menu after 12.6, and it runs on the new kernel (WindowServer on the GPU at the login screen after two minutes, no new crash reports). For the second restart the key 2 was sent every 0.7 s without seeing the menu: 12.6 started.

| 12.6 on the Pi, new kernel and plug-in | Before | Now |
|---|---|---|
| `kern.macgpu` after the start, with `macgpu=1` in cmdline.txt | 1 | 2 |
| tests/hw/mallocs.c with the aid on | 7 of 9 runs abort | 0 of 12 |
| tests/metal/depth.m | 10 of 34 wrong | 34 right |
| device, queue, reuse, picture, mip_views, stray | pass | pass |
| Apple's WebGL library, triangle with depth | 0 of 9600 pixels | 9600 |
| Safari, page with 15 WebGL pictures | those with depth wrong | all 15 right, also on the screen |
| Safari, spinning cube of 640 x 480 | | 11, 16, 19 frames/s in the first 12 s, after a reload 29 to 33, no WebGL error |

The cube was measured while the owner was using the Mac (Activity Monitor open) and the system was still busy from the login. Its own picture was not photographed: a window was in front.

Open:

- Safari reloaded the page of the cube once ("a problem occurred"), no crash report. Cause not looked into.
- Activity Monitor says 32 GB. `hw.memsize` is right (8 GB); the kernel counts pages of 4 KiB and the program takes them for 16 KiB, so all its sizes of the whole system are four times too large.
- Activity Monitor says 0 % GPU for every program: PIEV3D does not report use per program.
- WindowServer uses 60 to 70 % of one processor while the cube spins. Safari's graphics process (2D canvases) is as slow as before.

## 2027-01-01, night, to 01-02: keys for the boot menu; why Monterey's desktop is slow

The owner asked for everything to work at 100 % and for the keyboard to choose the system. Two parts: a USB keyboard in American Pi(e)'s menu,
and the speed of 12.6's desktop.

**American Pi(e) 0.0.3, keyboard.** New `usbkbd.c`: the Pi's PCIe bridge, the VL805's firmware (asked for over the mailbox), xHCI, hubs inside
hubs, keyboards in their boot protocol. It is only used when there is a question to answer, every wait has an end, and the bridge is back in
reset before the kernel starts. What it found is in the boot-args (`pieboot.usbkbd=ok,1,4`), because nobody can read the menu's serial output
at the moment. `tests/qemu/usbkbd-test.py`: 15 of 15 on QEMU's "virt" board. `menu-test.py`: 17 of 17. **Not covered by QEMU:** the Pi's own
bridge, the VL805, and a low speed keyboard behind a high speed hub, which is what the owner has.

**What slows the desktop down,** measured on the Pi with the kernel of yesterday (dfce40e4...), 20 minutes after the start:

| Traps into the kernel, since the start | Number | Why |
|---|---|---|
| atomic instructions | 503 million | not one was replaced in 12.6 ("stubs 0") |
| pointer authentication in programs' own files | 290 million | only the shared cache is patched; dyld is a file of its own |
| AES and SHA | 260 million | the A72 of the Pi lacks them |

At rest there were still 125,000 traps a second. While Finder and two others were busy, 71 % of the busy time was spent below the kernel's
entry for such traps.

**Why no atomics were replaced in 12.6:** the code that replaces one needs some free room near it. 26.5's shared cache has it behind each
library's code. 12.6's cache gives library sizes rounded to pages, so there is none behind; it is in front, between the load commands and the
first section: 2274 libraries, 12.3 MB, all zero.

**Changes in the kernel** (patch 0023, and in 0003, 0013, 0018):

1. Room in front of a library's code is used too.
2. `a72_fast.s`: a short way for RETAB, BLRAA, PACIA ... in programs' own files. It needs five registers and no switch to the kernel's stack.
3. `a72_run.c`: after an AES or SHA instruction the kernel goes on through the loop that it is in, instead of returning and being called again.
4. Programs are told that pages are 16 KB, and the page counts are divided accordingly. Activity Monitor multiplied 4 KB pages by 16 KB: 32 GB.

Two mistakes found by testing, before anything was on the Pi:

- The short way knew only the largest of the kernel's maps of the memory. In QEMU dyld was in the other one, and the counters stayed at 0. On the
  Pi with 8 GB (three pieces of RAM) about half of all pages would have been missed without any sign of it. It now has the four largest.
- The bundle for the regression suite had lost its RAM disk, because the script that exchanges the kernel did not know that entry. The suite
  failed with "md0 has not been configured", which has nothing to do with the kernel. The script now stops at entries that it does not know.

**12.6 in QEMU, single user, processor without AES and SHA, old and new kernel at the same time on the same PC:**

| | dfce40e4 (on the Pi) | new |
|---|---|---|
| Apple's self-test of the crypto library (`cc_fips_test`) | passes, 33.7 s | passes, 6.7 s |
| traps for AES and SHA in it | 1,695,000 | 19,800, with 2,959,000 instructions done after the first |
| atomics that trapped after it | 233,583 | 0 |
| returns in programs' own files | each trap the long way | 1,800,023 of 2,249,894 the short way |

(The two columns are not from the same minute: the new one ran when only one of the two was left, so the times are not a fair comparison. The counts are.)

**The regression suite with the new kernel:** M8a 9, M8rw 6, M8b 6, M8c 7, all pass. 288 instruction tests acf7b43e7f504cfe, the same as the reference, with
`a72_patch` 0, 1, 2 and with the two new ways off. `pairtest` lives with `a72_patch=2` and dies with 0 and 1, as it did before. `tests/a72run`: 1500 random
programs, 0 bad. `tests/a72stub`: pass.

### The display reads WindowServer's own buffers

Planned on 2026-12-26 ("Next"), written now. In 12.6 WindowServer's full-screen buffers are BGRA with the row length of the display (seen in QEMU, `format 0x42475241`).
With `macflip=1` they are allocated in American Pi(e)'s 96 MB, never cached. A swap then only puts the other address into the display's list, when the GPU is done.
Before the GPU draws into a buffer again it waits until the display has left it.

`tests/scanout` now has a WindowServer with such buffers. It found a mistake at once: when WindowServer is a picture ahead of the GPU, the waiting picture was dropped
and the next one was drawn into the buffer on the screen. Waiting pictures are a queue now, as long as the GPU's. 25,782 pictures of this kind, none seen half drawn;
with the waiting taken out (`run.sh x`) the test fails, as it has to.

### Programs without entitlements

`SafariBookmarksSyncAgent` ends with an exception of CloudKit again and again (108 starts in an hour on the Pi). Started by hand, it says why: its entitlements cannot
be read, error 85. Asking the kernel about all 168 running programs (`csops`) showed two faults of this port:

1. **No program of 12.6 has any entitlements,** Finder included. XNU 12's Security asks for them as XML; XNU leaves that answer to AppleMobileFileIntegrity, which
   does not exist here. XNU 26 asks for the DER form, which XNU answers itself. New: patch 0024, `pie_entitlements=0` switches it off.
2. **Safari.app and /Library/Apple do not count as system programs,** because the image builder did not set the protection flag there. Apple's own list
   (`/System/Library/Sandbox/rootless.conf`) names both. `tools/hfs_restrict.py` corrected; on an installed system `chflags -R restricted` does it.

Whose signature counts has not changed: files of root's with that flag.

In single-user 12.6 (QEMU): before, the agent has the flags 00002001 and asking for its entitlements gives error 85; with the new kernel and after `chflags` the
flags are 24002001 and it gets 1947 bytes. launchd gets 798 (before: none).

**CalendarAgent,** the only other service of the session that ends with signal 6, most likely has the same cause. Its log on the Pi: a request to the privacy service
(TCC), then `Access to this event store is unauthorized`, then an exception because it goes on with nothing. It has the entitlements for that access, and the
privacy service could not see them. To be confirmed on the Pi with the new kernel.

### On the Pi: the menu did not see the keyboard (0.0.3)

Loader 0.0.3 and kernel 19a562fa... were written to the boot partition (the owner's OK) after the last runs in QEMU: M8a 9, M8rw 6, M8b 6, M8c 7; 12.6 drawn by the (dry) GPU from
the start through the login to Dock and Finder, CalendarAgent running and no program dead (raspi4b-20270101T234027Z-270241.log); 26.5 twice to the login window.
In the first of those two opendirectoryd died once and was started again, as in single runs before.

The Pi started 26.5: no key had arrived. `kern.bootargs` says `pieboot.usbkbd=controller,0,0`: the PCIe link was up, the USB chip did not answer.
The VL805 has no firmware after a reset. The Pi's firmware loads it when it is asked through the mailbox, and **the loader had not opened the mailbox:** it does so when it
needs a screen, and on the Pi the screen is described in the device tree already (1920x1080, although the bundle asks for 1280x720). QEMU has no such description, and no VL805.

0.0.4 opens the mailbox itself and says in `pieboot.usbkbd=` which step failed: link, controller, registers, mailbox, firmware, start. New: `tests/usbkbd`, a model of the
bridge and of the VL805 on the PC. 0.0.3 fails on it with the same `controller,0,0`, 0.0.4 passes. `usbkbd-test.py` 15 of 15, `menu-test.py` 17 of 17.

### On the Pi: the menu sees the keyboard (0.0.4); 26.5 with its glass look

Written with the owner's OK: loader 0.0.4 (dd6dec18...), and in 26.5 the Metal plug-in d365a954... with `Solarium.Enabled` true, `reduceTransparency` and `reduceMotion` off.
Before that the same 26.5 reached Dock, Control Center, Finder and Calculator in QEMU (dry GPU, raspi4b-20270102T000516Z-279127.log).

- `pieboot.usbkbd=ok,1,3`: the controller works, one keyboard, three devices. 26.5 was started. Whether by key 1 or by the countdown, `kern.bootargs` does not tell.
- WindowServer started once and draws with the GPU. `kern.piescreen` shows the login screen complete, the clock with glass edges. Its digits are dark; not known whether that is right.
- WindowServer's log has one graphics failure: "Metal failed to load binary archive". No refused shader in the lines looked at.
- applekeystored, kmutil and analyticsd died at the start, as before.
- The plug-in's tests on the Pi in 26.5: 12 of 14 pass; `arithmetic` and `capabilities` fail as in 12.6.

**Not seen yet:** the desktop with glass after the login, its speed, 12.6 with this kernel on the Pi, the direct display on the Pi.


### Sound, Bluetooth, a Wi-Fi menu: in QEMU (2027-01-02)

New: `kexts/PIEAudio` (headphone jack), `PIEAudio.driver` for XNU's sound server, `kexts/PIEBluetooth` with `pie-bluetooth`, `Pi Wi-Fi.app` with its helper,
and an installer for a system that runs. How they work: [M17](M17-sound-bluetooth.md). Nothing of this has been on the Pi yet.

Single-user 12.6, raspi4b-20270102T015452Z-298331.log:

- The sound driver runs "dry" (no PWM block): 48003.07 Hz, one turn of the ring 341.311 ms; position against calculation after 14 s: 0 to 307 us, a step is 333 us.
  `pie-beep` plays 3 s of 1000 Hz with no piece late; a second program that listens to the ring finds 1000 Hz.
- The Bluetooth port against the pretended chip (`tests/bluetooth/chip.py`): 10 commands in two runs, 59 bytes sent, 582 received, 43 interrupts, no overrun. 115,131 baud instead of 115,200.

Three mistakes found there, none of which reached the Pi:

- Both drivers named `com.apple.kpi.private` as a dependency. The kernel allows that to Apple's kexts only (0xdc00800e).
- The whole emulator stood still when the sound driver started. Its PWM registers keep what is written, so the driver took it for the real block and started a DMA
  transfer that starts itself again; QEMU's model works through such a chain without an end. Now the block's queue is asked ("empty", then "not empty").
- As a boot job the start script got 2 s of processor time in several minutes while the desktop was loading. The jobs have `ProcessType` Interactive now.

### Sound and Bluetooth with XNU's own services (2027-01-02, QEMU)

Sound: `coreaudiod` of 12.6 loads `PIEAudio.driver` and plays through it (raspi4b-20270102T155706Z-29385.log). The ring is silent at rest.

Bluetooth: `bluetoothd` of 12.6 now works with the (pretended) chip by itself, and the system's report says "State: On, Transport: UART" with the chip's
address. What it took, in this order:

1. A service named `IOBluetoothHCIController` (`PIEBluetoothHCI.cpp`). Without it `bluetoothd` waits for ever.
2. A longer answer of the pretended chip to `fc79`: six bytes. With fewer the program ended with an assertion.
3. A sign of life. Every two minutes `bluetoothd` ended with code 0 and came back: it wants message number 7 at least every 120 s. With one every 20 s it
   ran for 20 minutes, until the end of the test, with 48 s of processor time.
4. The chip's number. All 40 commands of the setup passed, then the chip was switched off ("Unable to get ... chipset ID"): 107 is not in the list of
   `bluetoothd`. `PIEBluetooth` now hands on 63 instead. The pretended chip refuses the maker's commands that Linux does not use: three of them come, and
   `bluetoothd` goes on without.

Keys and movement: `tests/bluetooth/keyboard.c` takes the place of `bluetoothd` and a keyboard. "hello from bluetooth 123", typed by it, stood in TextEdit,
complete and in order, and the pointer moved.

**Not known from this:** whether the real chip accepts the same commands, and everything about radio: finding, pairing, connecting.

Two traps of our own build: a patch file that is 1 s "in the future" for WSL made `make` put all patches onto the kernel a second time. Now a patch is only
applied when all of it fits, and the mark of the last run is newer than every patch. The unchanged kernel came out identical to the byte afterwards.

The kernel of these runs (9ccc3949...) also starts 26.5 with the (dry) GPU up to Dock and Finder, raspi4b-20270102T183207Z-162625.log. applekeystored, kmutil and analyticsd end at
the start, as with the kernels before.
