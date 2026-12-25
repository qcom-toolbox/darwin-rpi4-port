# graphics: from Metal to the Pi 4's GPU

The parts between XNU's Metal and the kernel driver `xnu/graphics/PIEV3D.cpp`. The plan is docs/M14-gpu.md.

    Metal -> plug-in -> AIR (Apple's shader format, LLVM bitcode) -> Mesa's NIR -> programs for V3D 4.2 -> PIEV3D

There is no Vulkan in between.

| | |
|---|---|
| `build.sh` | builds Mesa's compiler and the graphics layer, for this PC and for XNU; for XNU also the test program `v3dtest`; with `air` the survey of Apple's shader libraries (tests/v3d42/survey.c), on the PC |
| `air/*.patch` | a change to its translator from Apple's shader format (`malum-air2v3d/runtime`): 0001 builds with LLVM 21 |
| `v3d/*.patch` | changes to ProjectMalum's layer `malum-metal/v3d` (commit f216287), made for the Pi 5's V3D 7.1: 0001 the Pi 4's V3D 4.2, 0002 the connection to PIEV3D |
| `hostcompat/` | stand-ins for three headers of XNU, so that layer and translator compile on the PC |

Tests: `tests/v3d42` (pictures made by the GPU, compared pixel by pixel).

## Whose work this is

- [ProjectMalum](https://github.com/Cam396/ProjectMalum) by cam396 and contributors, MIT licence: the graphics layer, its
  patches for Mesa, the test. The patches here contain lines of it and are under the same licence. Nothing else of it is
  copied into this repository; build.sh takes it from `refs/Cam396_ProjectMalum`.
- [Mesa](https://mesa3d.org) 26.3.2, MIT licence: the compiler for V3D, and the source for what is different on 4.2
  (`src/broadcom/vulkan/v3dvx_*.c`). Downloaded, not in this repository.
