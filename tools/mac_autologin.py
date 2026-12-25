#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Log one user in at boot without asking, as System Settings > Users & Groups > "Automatically log in as" does.

  mac_autologin.py LOGIN_FILE ROOT        LOGIN_FILE: one line "name:password"; ROOT: folder that is copied over the root
loginwindow reads the name from its preferences and the password from /etc/kcpassword. That file is only scrambled
with a fixed, publicly known key, not encrypted: whoever has the drive can read the password.
"""
import os, plistlib, sys

KEY = bytes.fromhex("7d895223d2bcddeaa3b91f")
name, password = open(sys.argv[1]).read().strip().split(":", 1)
root = sys.argv[2]
plain = password.encode() + b"\0"
plain += bytes(-len(plain) % 12)
os.makedirs(root + "/private/etc", exist_ok=True)
os.makedirs(root + "/Library/Preferences", exist_ok=True)
with open(root + "/private/etc/kcpassword", "wb") as f:
    f.write(bytes(b ^ KEY[i % len(KEY)] for i, b in enumerate(plain)))
os.chmod(root + "/private/etc/kcpassword", 0o600)
p = root + "/Library/Preferences/com.apple.loginwindow.plist"
settings = plistlib.load(open(p, "rb")) if os.path.exists(p) else {}
settings["autoLoginUser"] = name
if os.path.exists(p):
    os.remove(p)
with open(p, "wb") as f:
    plistlib.dump(settings, f, fmt=plistlib.FMT_BINARY)
