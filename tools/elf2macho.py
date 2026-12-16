#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""
Wrap a statically linked AArch64 ELF into an arm64 MH_EXECUTE Mach-O, shaped like an
xnu kernel as far as American Pi(e)'s loader (bootloader/american-pie/macho.c) looks:

  mach_header_64      magic 0xfeedfacf, cputype CPU_TYPE_ARM64, filetype MH_EXECUTE
  LC_SEGMENT_64 x N   one per ELF PT_LOAD (vmaddr/vmsize/fileoff/filesize), no sections
  LC_UNIXTHREAD       ARM_THREAD_STATE64 with pc = ELF e_entry

Why: ld64.lld (LLVM 20) cannot make this. It ignores -static and -image_base and emits
LC_MAIN, a user-space entry. Apple's ld64, which links real xnu kernels, does not run
on Linux. This tool is for test payloads only; it is not used for xnu itself.

Usage: elf2macho.py IN.elf OUT.macho
"""
import struct
import sys

MH_MAGIC_64 = 0xFEEDFACF
CPU_TYPE_ARM64 = 0x0100000C
CPU_SUBTYPE_ARM64_ALL = 0
MH_EXECUTE = 0x2
MH_NOUNDEFS = 0x1
LC_SEGMENT_64 = 0x19
LC_UNIXTHREAD = 0x5
ARM_THREAD_STATE64 = 6
ARM_THREAD_STATE64_COUNT = 68          # 32-bit words: x0-x28, fp, lr, sp, pc (8 bytes each) + cpsr + pad
VM_PROT_R, VM_PROT_W, VM_PROT_X = 1, 2, 4
PT_LOAD = 1
PF_X, PF_W, PF_R = 1, 2, 4
PAGE = 0x4000                           # 16 KB file alignment, as Apple's ld64 uses for arm64


def read_elf(path):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        sys.exit(f"{path}: not a little-endian ELF64 file")
    e_machine, = struct.unpack_from("<H", data, 18)
    if e_machine != 183:
        sys.exit(f"{path}: not AArch64 (e_machine {e_machine})")
    e_entry, e_phoff = struct.unpack_from("<QQ", data, 24)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 54)
    loads = []
    for i in range(e_phnum):
        p_type, p_flags, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, _p_align = \
            struct.unpack_from("<IIQQQQQQ", data, e_phoff + i * e_phentsize)
        if p_type == PT_LOAD and p_memsz:
            loads.append((p_flags, p_vaddr, p_memsz, data[p_offset:p_offset + p_filesz]))
    if not loads:
        sys.exit(f"{path}: no PT_LOAD segments")
    return e_entry, sorted(loads, key=lambda s: s[1])


def segname(flags):
    if flags & PF_X:
        return b"__TEXT"
    return b"__DATA" if flags & PF_W else b"__DATA_CONST"


def prot(flags):
    return ((VM_PROT_R if flags & PF_R else 0) | (VM_PROT_W if flags & PF_W else 0) |
            (VM_PROT_X if flags & PF_X else 0))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    entry, loads = read_elf(sys.argv[1])
    if not any(v <= entry < v + m for (_f, v, m, _b) in loads):
        sys.exit(f"entry 0x{entry:x} is outside every segment")

    seg_cmd_size = 72
    thread_cmd_size = 8 + 8 + ARM_THREAD_STATE64_COUNT * 4
    sizeofcmds = len(loads) * seg_cmd_size + thread_cmd_size
    header_size = 32 + sizeofcmds

    cmds = b""
    body = b""
    fileoff = max(PAGE, -(-header_size // PAGE) * PAGE)
    for flags, vaddr, memsz, payload in loads:
        name = segname(flags).ljust(16, b"\0")
        off = fileoff if payload else 0
        cmds += struct.pack("<II16sQQQQIIII", LC_SEGMENT_64, seg_cmd_size, name,
                            vaddr, memsz, off, len(payload), prot(flags), prot(flags), 0, 0)
        if payload:
            body += payload.ljust(-(-len(payload) // PAGE) * PAGE, b"\0")
            fileoff += -(-len(payload) // PAGE) * PAGE

    state = [0] * 32 + [entry]          # x0-x28, fp, lr, sp, pc
    cmds += struct.pack("<IIII", LC_UNIXTHREAD, thread_cmd_size, ARM_THREAD_STATE64, ARM_THREAD_STATE64_COUNT)
    cmds += struct.pack("<33QII", *state, 0, 0)

    header = struct.pack("<IiiIIIII", MH_MAGIC_64, CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64_ALL,
                         MH_EXECUTE, len(loads) + 1, sizeofcmds, MH_NOUNDEFS, 0)
    out = (header + cmds).ljust(max(PAGE, -(-header_size // PAGE) * PAGE), b"\0") + body
    open(sys.argv[2], "wb").write(out)
    print(f"{sys.argv[2]}: {len(loads)} segment(s), entry 0x{entry:x}, {len(out)} bytes")


if __name__ == "__main__":
    main()
