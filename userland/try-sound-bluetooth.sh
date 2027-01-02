#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# On the Pi, as root: loads the drivers from a temporary folder, without installing anything. After a restart they are gone.
#   try.sh sound      loads the sound driver, measures its clock for 10 s (silent)
#   try.sh bluetooth  loads the serial port's driver, prepares the chip, lists devices that are heard
cd "$(dirname "$0")" || exit 1
[ "$(id -u)" = 0 ] || { echo "not root"; exit 1; }
T=/private/var/tmp/pie-try; rm -rf $T; mkdir -m 755 $T && tar -xf files.tar -C $T && (cd $T && shasum -a 256 -c SUMS >/dev/null) || { echo "files.tar"; exit 1; }
chown -R root:wheel $T; N=$T/root/usr/local; K=/usr/local/lib/kexts; P=$K/System.kext/PlugIns
B="$P/Libkern.kext $P/Mach.kext $P/BSDKernel.kext $P/IOKit.kext $P/Private.kext $P/Unsupported.kext $P/PIE.kext"; sync
case $1 in
sound)
	/usr/local/sbin/pie-kextload -b darwin-rpi4.driver.audio $B $N/lib/kexts/PIEAudio.kext; sleep 2
	dmesg | grep -a PIEAudio | tail -5; ioreg -rc PIEAudio -d1 | grep MonitorHas; $N/sbin/pie-beep 0 ;;
bluetooth)
	/usr/local/sbin/pie-kextload -b darwin-rpi4.driver.bluetooth $B $N/lib/kexts/IOSerialFamily.kext $N/lib/kexts/PIEBluetooth.kext; sleep 2
	$N/sbin/pie-bluetooth info; $N/sbin/pie-bluetooth scan 6 | sed 's/^  ..:..:.. /  a device /'
	dmesg | grep -a PIEBluetooth | tail -5; ioreg -rc PIEBluetooth -d1 | grep "Sent\|Received\|Baud\|Clock\|Overr\|Interr" ;;
esac
