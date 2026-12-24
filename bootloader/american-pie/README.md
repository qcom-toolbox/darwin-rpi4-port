# American Pi(e)

The boot shim that starts XNU on the Raspberry Pi 4 Model B (BCM2711) for the
darwin-rpi4-port project.

American Pi(e) is a fork of **pieboot 0.1.4**
(https://github.com/blueberrypieos/pieboot, tag `0.1.4`, commit `2fde8cd`),
BSD-2-Clause. pieboot's original documentation is kept unchanged in
[README.pieboot.md](README.pieboot.md); everything it says about the boot
contract, the ADT, placement, PSCI and the framebuffer still applies.

## What changed from pieboot

| Change | Where |
|---|---|
| Name and version (`version.h`): banner line and the ADT `/chosen firmware-version` now read `American Pi(e) 0.0.1 (pieboot 0.1.4)` | `version.h`, `main.c` |
| Output file is `american-pie.bin` (was `pieboot.bin`) | `Makefile` |
| Debian packaging removed | `debian/` |
| PSCI SYSTEM_OFF switches off: it marks the reset as a halt (partition 63 in PM_RSTS, as Linux does) and lets the watchdog reset the chip; the firmware then stays off. Before, only the calling CPU was parked, and XNU panicked 30 s later ("Halt/Restart Timed Out") | `psci.c` |
| Boot-arg `pieboot.fbsize=WIDTH,HEIGHT` (320 to 4096, 200 to 4096; in the bundle's arguments or the device tree's): a framebuffer of that size. The HDMI mode stays, the firmware scales the picture. Fewer pixels to draw for a CPU-drawn GUI | `main.c`, `mbox.c` |
| The CPUs' counter ticks at 24 MHz instead of 54 MHz (ARM_LOCAL's prescaler at 0xff800008 = 0x38e38e39), measured against the 1 MHz system timer; if it is not right, the old value comes back and the kernel is told 54 MHz. Reason: XNU's Swift runtime turns deadlines into ticks with a fixed 3/125, the factor for Apple's 24 MHz; with 54 MHz every `Task.sleep` and timeout ends at once | `timer.c`, `main.c` |

**Unchanged on purpose:** the boot protocol names. The ADT properties
`pieboot,*`, the boot-args `pieboot.*` and `pieboot-kernel=`, and the bundle
magic `PIEBUNDL` are part of the interface the kernel reads (the Blueberry Pie
OS kernel, for example). Renaming them would break boot. See
[docs/adr/0001-american-pie-from-pieboot.md](../../docs/adr/0001-american-pie-from-pieboot.md).

The RK3566/RK3568 and Allwinner H700 display code is still present and still
built. Removing it is a separate, tested change.

## Build

Needs clang-20, ld.lld-20 and llvm-objcopy-20 (Ubuntu 24.04: `clang-20 lld-20 llvm-20`).
On Windows, build inside WSL:

```sh
make            # american-pie.bin
make test       # host unit tests (placement, overlay, panel data); needs only cc
```

## Install on a Pi 4 (does not touch the EEPROM or firmware files)

Copy `american-pie.bin` to the SD card's FAT boot partition and add to `config.txt`:

```
arm_64bit=1
kernel=american-pie.bin
initramfs xnu.bundle followkernel
enable_uart=1
dtoverlay=disable-bt
```

`dtoverlay=disable-bt` is required: without it the Pi 4's PL011 (which American Pi(e) and
the kernel use) is wired to Bluetooth, not to header pins 8/10. Wiring and terminal settings
are in [docs/hw/serial-console.md](../../docs/hw/serial-console.md).

Use a spare SD card, or `tryboot`, so the normal boot can always be restored.

## License

BSD-2-Clause; see [LICENSE](LICENSE) (pieboot authors' copyright retained).
