# M12: Apple's XNU 26.5 userland on our Darwin kernel on the Pi 4: plan

Date: 2026-12-21. Status: U0 to U3 done, in QEMU and on the Pi; U4 (replacing instructions in memory) done in the kernel instead of beforehand (patches 0013 and 0018). What came after: M13-macos-gui.md.

The owner chose this path after the census (docs/M12-census.md) and the survey of other projects (docs/M12-other-projects.md).

**Licensing:** running Apple's userland on non-Apple hardware is outside Apple's licence. The owner decided to go ahead (DEVLOG 2026-12-21). Apple's files stay on the owner's PC (D:), never in this repository.

## 1. Why 26.5 and this architecture

- **Our kernel:** the Pi 4 already boots our kernel built from **xnu-12377.121.6**, the exact kernel source of **XNU 26.5 (25F71)** [SRC: starbite xnu/series-12377/README; Apple's macos-265 release]. Apple's userland of the same release expects that kernel's interfaces. XNU 27's kernel source is unpublished, so 27's userland is not a target.
- **No Apple kernel:** Blueberry Pie's kernel already gives processes 16 KiB pages on the A72's 4 KiB hardware. (Corrected 2026-12-22: not through PAGE_RATIO. The kernel's own PAGE_SHIFT is 12; only the 64-bit user maps and the shared-region submap are 16 KiB. Code that compares a file's page size with PAGE_SIZE therefore needs patches 0005/0006.) So the kernelcache census and the 16K granule question do not block this path.
- **What remains is the userland gap**, measured on 27.3 (docs/M12-census.md §5) and to be re-measured on 26.5:
  - non-hint PAC (tens of millions of static sites);
  - LSE, RCPC/RCPC2, FP16, FHM, DIT, FJCVTZS, crypto (AES/SHA on the BCM2711), DotProd;
  - SME/AMX, which must stay unused.

## 2. Techniques to reuse (read, not yet ported)

| Source | Technique | Licence | Use here |
|---|---|---|---|
| starbite xnu/series-12377 (on Apple's plain xnu-12377.121.6) | 0319: arm64e slices graded acceptable; EL0 undefined instructions go to `sweet_a64e_emulate()` (PAC/AUT/XPAC → no-op, RETA*/BRA*/BLRA* → RET/BR/BLR, LDRAA/B → LDR, PACGA → fixed hash, FJCVTZS, FCADD). 0342–0344: CAS/CASP/LD&lt;op&gt;/SWP/LDAPR emulated via copyio CAS; other gaps pin the thread to an A55. 0350–0355: DIT/LRCPC2, FHM, SHA3/SHA512/SB, DotProd. 0320/0321/0334/0417: dyld pager and shared-cache slide for 16K caches on 4K pages | APSL-2.0 (XNU patches) | Port into xnu/patches/ as the **fallback** layer. The Pi 4 has no core to pin threads to, so every case must be emulated |
| refract `lse_tramp.py` + kernel `lse_emul.S` (A8X, ARMv8.0) | Rewrites the user's own shared cache at build time: LSE/CAS/CASP/FP16 → branch to native LDXR/STXR trampolines (5–40 ns against ~450 ns per trap), with liveness analysis and a verification suite | GPL-3.0 | Reimplement the technique (not the code) for our MIT tools, and extend it to **PAC** (PAC*/AUT* → NOP, RETA*/BRA*/BLRA* → RET/BR/BLR, as HackintARM and ProjectMalum do). Trapping every call and return would make the system unusable |
| HackintARM (QEMU) | PAC rewritten per page at first execution; trapping explicitly rejected ("two traps per function call") | GPL-2.0 | Design evidence only |

## 3. Stages (one untested component at a time)

| Stage | What | Test | Pass |
|---|---|---|---|
| **U0** | Material: the owner's 26.5 (25F71) IPSW on D:; decrypt SystemOS + OS (an AEA decryption tool (not included in this repository)), extract (7-Zip, tools/decmpfs.py); census the 26.5 cache | host only | 26.5 census table; the list of instruction classes to cover |
| **U1** | Kernel: accept arm64e slices; EL0 emulation of PAC/LSE/RCPC/FP16/FHM/DIT/FJCVTZS/SHA… (port of starbite's 0319/0342/0350–0355, A72 flavour) | **our own** arm64e and LSE test programs (pietoolchain can target arm64e), QEMU then the Pi; no Apple binary | each instruction class gives the same results as the reference semantics. **Done 2026-12-22: QEMU and the Pi match the reference** |
| **U2** | Shared region: Apple's 16K arm64e cache mapped and slid on our 4K/PAGE_RATIO kernel (check whether Blueberry Pie's kernel already copes; otherwise port 0320/0321/0334/0417) | a small Apple program that only needs libSystem, from the 26.5 root, in QEMU | it runs and exits 0. **Done 2026-12-22 in QEMU and on the Pi (true, echo, uname, ls)** |
| **U3** | Apple's `/sbin/launchd` and `/bin/sh` from 26.5 on our kernel (code signing/AMFI, trust cache, data-volume and sealed-system expectations; starbite 0025/0029/0035/0036/0322 for reference) | QEMU, then the Pi (a new partition: the root is much larger than 2 GB) | a shell prompt from Apple's userland. **Done 2026-12-22 in QEMU and on the Pi (launchd -s, 10/10)**. The normal boot logs in as root on the console in QEMU (2026-12-23, 12/12 also on -pi4, third login attempt) and on the real Pi (first attempt, about 4 minutes) |
| **U4** | Build-time rewriting of the user's own shared cache (PAC → plain, LSE/FP16 → trampolines) | per-shape verification against the emulation; boot time and trap counts before/after | trap rate down by orders of magnitude |
| **U5** | Measure: trap counts, boot time, simple benchmarks on the A72 | the Pi | numbers for the report |

WindowServer and the graphical desktop: docs/M13-macos-gui.md. (This plan first said that they need Metal. WindowServer also has a software compositor.)

## 4. Risks

- Trap cost on the A72 before U4: the first boots may be very slow [HYP].
- Apple's userland may use more instruction classes than the census shows to be gated (SME/AMX are expected to stay off when the CPU does not report them [SRC: starbite §11.3]; to be confirmed on 26.5).
- launchd's boot work (APFS data volume, cryptex grafting, sealed-system checks) may need several kernel-side answers (starbite lists these as open).
- Disk: the 26.5 root is far larger than our 2 GB partition. The USB drive (111.8 GB) has about 108 GB unpartitioned.

## 5. U0 result: the XNU 26.5 (25F71) shared cache census [MEAS]

Method as in docs/M12-census.md §5: code sections only, two LLVM passes, all features against cortex-a72.

| | XNU 26.5 dyld shared cache |
|---|---|
| Images | 3,528 (3,507 with A72-undefined code) |
| Code | 2.94 GB, 734,887,068 instructions |
| **UNDEFINED on the A72** | **28,166,807 (3.8 %)** |

What the A72 lacks, against what xnu/patches/0003 (the starbite emulator port) covers:

| Class | Sites | 0003 |
|---|---|---|
| PAuth, non-hint | 26,857,036 (3,507 images) | **yes** |
| LSE atomics | 787,660 (759) | **yes** (CAS loop on user memory) |
| RCPC / RCPC2 | 133,874 (411) | **yes** |
| SHA3 / SHA512 | 15,815 (67) | **yes** |
| DotProd / I8MM | 6,249 (53) | **yes** (DotProd) |
| FCADD (S/D) / FCADD (H) | ~16,000 | S/D **yes**, H **no** |
| **FP16 arithmetic** (H-form FMLA/FADD/FMUL/FMLS, UCVTF …) | ~117,000 (100 images) | **no**: starbite moved such threads to an A55; the A72 has no such core |
| **FCMLA** | 8,808 | **no** |
| **AES** | 7,315 (8 images) | **no**: the S9's cores have crypto; the BCM2711 does not |
| **SHA-1 / SHA-256** | 1,008 (6 images, libcorecrypto among them) | missing from this table until 2026-12-22, although the census had it; every process needs it at start-up. Now emulated (xnu/a72) |
| **PMULL 64-bit** | 1,064 (12 images) | the same omission; now emulated |
| MTE; BF16 / I8MM | 1,671 (13 images); 1,530 (1 image) | no; expected to be used only when the CPU reports them [HYP] |
| SME / streaming SVE (FMOPA, WHILELT, LD1W …) | ~170,000 (13 images, Accelerate) | no; expected unreachable when the CPU reports no SME [HYP: to confirm, starbite §11.3] |
| 0x00201xxx (Apple-private, AMX?) | 359,075 words | no; same reasoning [HYP] |
| PAC in hint space (NOP on the A72) | pacibsp 7,992,775; autibsp 3,095,003 | n/a |

**Emulator work before Apple's userland can run (U1b):** FP16 arithmetic (widen to single precision, compute, round back; exactly rounded for add/sub/mul), FCMLA, AES (AESE/AESD/AESMC/AESIMC in software), and FCADD (H). Then U2.
