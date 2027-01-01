# graphics: from Metal to the Pi 4's GPU

The parts between XNU's Metal and the kernel driver `xnu/graphics/PIEV3D.cpp`. The plan is docs/M14-gpu.md.

    Metal -> plug-in -> AIR (Apple's shader format, LLVM bitcode) -> Mesa's NIR -> programs for V3D 4.2 -> PIEV3D

There is no Vulkan in between.

| | |
|---|---|
| `build.sh` | builds Mesa's compiler and the graphics layer, for this PC and for XNU; for XNU also the test program `v3dtest`; with `air` the survey of Apple's shader libraries (tests/v3d42/survey.c), on the PC |
| `air/*.patch` | a change to its translator from Apple's shader format (`malum-air2v3d/runtime`): 0001 builds with LLVM 21 |
| `v3d/*.patch` | changes to ProjectMalum's layer `malum-metal/v3d` (commit f216287), made for the Pi 5's V3D 7.1: 0001 the Pi 4's V3D 4.2, 0002 the connection to PIEV3D, 0003 targets of 8 bits are read as half floats, 0004 depth can be loaded from elsewhere |
| `metal/build.sh` | the Metal plug-in for XNU (`plugin`), its test programs (`tests`), once before that LLVM's libraries (`llvm`) |
| `metal/*.patch` | changes to ProjectMalum's plug-in `malum-metal`: 0001 what it sends to the GPU, for 4.2; 0002 its name and largest picture; 0003 no plain copies with the copy unit; 0004 to 0008 WindowServer with Apple's programs, memory, messages; 0009 what XNU 12 asks for; 0010 depth of 16 bits |
| `metal/runtime/*.patch` | changes to its renderer `malum-air2v3d/runtime`: 0001 keeps the memory of passes; 0002 clears depth or stencil alone, which V3D 4.2 cannot (GFXH-1461); WebGL needs it |
| `metal/universal.py` | makes the plug-in's file for ordinary programs (arm64) also one for Apple's own (arm64e) |
| `metal/stubs.py`, `programs.py`, `programs.sha256` | stand-ins for Apple's SDK when linking; the plug-in's fixed GPU programs and their checksums |
| `hostcompat/` | stand-ins for three headers of XNU, so that layer and translator compile on the PC |

Tests: `tests/v3d42` (pictures made by the GPU, compared pixel by pixel); `tests/metal` (`picture.m` through Metal, `device.m`: does Metal find
the GPU by itself?, `cube.m`: a cube to look at, `window.m`: the same in a window, `depth.m`: depth and stencil, `filters.m`: Apple's ready filters, `gpuload.m`: jobs per second, and small headers with the public names of Foundation and Metal, written for these tests).

## Whose work this is

- [ProjectMalum](https://github.com/Cam396/ProjectMalum) by cam396 and contributors, MIT licence: the graphics layer, its
  patches for Mesa, the test. The patches here contain lines of it and are under the same licence. Nothing else of it is
  copied into this repository; build.sh takes it from `refs/Cam396_ProjectMalum`.
- [Mesa](https://mesa3d.org) 26.3.2, MIT licence: the compiler for V3D, and the source for what is different on 4.2
  (`src/broadcom/vulkan/v3dvx_*.c`). Downloaded, not in this repository.
- [LLVM](https://llvm.org) 23.1.7, Apache-2.0 with LLVM exceptions: reads and simplifies Apple's shader format. Downloaded, not in this
  repository; it is linked into the plug-in.
