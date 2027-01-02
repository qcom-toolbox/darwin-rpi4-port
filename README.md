# darwin-rpi4-port

Darwin (Apple's open-source XNU kernel) on the **Raspberry Pi 4 Model B, 8 GB**, started by our own bootloader
**American Pi(e)**. No virtual machine and no Linux underneath.

With files from your own copy of Apple's operating system (version 26.5), the kernel also runs its programs, up to the desktop, which the Pi's own
GPU draws through Metal.

![Cubes behind a pane of frosted glass, drawn by the Raspberry Pi 4's GPU through Metal](docs/images/metal-on-the-pi4.png)

*Our own test program (`tests/metal/picture.m`), drawn through Metal by the Pi 4's V3D 4.2 GPU.*

> [!WARNING]
> This is an experiment, not a product. There is no image to download and no installer. It is slow, and **XNU's
> protections are largely missing** (see [Security](#security)). Do not use it with an account or data that matter to you.

## What this repository does not contain

**No file of Apple's operating system is in this repository, and none will be added**: no system image, program, library, key, icon or
screenshot. The only Apple code here is what Apple publishes itself under the APSL, as context lines in our XNU patches.

- The Darwin part (kernel, shell, tools) is built from published source code only.
- The XNU part needs files that you take from **your own** copy of Apple's operating system 26.5 (25F71). The scripts work on your computer
  and leave the results there.
- Apple's operating system licence allows it on Apple computers only. **Running it on a Raspberry Pi is outside that licence.**
  Whether you do that is your own decision and responsibility. Do not open issues that ask for Apple's files, or offer them.

This project is not affiliated with, or endorsed by, Apple Inc., Raspberry Pi Ltd or Broadcom Inc. macOS, Metal and Safari are
trademarks of Apple Inc. Raspberry Pi is a trademark of Raspberry Pi Ltd.

## What works

State of 2 January 2027. "Pi" means seen on the real board; QEMU does not count as proof here.

| | State | Where |
|---|---|---|
| Boot from a USB drive, all 4 cores, 8 GB | works | Pi |
| Serial console, text on HDMI, USB keyboard and mouse | works | Pi |
| USB drives, HFS+ system that keeps its changes | works | Pi |
| Gigabit Ethernet, DHCP | works | Pi |
| Darwin with a shell and basic tools, built from source | works | Pi, QEMU |
| Weston (Wayland) with a terminal on Darwin, drawn by the CPU | works | Pi |
| XNU 26.5: login and desktop with Finder, Dock, System Settings, Terminal | works, slowly | Pi, QEMU |
| XNU 26.5: network settings, SSH, automatic login | works | Pi, QEMU |
| XNU 26.5: switching off | works in QEMU; not yet seen on the Pi | QEMU |
| Metal on the V3D 4.2 GPU | 6 of 7 of ProjectMalum's tests; the 7th needs instructions this GPU lacks | Pi |
| XNU's desktop drawn by the GPU | works; 20 to 30 frames per second in simple animations | Pi |
| Safari | shows simple pages; draws with the CPU so far | Pi |
| XNU 12.6 next to 26.5, chosen in the boot menu with a USB keyboard; its desktop drawn by the GPU, WebGL in Safari | works | Pi |
| Wi-Fi | the driver finds the networks around; none joined yet | Pi |
| Sound from the headphone jack, Bluetooth | drivers and a plug-in for XNU's sound server ([M17](docs/M17-sound-bluetooth.md)); not yet on the Pi | QEMU |
| Sound over HDMI, sleep, other screen sizes than the one set at boot | not done | |

The desktop appears about 2 minutes after switching on. Measurements, failures and open questions are in the
[development log](docs/DEVLOG.md).

## How it works

```
Raspberry Pi firmware
  └─ American Pi(e)          bootloader: describes the board to XNU, sets up CPUs, timer and screen
       └─ XNU 12377.121.6    Apple's kernel source + Blueberry Pie OS's board support + our patches
            ├─ Darwin        shell and tools from Apple's published source
            └─ XNU 26.5    your own copy of Apple's programs
```

XNU's programs expect an Apple chip. The Pi 4's Cortex-A72 is an older design, so three things stand in for what is missing:

- **Instructions.** Pointer authentication, atomics, half-precision and crypto instructions do not exist on this CPU. The
  kernel replaces them in memory where it can and emulates the rest ([xnu/a72](xnu/a72)).
- **Page size.** Apple's programs use 16 KB pages, the Cortex-A72 only has 4 KB ones. The kernel hides the difference
  ([xnu/patches](xnu/patches)).
- **Graphics.** Our own drivers stand in for Apple's screen, surface, input and GPU drivers ([xnu/graphics](xnu/graphics)). Metal comes from
  ProjectMalum's plug-in for the Raspberry Pi 5, changed for the Pi 4's older GPU ([graphics](graphics)).

## Getting started

You need a Linux system (Ubuntu 26.04 and 24.04 in WSL are what we use). The bootloader alone takes a few minutes; it starts in QEMU without a Pi:

```sh
bash build/qemu.sh                      # once: a pinned QEMU with the Raspberry Pi 4 machine
bash tests/qemu/fetch-dtb.sh            # once: the board's device tree
make -C bootloader/american-pie
bash tests/qemu/run-raspi4b.sh          # four lines with PASS
```

The kernel, Darwin, the drive for the Pi and the XNU part are described in **[docs/BUILDING.md](docs/BUILDING.md)**.

For the real board: a Raspberry Pi 4 Model B with 8 GB (the only one tested), a USB drive that may be erased, and a 3.3 V serial adapter
([wiring](docs/hw/serial-console.md)). Nothing here writes to the Pi's EEPROM.

## Repository

| Folder | Contents |
|---|---|
| [bootloader/american-pie](bootloader/american-pie) | the bootloader, based on pieboot |
| [xnu](xnu) | [patches](xnu/patches/README.md) for the kernel, instruction emulation, drivers for XNU's graphics, sandbox stand-in |
| [graphics](graphics) | Mesa's shader compiler and the Metal plug-in for V3D 4.2 |
| [userland](userland) | small programs, start scripts and settings for both systems |
| [build](build) | build scripts, and scripts that write the Pi's drive |
| [tests](tests) | QEMU runs, expected output from the real Pi, tests for the PC and for the GPU |
| [tools](tools) | image, census and measuring tools |
| [docs](docs/README.md) | plans, findings, decisions and the development log |

## Security

The XNU system that results is **much less protected than XNU on a Mac**:

- The sandbox accepts every request and enforces nothing.
- System programs count as signed by Apple without a check of the certificate, and page hashes are not checked.
- Programs that use the GPU share one address space there: one can read what another has drawn.
- With automatic login, whoever has the drive can read the password.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). In short: one tested change at a time, say where a result comes from (QEMU or the real
Pi), and nothing that belongs to Apple.

## Credits

This port stands on the work of others:

- **[Blueberry Pie OS](https://github.com/blueberrypieos)**: XNU's support for the Pi's chips, drivers, the toolchain, and pieboot
- **[ProjectMalum](https://github.com/Cam396/ProjectMalum)** and **[pectin](https://github.com/Cosmo/pectin)**: Metal and
  XNU's graphics on the Raspberry Pi 5
- **[starbite](https://github.com/starbite-project/starbite)**: emulation of arm64e instructions, 16 KB pages on a 4 KB kernel
- **[Mesa](https://mesa3d.org)**: the compiler for Broadcom's GPU
- **Apple**: XNU and the rest of Darwin, published as open source

## Licence

Our own work is under the [BSD 2-Clause licence](LICENSE). Parts that come from others keep their licence: patches to XNU are
under the APSL 2.0, most of the graphics code is under the MIT licence. The SPDX line at the top of a file decides; the whole list is in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
