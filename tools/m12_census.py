#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
# M12 census: which instructions in an Apple arm64 kernelcache the Raspberry Pi 4's Cortex-A72
# (ARMv8.0-A + CRC, no crypto on the BCM2711) cannot execute.
#
#   python3 -I tools/m12_census.py KERNELCACHE.im4p OUTDIR       (run in WSL Ubuntu-26.04)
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

def main():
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
    blob = os.path.join(outdir, os.path.basename(mpath) + ".code")
    open(blob, "wb").write(code)
    elf = blob + ".o"
    subprocess.run([OBJCOPY, "-I", "binary", "-O", "elf64-littleaarch64", "--rename-section",
                    ".data=.text,contents,alloc,load,readonly,code", blob, elf], check=True)

    starts = [s for s, _, _ in index]
    import bisect
    def entry_at(off):
        return index[bisect.bisect_right(starts, off) - 1][1]

    total = 0
    by_feature, by_mnemonic = collections.Counter(), collections.Counter()
    by_entry = collections.Counter()
    feature_entries = collections.defaultdict(collections.Counter)
    neither = collections.Counter()
    hint_pac = collections.Counter()
    sysregs = collections.Counter()
    full = objdump(elf, ["--mattr=+all"])
    a72 = objdump(elf, ["--mcpu=cortex-a72", "--mattr=-aes,-sha2"])
    for (o1, w1, mn1, ops1), (o2, w2, mn2, ops2) in zip(full, a72):
        assert o1 == o2 and w1 == w2, f"passes out of step at {o1:#x}/{o2:#x}"
        total += 1
        if mn1 == "<unknown>":
            neither[w1[:5]] += 1            # top 20 bits: data patterns or unknown encodings
            continue
        if mn2 == "<unknown>":
            f = feature_of(mn1)
            by_feature[f] += 1
            by_mnemonic[mn1] += 1
            e = entry_at(o1)
            by_entry[e] += 1
            feature_entries[f][e] += 1
        elif mn2 == "hint" and mn1 in ("paciasp", "autiasp", "pacibsp", "autibsp", "paciaz", "autiaz",
                                       "pacibz", "autibz", "pacia1716", "autia1716", "pacib1716",
                                       "autib1716", "xpaclri", "bti"):
            hint_pac[mn1] += 1
        if mn1 in ("msr", "mrs"):
            reg = (ops1.split(",")[0] if mn1 == "msr" else ops1.split(",")[-1]).strip()
            sysregs[reg.lower()] += 1

    if total == 0:
        raise SystemExit("no instructions disassembled")
    report = {
        "image_type": kind, "macho": os.path.basename(mpath),
        "fileset_entries": len(ents), "code_sections": len(index), "code_bytes": len(code),
        "words_disassembled": total,
        "a72_undefined_total": sum(by_feature.values()),
        "a72_undefined_by_feature": by_feature.most_common(),
        "a72_undefined_top_mnemonics": by_mnemonic.most_common(40),
        "entries_with_a72_undefined": len(by_entry),
        "entries_top": by_entry.most_common(25),
        "feature_spread": {f: {"entries": len(c), "top": c.most_common(5)} for f, c in feature_entries.items()},
        "pac_bti_hint_space_nops_on_a72": hint_pac.most_common(),
        "words_neither_pass_decodes": sum(neither.values()),
        "neither_top_prefixes": neither.most_common(15),
        "sysreg_accesses_top": sysregs.most_common(60),
        "segment_alignment": dict(align),
    }
    out = os.path.join(outdir, os.path.basename(mpath) + ".census.json")
    json.dump(report, open(out, "w"), indent=1)
    print(json.dumps({k: report[k] for k in ("image_type", "fileset_entries", "code_sections", "code_bytes",
                                             "words_disassembled", "a72_undefined_total",
                                             "entries_with_a72_undefined", "words_neither_pass_decodes",
                                             "segment_alignment")}, indent=1))
    print("by feature:")
    for f, n in by_feature.most_common():
        print(f"  {n:>9}  {f}  ({len(feature_entries[f])} entries)")
    print(f"report: {out}")

if __name__ == "__main__":
    main()
