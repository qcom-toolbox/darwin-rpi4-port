# M12: what existing projects offer for XNU 27 on the Raspberry Pi 4

Date: 2026-12-21.
- Repositories read through the GitHub API: READMEs, docs, recent commits.
- Labels: [SRC] = stated in that repository; [MEAS] = our own measurement; [HYP] = not checked.

## 1. The five projects

| Project | What it is | State (Dec 2026) | Target CPU | Relevance to the Pi 4 |
|---|---|---|---|---|
| **Cam396/ProjectMalum** | Retail XNU 27.2.1 on bare metal: Apple's vma2 kernelcache rewritten ahead of time (`malum-xlate`), an 8 KiB EL2 stub, own kext drivers, a Metal driver for V3D 7.1 | Aqua desktop running on a physical Pi 5 [SRC]; very active | Cortex-A76 (Pi 5), RK3588 | Method reusable in part. Its own table rates 4 KiB-only ARMv8.0 cores "HARDER (needs 16K→4K page table bridge + ARMv8.1 LSE emulation)" [SRC: porting guide] |
| **HackSucks/HackintARM** | UEFI bootloader + EL2 hypervisor; patches PAC away page by page as pages are first executed; **16K→4K incremental shadow page tables for 4K-only cores**; GPU bridged to Vulkan through a Linux helper | XNU 27.0 and 27.3 desktop **under QEMU only**; physical boards are "next up" [SRC]. Its 4K-only shadow path is "planned; no physical board yet" [SRC: baremetal.md] | Pi 5, RK3588, Snapdragon X; a 4K-only A73 is planned | The only project with a design for a 4K-only CPU like the A72, but unproven on hardware |
| **geerlingguy/pectin** | Retail XNU 27.2.1 on Pi 5, CM5, Pi 500+, with Metal; ProjectMalum credits Cosmo's Pectin for drivers [SRC] | Experimental, 4 days old | Pi 5 family only | None directly |
| **darwin-on-arm/xnu** | Early open-source XNU port to ARMv7/AArch64 boards | Last code 2016 | ARMv6–8 | Historical; superseded by Blueberry Pie's XNU, which we already run |
| **Darm64/XNU** | Research port of open-source XNU (xnu-6153 = XNU 10.15) to ARM devices | Last code 2020 | various | Historical; older than what we run |

## 2. How they handle what the census measured

| Blocker on the A72 (census, docs/M12-census.md) | ProjectMalum (Pi 5) | HackintARM | On the Pi 4 |
|---|---|---|---|
| **Pointer authentication**: ~0.85 M kernel + 32.3 M userland sites | Kernelcache rewritten ahead of time (PAC → plain); userland PAC: rewrite + traps (boot traps 59 M → 1.7 M after rewriting corecrypto) [SRC] | Rewrite once per 4 KiB page on first execution (PAC → NOP, RETAA → RET, PACGA → EOR); trapping explicitly rejected as "two traps per function call" [SRC] | Same problem as on the A76 (the A76 has no PAC either), so these methods apply unchanged |
| **LSE atomics**: 22 k kernel + 0.93 M userland | Not needed: the A76 has LSE | Not addressed for ARMv8.0 [SRC: none found] | **Not solved by anyone.** ProjectMalum's guide says to "add LSE translation (LDAXR/STLXR loops)" for ARMv8.0 cores, as a to-do [SRC]. A72 has no LSE [MEAS: ID_AA64ISAR0 = 0x10000 on our Pi 4] |
| **16 KiB pages** | Not needed: the A76 has a 16K granule | Incremental 16K→4K shadow page tables in EL2, validated in QEMU only [SRC] | Needed if the A72 lacks the 16K granule. Our only reading is QEMU's A72 model (TGran16 = 0). **Not read on the real Pi 4 yet.** ProjectMalum's guide lists the A72 as 16K-capable and "ARMv8.2-A" [SRC]; the latter is contradicted by our ISAR0 reading |
| **AES/SHA instructions** (BCM2711 has none [MEAS]) | Not needed: the BCM2712 has crypto | Not addressed | corecrypto, libwebrtc… (≈8 k AES sites). Needs trap-and-emulate or a software path [HYP: corecrypto may pick a software path if the CPU reports no AES] |
| FP16, SME, AMX, RCPC | A76 has FP16 and RCPC; SME/AMX avoided by using Apple's vma2 VM platform, where frameworks expect no AMX/SME [SRC, HYP] | Same vma2-style approach | FP16 (136 k sites) is not on the A72 and would need emulation or proof that it is only reached behind feature checks [HYP]; RCPC → LDAR rewrite is straightforward |
| GPU | Own Metal driver on V3D 7.1 (Pi 5) | Vulkan through a Linux helper | Pi 4's V3D 4.2: no Metal driver exists |

## 3. Assessment

- **These projects prove retail XNU 27 boots on a Pi 5**, a CPU without PAC but with LSE, crypto, FP16 and (they report) 16K pages. That validates the rewriting approach for PAC, which the census showed is 95 % of the instruction problem.
- **For the Pi 4, three things remain that no project has done on hardware:**
  - LSE translation, about 0.95 M sites;
  - crypto/FP16 handling;
  - the 16K→4K page layer, if the A72 really lacks the 16K granule. HackintARM has the only implementation, QEMU-validated.
  - Plus a Metal driver for V3D 4.2.
- **First fact to settle (cheap):** read `ID_AA64MMFR0_EL1` on the real Pi 4 (American Pi(e) runs at EL2 and can print it). With TGran16 present, the hardest blocker disappears; without it, a shadow-MMU hypervisor is mandatory.
- **Licensing:** all three projects require the user's own IPSW and keep Apple's files out of their repos [SRC]. Running XNU on non-Apple hardware is outside Apple's licence. The project brief says to respect Apple licensing, so actually booting retail XNU on the Pi is the owner's decision, not a technical step.

## 4. Added 2026-12-21: refract and starbite

| Project | What it is | State | Relevance to the Pi 4 |
|---|---|---|---|
| **CelestialSayuki/refract** (GPL-3.0) | Newer Apple OSes on old Apple devices; **XNU 12.6 userland on the iPad Air 2 (A8X: ARMv8.0, no PAC, no LSE)**, on that device's own iPadOS 15 kernel | Runs on the real device [SRC: docs/j81/macos12.md] | **The LSE/FP16 problem, solved on real ARMv8.0 hardware.** arm64e userland rewritten to arm64 (JIT PAC trapped). LSE, CAS, RCPC2, DIT and FJCVTZS emulated by kernel trap (~450 ns). `lse_tramp.py` rewrites the user's own shared cache: 61,578 LSE/CAS/CASP/FP16 sites become branches to native LDXR/STXR trampolines (5–40 ns), with liveness analysis and a verification suite against real Apple silicon. Measured: emulation CPU time 49 % → 0.6 % idle; pthread_mutex 900 → 81 ns [SRC] |
| **starbite-project/starbite** (mixed licences; XNU patches APSL-2.0) | Many OSes on a Galaxy S9 (Exynos 9810: ARMv8.0 M3 + A55). For XNU: **its own kernel built from xnu-12377 source + Apple's retail XNU 26.5 userland**, chosen because 26.5 matches that kernel source exactly | XNU doc (2026-11-03): groundwork; first test boot hung; blockers listed (instruction classes, Metal, APFS/data volume, RAM). The README claims a Ventura/Sequoia desktop booted; not backed by the doc [unverified] | **Same kernel as ours (xnu-12377.121.6).** Kernel patches for arm64e userland emulation (0319), arm64e shared-cache slide on 4 KiB pages (0320/0321), LSE emulation for ARMv8.0 cores (0342–0344), more emulation (0350–0352); SVE/SME/AMX/Apple IMPDEF registers stay absent for every process (§11.3) [SRC] |

### What changes

1. **The retail kernel is not needed.** starbite's design runs Apple's userland on a source-built xnu-12377 kernel, which is what already boots on our Pi 4.
   - Blueberry Pie's kernel already gives processes 16 KiB pages on 4 KiB hardware (PAGE_RATIO, M0 §6).
   - So the kernel-side census (the ~0.85 M PAC sites in the kernelcache) and the 16K-granule question no longer block this path.
2. **The userland gaps have proven techniques:**
   - PAC: rewrite arm64e to arm64, or trap;
   - LSE/FP16: refract's shared-cache trampolines plus kernel trap emulation;
   - DIT/RCPC2/FJCVTZS: kernel emulation;
   - SME/AMX: kept absent through the CPU feature flags.
3. **The version must match the kernel:** **XNU 26.5 (25F71)** userland on our xnu-12377.121.6, not XNU 27. XNU 27's kernel source is not published, and its userland expects the 27 kernel's interfaces [HYP: ABI mismatch, as starbite reasons].
4. **Still open:**
   - WindowServer needs Metal; no Metal exists for V3D 4.2 (ProjectMalum has V3D 7.1 only).
   - launchd's boot expectations (APFS data volume, sealed-system checks, cryptexes) have to be answered or disabled.
   - Performance of the trap paths on the A72 is unmeasured.
5. **Licensing is unchanged:** running Apple's userland on the Pi is outside Apple's licence; the owner decides.
