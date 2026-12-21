# M12: Apple's XNU 26.5 userland on our Darwin kernel on the Pi 4: plan

Date: 2026-12-21. Status: **plan**; nothing implemented.

The owner chose this path after the census (docs/M12-census.md) and the survey of other projects (docs/M12-other-projects.md).

**Licensing:** running Apple's userland on non-Apple hardware is outside Apple's licence. The owner decided to go ahead (DEVLOG 2026-12-21). Apple's files stay on the owner's PC (D:), never in this repository.

## 1. Why 26.5 and this architecture

- **Our kernel:** the Pi 4 already boots our kernel built from **xnu-12377.121.6**, the exact kernel source of **XNU 26.5 (25F71)** [SRC: starbite xnu/series-12377/README; Apple's macos-265 release]. Apple's userland of the same release expects that kernel's interfaces. XNU 27's kernel source is unpublished, so 27's userland is not a target.
- **No Apple kernel:** Blueberry Pie's kernel already gives processes 16 KiB pages on the A72's 4 KiB hardware (PAGE_RATIO). So the kernelcache census and the 16K granule question do not block this path.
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
| **U0** | Material: the owner's 26.5 (25F71) IPSW on D:; decrypt SystemOS + OS (tools/aea_decrypt.py), extract (7-Zip, tools/decmpfs.py); census the 26.5 cache | host only | 26.5 census table; the list of instruction classes to cover |
| **U1** | Kernel: accept arm64e slices; EL0 emulation of PAC/LSE/RCPC/FP16/FHM/DIT/FJCVTZS/SHA… (port of starbite's 0319/0342/0350–0355, A72 flavour) | **our own** arm64e and LSE test programs (pietoolchain can target arm64e), QEMU then the Pi; no Apple binary | each instruction class gives the same results as the reference semantics |
| **U2** | Shared region: Apple's 16K arm64e cache mapped and slid on our 4K/PAGE_RATIO kernel (check whether Blueberry Pie's kernel already copes; otherwise port 0320/0321/0334/0417) | a small Apple program that only needs libSystem, from the 26.5 root, in QEMU | it runs and exits 0 |
| **U3** | Apple's `/sbin/launchd` and `/bin/sh` from 26.5 on our kernel (code signing/AMFI, trust cache, data-volume and sealed-system expectations; starbite 0025/0029/0035/0036/0322 for reference) | QEMU, then the Pi (a new partition: the root is much larger than 2 GB) | a shell prompt from Apple's userland |
| **U4** | Build-time rewriting of the user's own shared cache (PAC → plain, LSE/FP16 → trampolines) | per-shape verification against the emulation; boot time and trap counts before/after | trap rate down by orders of magnitude |
| **U5** | Measure: trap counts, boot time, simple benchmarks on the A72 | the Pi | numbers for the report |

**Not in scope until U3 works:** WindowServer and the graphical desktop. They need Metal, and no Metal driver exists for V3D 4.2.

## 4. Risks

- Trap cost on the A72 before U4: the first boots may be very slow [HYP].
- Apple's userland may use more instruction classes than the census shows to be gated (SME/AMX are expected to stay off when the CPU does not report them [SRC: starbite §11.3]; to be confirmed on 26.5).
- launchd's boot work (APFS data volume, cryptex grafting, sealed-system checks) may need several kernel-side answers (starbite lists these as open).
- Disk: the 26.5 root is far larger than our 2 GB partition. The USB drive (111.8 GB) has about 108 GB unpartitioned.
