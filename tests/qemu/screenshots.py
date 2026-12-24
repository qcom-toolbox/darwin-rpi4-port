#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Save QEMU's screen each time it has changed: screenshots.py QMP-SOCKET OUTPUT-PREFIX [EVERY-SECONDS]
Start QEMU with -qmp unix:SOCKET,server=on,wait=off. Ends with QEMU. Files: PREFIX-<seconds>.png"""
import hashlib, json, os, socket, sys, time

path, prefix, every = sys.argv[1], os.path.abspath(sys.argv[2]), float(sys.argv[3]) if len(sys.argv) > 3 else 4
start = time.time()
s = socket.socket(socket.AF_UNIX)
while True:
    try:
        s.connect(path)
        break
    except OSError:
        if time.time() - start > 60:
            sys.exit(f"no QEMU at {path}")
        time.sleep(0.5)
f = s.makefile("rw")


def ask(name, **arguments):
    f.write(json.dumps({"execute": name, "arguments": arguments}) + "\n")
    f.flush()
    while True:
        line = f.readline()
        if not line:
            sys.exit(0)
        r = json.loads(line)
        if "return" in r or "error" in r:
            return r


f.readline()
ask("qmp_capabilities")
last = None
while True:
    name = f"{prefix}-{int(time.time() - start):04d}.png"
    r = ask("screendump", filename=name, format="png")
    if "error" in r:
        print(r["error"]["desc"])
    else:
        try:
            h = hashlib.sha256(open(name, "rb").read()).digest()
            if h == last:
                os.unlink(name)
            last = h
        except OSError as e:            # WSL's view of a Windows folder fails now and then when memory is short
            print(name, e, flush=True)
    time.sleep(every)
