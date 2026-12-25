#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Host test of xnu/a72/a72_equivalent.h against LLVM's assembler and disassembler.

  wsl -d Ubuntu-26.04 -u root -- python3 tests/a72patch/test_a72patch.py
1. Pairs "instruction / its replacement", with random registers and offsets: both are assembled, and the
   header must turn the first word into the second.
2. Random words that the header does replace must disassemble to an instruction that may be replaced.
3. objc_msgSend's lookup gets its "look again" at the right place, with the right target, and nothing else does.
"""
import glob, os, random, re, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
llvm = sorted(glob.glob("/usr/lib/llvm-*/bin"))[-1] + "/"
MC = [llvm + "llvm-mc", "-triple=aarch64", "-mattr=+v8.5a,+pauth,+dit,+sb,+rcpc,+rcpc-immo"]
rnd = random.Random(1)
tmp = tempfile.mkdtemp()

open(tmp + "/h.c", "w").write("""#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "%s/../../xnu/a72/a72_equivalent.h"
int main(int argc, char **argv) { unsigned w; (void)argv;
 if (argc > 1) { uint32_t c[64]; int n = 0; while (n < 64 && scanf("%%x", &c[n]) == 1) n++;
  for (int i = 0; i < n; i++) printf("%%08x\\n", a72_msgsend_retry(&c[i], (uint32_t)i)); return 0; }
 while (scanf("%%x", &w) == 1) { uint32_t n = a72_equivalent(w);
 printf("%%08x %%d %%d\\n", n, a72_is_replacement(n), a72_is_replacement(w) && n); } }
""" % here)
subprocess.run([llvm + "clang", "-Wall", "-Wextra", "-Werror", "-O1", "-o", tmp + "/h", tmp + "/h.c"], check=True)


def convert(words):
    out = subprocess.run([tmp + "/h"], input="\n".join("%x" % w for w in words), capture_output=True, text=True, check=True)
    return [(int(a, 16), int(b), int(c)) for a, b, c in (l.split() for l in out.stdout.splitlines())]


def assemble(lines):
    r = subprocess.run(MC + ["-show-encoding"], input="\n".join(lines), capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[:2000]
    enc = re.findall(r"encoding: \[([^\]]*)\]", r.stdout)
    assert len(enc) == len(lines), (len(enc), len(lines))
    return [int.from_bytes(bytes(int(b, 16) for b in e.split(",")), "little") for e in enc]


pairs = [("retaa", "ret"), ("retab", "ret"), ("sb", "isb"), ("msr dit, #1", "nop"), ("msr dit, #0", "nop")]
x = lambda: "x%d" % rnd.randrange(31)
xs = lambda: rnd.choice([x(), x(), x(), "sp"])
for _ in range(150):
    a, b = x(), x()
    for k in "ab":
        pairs += [(f"bra{k} {a}, {xs()}", f"br {a}"), (f"bra{k}z {a}", f"br {a}"),
                  (f"blra{k} {a}, {xs()}", f"blr {a}"), (f"blra{k}z {a}", f"blr {a}")]
        for op in "pac", "aut":
            for d in "id":
                pairs += [(f"{op}{d}{k} {a}, {xs()}", "nop"), (f"{op}{d}z{k} {a}", "nop")]
        n = xs(); off = rnd.randrange(-512, 512) * 8
        pairs.append((f"ldra{k} {a}, [{n}, #{off}]", f"ldr {a}, [{n}, #{off}]" if off >= 0 else
                      f"ldur {a}, [{n}, #{off}]" if off >= -256 else None))
        off = rnd.randrange(-40, 40) * 8
        pairs.append((f"ldra{k} {a}, [{n}, #{off}]", f"ldr {a}, [{n}, #{off}]" if off >= 0 else
                      f"ldur {a}, [{n}, #{off}]" if off >= -256 else None))
        if n != a:
            pairs.append((f"ldra{k} {a}, [{n}, #{off}]!", f"ldr {a}, [{n}, #{off}]!" if -256 <= off <= 255 else None))
    n = xs()
    pairs += [(f"pacga {a}, {b}, {c}", f"lsl {a}, {b}, #32") for b, c in [(x(), xs())]]
    pairs += [(f"xpaci {a}", "nop"), (f"xpacd {a}", "nop"), (f"msr dit, {a}", "nop"), (f"mrs {a}, dit", f"mov {a}, #0")]
    w = "w" + a[1:]
    for s, r in ("", a), ("", w), ("b", w), ("h", w):
        pairs += [(f"ldapr{s} {r}, [{n}]", f"ldar{s} {r}, [{n}]"), (f"ldapur{s} {r}, [{n}]", f"ldar{s} {r}, [{n}]"),
                  (f"stlur{s} {r}, [{n}]", f"stlr{s} {r}, [{n}]"),
                  (f"ldapur{s} {r}, [{n}, #{rnd.randrange(1, 256)}]", None), (f"stlur{s} {r}, [{n}, #-{rnd.randrange(1, 256)}]", None)]
    # what must stay an emulation, or needs none
    pairs += [(t, None) for t in (f"ldadd {a}, {b}, [{n}]", f"casal {a}, {b}, [{n}]", f"swpal {a}, {b}, [{n}]",
                                  f"ldr {a}, [{n}, #16]", f"add {a}, {b}, #4", "pacibsp", "xpaclri", f"ldapursw {a}, [{n}]",
                                  f"ldaddal {w}, {w}, [{n}]", f"br {a}", "ret", "nop", "dmb ish")]
before = assemble([p[0] for p in pairs])
after = iter(assemble([p[1] for p in pairs if p[1]]))
bad = 0
for (old, new), w, (got, known, twice) in zip(pairs, before, convert(before)):
    want = next(after) if new else 0
    if got != want or (want and not known) or twice:
        bad += 1
        print(f"FAIL {old}: {w:08x} -> {got:08x}, expected {want:08x} ({new}) known {known} twice {twice}")
print(f"{'FAIL' if bad else 'PASS'}: {len(pairs)} instructions, {sum(1 for p in pairs if p[1])} with a replacement, {bad} wrong")

# 2. random words, the interesting encoding groups included often
masks = [0xD65F0800, 0xD61F0800, 0xF8200400, 0xDAC10000, 0xD503405F, 0xD51B42A0, 0xD53B42A0, 0x38BFC000, 0x19000000, 0x19400000]
words = [rnd.getrandbits(32) for _ in range(1000000)]
for m in masks:
    words += [m ^ (rnd.getrandbits(32) & rnd.getrandbits(32) & rnd.getrandbits(32)) for _ in range(100000)]
hit = sorted({w for w, r in zip(words, convert(words)) if r[0]})
rnd.shuffle(hit); hit = hit[:30000]
r = subprocess.run(MC + ["-disassemble"], input="\n".join(" ".join("0x%02x" % b for b in w.to_bytes(4, "little")) for w in hit),
                   capture_output=True, text=True)
names = [l.split()[0] for l in r.stdout.splitlines() if l.strip() and not l.strip().startswith(".")]
allowed = re.compile(r"(reta[ab]|bl?ra[ab]z?|ldra[ab]|(pac|aut)[id]z?[ab]|xpac[id]|pacga|sb|msr|mrs|ldapu?r[bh]?|stlur[bh]?)$")
odd = sorted({n for n in names if not allowed.match(n)})
undefined = r.stderr.count("invalid instruction encoding")
ok = not odd and len(names) + undefined == len(hit)
print(f"{'PASS' if ok else 'FAIL'}: {len(hit)} random words replaced, {len(names)} are the intended instructions, "
      f"{undefined} no instruction at all, others: {odd}")

# 3. The instructions of objc_msgSend from "ldr x10, [x16, #0x10]" on, after four others
look = ["cmp x0, #0", "ldr x14, [x0]", "mov x16, x14", "mov x15, x16", "ldr x10, [x16, #0x10]", "lsr x11, x10, #48",
        "and x10, x10, #0xffffffffffff", "eor x12, x1, x1, lsr #7", "and w12, w12, w11", "add x13, x10, x12, lsl #4",
        "ldp x17, x9, [x13], #-0x10", "cmp x9, x1", "b.ne #12", "eor x10, x10, x1", "eor x10, x10, x16", "brab x17, x10"]


def retry(words):
    out = subprocess.run([tmp + "/h", "3"], input="\n".join("%x" % w for w in words), capture_output=True, text=True, check=True)
    return [int(l, 16) for l in out.stdout.split()]


code = assemble(look)
assert retry(code) == [0] * 15 + assemble(["cbz x17, #-36"]), "the lookup"      # brab[-2] to brab[-11]: -9 instructions
assert retry(code[5:]) == [0] * 11, "the page begins behind the lookup's first instruction"
for i in (4, 10, 13, 14, 15):
    assert not any(retry(code[:i] + [0xD503201F] + code[i + 1:])), "one instruction is another one: %d" % i
print("PASS: objc_msgSend's lookup")
sys.exit(bool(bad) or not ok)
