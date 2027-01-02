# Building

The order in which the parts were built here. Each script says at its top what it needs, where it writes and how it is called.

> [!NOTE]
> These steps have only been run on one computer, piece by piece as the project grew. Nobody has yet gone from an empty
> system to the end. If something is missing, please report it with the script's output.

## Computer

- Windows 11 with two WSL systems, because of the compiler versions: **Ubuntu 26.04** (clang 21: toolchain, kernel, programs, as
  root) and **Ubuntu 24.04** (clang 20: bootloader; QEMU). Plain Linux should do as well; only the `.ps1` scripts that write
  the Pi's drive and read the serial port need Windows. This has not been tried.
- About 16 GB of memory. For Darwin a few 10 GB of disk space, for the XNU part several 100 GB.
- Sources are fetched from their public repositories, at fixed commits. Results go to `out/`, which git ignores.
- Settings of your computer: copy `build/local.env.example` to `build/local.env`.

Below, *[26.04]* and *[24.04]* say in which system a command runs. From Windows:
`wsl -d Ubuntu-26.04 -u root -- bash build/xnu-bcm2711.sh`

## 1. Bootloader, in QEMU

```sh
# [24.04]
sudo apt install clang-20 lld-20 llvm-20 make
bash build/qemu.sh                  # QEMU 11.1.4, also as variants that behave like the BCM2711
bash tests/qemu/fetch-dtb.sh        # device tree and overlays from Raspberry Pi's firmware repository
make -C bootloader/american-pie
bash tests/qemu/run-raspi4b.sh      # four lines with PASS
```

## 2. Kernel

```sh
# [26.04], as root
bash build/darwin-toolchain.sh      # Blueberry Pie OS's toolchain: ld64, mig, SDK
KEXTS=1 bash build/xnu-bcm2711.sh   # XNU 12377.121.6 with Blueberry Pie's and our patches -> out/xnu, out/kexts
```

`xnu/patches` holds everything the kernel gets from us. The files in `xnu/a72`, `xnu/graphics` and `xnu/sandbox` are the readable
sources of the parts that are whole new files; the patches contain copies of them. After a change there: `python3 -I tools/xnu_patches.py`.

## 3. Darwin: shell and tools in a RAM disk

```sh
# [26.04], as root
bash build/hfs-tools.sh             # writes HFS+ images without mounting them
bash build/ports.sh libutil ncurses libxo zlib bzip2 xz init=8 ...    # libraries and init; the whole list is in DEVLOG, 2026-12-18
bash build/ports-root.sh
bash build/rootfs-m8.sh             # -> out/m8.bundle
# [24.04]
bash tests/qemu/run-m8-suite.sh     # four starts in QEMU, each with its own checks
```

`INIT=m8` in front of `rootfs-m8.sh` takes our own small first process instead of Blueberry Pie's init. Weston, the Wayland desktop:
`build/kernel-dev.sh`, `build/g2.sh`, `build/g4.sh` ([M11](M11-graphics-investigation.md)).

## 4. The real Raspberry Pi 4

> [!CAUTION]
> `build/prepare-pi-usb-drive.ps1` **erases the whole drive** it is pointed at. It needs the disk's number, name and size, and
> refuses if they do not belong together. Check them twice.

1. [Serial console](hw/serial-console.md): wiring and settings. Without it a failed start shows nothing.
2. `bash build/stage-pi-boot.sh` *[24.04]* collects the boot partition in `out/pi-boot`, with Raspberry Pi's firmware at a fixed commit.
3. [Starting from a USB drive](hw/usb-boot.md): partition it, copy the files. Take the SD card out: the system is found by its place on
   the first drive (`disk0s…`).
4. A system that keeps its changes: `ROOT_ON=disk bash build/rootfs-m8.sh`, then `build/prepare-m9-partition.ps1`.

Nothing here writes to the Pi's EEPROM. An SD card with Raspberry Pi OS starts as before.

## 5. XNU 26.5 (needs your own copy)

Read "[What this repository does not contain](../README.md#what-this-repository-does-not-contain)" first. You need the image of **XNU
26.5 (25F71)**, that version exactly: the kernel source belongs to it, and some offsets are only right for it.

This part is **not automatic**. The steps, with links to the details:

| Step | With |
|---|---|
| Unpack the system image and its cryptexes | an AEA decryption tool (not included in this repository), 7-Zip, `tools/decmpfs.py` ([M12](M12-macos26-plan.md)) |
| A first root with Apple's dyld and a few programs | `tests/qemu/mk-u2-sd.sh`, `tests/qemu/run-u2.sh` |
| launchd and text login | `tests/qemu/mk-u3-sd.sh`, `tests/qemu/mk-u3-firstboot.sh` |
| WindowServer, login window, desktop | `tests/qemu/mk-u3-gui.sh` ([M13](M13-macos-gui.md)) |
| Files for the Pi | `GUI=1 tests/qemu/mk-u3-pi.sh`, `build/add-u2-partition.ps1` |
| Owners of the services' folders, which unpacking loses | `tools/mac_owners.py` |
| Network, automatic login, SSH | `build/pi-update-tree.sh`, `userland/update/install.sh` ([M15](M15-network.md)) |

**XNU 12.6 (21G115), a trial** (DEVLOG 2026-12-26, late, and 2026-12-27): the same kernel with the boot argument `macos12=1` runs its programs, shell,
`launchd` and, since 2026-12-27, its desktop in QEMU, and since 2027-01-01 on the Pi. `tests/qemu/mk-mac12-sd.sh` makes its image, `mk-mac12-first.sh` does its long first login; how it gets next to
26.5 on the drive of the Pi: [M16](M16-two-systems.md). Its cache is in /System/Library/dyld, so both image builders get
`CACHE=/System/Library/dyld`, with OS, DSC and OUT pointing to its files; the expected results are `tests/qemu/U3-*-12-expected.txt`.

## 6. Metal on the Pi's GPU

```sh
git clone https://github.com/Cam396/ProjectMalum refs/Cam396_ProjectMalum
git -C refs/Cam396_ProjectMalum checkout f216287
# put mesa/mesa-26.3.2.tar.xz and llvm/llvm-project-23.1.7.src.tar.xz into PIE_WORK (build/local.env)
# [26.04], as root
bash graphics/build.sh pc mac
bash graphics/metal/build.sh llvm plugin tests
```

How the parts work together: [graphics/README.md](../graphics/README.md) and [M14](M14-gpu.md). QEMU has no such GPU: only the real Pi
can show whether it works.

## 7. Wi-Fi, sound, Bluetooth

```sh
# [26.04], as root, after step 2 with KEXTS=1 and build/kernel-dev.sh
bash build/wifi.sh                              # driver, tool, the chip's firmware (download, about 3 MB)
bash build/audio.sh; bash build/bluetooth.sh    # drivers, sound plug-in, tools
bash build/wifi-menu.sh                         # menu for choosing a network
bash build/pi-extras.sh                         # out/pi-extras: files.tar and install.sh for a Pi that runs
bash tests/audio/run.sh                         # how good the sound's signal path is, on the PC
```

What the parts do: [M15](M15-network.md) (Wi-Fi), [M17](M17-sound-bluetooth.md).
