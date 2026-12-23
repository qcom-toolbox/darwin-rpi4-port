# M13: the XNU 26.5 graphical interface on the Pi 4

Goal: Apple's WindowServer and loginwindow (XNU 26.5, 25F71, the owner's copy) on our XNU kernel, first in QEMU, then on
the real Pi 4. Status and test results: docs/DEVLOG.md. Everything below was found by running Apple's programs and reading
their error messages and calls, or is in the cited Apple source; what is only assumed is marked so.

## Route: no GPU

- There is no Metal driver for the Pi's GPU (V3D 4.2). SkyLight has two compositors, `activate_compositor_metal` and
  `activate_compositor_sw`. It asks once whether a Metal device exists, waits up to 30 s for one, and aborts without one
  ("No suitable Metal devices present after 30 seconds"). The software compositor is chosen when the answer is "no".
- `userland/wsnogpu`: a library loaded into WindowServer only (DYLD_INSERT_LIBRARIES in its launchd job). It marks that
  question as answered with "no", in the memory of the process. Apple's files are not changed. It checks SkyLight's UUID
  first and does nothing with another version.
- dyld ignores DYLD_INSERT_LIBRARIES unless the "AMFI" policy allows it (call 0x5A). `xnu/sandbox/kern_nosandbox.c` answers
  that call for WindowServer only, and only with the boot argument `macgfx=1`.
- A Metal driver (for example with Mesa's v3d) can replace this later.

## Kernel side (`xnu/graphics`, boot argument `macgfx=1`)

| File | Stands in for | What it does |
|---|---|---|
| PIEMacSurface | IOSurfaceRoot | shared pixel buffers with the calls that IOSurface.framework of 26.5 makes |
| PIEMacDisplay | IOMobileFramebuffer | one display: the firmware's framebuffer; up to 4 layers put together by the CPU at each swap |
| PIEMacInput | IOHIDSystem | session, default parameters and event queue calls; **no keyboard or mouse input yet** |

- IOHIDSystem must be a direct child of IOResources: IOKit.framework opens it by the path
  `IOService:/IOResources/IOHIDSystem`. Its property `HIDParameters` must have the defaults that Apple's driver sets
  (IOHIDFamily-2238.120.5, IOHIDSystem.cpp). Otherwise WindowServer asks the HID event system for them, which it serves
  itself, and waits for itself for ever.
- QuartzCore's screen buffers ask for the memory region "PurpleGfxMem". It is accepted and ordinary memory is used.
- Accepted but without effect: the accessibility colour matrix (call 0x45), display notifications (0x48).
- WindowServer (user 88) needs PRIV_WORK_INTERVAL, which XNU grants by entitlement: kern_nosandbox.c does the same.
- Parts of these drivers are derived from ProjectMalum (MIT, (c) 2026 cam396); noted in the files.

## User side

- The image needs XNU's pictures, translations, fonts and nib files, which the text-only image leaves out.
- `libLaunchServicesSupport.dylib` is in the system cryptex with LZBITMAP compression: `tools/decmpfs.py` decodes it.
- `tools/hfs_grow.py` replays an image's journal and enlarges its volume. An image that was booted with writes must have
  its journal replayed before it is edited: the next boot replays the journal over the edits.

## Tests

- `userland/gfxtest`: Apple's IOSurface and IOMobileFramebuffer frameworks against the drivers, without WindowServer.
- `tests/qemu/screenshots.py`: pictures of QEMU's screen whenever it changes.

## Not done

Keyboard and mouse input, GPU acceleration, display modes other than the one the firmware set, sleep.
