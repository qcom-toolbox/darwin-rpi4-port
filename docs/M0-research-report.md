# M0: Technical research and feasibility report
## Darwin / XNU 27 "Golden Gate" on Raspberry Pi 4 Model B (8 GB), booted by American Pi(e)

Date: 2026-12-16. Status: history. This report was written before any code and is kept as it was; what became of it is in the README and in docs/DEVLOG.md. In particular, XNU runs here on a kernel built from source, not on Apple's.

### How to read this report

Every important claim carries one of these labels:

| Label | Meaning |
|---|---|
| **[SRC]** | I checked it in the source code or the git history of a cloned repository. The path is given. |
| **[DOC]** | Taken from the project's own documentation or a published article. I have **not** reproduced it. |
| **[CLAIM]** | Something a project says about itself (results, screenshots, benchmarks) that I could not check. |
| **[HYP]** | My own inference or hypothesis. It needs testing. |

Nothing in this report has been built or run on hardware. Local clones used: `refs/` in this folder (shallow clones taken on 2026-12-16).

---

## 0. Executive summary

1. **Stock XNU 27 cannot boot natively on a Pi 4 the way ProjectMalum boots it on a Pi 5.** The Pi 4's Cortex-A72 is an ARMv8.0-A core. It lacks:
   - 16 KB translation granules,
   - LSE atomics,
   - PAN,
   - RCPC,
   - FP16 arithmetic,
   - DotProd,
   - pointer authentication,
   - and, on BCM2711 specifically, the ARMv8 Crypto Extensions.

   Apple's kernelcache and arm64e userland assume most of these. ProjectMalum's whole method relies on the Cortex-A76 having 16 KB pages and LSE natively (§7).
2. **The kernel source for XNU 27 is not public.** The newest tag in `apple-oss-distributions/xnu` is **`xnu-12377.121.6`** [SRC: `gh api repos/apple-oss-distributions/xnu/tags`]. That is the Darwin 25 / XNU 26 line. A source-built kernel today is a Darwin 25 kernel. It is not a XNU 27 kernel.
3. **An open-source Darwin port to the Pi 4 is realistic, and much of it already exists.** Three projects matter most:
   - **Blueberry Pie OS** (`blueberrypieos/xnu`): `xnu-12377.121.6` with BCM2711 support. It has a 4 KB-page kernel and IOKit drivers for SDHCI, PCIe/xHCI, GENET, GPIO, RNG, thermal, Wi-Fi SDIO and more. Its drivers are BSD-2-Clause.
   - **pieboot** (`blueberrypieos/pieboot`): a BSD-2-Clause EL2 shim that already boots XNU on the Pi 4.
   - **tansanrao/xnu-on-pi**: XNU 12377 built for the Cortex-A72 that reaches zsh on QEMU `raspi4b`.
4. **American Pi(e) is this project's own new bootloader. It does not exist yet.** I searched the web and GitHub on 2026-12-16 and found nothing by that name. Section 4 is therefore a design specification. It treats pieboot, m1n1, GenericBooter-RPi and the Inokinoki loader as reference designs, not replacements.
5. **Closest achievable target:** a reproducible **open-source Darwin 25 (xnu-12377.x) system on a real Pi 4 8 GB**, booted by American Pi(e). It would reach:
   - a serial shell,
   - then a persistent SD root,
   - then USB, Ethernet and a framebuffer console.

   Running unmodified XNU 27 binaries would be a separate research track on top of that, with a much lower chance of success.

---

## 1. Projects and sources

### 1.1 Primary projects from the brief

| Project | URL | Target HW | XNU / XNU | Furthest point reached | License | Activity |
|---|---|---|---|---|---|---|
| **XNU on Pi** (tansanrao) | https://tansanrao.com/building/xnu-on-pi/ · code: https://github.com/tansanrao/xnu-on-pi, https://github.com/tansanrao/xnu/tree/xnu-on-pi | QEMU `raspi4b` (BCM2711, A72); real Pi 5 | xnu-12377.101.15, KDK 26.5 | zsh 5.9 on QEMU Pi 4 and on a real Pi 5 [DOC] | Site CC BY-NC-SA 4.0. **No code license on GitHub** [SRC: `gh repo view` → none] | Posts dated 2026-12-03 |
| **ProjectMalum** | https://github.com/Cam396/ProjectMalum | **Raspberry Pi 5 only** (BCM2712, A76) | Stock XNU 27.2.1 `26B131` kernelcache plus static arm64e→v8.2 rewriting | Aqua desktop with V3D 7.1 GPU [CLAIM, README] | MIT (`LICENSE`) [SRC] | Very active; last push 2026-12-16 |
| **HackintARM** | https://github.com/HackSucks/HackintARM | QEMU (virtio); "bare metal" section | Retail XNU 27 `26A428` **VMApple** kernel collection under its own EL2 hypervisor | Desktop on QEMU [CLAIM, README] | GPL-2.0-or-later (README badge, `LICENSE`) [SRC] | Very active |
| **xnu-bcm2837-hackintosh** (Inokinoki) | https://github.com/Inokinoki/xnu-bcm2837-hackintosh | Pi 3 (BCM2837, A53) on QEMU `raspi3b` | xnu-8796.141.3 (XNU 13.5 generation) | Idle IOKit; no root fs; not tried on real HW [DOC, README] | `LICENSE` present (not yet classified) | Last commit 2026-10-27 [SRC] |
| **UniXNU** | https://unixnu.com/porting/ · https://github.com/UniXNU/UniXNU | UEFI-capable ARM64 phones and boards (for example SM8550) | iOS / XNU via UEFI boot manager "DarwinBoot" | GPU acceleration on Adreno 740 [CLAIM] | Site says BSD-2-Clause-Patent; GitHub reports NOASSERTION [SRC] | Very active |

### 1.2 Projects found during research (not in the brief)

| Project | URL | Relevance | License |
|---|---|---|---|
| **Blueberry Pie OS kernel** | https://github.com/blueberrypieos/xnu | **The most complete Pi 4 Darwin port found.** Apple xnu-12377.121.6 plus 31 patches plus an `xnu-overlay/` of BCM2711/2712 drivers, packaged for Debian (15 releases, `+pie1`…`+pie17`) [SRC: `debian/changelog`] | Apple code APSL-2.0; new drivers BSD-2-Clause (for example `xnu-overlay/iokit/Drivers/rpi/RPiSDHCI.cpp` header) [SRC] |
| **pieboot** | https://github.com/blueberrypieos/pieboot (`mxswd/pieboot` redirects to the same repo) | Working EL2 shim for XNU on Pi 4 / Pi 5 / RK3566 / H700. Builds ADT, boot_args, PSCI-over-HVC, framebuffer [SRC: `README.md`, `main.c`, `psci.c`, `adt.c`, `macho.c`] | **BSD-2-Clause** [SRC: `LICENSE`] |
| Blueberry Pie userland repos | https://github.com/blueberrypieos (`piegpu`, `piedisplay`, `piegfx`, `mesa`, `wayland`, `weston`, `pietoolchain`…) | A Darwin-kernel distribution with a Wayland/Mesa graphics stack. Not inspected in depth yet | per repo |
| **AsahiLinux/m1n1** | https://github.com/AsahiLinux/m1n1 | Reference for ADT parsing and the Apple boot protocol (Apple Silicon only) | MIT |
| **A64CorePkg** | https://github.com/A64Core/A64CorePkg | EDK II loader for arm64e XNU on generic UEFI (ADT, APFS, IMG4, kext prelink libraries). Early alpha [DOC] | GitHub: none detected; check repo |
| **GenericBooter-RPi** | https://github.com/steventroughtonsmith/GenericBooter-RPi | 2013 XNU booter for the Pi 1 (ARMv6, 32-bit). Historical only | none detected |
| **FlorentRevest/u-boot** | https://github.com/FlorentRevest/u-boot | U-Boot with a `bootxnu` command (2020–21) | GPL-2.0 (U-Boot) |
| **NSG650 blog** | http://nsg.0x650.com/blogs/8-7-2023.html, …/20-12-2023.html | Pi 3 XNU attempts (Limine, then U-Boot `bootxnu`). Reached UART output, then a kext crash [DOC] | none stated |
| **chenguokai writeup** | https://github.com/chenguokai/chenguokai/blob/master/writeup_xnu_bcm2837.md | XNU for BCM2837 with 4 KB pages; basis for NSG650's work | none detected |
| **PureDarwin** | https://puredarwin.org/ | Open Darwin distribution; arm64 QEMU images | various |

### 1.3 Hardware and upstream references (to use from M1 onward)

- Apple XNU: https://github.com/apple-oss-distributions/xnu (newest tag `xnu-12377.121.6`) and https://opensource.apple.com/releases/
- BCM2711 ARM Peripherals: https://datasheets.raspberrypi.com/bcm2711/bcm2711-peripherals.pdf
- Raspberry Pi docs (boot flow, `config.txt`, EEPROM, tryboot): https://www.raspberrypi.com/documentation/
- Raspberry Pi Linux: https://github.com/raspberrypi/linux (driver paths in §6)
- Mesa Broadcom (V3D 4.2 for Pi 4, the `v3d`/`v3dv` drivers): `src/broadcom/` in https://gitlab.freedesktop.org/mesa/mesa
- Asahi docs (Apple boot protocol, ADT): https://asahilinux.org/docs/
- U-Boot: https://docs.u-boot.org/
- QEMU `raspi4b` and Cortex-A72 model: `target/arm/tcg/cpu64.c` in https://github.com/qemu/qemu

---

## 2. Architecture comparison

| | ProjectMalum | HackintARM | UniXNU | tansanrao xnu-on-pi | Blueberry Pie OS + pieboot | Inokinoki |
|---|---|---|---|---|---|---|
| Kernel | **Apple retail kernelcache** (XNU 27.2.1), binary-rewritten | **Apple retail VMApple kernel collection** | Apple retail kernels | **Source-built** xnu-12377.101.15 | **Source-built** xnu-12377.121.6 | Source-built xnu-8796 |
| Userland | Stock XNU 27 (arm64e, PAC stripped) | Stock XNU 27 | Stock iOS/XNU | Own static `init`, built zsh, Vim | Own Debian-based userland, Wayland | none |
| Mechanism | Static rewrite: arm64e → ARMv8.2-A, plus a ~8 KiB EL2 stub, plus an EL1 shim [DOC: `malum-xlate/README.md`] | EL2 hypervisor (Gatehouse/Trestle) emulating VMApple devices | UEFI plus DarwinBoot loader plus patches | Swift loader, Mach-O `.incbin` [DOC] | pieboot (Linux `Image` header) plus Mach-O from initrd/bundle [SRC] | Small loader plus minimal ADT |
| CPU need | **A76: 16 KB granule, LSE, RCPC native** [SRC: `docs/ARM64E-PI5-TRANSLATION-ARCHITECTURE.md` L48, L70–73] | Virtualization (EL2) plus a capable CPU | Device-dependent | A72 OK (built `-mcpu=cortex-a72`) | A72 OK (`-mcpu=cortex-a72+nocrypto`) [SRC: `patches/0001…` L2568] | A53 |
| Page size | 16 KB (hardware) | 16 KB | 16 KB | 4 KB | **4 KB kernel on BCM2711**, 16 KB on BCM2712 [SRC: `patches/0001…` L3] | 4 KB |
| Pi 4 applicability | **Not directly** (§7) | Needs EL2 virtualization; A72 has it, but performance and VMApple assumptions are unknown [HYP] | No Pi 4 board support found | **High** | **Very high** | Pattern only (Pi 3) |

**Key insight:** there are two separate families.
- **"Retail Apple binaries" family** (ProjectMalum, HackintARM, UniXNU): runs Apple's actual XNU 27, but needs a CPU close to Apple's (16 KB pages, LSE, ideally PAC) or a hypervisor.
- **"Open-source Darwin" family** (tansanrao, Blueberry Pie, Inokinoki): rebuilds XNU for the board. It works on the A72, but the result is Darwin, not XNU.

---

## 3. Feasibility for BCM2711 specifically

### 3.1 CPU feature gap (Cortex-A72 r0p3 in BCM2711)

Source: QEMU's Cortex-A72 model sets `ID_AA64MMFR0 = 0x00001124` and `ID_AA64ISAR0 = 0x00011120` [SRC: `qemu/target/arm/tcg/cpu64.c`, `aarch64_a72_initfn`].
- `MMFR0.TGran16` (bits 23:20) = 0, so **no 16 KB granule**.
- `ISAR0.Atomic` = 0, so **no LSE**.
- The real BCM2711 also ships **without** the Crypto Extensions. Blueberry Pie builds with `+nocrypto` [SRC], and tansanrao replaced corecrypto with BearSSL [DOC]. I still need to check this on real hardware against `/proc/cpuinfo` from Raspberry Pi OS (M1 task).

| Feature | Arch level | A72 (Pi 4) | A76 (Pi 5) | Apple M-series | Effect on retail XNU 27 |
|---|---|---|---|---|---|
| 16 KB granule | optional | **No** | Yes | Yes | Kernelcache page tables are 16 KB, so the retail kernel cannot run [HYP: strong] |
| LSE atomics (CAS, LDADD, SWP…) | v8.1 | **No** | Yes | Yes | Everywhere in the kernel and userland; 1→N rewrite or trap-emulate |
| PAN | v8.1 | **No** | Yes | Yes | XNU must be built with `__ARM_PAN_AVAILABLE__ 0` (tansanrao needed `1` on Pi 5) [DOC] |
| RCPC (LDAPR) | v8.3 | **No** | Yes | Yes | 1:1 rewrite to LDAR possible (stronger ordering) [HYP] |
| FP16 arithmetic, DotProd, RDM | v8.2 / v8.1 | **No** | Yes | Yes | SIMD code paths; some libraries check commpage capabilities, others do not [HYP] |
| PAC (arm64e) | v8.3 | No | No | Yes | Same problem as on the Pi 5; ProjectMalum rewrites it (§7) |
| Crypto Ext (AES/SHA) | optional | **No (BCM2711)** | Yes | Yes | corecrypto and CommonCrypto fast paths trap |
| CNTVCTSS etc. | v8.6 | No | No | Yes | 1:1 rewrite [DOC: ProjectMalum porting guide L161] |

ProjectMalum's own porting guide rates 4 KB-only ARMv8.0 cores as **"HARDER (Needs 16K→4K page table bridge + ARMv8.1 LSE emulation)"** [SRC: `docs/MACOS-27-PI5-PORTING-GUIDE.md` L82]. The Pi 4 is in that class, and also lacks crypto.

> Note: the same guide's checklist (L90) lists the A72 among the `TGran16 = 1` cores, which contradicts both QEMU's A72 ID registers and the guide's own translation-architecture doc (L70: "unlike Pi 3 A53 / Pi 4 A72"). I treat TGran16 = 0 as correct, pending a register read on real hardware in M2.

### 3.2 SoC facts that help

- **GIC-400 (GICv2)**: the same interrupt-controller family as the Pi 5. tansanrao and Blueberry Pie both drive it on the Pi 4 (`RPiGICInterruptController.cpp`) [SRC].
- **PL011 UART**: supported by stock XNU `pexpert/arm/pe_serial.c` [SRC: listed as patched in Blueberry Pie 0001].
- **Spin-table SMP** (no PSCI in the stock armstub): pieboot implements PSCI 0.2 over HVC itself [SRC: `pieboot/psci.c`, README].
- **Generic timer at 54 MHz**: PPI 27 handled by `rtclock_intr` [DOC: tansanrao; SRC: `pieboot/mbox.c` `MBOX_DEFAULT_FREQ`].

### 3.3 SoC facts that hurt

- **DMA addressing limits**: the BCM2711 display reaches only the low 1 GB, which is why pieboot reserves a 96 MB display pool [SRC: `pieboot/main.c` L1329–1372]. Several buses carry `dma-ranges`, which pieboot passes on as `pieboot,dma-ranges` [SRC: README].
- **The 8 GB board has a peripheral window inside the RAM span**: pieboot reports it as `dram-holes` [SRC: README "RAM"].
- **Not cache-coherent for DMA**: Apple's `flush_dcache` is a no-op on coherent Apple silicon. Copying `__ARM_COHERENT_IO__` caused bugs for tansanrao (Pi 5) and ProjectMalum [DOC]. Every DMA driver must clean and invalidate.
- **USB 3 sits behind PCIe** (VL805 xHCI, firmware loaded through the VideoCore mailbox). Blueberry Pie has `RPiPCIe.cpp` and `XHCIController.cpp` [SRC].

---

## 4. American Pi(e): integration analysis and design specification

### 4.1 Status

American Pi(e) is a new project to be written here. No source exists. I won't describe capabilities it does not have yet. Below is what it **must** do, backed by working reference implementations.

### 4.2 The Pi 4 boot chain American Pi(e) sits in

```
SPI EEPROM bootloader (never modified)
  → start4.elf / fixup4.dat on the FAT boot partition (VideoCore firmware)
    → armstub8 (EL3 → EL2; spin-tables for secondary cores)
      → kernel8.img = American Pi(e)          ← our code, entered at EL2, x0 = FDT
        → XNU Mach-O (from initrd or bundle)  ← entered at EL1, MMU off, x0 = boot_args
```

Recovery rule: American Pi(e) is only ever a file on the SD card's boot partition. The EEPROM and `start4.elf` are never written. Use `tryboot` / `autoboot.txt` A/B partitions for safe testing. pieboot already arms a watchdog fallback (`fallback.c`) [SRC].

### 4.3 Required capabilities

| # | Capability | Requirement | Reference implementation |
|---|---|---|---|
| 1 | **Boot protocol in** | Linux arm64 `Image` header so `start4.elf` loads it with `kernel=`; FDT pointer in `x0` | `pieboot/start.S`, `link.ld` [SRC] |
| 2 | **Executable format** | Position-independent, self-relocating flat binary; `-mstrict-align` (MMU off means Device memory) | pieboot README "Build" [SRC] |
| 3 | **Mach-O loading** | Parse `MH_EXECUTE` `LC_SEGMENT_64` / `LC_UNIXTHREAD`; later `MH_FILESET` (kernel collections) | `pieboot/macho.c`; Inokinoki `loader/`; tansanrao `loader/Loader.swift` [DOC] |
| 4 | **Placement** | Kernel physical base congruent to its virtual base mod 32 MB (L2 block bootstrap maps); RAM below the base is lost to XNU | `pieboot/place.c` plus host tests `place-test.c` [SRC] |
| 5 | **Memory init** | Merge `/memory` ranges, report holes (`/chosen/dram-holes`), reserve the panic region (`/pram`), display pool | pieboot README "RAM", "Panic region" [SRC] |
| 6 | **Exception level** | EL2→EL1: `HCR_EL2.RW=1`, `CNTHCTL_EL2` timer access, `CNTVOFF_EL2=0`, `MDCR_EL2` no traps; leave `VBAR_EL2` for PSCI | pieboot README step 5 [SRC] |
| 7 | **Apple Device Tree** | Build an ADT (Apple's packed node/property format, 31-char names, little-endian `reg` pairs relative to `/arm-io` `ranges`). **Not an FDT.** | `pieboot/adt.c`; m1n1 `src/adt.c` (parser) |
| 8 | **boot_args** | XNU `boot_args` struct (revision, virtBase, physBase, memSize, topOfKernelData, `Video`, `deviceTreeP/Length`, `CommandLine`, flags) | XNU `pexpert/pexpert/arm64/boot.h` (in `refs/apple_xnu`); `pieboot/boot_args.h` |
| 9 | **Framebuffer** | Mailbox property interface → 32 bpp framebuffer → `boot_args.Video`; translate the VideoCore bus address back to the ARM physical address | `pieboot/mbox.c` [SRC] |
| 10 | **SMP** | PSCI 0.2 over HVC for `CPU_ON` (spin-table release), `SYSTEM_RESET` via the PM watchdog | `pieboot/psci.c` [SRC] |
| 11 | **Payloads** | Kernel plus RAM disk plus boot-args bundle; RAM disk padded to the page size and described in `/chosen/memory-map` | `pieboot/mkbundle.py` [SRC] |
| 12 | **Entropy** | `random-seed` in `/chosen` (XNU needs a boot seed). Use the BCM2711 RNG200, not a constant | tansanrao Pi 5 post (RNG200) [DOC] |
| 13 | **Storage** | Not needed in the bootloader at first: `start4.elf` already loads the initrd from FAT. Optional later: read a kernel from FAT/ext/HFS+ itself | (design choice, §4.4) |

### 4.4 Design decisions to make before M1 (your call)

- **D1. [DECIDED 2026-12-16: fork pieboot, see docs/adr/0001] Write it from scratch, or start as a fork of pieboot?** pieboot is BSD-2-Clause, small (≈13.5 k lines including RK/H700 display code) and already boots XNU on the Pi 4. Forking it would be allowed with attribution. Writing from scratch is better for learning but repeats solved problems. Recommendation: **write American Pi(e) as your own codebase, Pi 4 only, and use pieboot as the reference and test oracle.** Then compare ADT dumps between the two on the same kernel.
- **D2. Language:** C plus assembly (like pieboot and m1n1), or Rust / Swift (tansanrao used Embedded Swift).
- **D3. Chainload stage:** be the `kernel8.img` directly (simplest), or sit behind U-Boot for development network boot (TFTP). Both keep firmware untouched.

---

## 5. Required XNU modifications (for a Pi 4 source build)

Baseline: **xnu-12377.121.6** (the newest public source, the same base as Blueberry Pie). The file list below comes from Blueberry Pie's `patches/0001-raspberry-pi-support.patch` (6,074 lines) and its overlay, plus tansanrao's posts.

| Area | Change | Evidence |
|---|---|---|
| Build | New machine config `BCM2711`; `SUPPORTED_ARM64_MACHINE_CONFIGS += BCM2711`; `MACHINE_FLAGS_ARM64_BCM2711 = -DARM64_BOARD_CONFIG_BCM2711 -mcpu=cortex-a72+nocrypto`; `config/MASTER.arm64.bcm2711` | [SRC] `makedefs/MakeInc.def`, `xnu-overlay/config/MASTER.arm64.bcm2711` |
| Board config | `pexpert/pexpert/arm64/board_config.h` entry; new `BCM2711.h` (no PAN, no LSE, 4 KB pages, non-coherent I/O) | [SRC] overlay `pexpert/pexpert/arm64/BCM2711.h` |
| Page size | `ARM_PGSHIFT == 12` paths in `osfmk/arm/pmap/pmap.c`, `osfmk/mach/arm/vm_param.h`, `arm_vm_init.c`; kernel with 4 KB pages while user space sees 16 KB (`PAGE_RATIO`) | [SRC] 0001 patch L2854–3220; changelog "+pie" entry on the 4 KB/16 KB leak |
| Atomics | Replace `casa`-style LSE in `osfmk/arm/commpage/commpage_asm.s` with LDAXR/STXR loops | [DOC] tansanrao commit `ca29a30` |
| Early boot | `osfmk/arm64/start.s`, `arm_init.c`, `machine_routines.c`, `cpu.c`, `caches_asm.s`, `sleh.c` (FIQ vs IRQ timer path on non-secure GICv2) | [SRC] 0001 file list |
| Platform expert | `pexpert/arm/pe_init.c`, `pe_serial.c` (PL011), `pe_fiq.c`; IOKit `RPiPlatformExpert.cpp`, `RPiGICInterruptController.cpp`, `RPiL2InterruptController.cpp` | [SRC] overlay |
| Crypto | corecrypto is not redistributable in source-buildable form for this use. Alternatives: BearSSL (tansanrao), `piecrypto` (Blueberry Pie), LibTomCrypt (ProjectMalum's ravyn track) | [DOC]/[SRC] |
| Kexts | Static linking first (no kernel collection builder). Blueberry Pie patches `libkern/kxld/*` for runtime kext loading | [SRC] |
| Security | Trust cache, AMFI, code signing: relaxed or replaced (Blueberry Pie `kern_pie_trust.c`) | [SRC] |
| Debug | Panic log into `/pram`; serial console; KDP over serial later | [SRC] pieboot README; changelog |

---

## 6. Hardware driver roadmap

Linux driver paths are in `raspberrypi/linux` (rpi-6.x branches). "BBP" means an existing Blueberry Pie OS implementation [SRC: paths under `blueberrypieos/xnu`]. Reuse is possible under BSD-2-Clause with attribution, after a per-file license check. GPL Linux code may be read for register behaviour but **not copied** into APSL/BSD code.

### Priority 1

| Device | HW block | Linux reference | Existing Darwin code | Strategy |
|---|---|---|---|---|
| UART debug | PL011 (UART0) | `drivers/tty/serial/amba-pl011.c` | XNU `pexpert/arm/pe_serial.c`; BBP `kexts/Serial/RPiPL011Serial.cpp` | Early `pe_serial` then IOKit serial |
| CPU init / SMP | 4× A72, spin-table | `arch/arm64/kernel/smp_spin_table.c` | pieboot `psci.c`; tansanrao `BCM2711CPU.cpp` | PSCI-over-HVC in American Pi(e) |
| Interrupt ctlr | GIC-400 plus ARM local intc / L2 | `drivers/irqchip/irq-gic.c`, `irq-bcm2836.c`, `irq-bcm7120-l2.c` | BBP `RPiGICInterruptController.cpp`, `RPiL2InterruptController.cpp` | IOKit interrupt controller; timer via `sleh` |
| Generic timer | CNTV, 54 MHz, PPI 27 | `drivers/clocksource/arm_arch_timer.c` | XNU `rtclock`; tansanrao | Stock plus board config |
| RAM mgmt | 8 GB, holes, DMA zones | `arch/arm64/mm/` | pieboot holes plus XNU `arm_vm_init.c` | Boot ADT `dram-holes`; low-GB DMA pool |
| SD storage | EMMC2 (SDHCI, `brcm,bcm2711-emmc2`) | `drivers/mmc/host/sdhci-iproc.c` | BBP `RPiSDHCI.cpp`, `sdmmc/PIESDCard.cpp` | IOBlockStorageDevice then HFS+ |

### Priority 2

| Device | HW | Linux reference | Existing Darwin code |
|---|---|---|---|
| USB 2.0 (USB-C OTG) | DWC2 | `drivers/usb/dwc2/` | none found |
| USB 3.0 / 2.0 ports | VL805 xHCI over PCIe (brcmstb) | `drivers/pci/controller/pcie-brcmstb.c`, `drivers/usb/host/xhci-pci.c`, VL805 reset/firmware in `drivers/usb/host/pci-quirks.c` | BBP `RPiPCIe.cpp`, `usb/XHCIController.cpp`, `PIEUSBHID.cpp`, `PIEUSBMassStorage.cpp` |
| Ethernet | GENET v5 plus BCM54213PE PHY | `drivers/net/ethernet/broadcom/genet/` | BBP `kexts/Ethernet/RPiGENET.cpp`, `RPiPHY.cpp` |
| HDMI framebuffer | firmware FB (mailbox); later HVS/HDMI | `drivers/gpu/drm/vc4/` (vc4_hvs, vc4_hdmi), `drivers/firmware/raspberrypi.c` | pieboot `mbox.c`; BBP `rpi/BootDisplay.cpp` |
| GPIO | bcm2711 GPIO | `drivers/pinctrl/bcm/pinctrl-bcm2835.c` | BBP `kexts/GPIO/PieGPIOBCM2711.cpp` |
| I²C | BSC | `drivers/i2c/busses/i2c-bcm2835.c` | none found |
| SPI | SPI0 | `drivers/spi/spi-bcm2835.c` | none found |

### Priority 3

| Device | HW | Linux reference | Existing Darwin code |
|---|---|---|---|
| Wi-Fi | CYW43455 over SDIO | `drivers/net/wireless/broadcom/brcm80211/brcmfmac/` | BBP SDIO host (`RPiSDHCISDIO.cpp`, `sdmmc/PIESDIO.cpp`); `blueberrypieos/piewifi`. ProjectMalum has a Pi 5 driver for the **same chip** (`malum-kext`) [DOC] |
| Bluetooth | CYW43455 UART (HCI) | `drivers/bluetooth/hci_bcm.c` | none found |
| Audio | HDMI audio (vc4), PWM headphone | `drivers/gpu/drm/vc4/vc4_hdmi.c`, `sound/` | none found |
| GPU 3D | **V3D 4.2** (VideoCore VI) | `drivers/gpu/drm/v3d/`; Mesa `src/broadcom/` (`v3d`, `v3dv` Vulkan) | `blueberrypieos/piegpu`, `mesa` (not inspected yet) |

**On VideoCore VI acceleration and Metal:** there is no public register documentation. The open references are Mesa and Linux DRM. ProjectMalum's Metal work targets **V3D 7.1.7** (VideoCore VII). V3D 4.2 is an older generation with different packets and QPU details, so nothing there carries over without real porting [HYP]. A feasible path is a Mesa-on-Darwin stack (Gallium/Vulkan via a DRM-like kernel interface), which is what both Blueberry Pie and ProjectMalum use. **No Metal implementation exists for the Pi 4, and this report doesn't claim one is feasible.** A Metal layer on V3D 4.2 is research with no current evidence behind it.

---

## 7. ARM64 / ARM64e compatibility analysis

1. **ARMv8.0 vs ARMv8.2:** see §3.1. The relevant gaps are LSE, PAN, RCPC, FP16, DotProd, RDM and the 16 KB granule.
2. **arm64 vs arm64e:** arm64e is Apple's ABI with pointer authentication (PAC instructions, signed pointers in vtables, ObjC isa, function pointers, the shared cache). Many PAC instructions are in the HINT space (`PACIBSP`, `AUTIBSP`), which run as NOPs on any v8.0 core. Others (`RETAB`, `BLRAA`, `BRAA`, `LDRAA`) are **UNDEFINED** on non-PAC cores and must be rewritten or trapped [DOC: ProjectMalum translation doc L109, L199].
3. **BTI** (v8.5): `BTI` is a HINT and runs as a NOP. Harmless.
4. **Apple-specific instructions/registers:** APRR/SPRR, GXF, AMX, CTRR, AIC. ProjectMalum neutralizes them in the kernelcache [DOC]. Source-built XNU for BCM2711 doesn't use them (no `HAS_*` flags).
5. **4 KB vs 16 KB pages:** the A72 can only do 4 KB (or 64 KB). Source-built XNU supports a 4 KB-page kernel and keeps a 16 KB user-visible page size [SRC: Blueberry Pie 0001 patch; changelog]. The **retail** XNU 27 kernelcache is built for 16 KB and cannot simply be re-pointed at 4 KB tables. ProjectMalum's guide suggests a "16K→4K shadow MMU" or "patch XNU's pmap" for such CPUs [SRC: porting guide L89–90]. Both mean deep surgery inside a binary kernelcache [HYP: very high effort].
6. **Kext ABI:** source-built kernels don't match Apple's retail kext ABI or the KDK symbol sets exactly. Apple-binary kexts (IOGPUFamily, AppleUSB*, …) are not loadable without matching symbols and an arm64e/PAC-compatible kernel [HYP].
7. **Is binary translation needed?**
   - **Open-source Darwin track: no.** Everything is compiled for `cortex-a72+nocrypto`.
   - **Running retail XNU 27 binaries: yes, and more than ProjectMalum does.** On top of PAC rewriting you also need LSE emulation: 1→N, so trampolines or trap-and-emulate. You also need RCPC/FP16/DotProd/Crypto handling. ProjectMalum's measured instruction census covers Big Sur and the A76 only [DOC]. A Pi 4 census of the XNU 27 shared cache does not exist yet [HYP: first experiment for the research track].
   - **Instruction translation alone is not enough.** The retail userland also expects Apple IOKit services, WindowServer/Metal, code-signing and trust caches, APFS/Cryptex sealed volumes, and a 16 KB kernel. ProjectMalum gets there only by turning off SIP, root-hash auth and FIPS self-tests [SRC: README "Security Posture"].

---

## 8. Proposed repository architecture

```
darwin-rpi4-port/
├── README.md, LICENSE, NOTICE              # project license + third-party attributions
├── docs/
│   ├── M0-research-report.md               # this file
│   ├── DEVLOG.md                           # dated development log
│   ├── adr/                                # architecture decision records (D1–D3 …)
│   └── hw/                                 # BCM2711 notes, register maps, memory map
├── bootloader/american-pie/                # our bootloader (own code)
│   ├── src/ (start.S, main.c, fdt.c, adt.c, macho.c, mbox.c, psci.c, uart.c)
│   ├── tests/ (host unit tests: ADT builder, placement, Mach-O parser)
│   └── Makefile
├── adt/                                    # ADT schema for BCM2711 + host tools (dump/diff)
├── xnu/
│   ├── upstream/            → git submodule apple-oss-distributions/xnu @ xnu-12377.121.6 (pristine)
│   ├── patches/             # numbered quilt-style patch series, each documented
│   └── overlay/             # new files: pexpert BCM2711.h, platform expert, GIC, …
├── drivers/                                # IOKit drivers (kexts), one dir per device
│   ├── serial-pl011/  sdhci-emmc2/  genet/  pcie-brcmstb/  xhci/  gpio/ …
├── userland/
│   ├── init/  shell/  libsystem/  dyld/  rootfs/   # RAM-root builder (HFS+)
├── tools/                                  # mkbundle, adt-dump, serial capture, image builder
├── build/                                  # scripts: toolchain, kernel, bootloader, SD image
├── tests/
│   ├── qemu/                               # QEMU raspi4b smoke tests (early milestones only)
│   └── hw/                                 # real-Pi serial log checks (expected-output files)
├── third_party/                            # submodules: pieboot (reference), m1n1 (reference)
└── refs/                                   # local read-only research clones (git-ignored)
```

Principles:
- Upstream XNU stays pristine (submodule). All changes are an ordered patch series plus an overlay. Every patch records why it exists and its source evidence.
- Each milestone has a `tests/hw/Mx-expected.txt` with exact serial lines to match.

---

## 9. Milestone plan

Validation for every milestone: a cold boot on the **real Pi 4 8 GB** with a USB-serial adapter on GPIO14/15 at 115200 baud. Capture the log with `tools/serial-capture` and diff it against `tests/hw/Mx-expected.txt`, twice from power-off. QEMU `raspi4b` is used for fast iteration only and never counts as acceptance (it models only the first RAM bank and lacks PCIe, GENET and V3D).

| M | Objective | Key files / deps | Expected output | Known limits |
|---|---|---|---|---|
| **M0** | Research (this report) | `docs/` | report plus decisions D1–D3 | no HW evidence yet |
| **M1** | American Pi(e) boots as `kernel8.img` and prints its banner | `start.S`, `uart.c`, `link.ld`; clang/lld cross toolchain; stock firmware | `American Pi(e) vX` plus the EL it was entered at (expect EL2) plus FDT address | PL011 only; no MMU |
| **M2** | Reliable debug: FDT parse, memory map, CPU ID registers dump | `fdt.c`, `lib.c` | `/memory` ranges, `MIDR=0x410fd083`, `ID_AA64MMFR0`, `ID_AA64ISAR0` (confirms §3.1 on silicon) | — |
| **M3** | Load and run a custom ARM64 **Mach-O** test payload at EL1 | `macho.c`, `place.c`, test payload | payload prints its own banner from EL1 with `x0` = boot_args | static MH_EXECUTE only |
| **M4** | Boot a modified XNU (BCM2711 config) | xnu submodule plus patches; ADT builder; KDK-free build on XNU host | `Darwin Kernel Version 25.x …` on UART | panic expected after early init |
| **M5** | Stable serial console through IOKit platform attach | platform expert, GIC, timer | `IOKit … platform expert registered`; no panic for 60 s | single CPU |
| **M6** | MM, interrupts, SMP (4 CPUs) | PSCI-over-HVC, IPIs | `sysctl hw.ncpu = 4` (later), all CPUs online in the log | — |
| **M7** | RAM root (HFS+ md0) | rootfs builder, hfs kext static | `root device md0` mounted | read-only |
| **M8** | Minimal userland plus shell | dyld/libSystem from Apple OSS or static init, zsh | `#` prompt; `uname -a` | static binaries first |
| **M9** | Persistent storage on SD | EMMC2 SDHCI driver | HFS+ root from SD survives a reboot | — |
| **M10** | USB, Ethernet, display | PCIe/xHCI/VL805, GENET, framebuffer console | keyboard input, `ping`, text on HDMI | — |
| **M11** | Graphical userland investigation | Mesa V3D 4.2 on Darwin; or retail-binary census | written feasibility result | research |
| **M12** | Toward XNU 27 environment | depends on M11 | — | see §11 |

Build host: Apple's XNU build needs XNU with Xcode and a KDK (tansanrao used Xcode 27 plus KDK 26.5 [DOC]). Blueberry Pie builds on Debian with its own `pietoolchain` (LLVM 21) [SRC: `debian/copyright`, changelog]. **You are on Windows.** American Pi(e) (M1–M3) can be built with clang/lld under WSL2. The XNU build (M4+) needs either a Mac or a Linux toolchain like pietoolchain (decision for M4).

---

## 10. Blockers and unknowns

| # | Item | Type | Effect |
|---|---|---|---|
| B1 | XNU 27 XNU source is not published (newest is xnu-12377.121.6) | Blocker | A source-built kernel is Darwin 25, not XNU 27 |
| B2 | A72 has no 16 KB granule | Blocker for the retail kernel | Retail XNU 27 kernelcache cannot run without a pmap rewrite / shadow MMU |
| B3 | A72 has no LSE, PAN, RCPC, FP16, DotProd; BCM2711 has no crypto | Blocker for retail binaries | Needs 1→N rewriting or trap emulation across the whole OS |
| B4 | corecrypto, Metal, WindowServer, AppleUSB*, APFS kext are proprietary | Legal / technical | Cannot be redistributed; usable only from the user's own legally obtained install media, on their own device |
| B5 | No V3D 4.2 Metal implementation exists | Unknown | Graphical XNU needs a new GPU stack |
| U1 | Exact A72 ID registers on the real BCM2711 (crypto fused off?) | Unknown | Confirm in M2 |
| U2 | Code license of tansanrao/xnu-on-pi | Unknown | No LICENSE file; treat as read-only reference until clarified |
| U3 | A64CorePkg / GenericBooter / Inokinoki license details | Unknown | Check before reusing any code |
| U4 | XNU build host (Mac vs Linux toolchain) | **Decided 2026-12-16** | Linux: WSL Ubuntu-26.04 + pietoolchain (ADR 0002) |
| U5 | Blueberry Pie OS real-HW status per Pi 4 device | Unknown | Changelog mentions Pi 4 fixes (Wi-Fi SDIO, cache, page leak) [SRC], but there is no test matrix; verify by booting their release image on your Pi 4 as a baseline |

---

## 11. Realistic assessment

**Can XNU 27 Golden Gate actually boot natively on a Raspberry Pi 4 8 GB?**

**Not as unmodified, stock XNU 27, and not with any approach demonstrated so far.** The approach that works on the Pi 5 (ProjectMalum) depends on the A76 having 16 KB pages and LSE atomics in hardware. The Pi 4's A72 has neither, and lacks five more ISA features that Apple's binaries use. Getting retail XNU 27 onto a Pi 4 would need all of the following at once, with no one having shown any of them working on this CPU:
- a binary-patched 16 KB→4 KB memory-management layer inside Apple's kernelcache,
- whole-OS LSE, PAC and crypto translation,
- a new GPU stack.

Treat it as an open research question, not a milestone.

**Closest technically achievable intermediate target:**
> A native, reproducible **open-source Darwin 25 (xnu-12377.121.x) system on a real Pi 4 8 GB, booted by American Pi(e)**, with an SD-card root, serial plus HDMI console, USB keyboard and storage, and Ethernet.

There is strong evidence this is achievable. tansanrao reached a shell on QEMU `raspi4b` with this kernel line. Blueberry Pie OS ships BCM2711 builds with the drivers listed in §6.

**Minimum engineering work to reach that target (M1–M10):**
1. American Pi(e): about 3–6 k lines of C and assembly (pieboot's Pi-relevant subset is about that size, excluding RK/H700 display code [SRC: line counts]).
2. A BCM2711 XNU patch series: about 6 k lines of diff, comparable to Blueberry Pie's `0001` patch [SRC].
3. Platform expert, GIC, timer and SMP glue.
4. Drivers for SDHCI, PCIe plus VL805 xHCI, USB HID/MSC, GENET, and a framebuffer.
5. A userland build of libSystem/dyld from Apple OSS plus a shell.

Items 2–4 can lean heavily on BSD-licensed Blueberry Pie code, which shortens the path a lot. Hours or week counts aren't included; they would be made up.

**After that (optional research track):** do an instruction census of the XNU 27 dyld shared cache against the A72 feature set. That measures what a Pi 4-specific translation layer would have to cover, before any commitment to M11–M12.
