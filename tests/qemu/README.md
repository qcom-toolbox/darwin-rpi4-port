# QEMU raspi4b smoke tests

A fast development loop only: **not milestone acceptance** (that is the real Pi 4 over serial).
QEMU's raspi4b has no PCIe, GENET, RNG200 or thermal sensor (it disables them in the DTB),
and its FDT describes only the first RAM bank.

One-time setup, inside WSL Ubuntu:

```sh
build/qemu.sh                 # pinned QEMU v11.1.4 -> ~/opt/qemu-v11.1.4 (Ubuntu 24.04's 8.2 has no raspi4b)
tests/qemu/fetch-dtb.sh       # pinned bcm2711-rpi-4-b.dtb, checked against its .sha256
make -C bootloader/american-pie
```

Run:

```sh
tests/qemu/run-raspi4b.sh                         # checks tests/qemu/M1-expected.txt
tests/qemu/run-raspi4b.sh FILE SECONDS -- ARGS    # other expectations, run time, extra QEMU args
```

Each run writes `tests/qemu/logs/raspi4b-<UTC time>.log` (git-ignored) with the QEMU version and
the sha256 of the bootloader and DTB used.

## M3: a Mach-O payload

```sh
make -C tests/payloads/m3-hello      # m3-hello.macho (ELF linked, wrapped by tools/elf2macho.py)
tests/qemu/run-raspi4b.sh tests/qemu/M3-expected.txt 6 -- -initrd tests/payloads/m3-hello/m3-hello.macho
```

The payload is linked at 0xfffffe0007004000 like an xnu kernel, entered at EL1 with the MMU off,
and prints the CPU ID registers, boot_args and the ADT root properties.

## M4: the Blueberry Pie BCM2711 kernel

```sh
# in Ubuntu-26.04 (after build/darwin-toolchain.sh):
wsl -d Ubuntu-26.04 -u root -- bash build/xnu-bcm2711.sh          # -> out/xnu/kernel.development.bcm2711
# in Ubuntu (QEMU):
tests/qemu/run-raspi4b.sh tests/qemu/M4-expected.txt 25 -- \
    -initrd out/xnu/kernel.development.bcm2711 -append "debug=0x8 serial=3 -v"
```

## M7: HFS+ RAM-disk root and a PID 1

```sh
# in Ubuntu-26.04:
wsl -d Ubuntu-26.04 -u root -- bash build/hfs-tools.sh     # once: mkfs.hfsplus + libdmg-hfsplus
wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m7.sh     # -> out/m7-root.hfs, out/m7.bundle
# in Ubuntu (QEMU):
tests/qemu/run-raspi4b.sh tests/qemu/M7-expected.txt 40 -- -initrd out/m7.bundle
```

## M8a: dyld + libSystem + a dynamic program

```sh
wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m8.sh     # -> out/m8.bundle (+ out/m8-root.manifest)
tests/qemu/run-raspi4b.sh tests/qemu/M8a-expected.txt 45 -- -initrd out/m8.bundle
```

## M8b: an interactive shell on the console

```sh
wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m8.sh       # builds userland/sh too
INPUT=tests/qemu/M8b-input.txt INPUT_DELAY=35 INPUT_GAP=6 \
    tests/qemu/run-raspi4b.sh tests/qemu/M8b-expected.txt 100 -- -initrd out/m8.bundle
```

`INPUT` lines are typed into the UART. Under QEMU's emulation a dynamic program takes a few
seconds to start, so use gaps long enough for each command to finish (see DEVLOG M8b).

## M8c: base tools

```sh
wsl -d Ubuntu-26.04 -u root -- bash userland/tools/check.sh    # build + check: libSystem-only
wsl -d Ubuntu-26.04 -u root -- bash build/rootfs-m8.sh
INPUT=tests/qemu/M8c-input.txt INPUT_DELAY=35 INPUT_GAP=8 \
    tests/qemu/run-raspi4b.sh tests/qemu/M8c-expected.txt 140 -- -initrd out/m8.bundle
```

## M8: read-write root

```sh
INPUT=tests/qemu/M8rw-input.txt INPUT_DELAY=35 INPUT_GAP=8 \
    tests/qemu/run-raspi4b.sh tests/qemu/M8rw-expected.txt 110 -- -initrd out/m8.bundle
```

## American Pi(e)'s menu for several systems

```sh
python3 tests/qemu/menu-test.py                 # 17 cases: keys, countdown, cmdline.txt's arguments, a damaged table; 10 s
python3 tests/qemu/menu-test.py -p DIR number   # only the cases with "number" in their name, with pictures of the screen
python3 tests/qemu/usbkbd-test.py               # 15 cases: the menu with USB keyboards, hubs, a drive and a mouse, on QEMU's "virt" board; 30 s
```

`dual-disk.sh` joins the first partitions of several images into one read-only drive, without copying them, so that one
bundle can start each of them (its header says how).
