#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""American Pi(e)'s menu for several systems, on QEMU's raspi4b: menu-test.py [-k KERNEL] [-p PICTURES-DIR]

Each case starts QEMU with a small bundle, types into the serial console once the menu has asked, and looks at the boot-args
that the kernel would get. What the kernel does with them is not looked at. About a minute, three at a time."""
import argparse
import concurrent.futures
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PIE = os.path.join(ROOT, "bootloader/american-pie")
COMMON = "debug=0x8 serial=3"
SYSTEMS = ["-s", "macos26=XNU 26.5: rd=disk0s4", "-s", "macos12=XNU 12.6: rd=disk0s2 macos12=1",
           "-s", "shell=Darwin shell: rd=md0 -v"]
ARGS = {"macos26": "rd=disk0s4 " + COMMON, "macos12": "rd=disk0s2 macos12=1 " + COMMON, "shell": "rd=md0 -v " + COMMON}
ASKS = "or the arrow keys and Enter"

# name, bundle, FDT boot-args, [(seconds after the question, keys)], system that starts, at least/at most so many seconds of menu, more text
CASES = [
    ("countdown", "three", "", [], "macos26", 2.5, 6, None),
    ("number", "slow", "", [(0.5, b"2")], "macos12", 0, 5, None),
    ("arrow and Enter", "slow", "", [(0.5, b"\x1b[B"), (0.3, b"\r")], "macos12", 0, 5, None),
    ("arrow up goes round", "slow", "", [(0.5, b"\x1b[A\r")], "shell", 0, 5, None),
    ("Enter alone", "slow", "", [(0.5, b"\r")], "macos26", 0, 5, None),
    ("other keys do nothing", "three", "", [(0.3, b"x7 \x7f\x1b[3~\x1b[1;5C")], "macos26", 2.5, 6, None),
    ("an arrow gives more time", "three", "", [(0.5, b"j"), (4.5, b"\r")], "macos12", 4.5, 9, ", in 60 s"),
    ("typed before the question", "three", "", [(None, b"2222")], "macos26", 2.5, 6, None),
    ("pieboot.system=", "three", "pieboot.system=macos12", [], "macos12", 2.5, 6, None),
    ("pieboot.system= unknown", "three", "pieboot.system=linux", [], "macos26", 2.5, 6, "no such system"),
    ("pieboot.menu=0", "slow", "pieboot.menu=0 pieboot.system=shell", [], "shell", None, None, None),
    ("pieboot.menu=1", "slow", "pieboot.menu=1", [], "macos26", 0.5, 4, None),
    ("chosen before cmdline.txt's", "three", "rd=disk9 -v", [(0.3, b"2")], "macos12", 0, 3, None),
    ("--start and --timeout 0", "nowait", "", [], "macos12", None, None, None),
    ("one system", "one", "", [], "macos26", None, None, None),
    ("no systems", "plain", "", [], None, None, None, None),
    ("damaged table", "damaged", "", [], "macos26", None, None, "table of systems is damaged"),
]


def bundles(kernel, folder):
    def make(name, *extra):
        out = os.path.join(folder, name)
        subprocess.run([sys.executable, os.path.join(PIE, "mkbundle.py"), "-o", out, "-k", kernel, "-a", COMMON, *extra], check=True)
        return out
    b = {
        "three": make("three", *SYSTEMS, "--timeout", "3"),
        "slow": make("slow", *SYSTEMS, "--timeout", "40"),
        "nowait": make("nowait", *SYSTEMS, "--timeout", "0", "--start", "macos12"),
        "one": make("one", *SYSTEMS[:2]),
        "plain": make("plain"),
        "damaged": make("damaged", *SYSTEMS),
    }
    with open(b["damaged"], "r+b") as f:
        data = f.read()
        f.seek(data.index(b"default macos26\n"))
        f.write(b"default macosXX\n")
    return b


class Qemu:
    def __init__(self, bundle, append, folder):
        qemu = os.environ.get("QEMU") or os.path.expanduser("~/opt/qemu-v11.1.4/bin/qemu-system-aarch64-pi4")
        self.qmp_path = tempfile.mktemp(prefix="qmp-", dir=folder)
        self.text = ""
        self.asked = self.entered = None
        self.p = subprocess.Popen(
            [qemu, "-M", "raspi4b", "-display", "none", "-serial", "stdio", "-monitor", "none",
             "-qmp", "unix:%s,server=on,wait=off" % self.qmp_path,
             "-kernel", os.path.join(PIE, "american-pie.bin"), "-dtb", os.path.join(ROOT, "tests/qemu/dtb/bcm2711-rpi-4-b.dtb"),
             "-initrd", bundle, "-append", append],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        while data := os.read(self.p.stdout.fileno(), 4096):
            self.text += data.decode("ascii", "replace")
            if self.asked is None and ASKS in self.text:
                self.asked = time.monotonic()
            if self.entered is None and "entering kernel" in self.text:
                self.entered = time.monotonic()

    def type(self, keys):
        self.p.stdin.write(keys)
        self.p.stdin.flush()

    def wait(self, what, seconds):
        end = time.monotonic() + seconds
        while getattr(self, what) is None and time.monotonic() < end and self.p.poll() is None:
            time.sleep(0.02)
        return getattr(self, what) is not None

    def picture(self, path):
        s = socket.socket(socket.AF_UNIX)
        s.connect(self.qmp_path)
        f = s.makefile("rw")
        f.readline()
        for command in ({"execute": "qmp_capabilities"},
                        {"execute": "screendump", "arguments": {"filename": path, "format": "png"}}):
            f.write(json.dumps(command) + "\n")
            f.flush()
            f.readline()


def run(case, bundle, folder, pictures):
    name, _, append, keys, system, least, most, more = case
    append = ("test=1 " + append).strip()       # without any, the device tree's own would stay
    menu = os.path.basename(bundle) not in ("plain", "damaged")
    q = Qemu(bundle, append, folder)
    wrong = []
    try:
        if keys and keys[0][0] is None:
            q.type(keys[0][1])
            keys = []
        if least is not None and not q.wait("asked", 40):
            wrong.append("the menu did not ask")
        for i, (delay, k) in enumerate(keys):
            time.sleep(delay)
            if pictures:
                q.picture(os.path.join(pictures, re.sub(r"[^a-z0-9]+", "-", name.lower()) + "-%d.png" % i))
            q.type(k)
        if not q.wait("entered", 40):
            wrong.append("the kernel was not started")
        elif least is not None and q.asked and not least <= q.entered - q.asked <= most:
            wrong.append("%.1f s from the question to the kernel, not %s to %s" % (q.entered - q.asked, least, most))
        text = q.text.replace("\r", "")
        if least is None and ASKS in text:
            wrong.append("the menu asked")
        got = re.search(r'pieboot: boot-args "([^"]*)"', text)
        want = "%s %s" % ((ARGS[system], append) if menu else (append, ARGS[system] if system else COMMON))
        if not got or got[1] != want:
            wrong.append("boot-args %r, not %r" % (got and got[1], want))
        if menu and "(%s)" % system not in text:
            wrong.append("no line that names %s" % system)
        if more and more not in text:
            wrong.append("no %r" % more)
    finally:
        q.p.kill()
        q.p.wait()
    print(("FAIL: %s: %s" % (name, "; ".join(wrong))) if wrong else "PASS: %s" % name, flush=True)
    return not wrong


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("-k", "--kernel", default=os.path.join(ROOT, "out/xnu/kernel.development.bcm2711"))
    ap.add_argument("-p", "--pictures", help="save the screen before each key here")
    ap.add_argument("only", nargs="*", help="cases whose name has one of these words")
    a = ap.parse_args()
    if a.pictures:
        os.makedirs(a.pictures, exist_ok=True)
    cases = [c for c in CASES if not a.only or any(w in c[0] for w in a.only)]
    with tempfile.TemporaryDirectory(prefix="menu-") as folder:
        b = bundles(a.kernel, folder)
        with concurrent.futures.ThreadPoolExecutor(3) as pool:
            good = list(pool.map(lambda c: run(c, b[c[1]], folder, a.pictures and os.path.abspath(a.pictures)), cases))
    print("%d of %d" % (sum(good), len(good)))
    sys.exit(not all(good))


if __name__ == "__main__":
    main()
