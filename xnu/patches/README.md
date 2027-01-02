# Patches for XNU

Applied in this order, after Blueberry Pie OS's own patches, to `blueberrypieos/xnu` tag `12377.121.6+pie17` (Apple's
xnu-12377.121.6) by [build/xnu-bcm2711.mk](../../build/xnu-bcm2711.mk).

**Licence.** A change to an existing file is under the licence of that file: the APSL 2.0 for Apple's, BSD-2-Clause for Blueberry
Pie's (`RPiPCIe.cpp`, `kern_pie_trust.c`, `PIEUSBHID.cpp`). New files have their licence in their own header; if they were written
or adapted here, their source is also in `xnu/a72`, `xnu/graphics` or `xnu/sandbox`.

| Patch | What it does | New files |
|---|---|---|
| 0001 | start with 8 GB of memory | |
| 0002 | PCIe: reset the bridge before the first register is read | |
| 0003 | arm64e programs on the Cortex-A72: missing instructions are emulated | starbite (MIT), ours (BSD-2-Clause) |
| 0004 | log faults of programs that nothing handles | |
| 0005 | XNU's shared cache with 16 KB pages on a 4 KB kernel; partly from starbite (APSL 2.0) | |
| 0006 | the same for dyld and madvise; from starbite (APSL 2.0) | |
| 0007 | a sandbox policy that allows everything, code requirements | ours (BSD-2-Clause) |
| 0008 | say why a program died | |
| 0009 | system programs count as signed | |
| 0010 | debugging aids, off by default | |
| 0011 | screen, surfaces and input for XNU (`macgfx=1`); the name under which XNU 12 looks for a Bluetooth chip (`macbt=1`); keys and movement from drivers | from ProjectMalum (MIT), the name: ours |
| 0012 | opendirectoryd is told that its volume is APFS | |
| 0013 | replace missing instructions in memory instead of emulating them | ours (BSD-2-Clause) |
| 0014 | the GPU, V3D 4.2 | ours, calls from ProjectMalum (MIT) |
| 0015 | no address range kept free for Apple's GPUs | |
| 0016 | code that a program writes is what runs | |
| 0017 | sampling profiler, off by default | ours (BSD-2-Clause) |
| 0018 | atomic instructions run in the program | ours (BSD-2-Clause) |
| 0019 | root can read the screen, for tests | ours (BSD-2-Clause) |
| 0020 | pictures and pointer go to the screen without a copy, off by default | ours, logic from ProjectMalum (MIT) |
| 0021 | XNU 12's own programs run, with the boot argument `macos12=1`, off by default (parts of it in 0003 and 0013) | ours (BSD-2-Clause) |
| 0022 | memory that XNU 12's malloc gives back by mistake is kept | ours (BSD-2-Clause) |
| 0023 | fewer and shorter ways through the kernel for instructions that the A72 lacks; programs are told that pages are 16 KB | ours (BSD-2-Clause) |
| 0024 | the entitlements of system programs are also told as XML, which XNU 12 asks for | ours (BSD-2-Clause) |

**These patches switch protections off** (0005, 0007, 0009). They are made for running XNU's programs on a test system, not
for a kernel that should keep anyone out.

**After a change in `xnu/a72`, `xnu/graphics` or `xnu/sandbox`** run `python3 -I tools/xnu_patches.py`: it takes the changed files over
into these patches. `--tree` also puts them into a source tree that is patched already, `--check` only compares.
