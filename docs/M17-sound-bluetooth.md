# M17: sound, Bluetooth and a Wi-Fi menu

**State 2027-01-02: tested in QEMU only. Nothing of this has run on the real Pi yet.**

`build/audio.sh`, `build/bluetooth.sh`, `build/wifi-menu.sh` build the parts, `build/pi-extras.sh` packs them with `install.sh`, which checks,
installs, and can take everything out again. The boot job `darwin-rpi4.drivers` loads the drivers.

## Sound: the headphone jack

| Layer | What | |
|---|---|---|
| Hardware | the second PWM block, both channels, on pins 40 and 41; its clock from PLLD (750 MHz / 6); DMA channel 4 | a fixed 48003 Hz |
| Driver | `kexts/PIEAudio`: a ring of pulse lengths (512 KB, 341 ms) that the DMA sends round and round without the CPU | the position comes from the DMA's source address |
| Signal | `userland/audio/dsp.h`: 48 kHz to 192 kHz, then third-order noise shaping to 652 pulse lengths | `tests/audio`: signal to noise 88 dB at 1 kHz, flat within 0.03 dB up to 18 kHz |
| System | `PIEAudio.driver`, a plug-in of XNU's sound server: one device "Headphones" with volume and mute | the plug-in writes the ring itself, through shared memory |
| Test | `pie-beep` plays a tone without the sound server, compares the hardware's clock with ours, or listens to what others play | |

The jack shares the chip's supply and has a simple filter, so the real noise will be higher than what the test on the PC says. Sound over HDMI
is not done. The driver notes in `MonitorHasAudio` whether the screen has loudspeakers.

An emulator has no PWM block, but something that keeps what is written to it. The first check ("does the register keep its value?") was fooled by that,
and QEMU's DMA model never comes back from a transfer that starts itself again: the whole emulator stood still. The driver now asks the block's queue
whether it is empty before and after one value, and calculates the position ("dry") where the answer is wrong.

## Bluetooth

The chip (in the CYW43455) hangs on pins 30 to 33. Two serial ports reach them: the PL011, which is our console, and the small one of the
"auxiliary" block. `kexts/PIEBluetooth` drives the small one, on Apple's open `IOSerialFamily`.

- XNU's own `bluetoothd` uses a serial chip when there is a service named `BLTH`, and opens `/dev/cu.BLTH`. It looks for that name once, when it starts; if
  the name is not there, it waits for another kind of chip for ever. A driver loaded by a boot job comes too late, so our kernel announces the name
  (`PIEInputStart`, boot argument `macbt=1`, by default with `macos12=1`), and no file of the system has to be changed.
- The port appears when the chip is ready: until then it is `/dev/cu.pie-bluetooth`, on which `pie-bluetooth start` does the reset, the patch file
  and the address. `bluetoothd` waits 15 s for its port, then ends, and launchd starts it again.
- In a 12.6 without this driver `bluetoothd` would start again and again: `macbt=0` keeps the kernel from announcing the chip there.
- After that `bluetoothd` still waits, for a kernel service whose name is `IOBluetoothHCIController`. With a serial chip it speaks to the chip itself,
  and wants four things from the kernel: the chip's power pins, a sign of life, a message channel, and somebody who takes what keyboards and mice
  send. `PIEBluetoothHCI.cpp` is such a service; the calls are listed there. It leaves the power pins alone, or the chip would forget its patch file.
  The sign of life is a message with the number 7. After 120 s without one `bluetoothd` ends and is started again; ours comes every 20 s.
- The chip says what it is after the maker's command `fc79`. `bluetoothd` has a list of 13 numbers. That of the CYW43455, 107, is not in it, and then the
  chip is set up completely and switched off again ("Unable to get ... chipset ID"). `PIEBluetooth` lets it read 63, a BCM20702A3. So the system's
  report names a wrong chip; `pie-bluetooth info`, before the port has its final name, shows the right number.
- Keyboards and mice: `bluetoothd` hands over the report descriptor (an order) and then each report (through shared memory). `PIEBluetoothHID.cpp`
  takes keys and movement out of them, and they go on like those of a USB device. Not done: the lights of a keyboard, volume keys, gestures on a
  trackpad. `tests/bluetooth/hid.cpp` checks this part on any computer, `tests/bluetooth/keyboard.c` stands in for a keyboard on the Pi.
- The port's memory holds 8 bytes each way, so the interrupt itself moves the bytes. Flow control (RTS, CTS) is always on.
- Its clock is the VideoCore's core clock, which may change; the driver asks the firmware once a second and sets the divider anew.
- The device tree of the board gives 230,400 baud as this port's limit for the chip.
- The maker's patch file, `BCM4345C0.hcd`, belongs in `/usr/share/firmware/brcm`. It is not part of this repository. Without it the chip runs with
  what it has built in; what is missing then is not known.
- The address: the Ethernet address plus 2, as the board's addresses follow each other (assumption: Wi-Fi has plus 1).
- `tests/bluetooth/chip.py` is a pretended chip for QEMU's second serial port. It answers commands; it has no devices near it.

## Wi-Fi menu

XNU's own menu speaks to Apple's Wi-Fi family only (M15). `Pi Wi-Fi.app` is a menu of ours: networks in reach, the one in use, joining with a password.
It asks `pie-wifi-helper`, which runs as root and answers only root and the owner of `/dev/console`. The password goes to `pie-wifi` through a
terminal of its own, never on a command line; stored is the derived key.
