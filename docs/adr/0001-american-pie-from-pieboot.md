# ADR 0001: American Pi(e) starts as a fork of pieboot

Date: 2026-12-16. Status: accepted (decided by the project owner).

## Context

The M0 report (§4.4, D1) asked whether to write American Pi(e) from scratch or
start from pieboot. pieboot (https://github.com/blueberrypieos/pieboot,
BSD-2-Clause) already implements the Pi 4 XNU boot contract: Linux `Image`
header entry, FDT→ADT conversion, Mach-O placement, `boot_args`, PSCI over HVC
for spin-table SMP, a mailbox framebuffer, a panic region and a watchdog fallback.

## Decision

- Import pieboot tag `0.1.4` (commit `2fde8cd`) unchanged into
  `bootloader/american-pie/` as a `git subtree --squash` commit, so upstream
  changes can later be pulled with `git subtree pull`.
- Rebrand only what users see (banner, `firmware-version`, binary name).
- Keep every boot-protocol name (`pieboot,*` ADT properties, `pieboot.*` and
  `pieboot-kernel=` boot-args, `PIEBUNDL` bundle magic). Kernels that already
  consume them (Blueberry Pie OS) can then be used as a test oracle.
- Keep pieboot's BSD-2-Clause license and copyright notice.

## Consequences

- M1 (a boot banner over UART) is mostly validating an existing,
  hardware-tested code path on our own Pi 4 rather than new code.
- The non-Pi display drivers (RK3566/RK3568, H700) stay for now. Dropping them
  is a later, separately tested change.
- Any future protocol rename needs a matching XNU-side change and its own ADR.
