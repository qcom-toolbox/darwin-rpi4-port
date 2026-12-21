#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# M12 census: which instructions in an Apple arm64 kernelcache the Raspberry Pi 4's Cortex-A72
# (ARMv8.0-A + CRC, no crypto on the BCM2711) cannot execute.
#
#   python3 -I tools/m12_census.py KERNELCACHE.im4p OUTDIR       (run in WSL Ubuntu-26.04)
#   python3 -I tools/m12_census.py --dsc CACHEFILE... OUTDIR    dyld shared cache files (phase 2)
#
# Method: every code section of the kernelcache (the kernel and each kext of the Mach-O fileset)
# is disassembled twice by LLVM's llvm-objdump: with every AArch64 feature (--mattr=+all) and
# restricted to the A72 (--mcpu=cortex-a72, without aes/sha2). A word that decodes in the first
# pass but is <unknown> in the second is an instruction the A72 cannot execute (UNDEFINED on it).
# The feature names come from a mnemonic table below; the classification itself is LLVM's.
# Also counted: system-register accesses by name, PAC/BTI instructions in the hint space (NOPs on
# the A72), words neither pass decodes (data, or encodings LLVM does not know), and the segments'
# page alignment. Apple's bytes and disassembly stay in OUTDIR (git-ignored); the report has counts.
import collections, json, os, re, struct, subprocess, sys

OBJDUMP = "/usr/lib/llvm-21/bin/llvm-objdump"
OBJCOPY = "aarch64-linux-gnu-objcopy"

# ---- IM4P (DER) -> payload -> LZFSE -> Mach-O ----------------------------------------------
def der(buf, off):
    tag = buf[off]; off += 1
    ln = buf[off]; off += 1
    if ln & 0x80:
        n = ln & 0x7f
        ln = int.from_bytes(buf[off:off + n], "big"); off += n
    return tag, off, ln

def im4p_payload(buf):
    tag, off, ln = der(buf, 0)                 # SEQUENCE
    assert tag == 0x30, "not an IM4P"
    fields = []
    end = off + ln
    while off < end and len(fields) < 4:
        t, o, l = der(buf, off)
        fields.append((t, buf[o:o + l]))
        off = o + l
    assert fields[0][1] == b"IM4P", "not an IM4P"
    return fields[1][1].decode(), fields[3][1]  # type, payload (OCTET STRING)

def macho_from(path, outdir):
    raw = open(path, "rb").read()
    kind, payload = im4p_payload(raw)
    out = os.path.join(outdir, os.path.basename(path).replace(".im4p", ".macho"))
    if payload[:4] == b"bvx2":
        comp = out + ".lzfse"
        open(comp, "wb").write(payload)
        subprocess.run(["lzfse", "-decode", "-i", comp, "-o", out], check=True)
        os.remove(comp)
    else:
        open(out, "wb").write(payload)
    return kind, out

# ---- Mach-O fileset walk -------------------------------------------------------------------
MH_MAGIC_64, MH_FILESET = 0xfeedfacf, 0xc
LC_SEGMENT_64, LC_FILESET_ENTRY = 0x19, 0x80000035
S_ATTR_PURE_INSTRUCTIONS, S_ATTR_SOME_INSTRUCTIONS = 0x80000000, 0x400

def load_commands(m, hoff):
    magic, cpu, sub, ftype, ncmds, sizecmds, flags, _ = struct.unpack_from("<8I", m, hoff)
    assert magic == MH_MAGIC_64, f"no Mach-O at {hoff:#x}"
    off = hoff + 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<2I", m, off)
        yield cmd, off, size
        off += size
    return

def segments(m, hoff):
    segs = []
    for cmd, off, size in load_commands(m, hoff):
        if cmd != LC_SEGMENT_64:
            continue
        name = m[off + 8:off + 24].rstrip(b"\0").decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<4Q", m, off + 24)
        nsects = struct.unpack_from("<I", m, off + 64)[0]
        sects = []
        for i in range(nsects):
            s = off + 72 + i * 80
            sname = m[s:s + 16].rstrip(b"\0").decode()
            addr, ssize = struct.unpack_from("<2Q", m, s + 32)
            soff = struct.unpack_from("<I", m, s + 48)[0]
            sflags = struct.unpack_from("<I", m, s + 64)[0]
            sects.append((sname, addr, ssize, soff, sflags))
        segs.append((name, vmaddr, vmsize, fileoff, filesize, sects))
    return segs

def fileset_entries(m):
    ftype = struct.unpack_from("<I", m, 12)[0]
    if ftype != MH_FILESET:
        return [("kernel", 0)]
    ents = []
    for cmd, off, size in load_commands(m, 0):
        if cmd == LC_FILESET_ENTRY:
            vmaddr, fileoff, idoff = struct.unpack_from("<2QI", m, off + 8)
            ent_id = m[off + idoff:off + size].split(b"\0")[0].decode()
            ents.append((ent_id, fileoff))
    return ents

# ---- feature table: mnemonic (regex) -> ARM feature --------------------------------------------
FEATURES = [
    (r"^(cas|casp)(a|l|al)?(b|h)?$", "LSE atomics (v8.1)"),
    (r"^(ld|st)(add|clr|eor|set|smax|smin|umax|umin)(a|l|al)?(b|h)?$", "LSE atomics (v8.1)"),
    (r"^swp(a|l|al)?(b|h)?$", "LSE atomics (v8.1)"),
    (r"^(ldapr|ldaprb|ldaprh)$", "RCPC (v8.3)"),
    (r"^(ldapur|ldapursb|ldapursh|ldapursw|ldapurb|ldapurh|stlur|stlurb|stlurh)$", "RCPC2 (v8.4)"),
    (r"^(retaa|retab|braa|brab|braaz|brabz|blraa|blrab|blraaz|blrabz|eretaa|eretab|ldraa|ldrab|"
     r"pacga|pacia|pacib|pacda|pacdb|paciza|pacizb|pacdza|pacdzb|autia|autib|autda|autdb|autiza|"
     r"autizb|autdza|autdzb|xpaci|xpacd)$", "PAuth, non-hint (v8.3)"),
    (r"^(aese|aesd|aesmc|aesimc)$", "Crypto: AES"),
    (r"^(sha1[a-z0-9]*|sha256[a-z0-9]*)$", "Crypto: SHA1/SHA256"),
    (r"^(sha512[a-z0-9]*|eor3|rax1|xar|bcax)$", "Crypto: SHA512/SHA3 (v8.2)"),
    (r"^pmull2?$", "Crypto: PMULL 64-bit"),
    (r"^(sm3[a-z0-9]*|sm4[a-z0-9]*)$", "Crypto: SM3/SM4"),
    (r"^(sdot|udot|usdot|sudot)$", "DotProd / I8MM"),
    (r"^(sqrdmlah|sqrdmlsh)$", "RDM (v8.1)"),
    (r"^(fjcvtzs)$", "JSCVT (v8.3)"),
    (r"^(fcmla|fcadd)$", "FCMA (v8.3)"),
    (r"^(fmlal2?|fmlsl2?)$", "FHM (v8.2)"),
    (r"^(frint32x|frint32z|frint64x|frint64z)$", "FRINTTS (v8.5)"),
    (r"^(cfinv|rmif|setf8|setf16|axflag|xaflag)$", "FlagM (v8.4/8.5)"),
    (r"^(bfcvt|bfcvtn2?|bfdot|bfmlal[bt]|bfmmla|smmla|ummla|usmmla)$", "BF16 / I8MM (v8.6)"),
    (r"^(irg|gmi|subp|subps|addg|subg|stg|st2g|stzg|stz2g|stgp|ldg|ldgm|stgm|stzgm)$", "MTE (v8.5)"),
    (r"^(cpy[a-z]*|set[pme][a-z]*)$", "MOPS (v8.8)"),
    (r"^(ld64b|st64b|st64bv|st64bv0)$", "LS64 (v8.7)"),
    (r"^(smstart|smstop|zero|fmopa|fmops|smopa|umopa|ldr|str|mova|addha|addva)$", "SME (only if A72 pass failed)"),
    (r"^(wfet|wfit)$", "WFxT (v8.7)"),
]
FEATURE_RE = [(re.compile(p), f) for p, f in FEATURES]

def feature_of(mn):
    for r, f in FEATURE_RE:
        if r.match(mn):
            return f
    if re.match(r"^f[a-z0-9]+$", mn):
        return "FP: FP16 or later (v8.2+)"
    return "other v8.1+ (" + mn + ")"

LINE = re.compile(r"^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)?\s*(.*)$")

def objdump(elf, args):
    p = subprocess.Popen([OBJDUMP, "-d", "-z", *args, elf],
                         stdout=subprocess.PIPE, text=True, bufsize=1 << 20)
    for line in p.stdout:
        m = LINE.match(line)
        if m:
            yield int(m.group(1), 16), m.group(2), (m.group(3) or ""), m.group(4)
    p.wait()
    if p.returncode != 0:
        raise SystemExit(f"llvm-objdump {args} failed ({p.returncode})")

def census(code, index, outdir, tag, agg):
    """Two-pass census of one code blob; adds into the aggregate dict agg."""
    blob = os.path.join(outdir, tag + ".code")
    open(blob, "wb").write(code)
    elf = blob + ".o"
    subprocess.run([OBJCOPY, "-I", "binary", "-O", "elf64-littleaarch64", "--rename-section",
                    ".data=.text,contents,alloc,load,readonly,code", blob, elf], check=True)
    os.remove(blob)
    starts = [st for st, _, _ in index]
    import bisect
    def entry_at(off):
        return index[bisect.bisect_right(starts, off) - 1][1] if index else "?"
    full = objdump(elf, ["--mattr=+all"])
    a72 = objdump(elf, ["--mcpu=cortex-a72", "--mattr=-aes,-sha2"])
    n = 0
    for (o1, w1, mn1, ops1), (o2, w2, mn2, ops2) in zip(full, a72):
        assert o1 == o2 and w1 == w2, f"passes out of step at {o1:#x}/{o2:#x}"
        n += 1
        if mn1 == "<unknown>":
            agg["neither"][w1[:5]] += 1
            continue
        if mn2 == "<unknown>":
            f = feature_of(mn1)
            agg["by_feature"][f] += 1
            agg["by_mnemonic"][mn1] += 1
            e = entry_at(o1)
            agg["by_entry"][e] += 1
            agg["feature_entries"][f][e] += 1
        elif mn2 == "hint" and mn1 in ("paciasp", "autiasp", "pacibsp", "autibsp", "paciaz", "autiaz",
                                       "pacibz", "autibz", "pacia1716", "autia1716", "pacib1716",
                                       "autib1716", "xpaclri", "bti"):
            agg["hint_pac"][mn1] += 1
        if mn1 in ("msr", "mrs"):
            reg = (ops1.split(",")[0] if mn1 == "msr" else ops1.split(",")[-1]).strip()
            agg["sysregs"][reg.lower()] += 1
    os.remove(elf)
    if n == 0:
        raise SystemExit(f"{tag}: no instructions disassembled")
    agg["words"] += n
    agg["code_bytes"] += len(code)
    agg["entries_seen"].update(e for _, e, _ in index)

def new_agg():
    return dict(words=0, code_bytes=0, entries_seen=set(), by_feature=collections.Counter(),
                by_mnemonic=collections.Counter(), by_entry=collections.Counter(),
                feature_entries=collections.defaultdict(collections.Counter), neither=collections.Counter(),
                hint_pac=collections.Counter(), sysregs=collections.Counter())

def write_report(agg, outdir, tag, extra):
    bf, fe = agg["by_feature"], agg["feature_entries"]
    report = dict(extra)
    report.update({
        "entries": len(agg["entries_seen"]), "code_bytes": agg["code_bytes"],
        "words_disassembled": agg["words"],
        "a72_undefined_total": sum(bf.values()),
        "a72_undefined_by_feature": bf.most_common(),
        "a72_undefined_top_mnemonics": agg["by_mnemonic"].most_common(40),
        "entries_with_a72_undefined": len(agg["by_entry"]),
        "entries_top": agg["by_entry"].most_common(25),
        "feature_spread": {f: {"entries": len(c), "top": c.most_common(5)} for f, c in fe.items()},
        "pac_bti_hint_space_nops_on_a72": agg["hint_pac"].most_common(),
        "words_neither_pass_decodes": sum(agg["neither"].values()),
        "neither_top_prefixes": agg["neither"].most_common(15),
        "sysreg_accesses_top": agg["sysregs"].most_common(60),
    })
    out = os.path.join(outdir, tag + ".census.json")
    json.dump(report, open(out, "w"), indent=1)
    print(json.dumps({k: report[k] for k in report if not isinstance(report[k], (list, dict))}, indent=1))
    print("by feature:")
    for f, n in bf.most_common():
        print(f"  {n:>10}  {f}  ({len(fe[f])} entries)")
    print(f"report: {out}")

# ---- dyld shared cache --------------------------------------------------------------------
LC_ID_DYLIB = 0xd
def dsc_code(path):
    """The code sections (S_ATTR_PURE/SOME_INSTRUCTIONS: __text, __stubs, __auth_stubs…) of every
    image whose Mach-O header lies in this cache file's executable mappings. A cache image's whole
    __TEXT segment is mapped executable and also holds strings, constants and ObjC metadata, so
    taking the mappings whole would count data as code (first run, DEVLOG). Section addresses are
    turned into file offsets through the mapping that holds them."""
    m = open(path, "rb").read()
    assert m[:7] == b"dyld_v1", f"{path}: not a dyld cache"
    moff, mcount = struct.unpack_from("<II", m, 0x10)
    maps = [struct.unpack_from("<QQQII", m, moff + 32 * i) for i in range(mcount)]
    def file_off(addr, size):
        for a, sz, fo, mx, ip in maps:
            if a <= addr and addr + size <= a + sz:
                return fo + (addr - a)
        return None
    code, index = bytearray(), []
    for a, size, foff, maxp, initp in maps:
        if not initp & 4 or not size:
            continue
        for p in range(0, size, 0x1000):
            h = foff + p
            if struct.unpack_from("<I", m, h)[0] != MH_MAGIC_64:
                continue
            try:
                name, secs = None, []
                for cmd, off, sz in load_commands(m, h):
                    if cmd == LC_ID_DYLIB:
                        noff = struct.unpack_from("<I", m, off + 8)[0]
                        name = m[off + noff:off + sz].split(b"\0")[0].decode()
                for seg in segments(m, h):
                    for sname, saddr, ssize, soff, sflags in seg[5]:
                        if sflags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS) and ssize:
                            secs.append((seg[0] + "," + sname, saddr, ssize))
            except (AssertionError, struct.error, UnicodeDecodeError):
                continue
            if not name:
                continue
            for sec, saddr, ssize in secs:
                fo = file_off(saddr, ssize)
                if fo is None:
                    continue            # section lives in another cache file
                index.append((len(code), name, sec))
                code += m[fo:fo + ssize]
                code += b"\0" * (-len(code) % 4)
    return code, index

def main():
    if sys.argv[1] == "--dsc":
        caches, outdir = sys.argv[2:-1], sys.argv[-1]
        os.makedirs(outdir, exist_ok=True)
        agg = new_agg()
        for c in caches:
            code, index = dsc_code(c)
            if not code:
                print(f"{os.path.basename(c)}: no executable mapping", file=sys.stderr)
                continue
            print(f"{os.path.basename(c)}: {len(code) / 2**20:.0f} MiB of code, {sum(1 for x in index if x[2] == 'image')} images", file=sys.stderr, flush=True)
            census(bytes(code), index, outdir, os.path.basename(c), agg)
        write_report(agg, outdir, "dyld_shared_cache", {"cache_files": [os.path.basename(c) for c in caches]})
        return
    src, outdir = sys.argv[1], sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    kind, mpath = macho_from(src, outdir)
    m = open(mpath, "rb").read()
    ents = fileset_entries(m)
    code = bytearray()
    index = []                                   # (start offset in blob, entry, section)
    align = collections.Counter()
    for ent, hoff in ents:
        for name, vmaddr, vmsize, fileoff, filesize, sects in segments(m, hoff):
            if vmsize:
                align["16K-aligned" if vmaddr % 0x4000 == 0 else "4K-aligned" if vmaddr % 0x1000 == 0 else "unaligned"] += 1
            for sname, addr, ssize, soff, sflags in sects:
                if not (sflags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS)) or not ssize:
                    continue
                index.append((len(code), ent, f"{name},{sname}"))
                code += m[soff:soff + ssize]
                code += b"\0" * (-len(code) % 4)
    agg = new_agg()
    census(bytes(code), index, outdir, os.path.basename(mpath), agg)
    write_report(agg, outdir, os.path.basename(mpath),
                 {"image_type": kind, "macho": os.path.basename(mpath), "fileset_entries": len(ents),
                  "code_sections": len(index), "segment_alignment": dict(align)})

if __name__ == "__main__":
    main()
