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
