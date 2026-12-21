# M12 census, phase 1: XNU 27.3 kernelcache vs the Raspberry Pi 4's Cortex-A72

Status: **measured** (kernel side). Date: 2026-12-21. Userland (dyld shared cache): not yet.

Question (M0 report §11): what would a Pi 4-specific translation layer have to cover for Apple's
retail XNU 27 to run on the Cortex-A72 (ARMv8.0-A + CRC; the BCM2711 has no crypto extensions)?

Labels as in the M0 report:
- [MEAS] = counted by tools/m12_census.py on Apple's binaries;
- [SRC] = read in a named source;
- [HYP] = hypothesis, not checked.

## 1. Material and legal scope

- **Image:** `UniversalMac_27.3_26C62_Restore.ipsw` (XNU 27.3, build 26C62, signed), from Apple's own CDN (updates.cdn-apple.com), found through the public ipsw.me index.
- **Download:** only what was needed, by HTTP range requests (tools/remote_zip.py):
  - the table of contents: 743 KB read out of the 25.97 GB archive;
  - two kernelcaches: `kernelcache.release.vma2` (Apple's virtual-machine kernel, 23.3 MB) and `kernelcache.release.mac16g` (an Apple-silicon Mac kernel, 33.9 MB).
- **Legal scope:** static analysis only.
  - Apple's files and their disassembly stay in git-ignored out/m12 and /root/build/m12; nothing of Apple's is committed or published. This report contains only counts and conclusions.
  - Running XNU on non-Apple hardware is outside Apple's licence; this project does not do it (see §6).

## 2. Method

- **Unpacking:** IM4P (DER) → LZFSE payload (`bvx2`, decompressed with lzfse) → Mach-O fileset (MH_FILESET).
- **Code:** every code section (S_ATTR_PURE/SOME_INSTRUCTIONS) of every fileset entry, the kernel and each kext.
- **Two disassembly passes** with LLVM 21.1.8 `llvm-objdump`:
  - (a) every feature, `--mattr=+all`;
  - (b) exactly the Pi 4's CPU, `--mcpu=cortex-a72 --mattr=-aes,-sha2`.
  - A word that (a) decodes and (b) reports `<unknown>` is UNDEFINED on the A72. The verdict is LLVM's instruction tables, not a hand-written list. Mnemonics are then grouped into ARM features for the report.
  - Checked on known encodings: `casal`, `ldadd`, `retaa`, `ldapr` and `aese` are unknown in (b); `paciasp` and `autiasp` decode as `hint #25` and `hint #29` (NOPs on the A72).
- **Separately counted:**
  - PAC/BTI in the HINT space (NOPs on the A72, so they cost no correctness, only the protection);
  - system-register accesses by name;
  - words neither pass decodes.
- **Caveat:** pass (a) decodes any bit pattern it can, so data inside code sections (constant pools, tables) can appear as rare "new instructions". The large counts below are code; single-digit entries (SVE loads, CB<cc>, etc.) are not established as real code.

## 3. Results [MEAS]

| | vma2 (VM kernel) | mac16g (Mac kernel) |
|---|---|---|
| Fileset entries (kernel + kexts) | 218 | 363 |
| Code | 42.9 MB, 10,729,207 words | 62.1 MB, 15,515,045 words |
| **UNDEFINED on the A72** | **565,166 (5.3 %)** | **872,310 (5.6 %)** |
| Entries with at least one | 218 of 218 | 363 of 363 |
| PAuth, non-hint (v8.3) | 539,332 (all 218 entries) | 845,261 (all 363) |
| LSE atomics (v8.1) | 21,442 (40 entries) | 22,039 (42) |
| Crypto AES / SHA / PMULL | 1,949 / 618 / 188 (corecrypto + 4) | same |
| RCPC (v8.3) / RCPC2 (v8.4) | 1,112 / 4 | 712 / 692 |
| SME (v9.2) | 364 (kernel 360) | 675 |
| FP16, DotProd, MTE, MOPS, misc. | < 100 in total | < 100 |
| PAC/BTI in hint space (NOP on A72) | bti 150,676; pacibsp 105,417; autibsp 26,128 | bti 237,102; pacibsp 150,941; autibsp 37,833 |
| Words neither pass decodes | 3,169 | 3,562 |

**Top A72-undefined mnemonics (vma2):** blraa 171,461; autda 169,413; retab 84,200; braa 38,255; xpacd 32,693; pacda 25,616; pacia 12,659; casl 6,602; ldadd 6,580; casa 5,033; ldapr 1,029; aese 892.

**Where:**
- **The kernel itself** (`com.apple.kernel`): 80,330 A72-undefined instructions in vma2. That includes 19,028 of the 21,442 LSE atomics, 891 of the RCPC loads and 360 SME instructions.
- **Kexts with the most:** AppleBCMWLANCore 42,168; IO80211Family 25,250; IOAccessoryManager 24,478.
- **APFS:** 1,677 LSE atomics.
- **Crypto:** only in corecrypto (com.apple.kec.corecrypto).

**System registers:**
- Apple implementation-defined registers (S3_4_C15_*, S3_5_C15_*, S3_6_C15_*) are accessed. Those registers do not exist on the A72 and would trap.
- Also v8.1+ PSTATE fields: `pan` 21, `uao` 6, `dit` 27, `ssbs` 6; and SME state (`svcr`, `tpidr2_el0`).

**Words neither pass decodes:**
- 163 (vma2) and 349 (mac16g) lie in the 0x00201xxx encoding range. Public reverse-engineering work attributes that range to Apple-private instructions (GXF/AMX) [HYP: not verified here]. Either way, they cannot run on the A72.
- The remaining ~3,000 are mostly data (e.g. 0xfffff… patterns).

**Page size:** the fileset's segments are laid out for 16 KiB pages (234 of the vma2 segment starts are 16 KiB-aligned, 11 only 4 KiB-aligned). Apple's arm64 kernels are built with 16 KiB pages [SRC: XNU's osfmk/mach/arm/vm_param.h, M0 §6], a granule the A72 lacks (ID_AA64MMFR0.TGran16 = 0 [HW, M2]). This census does not count page-size assumptions inside code; they are compile-time constants, not instructions.

## 4. What this means for a translation layer

1. **Pointer authentication is the decisive obstacle, not LSE.**
   - About 95 % of the A72-undefined instructions are non-hint PAC, in every binary.
   - Most are indirect calls and returns with authentication (`blraa`, `retab`, `braa`), plus data-pointer signing (`pacda`, `autda`, `xpacd`). So nearly every function in XNU 27's kernel contains at least one instruction that faults on the A72.
2. **Trapping costs too much.** Emulating those by trap (UNDEFINED → handler → emulate → return) would trap on almost every call and return, hundreds of thousands of trap sites, each costing an exception round-trip [HYP: order of magnitude slower than native; not measured].
   - Static rewriting must replace each one with equivalent v8.0 code. The PAC semantics can be dropped (strip, plain branch), but branch targets and code size change.
   - It all happens inside a signed kernelcache, whose code is also checked at run time (KTRR/CTRR, code signing) [SRC: M0 report].
3. **LSE (about 22,000 sites, mostly the kernel and APFS)** is tractable by comparison. Each atomic maps onto a v8.0 LDXR/STXR loop, by binary rewriting or trap-and-emulate.
4. **Crypto, RCPC and SME are small and concentrated** (corecrypto; a few hundred sites), but SME carries architectural state the A72 lacks.
5. **The 16 KiB page size is a separate, structural blocker** (M0 B2). No instruction rewriting addresses it; the kernel's memory manager would have to run on 4 KiB hardware pages.
6. **Apple implementation-defined system registers and private encodings** (0x00201xxx) also have no A72 counterpart and would have to be emulated or removed.

**Verdict for the kernel side [MEAS + HYP]:** running Apple's XNU 27 kernel on the Pi 4 would need
- a whole-kernel binary rewrite for about 0.9 million PAC sites;
- 22,000 LSE sites;
- crypto, RCPC and SME;
- a 16 KiB-on-4 KiB memory layer;
- emulation of Apple-private registers and instructions.

That is far beyond a "translation layer", and it confirms the M0 verdict with numbers: retail XNU 27 on the Pi 4 is not a realistic target.

## 5. Not covered yet (phase 2)

- **Userland:** the dyld shared cache (every system library and framework). The IPSW's large OS disk images are partly AEA-encrypted (`.dmg.aea`: 11.3, 2.5, 2.4, 1.3 GB and 0.3 GB) and partly plain (`.dmg`: 6.6 GB and smaller).
  - Which image holds the shared cache, and whether an encrypted one can be opened, is not yet established (BuildManifest.plist, 1.8 MB, would tell).
  - The userland is expected to be arm64e too (PAC everywhere) [HYP].
- **Other kernelcaches** (12 more Mac families): vma2 and mac16g agree closely, so others are expected to match [HYP].

## 6. Licensing

Apple's XNU licence restricts running XNU to Apple-branded hardware. This census only reads Apple's publicly distributed restore image to measure its instruction set. It does not run, modify or redistribute any of it, and the repository holds no Apple binary.
