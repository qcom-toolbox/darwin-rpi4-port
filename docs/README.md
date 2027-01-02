# Documents

Start with the [README](../README.md) of the project, then [BUILDING.md](BUILDING.md).

| Document | What it is |
|---|---|
| [BUILDING.md](BUILDING.md) | how to build and start each part |
| [DEVLOG.md](DEVLOG.md) | **the record**: every test, with numbers, mistakes and open questions, in order of time. When another document disagrees, the newest entry here is right |
| [hw/serial-console.md](hw/serial-console.md), [hw/usb-boot.md](hw/usb-boot.md) | wiring of the serial console, starting from a USB drive |

## By milestone

| Milestone | Document | State |
|---|---|---|
| M0 research | [M0-research-report.md](M0-research-report.md) | history: written before the first line of code |
| M1 to M7 bootloader, kernel, first process | DEVLOG, 2026-12-16 to 17 | done |
| M8 shell and tools | [M8-plan.md](M8-plan.md) | done |
| M9, M10 drive, USB, Ethernet, HDMI | DEVLOG, 2026-12-17 to 18 | done |
| M11 Wayland desktop on Darwin | [M11-graphics-investigation.md](M11-graphics-investigation.md) | works; not continued, XNU's own desktop took its place |
| M12 XNU's programs | [M12-census.md](M12-census.md) (what the CPU lacks), [M12-other-projects.md](M12-other-projects.md), [M12-macos26-plan.md](M12-macos26-plan.md) | done |
| M13 XNU's desktop | [M13-macos-gui.md](M13-macos-gui.md) | works |
| M14 GPU | [M14-gpu.md](M14-gpu.md) | works; being made faster |
| M15 network and login | [M15-network.md](M15-network.md) | Ethernet, SSH and login work; Wi-Fi open |
| M16 XNU 12.6 next to 26.5 | [M16-two-systems.md](M16-two-systems.md) | both start from the menu on the Pi (2027-01-01) |
| M17 sound, Bluetooth, Wi-Fi menu | [M17-sound-bluetooth.md](M17-sound-bluetooth.md) | in QEMU; not yet on the Pi |

Decisions: [adr/0001](adr/0001-american-pie-from-pieboot.md) (bootloader from pieboot), [adr/0002](adr/0002-xnu-build-host-wsl.md)
(XNU is built on Linux).

## Words used here

- **The owner**: the person who runs this project and owns the Pi and the copy of XNU it uses.
- **[SRC], [DOC], [CLAIM], [HYP], [MEAS]**: read in source code, read in documentation, claimed by someone else, assumed, measured here.
- **QEMU / the Pi**: a result from QEMU never counts as one from the real board.
- **m8.bundle, xnu.bundle**: kernel, start arguments and RAM disk in one file, for the bootloader.
