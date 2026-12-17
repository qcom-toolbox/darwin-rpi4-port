# Serial console on the Raspberry Pi 4 (for M1 and later)

American Pi(e) and the XNU kernel print to the Pi 4's **PL011 UART** (`uart0`, `arm,pl011`,
`serial@7e201000`). This is how to see that output on a PC.

## Wiring (40-pin header)

Use a **3.3 V** USB-to-TTL serial adapter (CP2102, CH340, FT232 set to 3.3 V, or a
Raspberry Pi Debug Probe). A 5 V adapter can damage the Pi.

```
 Pi 4 header (pin 1 is the corner nearest the SD-card end, on the inner row)

      3V3  (1) (2)  5V
           (3) (4)  5V
           (5) (6)  GND   ──────────► adapter GND
           (7) (8)  GPIO14 / TXD ────► adapter RX
      GND  (9) (10) GPIO15 / RXD ◄──── adapter TX
```

| Pi 4 pin | Signal | Connect to the adapter's |
|---|---|---|
| 6 | GND | GND |
| 8 | GPIO14, TXD (Pi transmits) | **RX** |
| 10 | GPIO15, RXD (Pi receives) | **TX** |

- TX and RX **cross over**: the Pi's TX goes to the adapter's RX.
- **Do not** connect the adapter's VCC/3V3/5V pin. The Pi is powered by its own USB-C supply.
- Settings: **115200 baud, 8 data bits, no parity, 1 stop bit (8N1), no flow control**.

## config.txt: put the PL011 on those pins

On a stock Pi 4 the header pins carry the **mini UART**, and the PL011 is wired to the
Bluetooth chip. The Pi 4 device tree (`bcm2711-rpi-4-b.dtb`, raspberrypi/firmware @65b6a5a7)
shows `serial0 = /soc/serial@7e215040` (`brcm,bcm2835-aux-uart`, the mini UART) and
`serial1 = /soc/serial@7e201000` (PL011).

American Pi(e) (`find_console()` in `bootloader/american-pie/main.c`) uses `stdout-path`
only if it names a PL011 or 8250 UART. Otherwise it falls back to the first PL011. Without
the overlay below, its output, and the kernel's, would go to the Bluetooth chip and nothing
would appear on pins 8/10.

```
enable_uart=1
dtoverlay=disable-bt
```

`dtoverlay=disable-bt` turns off Bluetooth and routes the PL011 to GPIO14/15, as `serial0`.
Bluetooth stays off while this project's kernel is running anyway.

## On Windows

1. Plug the adapter in and find its port in Device Manager → *Ports (COM & LPT)*, for example `COM5`.
2. Open PuTTY: *Connection type* **Serial**, *Serial line* `COM5`, *Speed* `115200`, then Open.
   Or, in PowerShell with the port name: `mode COM5 BAUD=115200 PARITY=n DATA=8 STOP=1`.
3. Power the Pi. The first expected line (M1) is
   `American Pi(e) 0.0.1 (pieboot 0.1.4): boot shim for xnu, EL2, FDT at …, Raspberry Pi 4 Model B`.

Nothing at all on screen usually means TX/RX are swapped, the overlay is missing, or the
adapter's ground is not connected. Garbage characters usually mean the wrong baud rate.

## What has been checked (2026-12-17, without hardware)

| Check | Result | How |
|---|---|---|
| With `disable-bt`: `serial0` = PL011 `/soc/serial@7e201000`, enabled, `stdout-path = serial0:115200n8`, Bluetooth disabled | PASS | `tests/qemu/check-serial-dtb.sh` on the firmware's own `bcm2711-rpi-4-b.dtb` + `overlays/disable-bt.dtbo` (raspberrypi/firmware @65b6a5a7), merged by `fdtoverlay` |
| Without the overlay: `serial0` = mini UART, Bluetooth on | confirmed (so the overlay is required) | same script on the stock tree |
| PL011 pin mux | **left to the firmware**: the overlay empties `uart0_pins` (its fragment@3), and `enable_uart=1` makes the firmware put the primary UART, now the PL011, on GPIO14/15 | decompiled `disable-bt.dtbo` |
| Baud rate | **115200 is set by the firmware and kept**: American Pi(e) leaves an already-enabled PL011 alone (`uart_setup()` in `uart.c` returns when UARTCR.UARTEN is set and IBRD ≠ 0), and xnu's `pl011_uart_init()` (`pexpert/arm/pe_serial.c`) only rewrites UARTCR/UARTLCR_H (8N1, FIFOs), never the divisors | source reading |
| Whole chain on the overlaid tree: American Pi(e) → kernel → PID 1 → dynamic program | PASS 10/10 | QEMU raspi4b with `DTB=…-disable-bt.dtb`, M8a |

So on hardware both `enable_uart=1` and `dtoverlay=disable-bt` are needed. With both,
nothing in American Pi(e) or the kernel changes the pins or the speed.

## Status

Still not run on a real Pi 4. QEMU always exposes the PL011 as its serial port, so it can't
show the routing problem itself; the device-tree check above is what covers it. If nothing
appears on hardware, check: wiring (TX↔RX crossed, common GND), both config.txt lines,
the COM port and 115200 8N1.
