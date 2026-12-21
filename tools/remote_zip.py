#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# M12: read a remote zip (an Apple IPSW) with HTTP range requests, without downloading all of it.
#   python -I tools/remote_zip.py list URL                 table of contents (name, sizes)
#   python -I tools/remote_zip.py get URL MEMBER OUTFILE   one member, decompressed
#   python -I tools/remote_zip.py head URL MEMBER N OUTFILE   the first N bytes of a member
# Only the central directory and the requested members' bytes are fetched.
import sys, struct, zlib, urllib.request

class RangeFile:
    """A read-only, seekable file over HTTP range requests, with a small block cache."""
    BLOCK = 1 << 20
    def __init__(self, url):
        self.url, self.pos, self.cache, self.fetched = url, 0, {}, 0
        req = urllib.request.Request(url, method="HEAD")
        with urllib.request.urlopen(req) as r:
            self.size = int(r.headers["Content-Length"])
    def _get(self, start, end):
        req = urllib.request.Request(self.url, headers={"Range": f"bytes={start}-{end - 1}"})
        with urllib.request.urlopen(req) as r:
            data = r.read()
        if len(data) != end - start:
            raise IOError(f"short range read {start}-{end}: {len(data)}")
        self.fetched += len(data)
        return data
    def seek(self, off, whence=0):
        self.pos = off if whence == 0 else self.pos + off if whence == 1 else self.size + off
        return self.pos
    def tell(self):
        return self.pos
    def read(self, n=-1):
        if n < 0 or self.pos + n > self.size:
            n = self.size - self.pos
        out = bytearray()
        while n > 0:
            b = self.pos // self.BLOCK
            if b not in self.cache:
                if len(self.cache) > 64:
                    self.cache.clear()
                s = b * self.BLOCK
                self.cache[b] = self._get(s, min(s + self.BLOCK, self.size))
            blk = self.cache[b]
            o = self.pos - b * self.BLOCK
            take = min(n, len(blk) - o)
            out += blk[o:o + take]
            self.pos += take
            n -= take
        return bytes(out)
    def seekable(self):
        return True

def main():
    import zipfile
    cmd, url = sys.argv[1], sys.argv[2]
    f = RangeFile(url)
    z = zipfile.ZipFile(f)
    if cmd == "list":
        for i in z.infolist():
            print(f"{i.file_size:>14} {i.compress_size:>14} {i.filename}")
        print(f"# archive {f.size} bytes; fetched {f.fetched} bytes for the listing", file=sys.stderr)
    elif cmd == "get":
        member, out = sys.argv[3], sys.argv[4]
        info = z.getinfo(member)
        with z.open(info) as src, open(out, "wb") as dst:
            while True:
                chunk = src.read(1 << 22)
                if not chunk:
                    break
                dst.write(chunk)
        print(f"# {member}: {info.file_size} bytes written to {out}; fetched {f.fetched} bytes", file=sys.stderr)
    elif cmd == "head":
        member, n, out = sys.argv[3], int(sys.argv[4]), sys.argv[5]
        f.BLOCK = 1 << 16
        f.cache.clear()
        with z.open(member) as src:
            data = src.read(n)
        open(out, "wb").write(data)
        print(f"# {member}: first {len(data)} bytes written to {out}; fetched {f.fetched} bytes in all", file=sys.stderr)
    else:
        sys.exit("usage: remote_zip.py list URL | get URL MEMBER OUTFILE | head URL MEMBER N OUTFILE")

if __name__ == "__main__":
    main()
