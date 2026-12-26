#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Check the serial routing in the Pi 4 device tree with `dtoverlay=disable-bt` applied
# (tests/qemu/dtb/bcm2711-rpi-4-b-disable-bt.dtb from fetch-dtb.sh): serial0 must be the
# PL011, enabled, with its pins on GPIO14/15 in alternate function 0, and Bluetooth off.
set -uo pipefail
DTB=${1:-$(cd "$(dirname "$0")" && pwd)/dtb/bcm2711-rpi-4-b-disable-bt.dtb}
DTS=$(mktemp)
trap 'rm -f "$DTS"' EXIT
dtc -I dtb -O dts "$DTB" >"$DTS" 2>/dev/null
fail=0
check() { if [ "$2" = "$3" ]; then echo "PASS: $1 = $2"; else echo "FAIL: $1 = '$2' (want '$3')"; fail=1; fi; }

# Print the properties of the node that owns `phandle = <PH>;` (nesting tracked by braces).
node_props_by_phandle() {
	awk -v ph="$1" '
		{ lines[NR] = $0 }
		/\{[ \t]*$/ { depth++; start[depth] = NR }
		$0 ~ "phandle = <" ph ">;" { want = start[depth]; wdepth = depth }
		/^[ \t]*\};/ { if (want && depth == wdepth && !wend) wend = NR; depth-- }
		END { for (i = want; i <= wend; i++) print lines[i] }' "$DTS"
}

serial0=$(fdtget -t s "$DTB" /aliases serial0)
check "serial0 alias" "$serial0" /soc/serial@7e201000
compat=$(fdtget -t s "$DTB" "$serial0" compatible)
case "$compat" in *arm,pl011*) check "serial0 is a PL011" yes yes ;; *) check "serial0 is a PL011" no yes ;; esac
check "PL011 status" "$(fdtget -t s "$DTB" "$serial0" status 2>/dev/null || echo okay)" okay
check "stdout-path" "$(fdtget -t s "$DTB" /chosen stdout-path)" serial0:115200n8

ph=$(printf '0x%02x' "0x$(fdtget -t x "$DTB" "$serial0" pinctrl-0 | awk '{print $1}')")   # dtc prints <0x09>
props=$(node_props_by_phandle "$ph")
echo "PL011 pinctrl-0 (phandle $ph):"
echo "$props" | sed 's/^/    /'
# bcm2835 pinctrl: brcm,pins are GPIO numbers; brcm,function 4 = ALT0 (uart0 TXD0/RXD0 on 14/15).
# The disable-bt overlay deliberately empties uart0_pins (its fragment@3): the firmware, with
# enable_uart=1, puts the primary UART (now the PL011) on GPIO14/15 before starting the kernel.
# So either the tree names GPIO14/15 ALT0 itself, or it leaves the pins to the firmware.
if echo "$props" | grep -q "brcm,pins = <0x0e 0x0f>" && echo "$props" | grep -q "brcm,function = <0x04>"; then
	check "PL011 pins" "GPIO14/15 ALT0 (from the tree)" "GPIO14/15 ALT0 (from the tree)"
elif echo "$props" | grep -qE "brcm,pins;" && echo "$props" | grep -qE "brcm,function;"; then
	check "PL011 pins" "left to the firmware (needs enable_uart=1)" "left to the firmware (needs enable_uart=1)"
else
	check "PL011 pins" "other" "GPIO14/15 ALT0, or left to the firmware"
fi

bt=$(awk '/bluetooth \{/ { f = 1 } f && /status/ { print; exit }' "$DTS")
echo "bluetooth node: ${bt:-<no status>}"
case "$bt" in *disabled*) check "Bluetooth" disabled disabled ;; *) check "Bluetooth" enabled disabled ;; esac
exit $fail
