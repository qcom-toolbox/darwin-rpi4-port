#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""American Pi(e)'s menu with USB keyboards: usbkbd-test.py [-k KERNEL] [-l LOADER] [-p PICTURES-DIR] [WORD ...]

QEMU's raspi4b has no PCIe, so this runs on its "virt" board: another PCI bridge, and the same driver for xHCI, hubs and
keyboards as on a Pi. Keys are pressed on the emulated keyboards (QMP input-send-event), never on the serial console. What cannot be seen
here: the Pi's own bridge, the VL805, and slow keyboards behind a fast hub (QEMU's hub is a slow one). About half a minute."""
import argparse
import concurrent.futures
import importlib.util
import json
import os
import re
import socket
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("menu_test", os.path.join(HERE, "menu-test.py"))
menu = importlib.util.module_from_spec(spec)
spec.loader.exec_module(menu)

XHCI = ["-device", "qemu-xhci,id=x"]
KBD = ["-device", "usb-kbd,bus=x.0,port=%s,id=k%s"]


def hub(port):
    return ["-device", "usb-hub,bus=x.0,port=" + port]


def kbd(port, *more):
    return ["-device", ",".join(["usb-kbd,bus=x.0,port=" + port, "id=k", *more])]


def mouse(port):
    return ["-device", "usb-mouse,bus=x.0,port=" + port]


def disk(port):
    return ["-drive", "if=none,id=d,format=raw,file.driver=null-co,file.size=1M", "-device", "usb-storage,bus=x.0,drive=d,port=" + port]


PLUG = ("device_add", {"driver": "usb-kbd", "bus": "x.0", "port": "1.3", "id": "late"})
# name, devices, FDT boot-args, [(seconds after the question, a key or a QMP command)], system, at least/at most seconds of menu,
# pieboot.usbkbd= for the kernel
CASES = [
    ("number", XHCI + kbd("1"), "", [(1.5, "2")], "macos12", 1.5, 5, "ok,1,1"),
    ("keypad", XHCI + kbd("2"), "", [(1.5, "kp_3")], "shell", 1.5, 5, "ok,1,1"),
    ("arrow and Return", XHCI + kbd("1"), "", [(1.5, "down"), (0.3, "ret")], "macos12", 1.5, 5, "ok,1,1"),
    ("arrow up goes round, Enter on the keypad", XHCI + kbd("1"), "", [(1.5, "up"), (0.3, "kp_enter")], "shell", 1.5, 5, "ok,1,1"),
    ("a fast keyboard", XHCI + kbd("1", "usb_version=2"), "", [(1.5, "2")], "macos12", 1.5, 5, "ok,1,1"),
    ("behind a hub", XHCI + hub("1") + kbd("1.4"), "", [(2, "2")], "macos12", 2, 6, "ok,1,2"),
    ("as on the Pi: hub, hub, keyboard; mouse and drive", XHCI + hub("1") + mouse("1.3") + hub("1.4") + kbd("1.4.2") + disk("2"), "",
     [(3, "down"), (0.3, "ret")], "macos12", 3, 7, "ok,1,3"),
    ("other keys do nothing", XHCI + kbd("1"), "pieboot.menu=5", [(1.5, "x"), (0.2, "7"), (0.2, "esc"), (0.2, "shift")], "macos26", 4, 8,
     "ok,1,1"),
    ("nobody presses a key", XHCI + kbd("1"), "pieboot.menu=3", [], "macos26", 2.5, 6, "ok,1,1"),
    ("no keyboard, a drive and a mouse", XHCI + disk("1") + mouse("2"), "pieboot.menu=3", [], "macos26", 2.5, 6, "ok,0,0"),
    ("plugged in during the menu", XHCI + hub("1"), "", [(2, PLUG), (2, "2")], "macos12", 4, 8, "ok,1,2"),
    ("pulled out and plugged in again", XHCI + hub("1") + kbd("1.3"), "",
     [(2, ("device_del", {"id": "k"})), (1, PLUG), (2, "2")], "macos12", 5, 9, "ok,1,2"),
    ("another make of controller", ["-device", "nec-usb-xhci,id=x"] + kbd("1"), "", [(1.5, "2")], "macos12", 1.5, 5, "ok,1,1"),
    ("no USB controller", [], "pieboot.menu=3", [], "macos26", 2.5, 6, "controller,0,0"),
    ("pieboot.usb=0", XHCI + kbd("1"), "pieboot.menu=3 pieboot.usb=0", [(1.5, "2")], "macos26", 2.5, 6, None),
]


class Qemu(menu.Qemu):
    def __init__(self, loader, bundle, append, devices, folder):
        self.devices, self.loader = devices, loader
        super().__init__(bundle, append, folder)
        self.sock = None

    def command(self, name, arguments):
        if not self.sock:
            self.sock = socket.socket(socket.AF_UNIX)
            self.sock.connect(self.qmp_path)
            self.file = self.sock.makefile("rw")
            self.file.readline()
            self.command("qmp_capabilities", {})
        self.file.write(json.dumps({"execute": name, "arguments": arguments}) + "\n")
        self.file.flush()
        while "return" not in (answer := json.loads(self.file.readline())):
            if "error" in answer:
                raise RuntimeError(answer["error"]["desc"])

    def press(self, key):
        for down in (True, False):
            self.command("input-send-event", {"events": [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": key}}}]})
            time.sleep(0.05)


def start(self, bundle, append, folder):
    qemu = os.environ.get("QEMU") or os.path.expanduser("~/opt/qemu-v11.1.4/bin/qemu-system-aarch64-pi4")
    self.qmp_path = tempfile.mktemp(prefix="qmp-", dir=folder)
    self.text = ""
    self.asked = self.entered = None
    self.p = menu.subprocess.Popen(
        [qemu, "-M", "virt", "-cpu", "cortex-a72", "-m", "2G", "-display", "none", "-serial", "stdio", "-monitor", "none",
         "-trace", "usb_xhci_run", "-trace", "usb_xhci_stop", "-trace", "usb_xhci_reset", "-nic", "none",
         "-qmp", "unix:%s,server=on,wait=off" % self.qmp_path, "-kernel", self.loader, "-initrd", bundle, "-append", append, *self.devices],
        stdin=menu.subprocess.PIPE, stdout=menu.subprocess.PIPE, stderr=menu.subprocess.STDOUT)
    menu.threading.Thread(target=self.read, daemon=True).start()


menu.Qemu.__init__ = start


def run(case, loader, bundle, folder, talk):
    name, devices, append, keys, system, least, most, report = case
    append = ("test=1 " + append).strip()
    q = Qemu(loader, bundle, append, devices, folder)
    wrong = []
    try:
        if not q.wait("asked", 30):
            wrong.append("the menu did not ask")
        for delay, k in keys:
            time.sleep(delay)
            if isinstance(k, str):
                q.press(k)
            else:
                q.command(*k)
        if not q.wait("entered", 50):
            wrong.append("the kernel was not started")
        elif not least <= q.entered - q.asked <= most:
            wrong.append("%.1f s from the question to the kernel, not %s to %s" % (q.entered - q.asked, least, most))
        text = q.text.replace("\r", "")
        got = re.search(r'pieboot: boot-args "([^"]*)"', text)
        want = "%s%s %s" % (menu.ARGS[system].replace(" " + menu.COMMON, ""), " " + menu.COMMON, append)
        if report:
            want = want.replace(" " + append, " pieboot.usbkbd=%s %s" % (report, append))
        if not got or got[1] != want:
            wrong.append("boot-args %r, not %r" % (got and got[1], want))
        # the controller must be off when the kernel starts: nothing of it may run after its last stop or reset
        seen = re.findall(r"usb_xhci_(run|stop|reset)", text)
        if "run" in seen and seen[-1] == "run":
            wrong.append("the controller still runs: %s" % seen)
    except (OSError, RuntimeError, ValueError) as e:
        wrong.append("%s: %s" % (type(e).__name__, e))
    finally:
        q.p.kill()
        q.p.wait()
    print(("FAIL: %s: %s" % (name, "; ".join(wrong))) if wrong else "PASS: %s" % name, flush=True)
    if talk:
        print(q.text)
    return not wrong


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("-k", "--kernel", default=os.path.join(menu.ROOT, "out/xnu/kernel.development.bcm2711"))
    ap.add_argument("-l", "--loader", default=os.path.join(menu.PIE, "american-pie.bin"))
    ap.add_argument("-v", "--verbose", action="store_true", help="print what the loader said")
    ap.add_argument("only", nargs="*", help="cases whose name has one of these words")
    a = ap.parse_args()
    cases = [c for c in CASES if not a.only or any(w in c[0] for w in a.only)]
    with tempfile.TemporaryDirectory(prefix="usbkbd-") as folder:
        b = menu.bundles(a.kernel, folder)["slow"]
        with concurrent.futures.ThreadPoolExecutor(3) as pool:
            good = list(pool.map(lambda c: run(c, a.loader, b, folder, a.verbose), cases))
    print("%d of %d" % (sum(good), len(good)))
    sys.exit(not all(good))


if __name__ == "__main__":
    main()
