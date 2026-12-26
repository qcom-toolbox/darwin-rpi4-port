# M15: network and login on the XNU desktop

**State 2026-12-25: automatic login, Ethernet and SSH work on the real Pi 4.** The Wi-Fi driver loads there and the chip answers;
no network has been joined yet.

Goal: the desktop appears without typing a password, Ethernet works through XNU's own settings, then Wi-Fi.
Remote login (SSH) also ends the need for a serial cable and for carrying the drive to the PC.

## Ethernet

| Layer | What we use | State |
|---|---|---|
| Driver | `RPiGENET` in Blueberry Pie's PIEEthernet.kext, with `IONetworkingFamily` 3.4 (Apple, open source) | on the real Pi 4: link at 1000 Mb/s, DHCP, ping (M10, 2026-12-18), with our own text system |
| Loading | our `kextload` (userland/kextload) as `/usr/local/sbin/pie-kextload`, started by the job `darwin-rpi4.ethernet` | kexts in `/usr/local/lib/kexts`: XNU 26.5 has its network family only inside its kernel collection |
| Network service (DHCP) | `pie-netservice` has `networksetup -detectnewhardware` make one if there is none | QEMU |
| Name, address, DNS | XNU: InterfaceNamer, PreferencesMonitor and IPConfiguration in `configd`, `mDNSResponder` | QEMU: address, DNS, IPv6, https (2026-12-25) |
| Remote login | XNU's `sshd`, switched on in launchd's `disabled.plist` | QEMU: login with a key (2026-12-25) |

QEMU's raspi4b has no network card. `build/qemu.sh` (net_slot) gives it a slot for QEMU's own card (virtio-mmio, at an
address and interrupt the chip does not use), `tests/qemu/net-dtb.sh` the device tree for it. The driver class is then
`VirtioMMIONet` from the same kext; everything above it is what the Pi runs.

## Automatic login

`tools/mac_autologin.py`: `autoLoginUser` in `/Library/Preferences/com.apple.loginwindow.plist` and
`/etc/kcpassword`, the two things System Settings writes. That password file is scrambled with a publicly known key,
not encrypted: whoever has the drive can read the password.

## Getting it onto the Pi

The Pi's partition 4 holds what its owner has done there, so it is not written anew. `build/pi-root-update.ps1 -Read`
copies it, XNU itself in QEMU changes an overlay of the copy (its own HFS+ code replays the journal first),
`tests/qemu/pi-root-update.sh changes` lists the changed blocks, and `-Write` writes only those, and only if the drive
still holds what the copy had.

## Wi-Fi

The chip is a CYW43455 on SDIO. **Our kernel already talks to it on the real Pi**: `RPiSDHCISDIO: SDIO card, ... 3 functions,
... ID 02d0:a9a6, 41666 kHz, 4-bit bus, high speed` in the serial logs of 31 starts.

| Part | Where from |
|---|---|
| `PIE80211Family.kext`: OpenBSD's net80211, WPA2-PSK | Blueberry Pie's `piewifi` 8c78e18f (BSD-2-Clause), 40 files of OpenBSD's source at 58ef3138 |
| `PIEbwfm.kext`: OpenBSD's bwfm; matches SDIO 02d0:a9a6 function 1 | same |
| `pie-wifi`: scan, join, forget, status, country, watch | same; its one OpenSSL function (PBKDF2) comes from XNU here (userland/wifi/openssl/evp.h) |
| Firmware, CLM blob, board file, in /usr/share/firmware/brcm | `pie-firmware-brcm` 46a3b2dd, LICENCE.cypress. The driver checks their SHA-256 |

`build/wifi.sh` downloads (about 3 MB, pinned, every OpenBSD file compared with git's hash) and builds everything into out/wifi.
The job `darwin-rpi4.wifi` waits for en0, loads the kexts and runs `pie-wifi watch`, which joins the stored networks.

- To XNU it is another Ethernet-like interface. `airportd` and CoreWLAN speak to Apple's own drivers only, so the
  Wi-Fi menu and settings will not see it (assumption, to be checked). In a root shell: `/usr/local/sbin/pie-wifi join NAME`
  asks for the password and stores the derived key, not the password.
- `sudo` works on the Pi since 2026-12-25. 7-Zip, which unpacked the system, drops the setuid and setgid bits; Apple's image has them on 20
  files (ps, top, su, sudo, login, newgrp, at and its relatives, crontab, quota, write, traceroute, authopen, ...), and they were set again by hand. A newly made image needs the same.
- WPA3-only networks will not work; WPA2 and mixed ones should.
- QEMU has no such chip: the driver can be loaded there, but only the Pi can show that it works.
