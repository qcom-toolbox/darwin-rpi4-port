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
  that call for WindowServer and iconservicesagent only (by name and entitlement), and only with the boot argument `macgfx=1`.
- The same trick for CoreImage in the icon service: `cisw.dylib`. CoreImage has a CPU renderer, but without a Metal device
  `-[CIContext initWithOptions:]` gives a context only to callers that ask for that renderer ("No supported back-end
  renderer is usable"). Folders with a symbol on them (Desktop, Documents, ...) then have no icon; plain folders do.
- A Metal driver (for example with Mesa's v3d) can replace this later.

## Kernel side (`xnu/graphics`, boot argument `macgfx=1`)

| File | Stands in for | What it does |
|---|---|---|
| PIEMacSurface | IOSurfaceRoot | shared pixel buffers with the calls that IOSurface.framework of 26.5 makes |
| PIEMacDisplay | IOMobileFramebuffer | one display: the firmware's framebuffer; up to 4 layers put together by the CPU; each layer is copied at its swap |
| PIEMacInput | IOHIDSystem, IOHIDEventService | session and event queue calls; a keyboard and a mouse service that WindowServer's own HID system reads |

- IOHIDSystem must be a direct child of IOResources: IOKit.framework opens it by the path
  `IOService:/IOResources/IOHIDSystem`. Its property `HIDParameters` must have the defaults that Apple's driver sets
  (IOHIDFamily-2238.120.5, IOHIDSystem.cpp). Otherwise WindowServer asks the HID event system for them, which it serves
  itself, and waits for itself for ever.
- QuartzCore's screen buffers ask for the memory region "PurpleGfxMem". It is accepted and ordinary memory is used.
- **Two buffers.** WindowServer draws by turns into two full-screen buffers, into each only what changed since the last
  frame, and never calls IOMobileFramebufferSwapDirtyRegion. What the other buffer got in between is missing (with a GPU
  driver the GPU copies it): black areas. PIEMacDisplay completes a new buffer from the last one and copies the
  changed lines of each frame into the others. It also keeps its own copy of each layer, because a frame that only moves
  the pointer shows the main buffer again while WindowServer is already drawing in it.
  After a sleep of the display 26.5 goes on with the same two buffers, 12.6 makes two new ones. The driver knows the last
  four; the oldest goes first.
- **XNU 12.6** (`macos12=1`, QEMU only so far) uses the same three drivers. What differs: IOSurface's replies and some call
  numbers, a shorter SwapEnd, and pointer movements as 16.16 fixed-point numbers instead of doubles. Keys, buttons and
  scrolling are the same.
- **Two connections.** WindowServer opens the display twice: one connection owns layer 0 (the picture, two buffers by turns),
  the other layer 1 (a 128x128 surface with the pointer). So the layers belong to the display, not to the connection.
  Lines that did not change are found by comparing them and skipped before the colour conversion.
- Calls 17, 40/41, 43 and 57 of IOSurface are not supported; nothing seen so far depends on them.
- A surface can lie over memory that the program already has (`IOSurfaceAddress`), and is pageable; the kernel maps it only
  when the display shows it. Sizes are rounded up to 16 KB, the page size that Apple's programs count with.
- The display's size in millimetres (call 29) is two **floats**. With whole numbers there the dots per inch become
  infinite, and ControlCenter sorts display modes for ever (a whole core, gigabytes of memory).
- **Input.** WindowServer hosts the HID event system (hidd only serves preferences). It matches services with
  `HIDServiceSupport` and loads `/System/Library/HIDPlugins/ServicePlugins/IOHIDEventServicePlugin.plugin`. The event
  format is that of Apple's IOHIDFamily source. `IOTaskHasEntitlement` works in our kernel, `copyClientEntitlement`
  always gives NULL. For tests: sysctl `kern.macinput` ("k USAGE DOWN", "m DX DY BUTTONS"); `kern.macframes=1` logs frames.
- Accepted but without effect: the accessibility colour matrix (call 0x45), display notifications (0x48).
- WindowServer (user 88) needs PRIV_WORK_INTERVAL, which XNU grants by entitlement: kern_nosandbox.c does the same.
- Parts of these drivers are derived from ProjectMalum (MIT, (c) 2026 cam396); noted in the files.

## The clock must tick at 24 MHz

- The counter of every Apple chip that XNU 26.5 was made for appears to programs as 24 MHz; the Pi's runs at 54 MHz (plain
  QEMU: 62.5). `mach_timebase_info` tells programs the real rate, and C code uses it. **Swift's runtime does not**: its
  `_swift_dispatchEnqueueWithDeadline` (libswift_Concurrency.dylib, read in the disassembly) computes ticks = nanoseconds * 3 / 125.
- Deadlines are points in time since the start, so with a faster counter they are always in the past: `Task.sleep`,
  timeouts and watchdogs of Swift programs end at once. Seen in WallpaperAgent: its 5 s limit struck after 2 to 900 ms.
- American Pi(e) sets the chip's prescaler so that the counter really ticks at 24 MHz (`bootloader/american-pie/timer.c`).
  Nothing in XNU or the kernel changes. build/qemu.sh gives our QEMU variants the chip's 54 MHz and the prescaler.

## Pairs that are not written at once

- An LDP or STP of two registers is one access on Apple's CPUs (FEAT_LSE2, ARMv8.4). ARMv8.0 promises that only for each half.
- `cache_t::insert` in libobjc publishes { function, selector } with one STP; `objc_msgSend` reads both with one LDP, compares
  the selector and jumps. With the halves apart it jumps to address 0. Seen once in 405 logs (TextEdit's helper for open and
  save), and made to happen at will with `userland/pairtest`: after 24 to 1265 lookups in QEMU, which copies halves one by one.
- `xnu/a72/a72_patch.c`, when it replaces the BRAB at the end of that lookup, also turns one of the two instructions that
  only make up the key's modifier into "function still 0: look again". With it: 46 million lookups without a fault.
- Open: whether a real Cortex-A72 tears an aligned pair at all (`/bin/pairtest` tells), and who else in XNU relies on it
  (128-bit atomic loads and stores of the Swift runtime are LDP and STP too) [HYP].

## User side

- The image needs XNU's pictures, translations, fonts and nib files, which the text-only image leaves out.
- `libLaunchServicesSupport.dylib` is in the system cryptex with LZBITMAP compression: `tools/decmpfs.py` decodes it.
- An app speaks a language when its LANGUAGE.lproj folder exists, also an empty one. 7z with a list of files leaves empty
  folders out; then the login window shows raw text keys.
- The rest of the system cryptex belongs under `/System/Cryptexes/OS`.
- Setup Assistant and Language Chooser need Metal: skipped with `/var/db/.AppleSetupDone`; `tools/mac_user.py` makes the
  user record (uid 501, admin) instead. The mark `;DisabledTags;SecureToken` keeps XNU from giving it a SecureToken.
- `opendirectoryd` crashes after a correct password when its volume is not APFS (its SecureToken state stays NULL and is
  used unchecked): the kernel tells it alone that HFS+ is "apfs" (patch 0012).
- An extension that should be in a sandbox stops itself when the answer to "am I in one?" is no. kern_nosandbox.c
  now remembers that a process accepted a profile, and passes that on to its children. Still nothing is enforced.
- PlugInKit stops an extension whose process has no container ("plugin has invalid sandbox or container"): the kernel
  keeps the container path that comes with a profile (sandbox calls 0, 4 and 51).
- **Questions about a peer's signature.** The Dock and Spotlight compare the programs that call them with a "lightweight
  code requirement": AMFI call 0x66, a DER dictionary of facts and operators. libxpc aborts when the call fails.
  `xnu/sandbox/kern_pie_lwcr.c` evaluates it from the real signature; a fact or operator it does not know counts as "does
  not match", and is logged ("lwcr: ..."). Test: `tests/lwcr/test_lwcr.py` (48 requirements, 200000 damaged ones).
- SecurityAgent accepts only callers with CS_VALID and CS_PLATFORM_BINARY: patch 0009 sets them for system programs.
- **No folder `/System/Volumes/Preboot`.** Before its service runs, CarbonCore registers "/" and that path as two volumes and
  aborts when they are one. `init_featureflags` died of it at every boot; without its table every program reads the
  feature flags from about 500 files.
- First login: UserAccountUpdater runs first; its Dock part waits until lsd has registered every program. Then Setup
  Assistant would run ("Your Mac has been updated"): `tools/mac_user.py` writes what it stores when all pages were seen.
- coreauthd asks for biometrickitd without a pause when that service is missing: it stays in although there is no sensor.
- `com.apple.DiskArbitration.diskarbitrationd.plist`: DADisableUnreadableNotification. Otherwise the desktop starts with
  "The disk you attached was not readable" and a button "Initialize...", which on the Pi means the firmware's partition.
- Apps need their whole bundle: with only the language folders the Dock shows crossed-out icons.
- `userland/rc.server` (XNU runs `/etc/rc.server` at start): empties /tmp and /var/run, sets the clock to at least the
  image's date (the Pi has no clock), gives a new home folder to its user, makes the icon cache's folder (iconservicesd
  runs as its own user and cannot; without it every icon is drawn again each time), and forgets the stored screen size.
- **Stored screen size.** `/Library/Preferences/com.apple.windowserver.displays.plist` keeps the size at the last login. With
  1024x768 stored and a 1280x720 screen, WindowServer writes to memory that is not there in its software compositor
  (`CA::OGL::SW::scanline`), dies, and dies again about 50 s after each restart: black screen. Without the file it is fine.
- **The desktop picture** comes from an "extension", a program of its own. WallpaperAgent asks for it once, right after the
  login, and gives up after about 30 s (almost at once with the counter at the wrong rate, see "The clock must tick at
  24 MHz"). In the rush after a login the extension needs longer, in one session on the -pi4f QEMU ten minutes: grey or
  white desktop for good. Three things about it in tests/qemu/mk-u3-gui.sh: only the extension for pictures is in the image;
  XNU's own default picture (HEVC, 3840x2160, decoded by the CPU: 164 s of processor time) is a small one;
  `userland/wallpaper-again`, started with each login, starts WallpaperAgent anew once the load has fallen.
  After removing extensions by hand from an image in use, LaunchServices still lists them (`lsregister -u` and `-gc` do not
  help; `lsregister -delete` and a restart do, and the database is then built anew).
- "Recents", the first thing in a new Finder window, waits for Spotlight's index for ever and redraws its spinner: a whole
  core for WindowServer. New windows show the home folder instead (`NewWindowTarget`). The screen saver is off as well.
- The text cursor of XNU 26 fades in and out. Drawn by the CPU that takes a whole core for as long as a text field is
  active, the login window's included (12.1 s of CPU time in 10 s, 0.5 s without). `PrefersNonBlinkingCursorIndicator`
  in `/Library/Preferences/com.apple.Accessibility.plist` stops it.
- When an app starts for the first time, `secinitd` has its icon drawn in ten sizes for the app's container (LaunchServices'
  "data container personality"). After the first login that kept a whole core busy for more than an hour (20 of 572 containers
  done). `LSDataContainerPersonalityInfo` = true in the container's metadata says it is done; userland/rc.server sets it.
- 219 of the 465 agents of a login (iCloud, Siri, phone, Home ...) are left out: `tests/qemu/u3-agents-off.txt`.
- XNU's own log is the best way to see what is wrong: `log show --last 5m --info --debug --predicate 'process == "..."'`.
- `tools/hfs_grow.py` replays an image's journal and enlarges its volume. An image that was booted with writes must have
  its journal replayed before it is edited: the next boot replays the journal over the edits.

## Tests

- `userland/gfxtest`: Apple's IOSurface and IOMobileFramebuffer frameworks against the drivers, without WindowServer.
- QEMU's raspi4b has 2 GB, and its device tree describes only the part below 1 GB: XNU had 960 MB and swapped until
  nothing answered. `PIE_RASPI4B_4GB=1` in the environment gives the -pi4 and -fast variants 4 GB (build/qemu.sh), and
  `tests/qemu/run-u2.sh` tells the bootloader about the rest (`pieboot.addmem`). The Pi's own firmware reports all its memory.
- `tests/qemu/mk-u3-gui.sh` builds the image. PICTURE=FILE.jpg: the desktop's picture (made from the owner's own XNU with
  `sips -Z 1920 -s format jpeg ...`, which works in the guest).
- `GUI=1 tests/qemu/mk-u3-pi.sh` makes the files for the Pi: 1280x720 (FBSIZE), because the CPU draws every pixel.
- `tests/qemu/screenshots.py`: pictures of QEMU's screen whenever it changes.

## Not done

GPU acceleration, display modes other than the one the firmware set, sleep, sound. 
