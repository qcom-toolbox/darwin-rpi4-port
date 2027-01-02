// SPDX-License-Identifier: BSD-2-Clause
// American Pi(e)'s USB driver against a model of what QEMU does not have: the BCM2711's PCIe bridge and the VL805 behind it, which has
// no firmware after a reset and gets it only when the Pi's firmware is asked through an open mailbox. No device is plugged in;
// keyboards and hubs are tests/qemu/usbkbd-test.py's. Registers as in Linux's pcie-brcmstb.c and in the xHCI specification.
#include <stdlib.h>
#include "usbkbd.c"

#define REGS    0xfd500000ULL
#define CPU     0x600000000ULL
#define PCI     0xc0000000U
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failed = true; } } while (0)

enum firmware { WORKS, NO_MAILBOX, REFUSES, NEVER_COMES, SLOW };
static bool failed;
static enum firmware firmware;
static uint64_t now, loaded_at;
static bool mailbox_open, loading;
static uint32_t rgr, index_, misc[0x1000], rc[0x400], bar, pci_command, usbcmd, portsc[6], asked_for;
static unsigned asked;

uint64_t read_cntpct(void) { return now += 54; }                // each look at the clock: a microsecond
static bool link_up(void) { return !(rgr & 3); }
static bool has_firmware(void) { return loading && now >= loaded_at; }

static void chip_reset(void)
{
	loading = false;
	bar = pci_command = usbcmd = 0;
	memset(portsc, 0, sizeof(portsc));
}

bool mbox_init(const struct fdt *fdt) { (void)fdt; return mailbox_open = firmware != NO_MAILBOX; }
bool mbox_notify_xhci_reset(uint32_t address)
{
	asked++;
	asked_for = address;
	if (!mailbox_open || firmware == REFUSES || !link_up()) {
		return false;
	}
	if (firmware != NEVER_COMES) {
		loading = true;
		loaded_at = now + 54000ULL * (firmware == SLOW ? 150 : 60);
	}
	return true;
}

static uint32_t chip_config(uint32_t off)
{
	switch (off) {
	case 0x00: return 0x34831106;
	case 0x04: return 0x00100000 | pci_command;
	case 0x08: return 0x0c033001;
	case 0x10: return (bar & 0xfffff000) | 4;                       // 4 KB, 64 bits wide
	case 0x50: return has_firmware() ? 0x000138c0 : 0;
	default: return 0;
	}
}

static uint32_t xhci(uint32_t off)
{
	switch (off) {
	case 0x00: return 0x01000020;
	case 0x04: return 5U << 24 | 32;
	case 0x08: return 31U << 27;                                    // 31 scratch pages
	case 0x10: return 0x100U << 16;                                 // extended capabilities at 0x400
	case 0x14: return 0x100;
	case 0x18: return 0x200;
	case 0x20: return usbcmd & ~2U;                                 // its reset is over at once
	case 0x24: return usbcmd & 1 ? 0 : 1;
	case 0x400: return 2U << 24 | 2;                                // USB 2: port 1
	case 0x408: return 1U << 8 | 1;
	default: return off >= 0x420 && off < 0x470 && off % 16 == 0 ? portsc[(off - 0x420) / 16] : 0;
	}
}

static bool window_open(void)
{
	uint32_t base = misc[0x70 / 4] >> 4 & 0xfff, limit = misc[0x70 / 4] >> 20;
	return misc[0x0c / 4] == PCI && misc[0x10 / 4] == 0 && (base | (misc[0x80 / 4] & 0xff) << 12) == CPU >> 20 &&
	    (limit | (misc[0x84 / 4] & 0xff) << 12) == (CPU >> 20) + 1023 && (rc[1] & 6) == 6 && rc[6] == 0x00010100 &&
	    (rc[8] & 0xfff0) <= PCI >> 16 && rc[8] >> 20 >= PCI >> 20;
}

uint32_t r32(uint64_t pa)
{
	if (pa >= CPU && pa < CPU + 0x1000) {
		CHECK(link_up() && window_open());
		return link_up() && window_open() && (pci_command & 2) && (bar & 0xfffff000) == PCI && has_firmware() ?
		    xhci((uint32_t)(pa - CPU)) : 0xffffffff;
	}
	uint32_t off = (uint32_t)(pa - REGS);
	if (pa < REGS || off >= 0x9310) {
		printf("FAIL: read at 0x%llx, where nothing is\n", (unsigned long long)pa);
		exit(1);
	}
	if (off == 0x9210) {
		return rgr;
	}
	if (rgr & 2) {
		printf("FAIL: register 0x%x while the bridge is in reset: a Pi stops here\n", off);
		exit(1);
	}
	if (off == 0x4068) {
		return link_up() ? 0xb0 : 0x80;
	}
	if (off >= 0x8000 && off < 0x9000) {
		return link_up() && index_ == 1U << 20 ? chip_config(off - 0x8000) : 0xffffffff;
	}
	return off >= 0x4000 && off < 0x8000 ? misc[(off - 0x4000) / 4] : off < 0x1000 ? rc[off / 4] : 0;
}

void w32(uint64_t pa, uint32_t v)
{
	if (pa >= CPU && pa < CPU + 0x1000) {
		uint32_t off = (uint32_t)(pa - CPU);
		CHECK(r32(CPU) != 0xffffffff);
		if (off == 0x20) {
			usbcmd = v & ~2U;
		} else if (off >= 0x420 && off < 0x470 && off % 16 == 0) {
			portsc[(off - 0x420) / 16] = v & 1U << 9;
		}
		return;
	}
	uint32_t off = (uint32_t)(pa - REGS);
	if (off == 0x9210) {
		rgr = v;
		if (v & 3) {
			chip_reset();
		}
		return;
	}
	(void)r32(pa);                                                  // the same rules
	if (off == 0x9000) {
		index_ = v;
	} else if (off == 0x8004) {
		pci_command = v & 0xffff;
	} else if (off == 0x8010) {
		bar = v;
	} else if (off >= 0x4000 && off < 0x8000) {
		misc[(off - 0x4000) / 4] = v;
	} else if (off < 0x1000) {
		rc[off / 4] = v;
	}
}

static struct fdt_node bridge;
static const uint8_t ranges[28] = { 2, 0, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0, 0, 0 };
struct fdt_prop *fdt_prop(const struct fdt_node *n, const char *name)
{
	static struct fdt_prop p = { ranges, sizeof(ranges) };
	(void)n;
	return strcmp(name, "ranges") ? NULL : &p;
}
struct fdt_node *fdt_find_compatible(struct fdt_node *from, const char *compat)
{
	(void)from;
	return strcmp(compat, "brcm,bcm2711-pcie") ? NULL : &bridge;
}
const char *fdt_prop_str(const struct fdt_node *n, const char *name) { (void)n; (void)name; return NULL; }
bool fdt_reg(const struct fdt_node *n, unsigned index, uint64_t *pa, uint64_t *size)
{
	(void)n; (void)index;
	*pa = REGS;
	*size = 0x9310;
	return true;
}

static void run(const char *name, enum firmware kind, bool good, const char *report)
{
	struct fdt fdt = { &bridge };
	char got[32] = "";
	rgr = 3;
	chip_reset();
	memset(misc, 0, sizeof(misc));
	memset(rc, 0, sizeof(rc));
	memset(&hc, 0, sizeof(hc));
	index_ = asked = asked_for = 0;
	mailbox_open = false;                                           // as on a Pi whose screen came from the device tree
	firmware = kind;
	uint64_t start = now;
	bool ok = usbkbd_start(&fdt);
	uint64_t ms = (now - start) / 54000;
	CHECK(ok == good);
	for (int i = 0; ok && i < 50; i++) {
		CHECK(usbkbd_getc() == -1);
		mdelay(10);
	}
	usbkbd_report(got, sizeof(got));
	CHECK(!strcmp(got, report));
	CHECK(ms < 1000);                                               // nobody waits longer for the menu because of this
	CHECK(!asked || asked_for == 1U << 20);
	if (ok) {
		usbkbd_stop();
	}
	CHECK(rgr == 3);                                                // the kernel finds the bridge as the Pi's firmware left it
	printf("%-44s %s after %llu ms\n", name, got, (unsigned long long)ms);
}

int main(void)
{
	run("the chip's firmware comes when asked", WORKS, true, "ok,0,0");
	run("it takes longer", SLOW, true, "ok,0,0");
	run("no mailbox", NO_MAILBOX, false, "mailbox,0,0");
	run("the mailbox refuses", REFUSES, false, "mailbox,0,0");
	run("asked, but it never comes", NEVER_COMES, false, "firmware,0,0");
	puts(failed ? "FAIL" : "PASS");
	return failed;
}
