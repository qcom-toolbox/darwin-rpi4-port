# M11: graphical userland investigation

Status: **written feasibility result** (the M11 deliverable in the M0 report §9). Nothing in
this document has been built or run yet. Date: 2026-12-18.

Notation, as in the M0 report:
- [SRC] = read in the named repository or file;
- [HW] / [QEMU] = observed on our hardware or emulator;
- [HYP] = hypothesis, not yet checked.

## 1. Result in one paragraph

A graphical userland on this system is **feasible with existing open-source code**, and the
path is concrete. Blueberry Pie OS ships a complete Wayland desktop stack for the Raspberry Pi 4:
- a kernel display/GPU access kext (PIEGfx);
- a shared-buffer kext (IOSurface);
- a user-space display and GPU daemon (pie-gpud) that runs the Linux vc4 and V3D drivers;
- Mesa's V3DV Vulkan driver;
- Weston with a `pie` backend.

All of it is built with the toolchain we already use. Every kernel requirement that could be
checked is met by our +pie17 kernel. The main structural change on our side is PID 1: the
display daemon publishes Mach services, so it needs a bootstrap server. Our M8 init is not one;
Blueberry Pie's init is. This track is unrelated to running Apple's retail XNU 27 graphics
(WindowServer/Metal), which stays out of reach for the reasons in M0 §11.

## 2. The stack, bottom to top

| Layer | Component (repo in github.com/blueberrypieos) | What it does | Licence |
|---|---|---|---|
| Kernel | `PIEGfx.kext` (piegfx) | Administrator display and GPU access on BCM2711, BCM2712, RK3566 and H700: register mappings, DMA buffers, V3D power (its own PM/ASB register code, PIEGfxV3D.h), the boot framebuffer "console copy" client [SRC: README, PIEGfxV3D.h] | BSD-2 |
| Kernel | `IOSurface.kext` (pieosurface) | Wired shared buffers and monotonic timelines, shared through Mach ports [SRC: debian/control] | BSD-2 |
| Framework | `IOSurface.framework` (pieosurfaceframework) | User-side API for those buffers; `iosurfacectl` [SRC] | BSD-2 |
| PID 1 | `/sbin/launchd` (init) | "a small init that is also the bootstrap server"; runs launchd jobs and launchctl [SRC: debian/control] | BSD-2 |
| Daemon | `pie-gpud`, `pie-gpuctl` (piedisplay) | Display and GPU daemon. Mach services `…gpud.display` and `…gpud.gpu`; loads driver bundles from /usr/lib/pie-gpud/drivers [SRC: README] | BSD-2 |
| Drivers | `piegpu-core`, `piegpu-vc4`, `piegpu-v3d` (piegpu) | The Linux DRM core, the GPU scheduler and dma-buf, plus the vc4 (HDMI/HVS display) and V3D (GPU) drivers, **running inside pie-gpud** through a linuxkpi layer [SRC: README] | GPL-2.0-only (our-side glue BSD-2) |
| GPU API | `mesa-vulkan-drivers` (mesa) | **Vulkan only**: `-Dvulkan-drivers=broadcom,panfrost`, `-Dplatforms=wayland`, OpenGL/EGL/GLES/GBM all disabled [SRC: debian/rules] | MIT |
| Compositor | `weston`, `libweston-16-0`, `pie-session` (weston) | `-Dbackend-pie=true` (default), headless; GL and Vulkan renderers **off**, so it composites with pixman on the CPU. Desktop and kiosk shells; weston-terminal; simple clients shm, damage, vulkan [SRC: debian/rules] | MIT |
| Login | `pie-login` (pielogin) | Launchd job; waits for the display service, runs a greeter in Weston's kiosk shell, `autologin=NAME` in /etc/pie/login.conf [SRC: README] | BSD-2 |
| Libraries | wayland, wayland-protocols, pie-wayland-protocols, libinput, libevdev, mtdev, libudev, epoll-shim, seatd (libseat), libxkbcommon, xkeyboard-config, pixman, cairo, freetype, fontconfig, fonts-dejavu, libpng, libdisplay-info, libffi, libexpat, vulkan-headers, vulkan-loader | Weston's dependency closure [SRC: weston debian/control] | various open source |

Weston also needs CoreFoundation and IOKit (both rebuilt from source and verified in M8d), and
zlib and libxml2 (likewise).

## 3. Requirements we checked against our system

| Requirement (source) | Our system | Verdict |
|---|---|---|
| "16 KiB process pages" (piegpu KERNEL-REQUIREMENTS.md) | Our BCM2711 kernel has 4 KiB hardware pages and a 16 KiB user page size (PAGE_RATIO; M0 §6 [SRC]). PIEGfx says: "On kernels with 4 KiB pages … each 16 KiB client page is then one bus-contiguous run" [SRC] | **met** |
| `blueberry-pie-os-kernel (>= 12377.121.6+pie17)` (piegfx) | Our kernel is built from tag 12377.121.6+pie17 plus our two patches | **met** |
| `pie-console-copy-abi (= 2)` (piegfx) | Provided by the +pie17 kernel's debian/control [SRC] | **met** |
| pietoolchain-host ≥ 0.3.3, pietoolchain-sdk ≥ 0.3.6 (piegfx, mesa, weston) | Our toolchain is pietoolchain 0.3.6, built with host 0.3.3 [SRC: its changelog] | **met** |
| BCM2711 targets (piegfx) | PIEGfx lists BCM2711; `kext.mk` checks the kext's imports against the BCM2711 kernel symbol set [SRC] | to check at build time against *our* kernel (our patches add no exports) |
| Bootstrap server for pie-gpud's Mach services | Our PID 1 (userland/m8-init) is not a bootstrap server | **gap**: adopt Blueberry Pie's init (depends on libbsm, rebuilt in M8d) |
| `libsystem (>= 1356-9)` (weston) | Our root's libSystem comes from pietoolchain 0.3.6's own Libsystem build | [HYP] compatible; dyld will tell us (a missing symbol fails at load) |
| V3D power and clocks | PIEGfx does the V3D power sequence itself [SRC]; clock rates go through the firmware mailbox. Kernel +pie18 changed mailbox clock-reply checks [SRC: changelog] | [HYP] +pie17 is enough (piegfx asks for ≥ pie17); watch for clock errors |

## 4. Testing limits

- QEMU's `raspi4b` model provides a mailbox framebuffer, which is what our HDMI console already
  uses. [HYP, to check] It does not emulate the HVS display pipeline or the V3D GPU, so the vc4
  and V3D drivers can only be tested on the real Pi. QEMU still covers the init switch, the kext
  loads, IOSurface and Weston's headless backend.
- vc4 takes the display over from the firmware framebuffer. pie-gpud handles the console
  hand-off, including "console copy" and recovery [SRC: piegpu README]. A failure there can blank
  HDMI, so the serial console stays the safety net (as in every milestone so far).

## 5. Staged plan (one untested component at a time)

Each stage has its own pass criterion. Packages are built from source with build/ports.sh, as in
M8d; it gets a mode that takes an explicit tag, because these packages are not in pietoolchain's
pinned list.

| Stage | Adds | Test | Pass criterion |
|---|---|---|---|
| **G1** | Blueberry Pie's init as /sbin/launchd (replacing userland/m8-init); our boot steps move into its jobs/rc | QEMU, then hardware | M8 regression and M9 persistence still pass; `launchctl list` works |
| **G2** | IOSurface.kext + PIEGfx.kext (+ piegfxctl), loaded with our kextload | QEMU (load only), hardware | Kexts load; on the Pi, `piegfxctl` reports the V3D and HVS targets |
| **G3** | pie-gpud + piegpu-core + piegpu-vc4 as a launchd job | hardware | pie-gpud logs vc4 for the display role; `pie-gpud-displaytest` puts a test pattern on HDMI; the console comes back afterwards |
| **G4** | Wayland libraries, pixman, cairo, fonts, libinput/seatd, Weston (kiosk shell) + weston-terminal | QEMU headless backend, then hardware | A Weston window on HDMI with a working terminal typed on the USB keyboard |
| **G5** | piegpu-v3d + Mesa V3DV + vulkan-loader | hardware | pie-gpud logs V3D for the GPU role; the weston `simple-vulkan` client renders |
| G6 (optional) | pie-login, the desktop shell, a user account | hardware | Graphical login |

Recovery for every stage: the PIBOOT fallback bundle and the previous root image are kept, and
the drive is rewritten only with `prepare-m9-partition.ps1 -Rewrite` (partition 2 only).

## 6. The other M11 track: the retail-binary census

The M0 report also allowed M11 to be an instruction census of Apple's XNU 27 binaries against
the A72 (no LSE, PAC, RCPC, crypto, 16 KiB granule). That census needs Apple's retail
binaries, which this project does not have and must not redistribute. It stays deferred. It
answers a different question (could Apple's own graphics stack ever run), which M0 §11 already
rates as an open research problem, not a milestone.

## 7. Open questions

1. Does PIEGfx link against our kernel's exports without changes? (G2: its `kext.mk` symbol check.)
2. Does Blueberry Pie's init run our boot as cleanly as userland/m8-init? Root remount rw, the
   sync daemon, the respawning shell and net-up need to become rc steps or jobs. (G1)
3. Is libSystem from pietoolchain 0.3.6 new enough for Weston (`>= 1356-9`)? (G4)
4. Does the vc4 hand-off keep the firmware framebuffer console usable, given that we boot with
   hdmi_force_hotplug and a forced 1080p mode? (G3)
