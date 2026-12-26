#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause
# Build a pinned QEMU with the raspi4b machine (QEMU >= 9.0) for American Pi(e) smoke tests.
# Ubuntu 24.04 ships QEMU 8.2, which has no raspi4b.
#
# Builds in the Linux filesystem (fast) and installs to $PREFIX; nothing in /usr is touched
# apart from the build dependencies installed with apt.
#
# Usage (inside WSL Ubuntu):  build/qemu.sh
#   VARIANTS_ONLY=1: the plain QEMU is built and installed already; make only the changed ones again.
set -euo pipefail

QEMU_TAG=v11.1.4
QEMU_COMMIT=d82d183997549b1c62836a19621dad1cb48fbaf5   # v11.1.4^{} (annotated tag object is 1f34a7bb...)
SRC=${QEMU_SRC:-$HOME/build/qemu-$QEMU_TAG}
PREFIX=${QEMU_PREFIX:-$HOME/opt/qemu-$QEMU_TAG}

[ -n "${NO_APT:-}" ] || sudo apt-get install -y -q git build-essential ninja-build pkg-config python3-venv \
    libglib2.0-dev libpixman-1-dev flex bison libslirp-dev

if [ ! -d "$SRC/.git" ]; then
	git clone -q --depth 1 --branch "$QEMU_TAG" https://gitlab.com/qemu-project/qemu.git "$SRC"
fi
test "$(git -C "$SRC" rev-parse HEAD)" = "$QEMU_COMMIT" || { echo "unexpected QEMU commit" >&2; exit 1; }

mkdir -p "$SRC/build"
cd "$SRC/build"
if [ -z "${VARIANTS_ONLY:-}" ]; then
../configure --prefix="$PREFIX" --target-list=aarch64-softmmu \
    --disable-docs --disable-werror --disable-gtk --disable-sdl --disable-vnc --enable-slirp
make -j"$(nproc)"
make install
fi

# QEMU's cortex-a72 has the optional crypto instructions; the BCM2711 has none of them (measured on the
# Pi: ID_AA64ISAR0_EL1 = 0x10000, CRC32 only). A second binary matches the chip, so that code using
# AES, SHA or PMULL traps as it does on the Pi. tests/qemu/run-raspi4b.sh uses it when present.
F=$SRC/target/arm/tcg/cpu64.c
P=$SRC/hw/arm/bcm2835_peripherals.c
B=$SRC/hw/arm/raspi4b.c
restore() { git -C "$SRC" checkout -q -- target/arm/tcg/cpu64.c hw/arm/bcm2835_peripherals.c hw/sd/sd.c target/arm/helper.c target/arm/tcg/pauth_helper.c hw/arm/raspi4b.c system/physmem.c target/arm/cpu.c hw/arm/bcm2838.c hw/intc/bcm2836_control.c; }
trap restore EXIT
# QEMU's raspi4b has 2 GB, too little for XNU's desktop: with PIE_RASPI4B_4GB=1 in the environment both variants
# below have 4 GB, of which the part up to the device registers at 0xfc000000 can be used.
more_ram() {
	sed -i 's|^    rmc->board_rev = 0xb03115; .*|    rmc->board_rev = getenv("PIE_RASPI4B_4GB") ? 0xc03115 : 0xb03115;|;s|ram_size - UPPER_RAM_BASE);|MIN(ram_size, 0xfc000000) - UPPER_RAM_BASE);|' "$B"
	[ "$(git -C "$SRC" diff --numstat -- hw/arm/raspi4b.c | cut -f1)" = 2 ] || { echo "RAM patch did not apply" >&2; exit 1; }
}
# A processor thread that waits for the SD card also runs QEMU's pending monitor commands. "screendump" there wants
# to redraw the screen and waits for every other processor, while one of them waits for this one to stop: QEMU hangs
# for good (seen 7 minutes into a start of XNU's GUI with tests/qemu/screenshots.py). So do not wait in such a thread;
# at worst a line of a picture is a moment old.
no_deadlock() {
	sed -i '/^static void tcg_log_global_after_sync(MemoryListener \*listener)$/,/^}/s/^    if (replay_mode == REPLAY_MODE_NONE) {$/    if (replay_mode == REPLAY_MODE_NONE \&\& !current_cpu) {/' "$SRC/system/physmem.c"
	[ "$(git -C "$SRC" diff --numstat -- system/physmem.c | cut -f1)" = 1 ] || { echo "deadlock patch did not apply" >&2; exit 1; }
}
chip_cpu() {
	sed -i '/^static void aarch64_a72_initfn/,/^}/s/ID_AA64ISAR0, 0x00011120/ID_AA64ISAR0, 0x00010000/' "$F"
	[ "$(git -C "$SRC" diff --numstat -- target/arm/tcg/cpu64.c | cut -f1)" = 1 ] || { echo "a72 crypto patch did not apply" >&2; exit 1; }
}
# The chip's CPU counter: 54 MHz (QEMU: 62.5), and the prescaler that American Pi(e) uses to make it 24 MHz
# (bootloader/american-pie/timer.c). Plain QEMU ignores that register, so there American Pi(e) sets it back.
chip_timer() {
python3 - "$SRC" <<'PY'
import sys
def sub(name, a, b):
    p = sys.argv[1] + "/" + name; s = open(p).read()
    assert s.count(a) == 1, (name, a, s.count(a))
    open(p, "w").write(s.replace(a, b))
sub("target/arm/cpu.c", "static void arm_cpu_propagate_feature_implications(ARMCPU *cpu)\n{", """void pie_timer_prescaler(uint32_t value);
void pie_timer_prescaler(uint32_t value)
{
    CPUState *cs;
    CPU_FOREACH(cs) {
        ARMCPU *cpu = ARM_CPU(cs);
        cpu->gt_cntfrq_hz = muldiv64(54000000, value, 1u << 31);
        for (int i = 0; i < NUM_GTIMERS; i++) {
            if (cpu->gt_timer[i]) {
                cpu->gt_timer[i]->scale = gt_cntfrq_period_ns(cpu);
            }
        }
    }
}

static void arm_cpu_propagate_feature_implications(ARMCPU *cpu)
{""")
sub("hw/arm/bcm2838.c", "        if (!qdev_realize(DEVICE(&s_base->cpu[n].core), NULL, errp)) {", """        object_property_set_int(OBJECT(&s_base->cpu[n].core), "cntfrq", 54000000, &error_abort);
        if (!qdev_realize(DEVICE(&s_base->cpu[n].core), NULL, errp)) {""")
f = "hw/intc/bcm2836_control.c"
sub(f, "#define REG_GPU_ROUTE           0x0c\n", """#define REG_GPU_ROUTE           0x0c
#define REG_PRESCALER           0x08
void pie_timer_prescaler(uint32_t value);
static uint32_t prescaler = 0x80000000;
""")
sub(f, "    BCM2836ControlState *s = opaque;\n\n    if (offset == REG_GPU_ROUTE) {\n        assert(", """    BCM2836ControlState *s = opaque;

    if (offset == REG_PRESCALER) {
        return prescaler;
    } else if (offset == REG_GPU_ROUTE) {
        assert(""")
sub(f, "    BCM2836ControlState *s = opaque;\n\n    if (offset == REG_GPU_ROUTE) {\n        s->route", """    BCM2836ControlState *s = opaque;

    if (offset == REG_PRESCALER) {
        prescaler = val;
        pie_timer_prescaler(val);
    } else if (offset == REG_GPU_ROUTE) {
        s->route""")
PY
}
# QEMU's raspi4b has no network card (the chip's GENET is not modelled). A slot for QEMU's own card, at an address and
# interrupt the chip does not use (the chip model gives the interrupt lines to "peripherals"); only a device tree that names it (tests/qemu/net-dtb.sh) makes the kernel look there.
net_slot() {
python3 - "$B" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
def sub(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
sub('#include "hw/arm/bcm2838.h"\n', '#include "hw/arm/bcm2838.h"\n#include "hw/core/sysbus.h"\n#include "hw/core/qdev.h"\n#include "hw/core/irq.h"\n')
sub("    raspi_base_machine_init(machine, &soc->parent_obj);\n", """    raspi_base_machine_init(machine, &soc->parent_obj);

    DeviceState *slot = qdev_new("virtio-mmio");
    qdev_prop_set_bit(slot, "force-legacy", false);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(slot), &error_fatal);
    sysbus_mmio_map_overlap(SYS_BUS_DEVICE(slot), 0, 0xfd590000, 2);
    sysbus_connect_irq(SYS_BUS_DEVICE(slot), 0, qdev_get_gpio_in(DEVICE(&soc->peripherals), 160));
""")
open(p, "w").write(s)
PY
}
more_ram; no_deadlock; chip_cpu; chip_timer; net_slot
make -j"$(nproc)"
install -m 755 qemu-system-aarch64 "$PREFIX/bin/qemu-system-aarch64-pi4"

# The same processor with a faster card and clock, for XNU's desktop (-pi4 reads 2.5 MB/s; the real Pi has a USB
# drive). It has the chip's instructions, so what works here is as good as on -pi4.
fast_io() {
# QEMU's SD controller offers no DMA, so the kernel copies every word itself (2.5 MB/s). The chip's has
# ADMA2: offer it (bit 19; QEMU also wants SDMA, bit 22, before it allows any DMA), with the GPU bus addresses that the device tree describes.
sed -i 's/^#define BCM2835_SDHC_CAPAREG 0x52134b4$/#define BCM2835_SDHC_CAPAREG 0x56934b4/;s/^    if (!sysbus_realize(SYS_BUS_DEVICE(&s->sdhci), errp)) {$/    object_property_set_link(OBJECT(\&s->sdhci), "dma", OBJECT(\&s->gpu_bus_mr), \&error_abort);\n&/' "$P"
[ "$(git -C "$SRC" diff --numstat -- hw/arm/bcm2835_peripherals.c | cut -f1)" = 2 ] || { echo "SD DMA patch did not apply" >&2; exit 1; }
# xnu reads the counter several times per system call, and QEMU takes its global lock for each read (70 % of
# a profile of the boot). The clock behind it is thread-safe; only -icount, not used here, needs the lock.
sed -i '/{ .name = "CNT[VP]CT_EL0", .state = ARM_CP_STATE_AA64,/,/},/s/ARM_CP_NO_RAW | ARM_CP_IO,/ARM_CP_NO_RAW,/' "$SRC/target/arm/helper.c"
git -C "$SRC" diff --quiet -- target/arm/helper.c && { echo "counter patch did not apply" >&2; exit 1; }
# The card model asks the host for every 512-byte block separately, which costs more than the copying.
# Read 128 KiB at a time; any write drops what was read ahead.
python3 - "$SRC/hw/sd/sd.c" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
def sub(a, b):
    global s
    assert s.count(a) == 1, a
    s = s.replace(a, b)
sub("static void sd_blk_read(SDState *sd, uint64_t addr, uint32_t len)\n{", """#define RA_SIZE (128 * KiB)
static uint8_t ra_buf[RA_SIZE];
static BlockBackend *ra_blk;
static uint64_t ra_base;

static bool sd_read_ahead(SDState *sd, uint64_t addr, uint32_t len)
{
    uint64_t base = addr & ~(uint64_t)(RA_SIZE - 1);
    if (!sd->blk || addr + len > base + RA_SIZE || base + RA_SIZE > blk_getlength(sd->blk)) {
        return false;
    }
    if (ra_blk != sd->blk || ra_base != base) {
        ra_blk = NULL;
        if (blk_pread(sd->blk, base, RA_SIZE, ra_buf, 0) < 0) {
            return false;
        }
        ra_blk = sd->blk;
        ra_base = base;
    }
    memcpy(sd->data, ra_buf + (addr - base), len);
    return true;
}

static void sd_blk_read(SDState *sd, uint64_t addr, uint32_t len)
{""")
sub("    if (!sd->blk || blk_pread(sd->blk, addr, len, sd->data, 0) < 0) {", "    if (sd_read_ahead(sd, addr, len)) {\n        return;\n    }\n    if (!sd->blk || blk_pread(sd->blk, addr, len, sd->data, 0) < 0) {")
sub("    if (!sd->blk || blk_pwrite(sd->blk, addr, len, sd->data, 0) < 0) {", "    ra_blk = NULL;\n    if (!sd->blk || blk_pwrite(sd->blk, addr, len, sd->data, 0) < 0) {")
open(p, "w").write(s)
PY
}
fast_io
make -j"$(nproc)"
install -m 755 qemu-system-aarch64 "$PREFIX/bin/qemu-system-aarch64-pi4f"
restore
more_ram; no_deadlock; chip_timer; net_slot; fast_io

# A fourth binary for finding problems faster, NOT for acceptance: its A72 also has what Apple's arm64e code
# uses (PAC, LSE, RCPC, FCMA, JSCVT, FP16, DotProd, crypto), so nothing traps into xnu/a72. PAC stays
# switched off by the kernel (SCTLR_EL1.En* = 0): the instructions are then no-ops, as in our emulator.
# (Without prop_pauth QEMU clears the PAC bits again.)
sed -i '/^static void aarch64_a72_initfn/,/^}/{s/ID_AA64ISAR0, 0x00011120);/ID_AA64ISAR0, 0x0000100010211120);\n    SET_IDREG(isar, ID_AA64ISAR1, 0x01111010);\n    cpu->prop_pauth = true;/;s/ID_AA64PFR0, 0x00002222/ID_AA64PFR0, 0x00112222/}' "$F"
[ "$(git -C "$SRC" diff --numstat -- target/arm/tcg/cpu64.c | cut -f1)" = 4 ] || { echo "a72 fast patch did not apply" >&2; exit 1; }
# PACGA works whatever SCTLR says, but goes to EL2 unless HCR_EL2.API is set. American Pi(e), at EL2, has no
# reason to set it on a chip without PAC. So leave that check out.
sed -i '/^uint64_t HELPER(pacga)/,/^}/{/pauth_check_trap/d}' "$SRC/target/arm/tcg/pauth_helper.c"
[ "$(git -C "$SRC" diff --numstat -- target/arm/tcg/pauth_helper.c | cut -f2)" = 1 ] || { echo "pacga patch did not apply" >&2; exit 1; }
make -j"$(nproc)"
install -m 755 qemu-system-aarch64 "$PREFIX/bin/qemu-system-aarch64-fast"
restore; trap - EXIT

"$PREFIX/bin/qemu-system-aarch64" --version | head -1
"$PREFIX/bin/qemu-system-aarch64" -M help | grep raspi4b
