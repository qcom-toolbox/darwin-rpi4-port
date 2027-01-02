# Third-party notices

This project's own work is under the BSD 2-Clause licence ([LICENSE](LICENSE)). The parts listed here come from others, or are
derived from their work, and keep their licence. An SPDX line or a licence text at the top of a file goes before this list.

## In this repository

| Part | From | Licence |
|---|---|---|
| `bootloader/american-pie` | [pieboot](https://github.com/blueberrypieos/pieboot) 0.1.4, © 2026 The pieboot authors; changed here | BSD-2-Clause ([text](bootloader/american-pie/LICENSE)) |
| ↳ `dwhdmi.c` | NetBSD, © 2019 Jared D. McNeill, © 2015 Oleksandr Tymoshenko | BSD-2-Clause (in the file) |
| ↳ `usbkbd.c`: order of the steps with the PCIe bridge and the xHCI controller | RPiPCIe.cpp and XHCIController.cpp of [blueberrypieos/xnu](https://github.com/blueberrypieos/xnu), © 2026 The Blueberry Pie OS Authors | BSD-2-Clause |
| ↳ `font.c` | [Spleen](https://github.com/fcambus/spleen) 2.2.0, © 2018-2026 Frederic Cambus | BSD-2-Clause (in the file) |
| `xnu/patches`: changes to Apple's files, and their context lines | [XNU](https://github.com/apple-oss-distributions/xnu) 12377.121.6, © Apple Inc. | [APSL-2.0](LICENSES/APSL-2.0.txt) |
| ↳ changes to Blueberry Pie's files (in 0002, 0009, 0011) | [blueberrypieos/xnu](https://github.com/blueberrypieos/xnu), © 2026 The Blueberry Pie OS Authors | BSD-2-Clause |
| ↳ 0003: `a72_a64e.c`, `a72_a64e_fp.s` | [starbite](https://github.com/starbite-project/starbite), © 2026 The Starbite project; changed here | [MIT](LICENSES/MIT-starbite.txt) |
| ↳ 0003, 0005, 0006: changes to XNU's files | starbite's XNU patches | [APSL-2.0](LICENSES/APSL-2.0.txt) |
| `xnu/graphics` (also in patches 0011, 0014, 0020) | drivers of [ProjectMalum](https://github.com/Cam396/ProjectMalum), © 2026 cam396, and [pectin](https://github.com/Cosmo/pectin), © 2026 pectin contributors; rewritten for XNU 26.5 and the Pi 4 | MIT ([ProjectMalum](LICENSES/MIT-ProjectMalum.txt), [pectin](LICENSES/MIT-pectin.txt)) |
| `graphics/v3d`, `graphics/air`, `graphics/metal`: patches; `universal.py` | ProjectMalum, pectin; in them code after [Mesa](https://mesa3d.org) 26.3.2 | MIT (as above, [Mesa](LICENSES/MIT-Mesa.txt)) |
| `build/xnu-bcm2711.mk`, `build/kernel-dev.sh`, `userland/sh`, `userland/tools`, `userland/net`, `userland/dhcpc`: build rules; `userland/kextload` | [Blueberry Pie OS](https://github.com/blueberrypieos), © 2026 The Blueberry Pie OS Authors | BSD-2-Clause |
| `kexts/PIEBluetooth`: the serial family's side | `RPiPL011Serial.cpp` of [blueberrypieos/xnu](https://github.com/blueberrypieos/xnu), © 2026 The Blueberry Pie OS Authors; rewritten for another port | BSD-2-Clause (in the file) |
| `build/patches/libdmg-hfsplus-64bit-offsets.patch` | [libdmg-hfsplus](https://github.com/mozilla/libdmg-hfsplus) | [GPL-3.0](LICENSES/GPL-3.0.txt) |

Facts about hardware (register addresses, order of steps) come from Linux's drivers, which are under the GPL. They were read; no code
of them was taken over. Where that was done, the file says so.

## Fetched by the build scripts, not in this repository

Whoever passes on something that was **built** with these scripts has to follow these licences too.

| What | By | Licence |
|---|---|---|
| Raspberry Pi firmware and device trees | `build/stage-pi-boot.sh`, `tests/qemu/fetch-dtb.sh` | Broadcom's redistributable licence; device trees GPL-2.0 |
| XNU and Blueberry Pie's drivers | `build/xnu-bcm2711.sh` | APSL-2.0, BSD-2-Clause, others |
| Blueberry Pie's toolchain and ports | `build/darwin-toolchain.sh`, `build/ports.sh`, `build/g2.sh`, `build/g4.sh` | each its own; `piegpu` is GPL-2.0 |
| Apple's command line tools | `userland/sh`, `tools`, `net`, `sync` | BSD, APSL-2.0 |
| Apple's IOSerialFamily (part of the Blueberry Pie tree above) | `build/bluetooth.sh` | APSL-2.0 |
| OpenBSD's Wi-Fi code; the chip's firmware | `build/wifi.sh` | ISC and BSD; Cypress's licence |
| QEMU | `build/qemu.sh` | GPL-2.0 |
| ProjectMalum, Mesa, LLVM | `graphics/build.sh`, `graphics/metal/build.sh` | MIT; MIT; Apache-2.0 with LLVM exceptions |
| libdmg-hfsplus, libzbitmap | `build/hfs-tools.sh`, `tools/build-libzbitmap.sh` | GPL-3.0; MIT |

## Apple

Nothing from Apple's operating system itself is in this repository. `graphics/metal/programs.sha256` holds names and checksums of ProjectMalum's
GPU programs, not Apple's. The lists in `tests/qemu/u3-*-off.txt` and `userland/gfxtest/symbols.txt` hold names of services and functions only.
