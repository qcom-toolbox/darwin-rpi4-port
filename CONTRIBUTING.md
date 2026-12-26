# Contributing

Reports from other Raspberry Pi 4 boards, corrections and patches are welcome.

## Rules

1. **Nothing that belongs to Apple.** No files from XNU or an IPSW, no decrypted images, no keys, no disassembly, no screenshots of
   XNU. Names, counts, checksums and your own description of what a program does are fine.
2. **No code from projects under the GPL**, such as Linux, in the kernel or in our programs. Reading a driver to learn what a
   register does is fine: say in a comment which one it was.
3. **One change at a time, and tested.** Two untested parts at once make it impossible to tell which one failed.
4. **Say where a result comes from**: QEMU or the real Pi, with the numbers. "Should work" is an assumption: mark it `[HYP]`.
   Failures belong in the log too.
5. **Say whose work it is.** New files need an SPDX line. What comes from others keeps its copyright line and goes into
   [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
6. Nothing may write to the Pi's EEPROM. Scripts that write a drive have to check that it is the expected one.

## Before you send a change

```sh
bash tools/check_repo.sh                 # a few seconds: licences, links, scripts, files that do not belong here
bash tests/qemu/run-raspi4b.sh           # after a change to the bootloader
bash tests/qemu/run-m8-suite.sh          # after a change to the kernel or to Darwin's programs
```

Small parts have their own tests on the PC: `tests/a72patch`, `tests/a72stub`, `tests/lwcr`, `tests/scanout`, `tests/v3d42`, and `make test` in
`userland/fatput` and `userland/growfs`. In `bootloader/american-pie`, `dsipanel-test` fails in the original pieboot 0.1.4 too; it is
about displays of other boards.

Add what you did and saw to the end of [docs/DEVLOG.md](docs/DEVLOG.md), with the date. If an XNU patch and its source folder
(`xnu/a72`, `xnu/graphics`, `xnu/sandbox`) both contain a file, change both.

## Reporting a problem

Please give: the board and its memory, the commit, the script and its output. If the Pi does not start, the serial log from the bootloader's first line on.
**Look through logs first**: they can contain the board's serial number, its MAC address and names in your network.

A contribution is accepted under the licence of the file it changes; new files are under BSD-2-Clause unless they say otherwise.
