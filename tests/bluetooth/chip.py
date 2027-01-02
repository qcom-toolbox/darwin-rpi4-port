#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# A pretended Bluetooth chip on a serial port, for QEMU: answers the commands of the Bluetooth core specification (volume 4,
# part E) like a CYW43455 without any device near it, and writes down what the system asks.
#   chip.py SOCKET LOG [MORE]   MORE: more answers, one per line ("fc79 006b000000"), read again for each command
#                               QEMU: -serial mon:stdio -serial unix:SOCKET (the second one is the Pi's small serial port)
import os, socket, struct, sys, time
ADDRESS = bytes.fromhex("dca632000001")[::-1]
path, log, more = sys.argv[1], open(sys.argv[2], "w", buffering=1), sys.argv[3] if len(sys.argv) > 3 else None
server = socket.socket(socket.AF_UNIX); server.bind(path); server.listen(1)
link, _ = server.accept(); begin = time.time(); data = b""; seen = {}
def say(text): log.write(f"{time.time() - begin:8.2f} {text}\n")
def event(code, body): link.sendall(bytes([4, code, len(body)]) + body)
def complete(op, body): event(0x0e, struct.pack("<BH", 1, op) + body)
ANSWERS = {
    0x1001: b"\0" + struct.pack("<BHBHH", 9, 0x0000, 9, 0x000f, 0x6119),      # version 5.0, Broadcom
    0x1002: b"\0" + b"\xff" * 64,
    0x1003: b"\0" + bytes.fromhex("bffecffedbff7b87"),                          # features
    0x1004: b"\0\0\2" + bytes.fromhex("bffecffedbff7b87"),
    0x1005: b"\0" + struct.pack("<HBHH", 1021, 64, 8, 1),
    0x1009: b"\0" + ADDRESS,
    0x0c14: b"\0" + b"Raspberry Pi".ljust(248, b"\0"),
    0x0c23: b"\0\0\0\0", 0x0c25: b"\0\x60\0",
    0x0c38: b"\0\1", 0x0c39: b"\0\x33\x8b\x9e", 0x0c58: b"\0\0", 0x0c0d: b"\0\0\0\0\0", 0x0c46: b"\0\0", 0x0c55: b"\0\0",
    0x2002: b"\0" + struct.pack("<HB", 251, 8), 0x2003: b"\0" + bytes([0x3d, 0x59, 0, 0, 0, 0, 0, 0]), 0x2007: b"\0\4",
    0x200f: b"\0\x10", 0x201c: b"\0" + bytes.fromhex("ffffffffff030000"), 0x2018: b"\0" + bytes(range(8)), 0x202a: b"\0\x10",
    0x202f: b"\0" + struct.pack("<HHHH", 251, 2120, 251, 2120), 0x2023: b"\0" + struct.pack("<HH", 27, 328), 0x203a: b"\0\x1f\0", 0x203b: b"\0\4",
    # The maker's own commands, as Linux uses them (drivers/bluetooth/btbcm.c): which chip, what it can do, its USB numbers.
    0xfc79: b"\0" + struct.pack("<BBHH", 107, 0, 0, 0), 0xfc6e: b"\0\x07" + bytes(7), 0xfc5a: b"\0" + bytes(4), 0xfc1b: b"\0" + bytes(5), 0xfc1d: b"\0" + bytes(5),
}
# More of them that need no answer but "done". Any other one is refused ("unknown command"), a real chip has some it does not know.
MAKER = {0xfc01, 0xfc18, 0xfc1c, 0xfc1e, 0xfc27, 0xfc2e, 0xfc45, 0xfc4c, 0xfc4e}
def answers():
    if more and os.path.exists(more):
        ANSWERS.update({int(w[0], 16): bytes.fromhex(w[1]) for w in (line.split() for line in open(more)) if len(w) == 2})
    return ANSWERS
while True:
    try: got = link.recv(4096)
    except OSError: break
    if not got: break
    data += got
    while data:
        kind = data[0]
        if kind == 1:                                           # a command
            if len(data) < 4 or len(data) < 4 + data[3]: break
            op, = struct.unpack_from("<H", data, 1); body = data[4:4 + data[3]]; data = data[4 + data[3]:]
            seen[op] = seen.get(op, 0) + 1; answers()
            say(f"command {op:04x} ({op >> 10:02x}:{op & 0x3ff:03x}) {body[:24].hex()}{'' if op in ANSWERS else '  (only: done)' if op < 0xfc00 or op in MAKER else '  (refused)'}")
            if op in (0x0401, 0x0405, 0x0413, 0x0419): event(0x0f, struct.pack("<BBH", 0, 1, op))
            if op == 0x0401: event(0x01, b"\0")                 # an inquiry ends at once: nobody is there
            elif op not in (0x0405, 0x0413, 0x0419): complete(op, ANSWERS.get(op, b"\0" if op < 0xfc00 or op in MAKER else b"\1"))
        elif kind == 2:                                         # data of a connection
            if len(data) < 5 or len(data) < 5 + struct.unpack_from("<H", data, 3)[0]: break
            n = struct.unpack_from("<H", data, 3)[0]; say(f"data {data[1:5 + n][:24].hex()}"); data = data[5 + n:]
        else:
            say(f"unknown byte {kind:02x}, then {data[1:9].hex()}"); data = data[1:]
say("end: " + " ".join(f"{k:04x}*{v}" for k, v in sorted(seen.items())))
