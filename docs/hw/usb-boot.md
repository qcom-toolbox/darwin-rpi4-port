# Booting from a USB drive (external HDD/SSD) instead of an SD card

The Pi 4 firmware loads everything American Pi(e) needs into RAM before it starts: the
firmware files, `config.txt`, `american-pie.bin` and the bundle (kernel plus HFS+ RAM disk)
as the initramfs. American Pi(e) and the kernel never read the drive: the root filesystem is
the RAM disk (`rd=md0`). So booting from USB changes nothing for M1–M8.
(Since M9 the root can also be a partition of that drive: the kernel then reads it through its own PCIe, xHCI and USB storage
drivers.)

## The Pi side (check, do not change unless needed)

- The EEPROM bootloader's `BOOT_ORDER` must include USB mass storage (`4`). Raspberry Pi
  EEPROM releases since late 2020 default to `0xf41`: SD card first, then USB, then retry.
  Check from Raspberry Pi OS with `rpi-eeprom-config`. If USB is missing, change it with Raspberry Pi
  Imager ("Bootloader → USB Boot") yourself. This project never writes the EEPROM.
- Remove the SD card, or the firmware tries it first.
- Use the **blue USB 3.0 ports**. The Pi 4's USB ports share about 1.2 A. A 2.5" spinning hard
  drive can need more at spin-up: if it clicks or does not boot, use a powered USB hub or a
  drive with its own power supply.

## The drive

The first partition must be **FAT32** (MBR partition table; recent EEPROMs also accept GPT).
Its top level holds:

| File | From |
|---|---|
| `start4.elf`, `fixup4.dat` | Raspberry Pi firmware (raspberrypi/firmware `boot/`, the same commit as the DTB, 65b6a5a7) |
| `bcm2711-rpi-4-b.dtb` | same |
| `overlays/disable-bt.dtbo` | same (needed for the serial console, see serial-console.md) |
| `american-pie.bin` | `make -C bootloader/american-pie` |
| `xnu.bundle` | `out/m8.bundle` (build/rootfs-m8.sh), renamed |
| `config.txt` | below |
| `cmdline.txt` | below |

`config.txt`:

```
arm_64bit=1
kernel=american-pie.bin
initramfs xnu.bundle followkernel
enable_uart=1
dtoverlay=disable-bt
```

`cmdline.txt` (one line; the firmware puts it in the device tree's `bootargs`, and American Pi(e)
adds the bundle's own `rd=md0 debug=0x8 serial=3 -v` after it):

```
-v
```

Everything else on the drive is left alone, so a drive that already holds other partitions keeps them.

## State

- The real Pi starts from such a drive since 2026-12-17 (docs/DEVLOG.md); also with an HFS+ system on a second partition (M9).
- build/stage-pi-boot.sh assembles this partition's files into out/pi-boot/ (pinned firmware, hashes in
  build/pi-firmware.sha256). Copying them to a drive is a separate, manual step.

## Done on 2026-12-17

- The project owner's 120 GB SSD in an ASMedia ASM1153E USB enclosure was erased, at their
  request, with `build/prepare-pi-usb-drive.ps1` (elevated; it refuses any disk that is not the
  expected USB disk). It now has an MBR with one active 1 GiB FAT32 partition (type 0x0C, label
  PIBOOT); the remaining ~110 GB is unallocated.
- `out/pi-boot/*` was copied there, and all 8 files were checked against `out/pi-boot.manifest`
  (SHA-256). The lines to expect on the serial console are in `tests/hw/first-boot-expected.txt`.
