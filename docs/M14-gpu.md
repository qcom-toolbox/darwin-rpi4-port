# M14: the Pi 4's GPU for XNU (Metal on V3D 4.2)

Goal: WindowServer and programs draw with the GPU instead of the CPU. The owner chose this before the network
(2026-12-24). What is only assumed is marked so. Results go into docs/DEVLOG.md.

## What there is

| | Raspberry Pi 4 | Raspberry Pi 5 |
|---|---|---|
| GPU | V3D 4.2 (VideoCore VI) | V3D 7.1 (VideoCore VII) |
| Metal driver for XNU | none | ProjectMalum's MalumV3DMetal (MIT), XNU 27.2.1 |
| shader compiler | Mesa's `src/broadcom/compiler`, both versions | the same |
| kernel side | this port: `xnu/graphics/PIEV3D.cpp` | ProjectMalum's `malum-kext/v3d71_hw.cpp` |

- There is no public register manual. Linux's `drivers/gpu/drm/v3d` and Mesa's `src/broadcom` are the references.
- **QEMU has no V3D**: everything about the GPU itself can only be tested on the real Pi.
- Metal of XNU 26.5 finds a driver as 27.2.1 does: a kernel service with the properties `MetalPluginName` and
  `MetalPluginClassName`, and a bundle of that name in `/Library/GPUBundles` or `/System/Library/Extensions` (both
  properties and both paths are in 26.5's Metal framework). Not tried yet: the test programs load the plug-in themselves.
- The plug-in of ProjectMalum declares what it uses of Foundation and Metal itself, so it needs none of Apple's headers. It
  needs LLVM as static libraries for XNU: 23.1.7, built by `graphics/metal/build.sh llvm`.

## V3D 4.2 beside 7.1

From Linux's v3d_regs.h, v3d_irq.c, v3d_sched.c, v3d_gem.c and Mesa's v3d_tfu.h:

| | 4.2 (Pi 4) | 7.1 (Pi 5) |
|---|---|---|
| address translation (one flat table, 4 KB pages, 4 GB) | the same | the same |
| queues for binning and rendering (CLE) | the same registers | the same registers |
| copy unit (TFU) | registers from 0x400; writes only the GPU's own layouts | from 0x700; can also write plain rows |
| compute (CSD) | registers from 0x904, 7 words, done bit 7 | from 0x930, 8 words, done bit 6 |
| memory guard (GMP) | in the core, 0x800 | in the hub, 0x600 |
| power | PM_GRAFX bit 6 and two bus bridges (rpivid_asb) | the same reset, then a state machine (SMS) |
| interrupt | one line for all, GIC SPI 74 | two lines, SPI 249 and 250 |
| cache cleaning | wait for the last flush first (GFXH-1897) | not needed |
| packets, shader code, texture and sampler records | `V3D_VERSION` 42 in Mesa | 71 |

Measured on the Pi (2026-12-25): the copy unit moves 156 to 229 MB/s, a render job that loads and stores 960 MB/s.

So the kernel side needs new register numbers and another power sequence. The plug-in needs Mesa's other set of packets,
shader records and limits. Where the Pi 5 driver copies a finished picture to the screen with the copy unit, the Pi 4
needs another way, since its unit cannot write plain rows: a render job that loads and stores, or the display reading
the picture directly.

## Steps

Each step is tested before the next one starts. "Pi" steps need the real board.

| | Step | Test |
|---|---|---|
| G1 | Power, identity, address translation, copies (kernel). **Passed on the Pi, 2026-12-25** | Pi: `sysctl kern.v3dtest=1`, `=2` |
| G2 | A forbidden memory access is stopped, the GPU is reset and works again. **Passed on the Pi, 2026-12-25** | Pi: `sysctl kern.v3dtest=3` |
| G3 | Jobs from programs (`userland/gpurun`): a copy, a cleared picture (**both pass on the Pi, 2026-12-25**), small compute programs (**pass on the Pi, 2026-12-25, in ProjectMalum's own test**) | QEMU: calls and memory without a GPU (`v3d=2`). Pi: gpurun scripts, `v3dtest` |
| G4 | A triangle: vertex and fragment programs compiled on the PC by Mesa for 4.2. **Passed on the Pi, 2026-12-25: triangle, depth, texture, no pixel wrong** | Pi: gpurun script, picture compared |
| G5 | The queue of the Pi 5 driver: waiting by interrupt, several clients, surfaces, buffers without a fixed number. **Works on the Pi, 2026-12-25, except a surface the CPU has just written; corrected in kernel 3deca0cd..., which is not on the Pi yet**. Open: several clients without root | QEMU: `gpuqueue dry` with `v3d=3`. Pi: `gpuqueue`, `sysctl kern.v3dtest=4` |
| G6 | Mesa 26.3.2 and LLVM built for XNU; the plug-in with 4.2's packets. **Built and running on the Pi, 2026-12-25** | PC: the desktop's shaders compile for 4.2 (**251 of 271, 2026-12-25**, `graphics/build.sh air`) |
| G7 | The plug-in in a test program. **Passed on the Pi, 2026-12-25: 6 of 7 tests of ProjectMalum and a picture; the 7th needs instructions that 4.2 does not have** | Pi: clear, triangle, texture, blur, compute through Metal |
| G8 | WindowServer on the GPU; `wsnogpu` stays as the way back. **On the real Pi, 2026-12-26: login screen and desktop are drawn by the GPU, no job failed. The processor load is about the same as before. `macgpu=1` is in the boot line, and a start with it works**. XNU 12.6 (2027-01-01): drawn by the GPU too, with the same plug-in; desktop picture and menus are the same as from the processor, pixel for pixel | Pi: desktop, processor load before and after |
| G9 | Speed, then programs (order changed by the owner, 2026-12-26). **Begun: GPU memory is used again; 20 to 30 frames per second in simple animations. Direct display (`kern.macflip`) on the Pi: the pointer works, the pictures are still copied, because WindowServer's are not half floats (DEVLOG, 2026-12-26, night). Since 2027-01-02 the display can read WindowServer's own buffers; tried in QEMU, not on the Pi yet** | Pi: `tests/metal/anim.m`, processor time |

## How XNU gets to the GPU (G8)

What Metal of XNU 26.5 asks for was found by reading and by trying; the names of the properties are those of ProjectMalum's
kernel service.

1. With the boot argument `macgpu=1` (or `sysctl kern.macgpu=1`) the driver's service, which is an `IOAccelerator` for the
   kernel, names its plug-in: `MetalPluginName`, `MetalPluginClassName`.
2. Metal looks for that bundle in /Library/GPUBundles and /System/Library/Extensions and asks the kernel whether anybody
   but the system may write to it. xnu/sandbox/kern_nosandbox.c now says no for folders in /System/Library/Extensions that
   belong to root and that nobody else may write to. It only answers; it does not prevent writing.
3. Metal loads the plug-in and gives it the service. WindowServer is an arm64e program, so the file has two parts
   (graphics/metal/universal.py).
4. The plug-in opens the driver. Root and WindowServer may, others only with `macgpu=2`.
   With XNU 12 (`macos12=1`) 1 counts as 2: its programs draw everything in the accent colour through Metal, and leave it out without.
5. WindowServer draws into two surfaces of the screen's size with 4 bytes per pixel (seen on the Pi, 2026-12-26). The display
   driver copies from there, only the lines that changed. The CPU's caches are dropped before. The plug-in could also convert
   surfaces of half floats and hand them over (calls 20 and 21); that has not been seen to happen.

**The way back to the CPU:** `userland/wsnogpu`, which is loaded into WindowServer, asks the kernel. The answer is "CPU"
without `macgpu`, without the plug-in, when the GPU cannot be switched on, and at the fourth start in a row of which none
lasted ten minutes. By hand, as root: `sysctl kern.macgpu=0; killall -HUP WindowServer` (this ends the login session).

## The driver's rules

- At boot it reserves the page table (4 MB in one piece) and does **not touch the GPU**. So a mistake in it cannot keep
  XNU from starting. It switches the GPU on for `sysctl kern.v3dtest`, for the first program that opens it, or at
  boot with `v3d=1`.
- Reading a register of a GPU that is switched off, or whose bridges are stopped, does not end with an error code but
  can stop the machine. So the order is fixed: clock, reset released, bridge to memory, bridge to the registers, and only
  then the first register.
- The GPU does not see the CPU's caches: buffers are written back before a job and dropped from the caches after it.
- One page stays free behind each buffer, so that a job which runs over the end is stopped there.
- Only root can open it, and WindowServer with `macgpu=1` (in XNU 12 every program): all programs share one address space on the GPU, so one could read
  what another has drawn. `macgpu=2` or `v3dopen=1` lets every program in.
- The calls are numbered and laid out as in ProjectMalum's `malum-kext/v3d_jobs.h`, for its plug-in.
- The copy unit of V3D 4.2 writes textures only. A job that wants plain rows, as the plug-in sends them on a Pi 5, is refused.

## The display without copies (`kern.macflip=1`)

- The bootloader keeps 96 MB for pictures that the display hardware (HVS) can read. WindowServer's full-screen buffers (BGRA, row length of
  the display) are allocated there, and are never cached, neither for the CPU nor for the GPU.
- At a swap the driver puts the buffer's address into the display's list. It does so only when the GPU has finished drawing into that buffer.
  Pictures whose job still runs wait in a queue as long as the GPU's own.
- Before a job draws into such a buffer the GPU's worker waits until the display has left it. Without that wait half-drawn pictures
  appear: `tests/scanout/run.sh x` shows it on the PC.
- `kern.macflip=0` gives the display back to the firmware's framebuffer at once; `kern.macflip_info` (root) shows the counts.

## GPU use in Activity Monitor

The driver publishes what Activity Monitor and `ioreg` read on a Mac: `AppUsage` for each program (time on the GPU) and `PerformanceStatistics`
for the whole GPU (use in per cent, memory). They are worked out when somebody reads them.

## Testing without moving the drive

`gpurun` reads a text script: make buffers, fill in words and bytes, one job, print or compare. The tool (51 KB) can be
sent over the serial cable once, and after that each new test is only text. So G1 to G4 need one drive swap, for the kernel.

## Sources

- Linux v3d driver as vendored by Blueberry Pie: `refs/blueberrypieos_piegpu/third_party/linux/drivers/gpu/drm/v3d`
  (GPL-2.0+; read for the register facts, no code taken)
- Blueberry Pie's `piegfx` (BSD-2-Clause): the Pi 4's power sequence with bridges and guard, `PIEGfxPower.cpp`
- ProjectMalum (MIT), f216287 of 2026-12-24: `malum-kext`, `malum-metal`, `malum-air2v3d`
- Mesa: `src/broadcom/common/v3d_tfu.h`, `v3d_csd.h`, `src/broadcom/vulkan/v3dvx_meta_common.c`, read on the
  chaotic-cx mirror because the paths tried on GitHub's Mesa3D/mesa do not exist; to be compared with the release archive
- Device tree of the Pi 4: `v3d@7ec04000` (registers fec00000 and fec04000, SPI 74), `watchdog@7e100000` (PM, ASB,
  rpivid_asb). `vc4-kms-v3d` in config.txt switches the node on.
