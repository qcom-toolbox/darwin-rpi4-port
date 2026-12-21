#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# M12 phase 2: decode APFS/HFS+ transparent compression (decmpfs) for files that 7-Zip extracted
# as NAME (empty), NAME:com.apple.decmpfs (the header) and NAME:com.apple.ResourceFork (the data).
# Supported: type 14 (LZBITMAP, data in the resource fork: a table of little-endian uint32
# offsets, then one chunk per 64 KiB of output), decoded with eafer/libzbitmap
# (tools/build-libzbitmap.sh); a chunk whose length equals its output is stored raw.
#   python3 -I tools/decmpfs.py LIBZBITMAP.so FILE...     (rewrites each FILE with its contents)
import ctypes, os, struct, sys

def main():
    lib = ctypes.CDLL(sys.argv[1])
    lib.zbm_decompress.restype = ctypes.c_int
    lib.zbm_decompress.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t,
                                   ctypes.POINTER(ctypes.c_size_t)]
    total = 0
    for name in sys.argv[2:]:
        hdr = open(name + ":com.apple.decmpfs", "rb").read()
        magic, typ, size = struct.unpack_from("<4sIQ", hdr)
        assert magic == b"fpmc", f"{name}: no decmpfs header"
        if typ != 14:
            raise SystemExit(f"{name}: decmpfs type {typ} not supported")
        rsrc = open(name + ":com.apple.ResourceFork", "rb").read()
        nchunks = (size + 0xffff) // 0x10000
        offs = struct.unpack_from(f"<{nchunks + 1}I", rsrc)
        assert offs[0] == 4 * (nchunks + 1), f"{name}: unexpected chunk table ({offs[0]} for {nchunks} chunks)"
        out = bytearray()
        outlen = ctypes.c_size_t()
        for i in range(nchunks):
            chunk = rsrc[offs[i]:offs[i + 1]]
            want = min(0x10000, size - i * 0x10000)
            if len(chunk) == want + 1 and chunk[0] == 0xff:     # stored, with a marker byte
                out += chunk[1:]
                continue
            buf = ctypes.create_string_buffer(want)
            src = ctypes.create_string_buffer(chunk, len(chunk))
            rc = lib.zbm_decompress(buf, want, src, len(chunk), ctypes.byref(outlen))
            if rc != 0 or outlen.value != want:
                raise SystemExit(f"{name}: chunk {i}: zbm_decompress {rc}, {outlen.value} of {want} bytes")
            out += buf.raw[:want]
        assert len(out) == size, f"{name}: {len(out)} bytes, expected {size}"
        with open(name, "wb") as f:
            f.write(out)
        total += size
    print(f"decmpfs: {len(sys.argv) - 2} files, {total} bytes")

if __name__ == "__main__":
    main()
