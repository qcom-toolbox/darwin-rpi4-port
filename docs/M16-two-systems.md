# M16: XNU 12.6 beside XNU 26.5 on the Pi's drive

**State 2027-01-01: all steps are done on the Pi. The menu starts 26.5 by itself and 12.6 with key 2 over the serial line; 12.6 shows its
desktop, has 40.1 GB and answers over SSH. With the wire, the second set of boot files starts.** Every step below that writes to
the Pi's drive needs the owner's go-ahead.

Goal: the bootloader asks which system to start, and XNU 12.6 Monterey is installed over the network, without carrying
the drive to the PC. Both systems run on the same kernel; 12.6 needs the boot argument `macos12=1`.

## The drive

120.0 GB with an MBR table (four entries, all in use).

| Entry | Now | Afterwards |
|---|---|---|
| 1 | PIBOOT, 1.07 GB | the same |
| 2 | M9Root, our own text system, 2.1 GB | the same; third entry of the menu, for repairs |
| 3 | U2Root, a test system from the first days of XNU 26.5, 6.3 GB | **XNU 12.6, 40.1 GB**, behind entry 4 |
| 4 | XNU 26.5, 110.5 GB, 24.4 GB of it used | XNU 26.5, 70.5 GB (67200 MiB), same start, still `disk0s4` |

Entry 3 is given up as an entry only. The 6.3 GB where U2Root lies are not written to, so the old table makes it whole
again. The price: these 6.3 GB stay unused.

Entries need not be in the order of their places on the drive. 26.5 keeps its number, so nothing in it has to change.

## Steps

All of this has been done once on a copy of the drive in QEMU, there and back (DEVLOG 2026-12-27). Commands run on the Pi as root
over the serial line, files come over SSH and wait in /private/var/root (XNU empties /tmp at every start). The scripts check first and stop at the first
thing that is not as expected; without their last word they only check.

| | Step | What it writes | Way back |
|---|---|---|---|
| 0 | Copy /Users, /Library and /private to the PC (about 1 GB). The rest of 26.5 can be made again from the recipe | nothing but a pipe in /tmp | |
| 1 | `put-files.sh` in `1-fallback`: today's bootloader and kernel under their second names, and a choice in config.txt | three files of PIBOOT | the old config.txt |
| 2 | `make-room.sh 67200 3 shrink`: 26.5's file system becomes shorter, while it runs. Programs have to wait meanwhile. Also `chown 0:0 /`: the root folder has no owner so far | file system of entry 4 | `growfs volume / grow` |
| 3 | `make-room.sh 67200 3 split`, then a restart | one sector, the partition table; the old one is kept in a file, on the Pi and on the PC. A line in 26.5's /etc/fstab: it does not mount 12.6 by itself, and if asked to, only for reading | `make-room.sh 67200 3 back`, restart, `growfs volume / grow` |
| 4 | `putimage disk0s3 write`: takes the image as a stream over SSH, checks each piece, writes it and compares everything at the end | entry 3 only | not needed: 26.5 does not look at it |
| 5 | `put-files.sh` in `2-menu`: kernel with both systems' boot arguments, bootloader 0.0.2; then a restart | two files of PIBOOT | the wire (below), then the old files |
| 6 | Start 12.6 from the menu, `growfs volume / grow` in it | entry 3 only | choose 26.5 |

**The restart in step 3 is necessary before step 4.** Until then the running system still writes a second copy of its
volume header to the end of its old partition, which is the end of the new one.

**Between steps 3 and 4 XNU may say that it cannot read a disk** and offer to initialize it. That is the new, still empty
partition: "Ignore" is the right answer.

Step 0 in detail. On the Pi, as root: `mkfifo -m 600 /tmp/pipe; chown pi /tmp/pipe; tar -cf /tmp/pipe -C / Users Library private`. On
the PC: `ssh pi@... 'cat /tmp/pipe' > pi-before.tar`.

Step 4 in detail. On the Pi, as root: `mkfifo -m 600 pipe; chown pi pipe; chmod 755 putimage; ./putimage disk0s3 write < pipe`. On the PC:
`tools/image_stream.py IMAGE 1048576 > STREAM`, then `ssh pi@... 'cat > .../pipe' < STREAM`. If the connection breaks, the
program says so, and the step starts again.

Step 6 in detail. 12.6 has the same user and accepts the same key over SSH as 26.5, but it is another computer to `ssh`: it makes a
host key of its own. `ssh -o HostKeyAlias=pi-monterey ...` keeps the two apart; without it `ssh` refuses, and rightly.
It logs in by itself, with the password that 26.5 had at first. A password changed in 26.5 since then does not apply to 12.6.

## Time

Measured on the Pi (2026-12-27): 34 MB/s over SSH, 76 MB/s for putimage's checksums. The image has 17 GB without its
zeros: about 15 minutes to send and write, 5 to compare (estimated; it was 26 and 20 on 2027-01-01: the drive took 12 MB/s and gave 16). The rest is waiting for restarts. Apple's own tools were no use here: `gunzip`
does 5 MB/s on the Pi, `shasum` 10, `openssl` 1, because they use instructions that the Cortex-A72 lacks and the kernel
has to stand in for.

## If a new boot file does not start

So far this would have meant carrying the drive to the PC. After step 1 there is a way without: the firmware reads
`[gpio5=0]` in config.txt (https://www.raspberrypi.com/documentation/computers/config_txt.html, "The GPIO filter").
**A wire between pin 29 (GPIO 5) and pin 30 (ground), which are next to each other, while the power is switched on, starts
the bootloader and the kernel of 2026-12-26**, which know only XNU 26.5. Without the wire the pin is
high: GPIO 0 to 8 have a pull-up from the start (`gpio_default_pullstate_2835`, also used for the 2711, in
https://github.com/RPi-Distro/raspi-gpio). This can be tried right after step 1, when both ways still lead to the same system. Both sets of files are equal
then, so only the firmware can say which one it took: with `uart_2ndstage=1` in config.txt it writes the names of the files that it loads to the serial line.

Step 1 itself has no such way back: if the firmware did not read the new config.txt as expected, the drive would have to go
to the PC once. So config.txt is written last, after both files that it names have been read back.

The wire does not help against a broken partition table or file system. For that there is step 0, and the kept first sector.

## The menu

American Pi(e) 0.0.2 counts down ten seconds on the screen and starts 26.5 if nobody answers. **Keys work over the serial
line only**: the bootloader has no USB keyboard driver. Without the serial line, `pieboot.system=macos12` in cmdline.txt
sets what starts by itself; `fatput` changes that file over SSH from either system.

## What only the Pi could show (2027-01-01)

- Keys over the serial line reach the menu.
- 12.6 runs on the real hardware. The GPU draws it since that evening; the plug-in is now built for 12.6 and 26.5 together, 26.5 still has
  the build before. `macgpu=0` in 12.6's menu line has no effect, because `macgpu=1` in cmdline.txt comes later.
- 12.6 gets on the network, SSH answers about a minute after the start.
- 26.5 runs on the new kernel, drawn by the GPU.
- 12.6 has the effects of a Mac with a GPU (transparency, animations) since `reduceTransparency` and `reduceMotion` are 0. Images made here set them to 1,
  for the processor's sake, unless `tests/qemu/mk-mac12-sd.sh` runs with `GPU=1` (that option has not been used for an image yet).
- Apple's malloc of XNU 12 gives back the wrong memory on a kernel with pages of 4 KiB; WindowServer once ended because of it. xnu/patches/0022.
- 26.5 starts from the menu after 12.6.
- The menu can be answered without seeing it, when only the wire towards the Pi works: send the number every 0.7 s during the restart.
- Still open: how 12.6 does over days.
