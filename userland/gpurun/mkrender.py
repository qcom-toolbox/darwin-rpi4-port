#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""M14 G3: writes render.gpu, a script for gpurun: the GPU renders pictures without a triangle.
The command lists are laid out as Mesa describes them for V3D 4.2 (src/broadcom/cle/v3d_packet.xml, max_ver 42) and
put in the order in which Mesa's Vulkan driver clears and copies pictures (v3dvx_meta_common.c). No binning: nothing
is drawn, so there are no tile lists to branch to.
   python3 mkrender.py > render.gpu"""

RASTER, RGBA8, TYPE_8 = 0, 27, 2                # Memory Format; Output Image Format; Internal Type
COLOR0, NOTHING = 0, 8                          # Buffer to Store


def packet(code, size, *fields):
    """One command: its number, then `size` bytes made of (first bit, bits, value). An address is a string for gpurun
    and takes four whole bytes."""
    v, addresses = 0, {}
    for start, bits, value in fields:
        if isinstance(value, str):
            assert start % 8 == 0 and bits == 32
            addresses[start // 8] = value
        else:
            assert 0 <= value < 1 << bits, (code, start, value)
            v |= value << start
    out, i = ["%02x" % code], 0
    while i < size:
        if i in addresses:
            out.append(addresses[i])
            i += 4
        else:
            out.append("%02x" % (v >> 8 * i & 255))
            i += 1
    return out


def length(packets):
    return sum(4 if x[0] == "@" else 1 for x in packets)


def store(buffer, address="@X", stride=0):
    if buffer == NOTHING:
        return packet(29, 12, (0, 4, NOTHING))
    return packet(29, 12, (0, 4, buffer), (4, 3, RASTER), (12, 6, RGBA8), (28, 20, stride), (64, 32, address))


def load(buffer, address, stride):
    return packet(30, 12, (0, 4, buffer), (4, 3, RASTER), (12, 6, RGBA8), (28, 20, stride), (64, 32, address))


def frame(width, height, target, stride, clear=None, source=None, tiles=None):
    """The lists for one picture: (main list, list for each tile). tiles: which 64x64 tiles; all of them otherwise."""
    across, down = (width + 63) // 64, (height + 63) // 64
    assert across * down <= 256                 # one tile is one supertile here
    each = packet(125, 0)                       # Tile Coordinates Implicit
    if source:
        each += load(COLOR0, source, stride)
    each += packet(26, 0)                       # End of Loads
    each += store(COLOR0, target, stride)
    each += packet(27, 0) + packet(18, 0)       # End of Tile Marker; Return from sub-list

    m = packet(121, 8, (0, 4, 0), (4, 4, 0), (8, 16, width), (24, 16, height), (46, 1, 1))      # Common; no early Z
    if clear is not None:
        m += packet(121, 8, (0, 4, 3), (8, 32, clear))                                          # Clear Colors Part 1
    m += packet(121, 8, (0, 4, 1), (4, 2, 0), (6, 4, TYPE_8))                                   # Color: 32 bits, "8"
    m += packet(121, 8, (0, 4, 2), (16, 32, 0x3F800000))                                        # Z 1.0, stencil 0
    m += packet(126, 1, (2, 1, 1), (0, 2, 0))                                                   # tile lists: 64 bytes
    m += packet(123, 4, (0, 32, "@T"))                                                          # where they would be
    m += packet(122, 8, (16, 8, across), (24, 8, down), (32, 12, across), (44, 12, down))       # Supertile Cfg
    for i in range(2):                          # GFXH-1742: twice an empty tile first
        m += packet(124, 3) + packet(26, 0) + store(NOTHING)
        if clear is not None and i == 0:
            m += packet(25, 1, (0, 1, 1), (1, 1, 1))                                            # Clear Tile Buffers
        m += packet(27, 0)
    m += packet(19, 0)                                                                          # Flush VCD cache
    m += packet(20, 8, (0, 32, "@L"), (32, 32, "@L+%d" % length(each)))                         # Generic Tile List
    for y in range(down):
        for x in range(across):
            if tiles is None or (x, y) in tiles:
                m += packet(23, 2, (0, 8, x), (8, 8, y))                                        # Supertile Coordinates
    return m + packet(13, 0), each                                                              # End of rendering


def job(lists):
    main, each = lists
    print("fill R 0\nfill L 0")
    print("bytes L 0", *each)
    print("bytes R 0", *main)
    print("render 0 0 @R @R+%d" % length(main))


print("""# M14 G3: written by mkrender.py (see there). R: main list, L: list for each tile, T: unused tile lists,
# A and B: pictures of 256x256, with a page behind each that has to stay as it is. C and D: 1280x720.
info
buffer R 8192
buffer L 4096
buffer T 65536
buffer A 266240
buffer B 266240
buffer C 3686400
buffer D 3686400
# 1. Clear 256x256
fill A 0x11111111""")
job(frame(256, 256, "@A", 1024, clear=0xff3377cc))
print("""same A 0 262144 0xff3377cc
same A 262144 4096 0x11111111
# 2. Clear only the tile in column 2, row 1; everything around it stays""")
job(frame(256, 256, "@A", 1024, clear=0xff00ff00, tiles={(2, 1)}))
print("""same A 0 65536 0xff3377cc
row A 65536 1024 64 512 256 0xff00ff00
row A 65536 1024 64 0 512 0xff3377cc
row A 65536 1024 64 768 256 0xff3377cc
same A 131072 131072 0xff3377cc
same A 262144 4096 0x11111111
# 3. Copy it through the tile memory: no clear, load each tile and store it elsewhere
fill B 0x22222222""")
job(frame(256, 256, "@B", 1024, source="@A"))
print("""equal A B 262144
same B 262144 4096 0x22222222
# 4. The size of the screen: clear, then copy a numbered picture""")
job(frame(1280, 720, "@C", 5120, clear=0x80402010))
print("same C 0 3686400 0x80402010\ncount C 0x01000193")
job(frame(1280, 720, "@D", 5120, source="@C"))
print("equal C D 3686400")
