#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Turns an image into the stream that userland/growfs/putimage writes on the Pi: image_stream.py IMAGE OFFSET [MIB] > STREAM

OFFSET: where the file system starts in IMAGE, in bytes. MIB: its length, otherwise up to the image's end. Zeros are only counted, not sent.
The format is described in putimage.c.
"""
import hashlib, os, struct, sys

PIECE, ZEROS, DATA, END = 1 << 20, 0, 1, 2


def main(image, offset, mib, out):
    size = os.path.getsize(image) - offset
    if mib:
        if mib << 20 > size:
            sys.exit("the image is shorter than that")
        size = mib << 20
    if size <= 0 or size % 4096:
        sys.exit("the image's size is not a multiple of 4096")
    whole, none, at, zeros = hashlib.sha256(), bytes(PIECE), 0, 0

    def head(data):
        whole.update(data)
        out.write(data)

    head(b"PIEIMG1\n" + struct.pack("<Q", size))
    with open(image, "rb") as f:
        f.seek(offset)
        while at < size:
            piece = f.read(min(PIECE, size - at))
            if piece == none[:len(piece)] and zeros < 1 << 30:
                zeros += len(piece)
            else:
                if zeros:
                    head(struct.pack("<QII", at - zeros, zeros, ZEROS))
                zeros = 0
                head(struct.pack("<QII", at, len(piece), DATA) + hashlib.sha256(piece).digest())
                out.write(piece)
            at += len(piece)
    if zeros:
        head(struct.pack("<QII", at - zeros, zeros, ZEROS))
    out.write(struct.pack("<QII", size, 0, END) + whole.digest())
    out.flush()


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    main(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) == 4 else 0, sys.stdout.buffer)
