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
| Name and version (`version.h`): banner line and the ADT `/chosen firmware-version` now read `American Pi(e) 0.0.2 (pieboot 0.1.4)` | `version.h`, `main.c` |
| Output file is `american-pie.bin` (was `pieboot.bin`) | `Makefile` |
| Debian packaging removed | `debian/` |
| PSCI SYSTEM_OFF switches off: it marks the reset as a halt (partition 63 in PM_RSTS, as Linux does) and lets the watchdog reset the chip; the firmware then stays off. Before, only the calling CPU was parked, and XNU panicked 30 s later ("Halt/Restart Timed Out") | `psci.c` |
| Boot-arg `pieboot.fbsize=WIDTH,HEIGHT` (320 to 4096, 200 to 4096; in the bundle's arguments or the device tree's): a framebuffer of that size. The HDMI mode stays, the firmware scales the picture. Fewer pixels to draw for a CPU-drawn GUI | `main.c`, `mbox.c` |
| The CPUs' counter ticks at 24 MHz instead of 54 MHz (ARM_LOCAL's prescaler at 0xff800008 = 0x38e38e39), measured against the 1 MHz system timer; if it is not right, the old value comes back and the kernel is told 54 MHz. Reason: XNU's Swift runtime turns deadlines into ticks with a fixed 3/125, the factor for Apple's 24 MHz; with 54 MHz every `Task.sleep` and timeout ends at once | `timer.c`, `main.c` |
| A menu for a bundle with several systems, see below | `menu.c`, `main.c`, `uart.c`, `fbcon.c`, `mkbundle.py` |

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

## Several systems in one bundle

The systems share the kernel and differ in their boot-args, above all in `rd=`, the root partition:

```sh
python3 mkbundle.py -o xnu.bundle -k ../../out/xnu/kernel.development.bcm2711 -a "debug=0x8 serial=3" \
    -s "macos26=XNU 26.5: rd=disk0s4" \
    -s "macos12=XNU 12.6: rd=disk0s2 macos12=1" --start macos26 --timeout 10
```

Before the kernel starts, a menu shows them on the HDMI screen and the serial console. `--start` names the one that starts
by itself when the time is up.

| Key (USB keyboard or serial console) | What it does |
|---|---|
| `1` to `9` | starts that system |
| arrow up, arrow down, or `k` and `j` | moves the mark, and gives 60 s more |
| Enter | starts the marked one |

- **USB keyboards** work since 0.0.4 (0.0.3 had them, but not on a real Pi) (`usbkbd.c`), also behind hubs and when plugged in while the menu is there. The line below
  the systems says whether one was found. It is looked for only when there is a question, and the controller and its PCIe bridge
  are switched off again before the system starts. `pieboot.usb=0` in `cmdline.txt` leaves them alone.
- The system can read what the menu saw in its boot-args (`sysctl kern.bootargs`): `pieboot.usbkbd=ok,1,4` is a working
  controller, one keyboard, four devices. Instead of `ok` stands what did not work.
- In `cmdline.txt` (the FAT partition), `pieboot.system=NAME` changes which one starts by itself, and `pieboot.menu=SECONDS`
  the time; `pieboot.menu=0` starts it without a menu.
- The chosen system's boot-args come before those of `cmdline.txt`: the kernel takes the first of two with the same name.
- `pieboot.fbsize=` is read before the menu, so all systems get the default one's.
- The menu always goes on by itself, and other keys and damaged characters do nothing. It keeps a fallback boot's watchdog
  (`pieboot.fallback=1`) from running out.
- The bundle's `bootargs` entry holds the default system's boot-args. An older boot loader, or one that finds the table
  damaged, starts that system.

The layout of the table is in `mkbundle.py`. Tests: `make test` (table and keys),
`python3 tests/qemu/menu-test.py`, and `python3 tests/qemu/usbkbd-test.py` for USB keyboards.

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
