# Development log

## 2026-12-16: M0 research, day 1

- Created the project folder and `refs/` with shallow clones: blueberrypieos/pieboot, blueberrypieos/xnu, Cam396/ProjectMalum, HackSucks/HackintARM, Inokinoki/xnu-bcm2837-hackintosh, A64Core/A64CorePkg, steventroughtonsmith/GenericBooter-RPi, apple-oss-distributions/xnu.
- Confirmed: XNU 27 "Golden Gate" is real (announced at WWDC, June 2026).
- Confirmed: no existing project is called "American Pi(e)". It is the user's own bootloader, to be written.
- Newest public XNU source tag: xnu-12377.121.6 (Darwin 25 line). No XNU 27 kernel source is public.
- QEMU Cortex-A72 model: ID_AA64MMFR0 = 0x00001124 (no 16 KB granule), ID_AA64ISAR0 = 0x00011120 (no LSE). To be checked on real silicon in M2.
- Main finding: Blueberry Pie OS (xnu-12377.121.6 plus BCM2711 patches, BSD-2 drivers) and pieboot (BSD-2) already boot XNU on the Pi 4. tansanrao/xnu-on-pi reached zsh on QEMU raspi4b.
- Wrote docs/M0-research-report.md (draft 1).
- Open decisions: D1 (American Pi(e) from scratch vs pieboot fork), D2 (language), D3 (direct kernel8.img vs U-Boot chainload), U4 (XNU build host).
- Nothing has been built or run on hardware yet.
