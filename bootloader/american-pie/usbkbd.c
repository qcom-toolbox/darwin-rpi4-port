/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * American Pi(e): USB keyboards for the menu.
 *
 * PCIe bridge, xHCI controller, hubs and keyboards in their boot protocol, and nothing else. Everything is polled, every wait
 * has an end, and usbkbd_stop() leaves the bridge in reset, as the Pi's firmware hands it over: the kernel starts from there.
 *
 * The order of the steps on the BCM2711 and for the devices follows Blueberry Pie's kernel drivers RPiPCIe.cpp and
 * XHCIController.cpp (BSD-2-Clause, Copyright (c) 2026 The Blueberry Pie OS Authors), which run on a real Pi 4.
 *
 * Two kinds of bridge: the Pi 4's (brcm,bcm2711-pcie, with the VL805 behind it), and the plain one of QEMU's "virt" board
 * (pci-host-ecam-generic), so that the rest can be tested without a Pi.
 *
 * The MMU and the caches are off here. So memory that the controller shares needs no cache care, only barriers.
 */

#include "lib.h"
#include "mbox.h"
#include "usbkbd.h"

/* --- time and registers ------------------------------------------------------ */

static uint64_t
ticks(unsigned ms)
{
	return read_cntfrq() / 1000 * ms;
}

static void
udelay(unsigned us)
{
	uint64_t start = read_cntpct(), n = read_cntfrq() / 1000000 * us;
	while (read_cntpct() - start < n) {
	}
}

static void
mdelay(unsigned ms)
{
	udelay(ms * 1000);
}

static uint32_t
r32(uint64_t pa)
{
	uint32_t v = *(volatile uint32_t *)pa;
	dsb_sy();
	return v;
}

static void
w32(uint64_t pa, uint32_t v)
{
	dsb_sy();
	*(volatile uint32_t *)pa = v;
	dsb_sy();
}

static void
w64(uint64_t pa, uint64_t v)
{
	w32(pa, (uint32_t)v);
	w32(pa + 4, (uint32_t)(v >> 32));
}

static uint16_t
le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

/* --- the PCI bridge ---------------------------------------------------------- */

enum {
	RC_VENDOR_REG1 = 0x0188, RC_ID_VAL3 = 0x043c,
	MISC_CTRL = 0x4008, MISC_WIN0_LO = 0x400c, MISC_WIN0_HI = 0x4010, MISC_BAR1_LO = 0x402c, MISC_BAR2_LO = 0x4034,
	MISC_BAR2_HI = 0x4038, MISC_BAR3_LO = 0x403c, MISC_STATUS = 0x4068, MISC_WIN0_BASE_LIMIT = 0x4070,
	MISC_WIN0_BASE_HI = 0x4080, MISC_WIN0_LIMIT_HI = 0x4084, MISC_HARD_DEBUG = 0x4204,
	EXT_CFG_DATA = 0x8000, EXT_CFG_INDEX = 0x9000, RGR1_SW_INIT_1 = 0x9210,

	SW_INIT_PERST = 1U << 0, SW_INIT_BRIDGE = 1U << 1,
	CTRL_SCB_ACCESS_EN = 1U << 12, CTRL_CFG_READ_UR = 1U << 13, CTRL_MAX_BURST = 3U << 20, CTRL_SCB0_SIZE = 0x1fU << 27,
	STATUS_LINK = 1U << 4 | 1U << 5, STATUS_ROOT_PORT = 1U << 7,
	HARD_DEBUG_CLKREQ = 1U << 1, HARD_DEBUG_SERDES_IDDQ = 1U << 27,

	PCI_ID = 0x00, PCI_COMMAND = 0x04, PCI_CLASS = 0x08, PCI_BAR0 = 0x10, PCI_BUSES = 0x18, PCI_MEM_WINDOW = 0x20,
	PCI_PREF_WINDOW = 0x24, PCI_PREF_BASE_HI = 0x28, PCI_PREF_LIMIT_HI = 0x2c,
	PCI_COMMAND_MEMORY = 1U << 1, PCI_COMMAND_MASTER = 1U << 2,
	VL805_ID = 0x34831106, VL805_VERSION = 0x50,
};
#define CLASS_XHCI              0x0c0330
#define DMA_LIMIT               0xc0000000ULL   /* what the BCM2711's bridge can reach */

static const char *step = "";           /* how far usbkbd_start() got */

static struct {
	uint64_t regs;                  /* the Pi's bridge, or the configuration space (ECAM) */
	bool brcm;
	uint64_t win_pci, win_cpu, win_size;
	uint32_t bus, dev;              /* the xHCI controller */
} pci;

static uint64_t
cfg(uint32_t bus, uint32_t dev, uint32_t off)
{
	if (!pci.brcm) {
		return pci.regs + ((uint64_t)bus << 20 | dev << 15 | off);
	}
	if (bus == 0) {
		return pci.regs + off;
	}
	w32(pci.regs + EXT_CFG_INDEX, bus << 20 | dev << 15);
	return pci.regs + EXT_CFG_DATA + off;
}

/* The window for 32-bit memory out of the bridge's "ranges". */
static bool
pci_window(const struct fdt_node *n)
{
	const struct fdt_prop *p = fdt_prop(n, "ranges");
	for (uint32_t off = 0; p && off + 28 <= p->len; off += 28) {
		if (((be32(p->val + off) >> 24) & 3) == 2) {
			pci.win_pci = be64(p->val + off + 4);
			pci.win_cpu = be64(p->val + off + 12);
			pci.win_size = be64(p->val + off + 20);
			return pci.win_size >= 0x100000 && pci.win_pci + pci.win_size <= 1ULL << 32;
		}
	}
	return false;
}

static void
brcm_reset(void)
{
	w32(pci.regs + RGR1_SW_INIT_1, r32(pci.regs + RGR1_SW_INIT_1) | SW_INIT_BRIDGE | SW_INIT_PERST);
}

/* The registers of MISC answer only after the bridge has left its reset (an SError otherwise). */
static bool
brcm_start(void)
{
	uint64_t b = pci.regs;
	brcm_reset();
	udelay(150);
	w32(b + RGR1_SW_INIT_1, r32(b + RGR1_SW_INIT_1) & ~SW_INIT_BRIDGE);
	w32(b + MISC_HARD_DEBUG, r32(b + MISC_HARD_DEBUG) & ~HARD_DEBUG_SERDES_IDDQ);
	udelay(150);

	/* Memory from 0 on at the same address for the devices; 4 GB, the next power of two above DMA_LIMIT. */
	uint32_t ctrl = (r32(b + MISC_CTRL) | CTRL_SCB_ACCESS_EN | CTRL_CFG_READ_UR) & ~(CTRL_MAX_BURST | CTRL_SCB0_SIZE);
	w32(b + MISC_CTRL, ctrl);
	w32(b + MISC_BAR2_LO, 32 - 15);
	w32(b + MISC_BAR2_HI, 0);
	w32(b + MISC_CTRL, ctrl | (32U - 15) << 27);
	w32(b + MISC_BAR1_LO, r32(b + MISC_BAR1_LO) & ~0x1fU);
	w32(b + MISC_BAR3_LO, r32(b + MISC_BAR3_LO) & ~0x1fU);

	w32(b + RGR1_SW_INIT_1, r32(b + RGR1_SW_INIT_1) & ~SW_INIT_PERST);
	mdelay(100);
	uint32_t status = 0;
	for (int i = 0; i <= 20 && ((status = r32(b + MISC_STATUS)) & STATUS_LINK) != STATUS_LINK; i++) {
		mdelay(5);
	}
	if ((status & STATUS_LINK) != STATUS_LINK || !(status & STATUS_ROOT_PORT)) {
		return false;
	}

	uint64_t first = pci.win_cpu >> 20, last = (pci.win_cpu + pci.win_size - 1) >> 20;
	w32(b + MISC_WIN0_LO, (uint32_t)pci.win_pci);
	w32(b + MISC_WIN0_HI, (uint32_t)(pci.win_pci >> 32));
	w32(b + MISC_WIN0_BASE_LIMIT, (r32(b + MISC_WIN0_BASE_LIMIT) & 0x000f000fU) | (uint32_t)(first & 0xfff) << 4 |
	    (uint32_t)(last & 0xfff) << 20);
	w32(b + MISC_WIN0_BASE_HI, (r32(b + MISC_WIN0_BASE_HI) & ~0xffU) | (uint32_t)((first >> 12) & 0xff));
	w32(b + MISC_WIN0_LIMIT_HI, (r32(b + MISC_WIN0_LIMIT_HI) & ~0xffU) | (uint32_t)((last >> 12) & 0xff));
	w32(b + RC_ID_VAL3, (r32(b + RC_ID_VAL3) & ~0xffffffU) | 0x060400);
	w32(b + RC_VENDOR_REG1, r32(b + RC_VENDOR_REG1) & ~0xcU);
	w32(b + MISC_HARD_DEBUG, r32(b + MISC_HARD_DEBUG) | HARD_DEBUG_CLKREQ);

	/* The bridge itself: bus 1 behind it, and the first megabyte of the window. */
	w32(cfg(0, 0, PCI_BUSES), (r32(cfg(0, 0, PCI_BUSES)) & 0xff000000U) | 0x00010100);
	w32(cfg(0, 0, PCI_MEM_WINDOW), (uint32_t)(pci.win_pci >> 16 & 0xfff0) * 0x10001U);
	w32(cfg(0, 0, PCI_PREF_WINDOW), 0x0000fff0);
	w32(cfg(0, 0, PCI_PREF_BASE_HI), 0);
	w32(cfg(0, 0, PCI_PREF_LIMIT_HI), 0);
	w32(cfg(0, 0, PCI_COMMAND), (r32(cfg(0, 0, PCI_COMMAND)) & 0xffff) | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);
	return true;
}

/* The xHCI controller's registers, or 0. */
static uint64_t
pci_find_xhci(const struct fdt *fdt)
{
	bool found = false;
	pci.bus = pci.brcm ? 1 : 0;
	for (pci.dev = 0; pci.dev < (pci.brcm ? 1U : 32U); pci.dev++) {
		uint32_t id = r32(cfg(pci.bus, pci.dev, PCI_ID));
		found = (id & 0xffff) != 0xffff && (id & 0xffff) != 0 && r32(cfg(pci.bus, pci.dev, PCI_CLASS)) >> 8 == CLASS_XHCI;
		if (found) {
			break;
		}
	}
	if (!found) {
		return 0;
	}
	uint64_t command = cfg(pci.bus, pci.dev, PCI_COMMAND);
	w32(command, r32(command) & 0xffff & ~(PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER));
	uint64_t bar = cfg(pci.bus, pci.dev, PCI_BAR0);
	uint32_t kind = r32(bar) & 0xf;
	w32(bar, 0xffffffff);
	uint32_t size = ~(r32(bar) & ~0xfU) + 1;
	if ((kind & 1) || size == 0 || size > 0x100000) {
		step = "registers";
		return 0;
	}
	w32(bar, (uint32_t)pci.win_pci | kind);         /* the window starts on a multiple of 1 MB */
	if ((kind & 6) == 4) {
		w32(bar + 4, 0);
	}
	w32(command, (r32(command) & 0xffff) | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER);

	/*
	 * Without its firmware the VL805 does nothing. The Pi's firmware loads it when asked, through the mailbox. That is not open
	 * yet when the screen came from the device tree (simple-framebuffer), as on a real Pi.
	 */
	if (r32(cfg(pci.bus, pci.dev, PCI_ID)) == VL805_ID && r32(cfg(pci.bus, pci.dev, VL805_VERSION)) == 0) {
		bool asked = mbox_init(fdt) && mbox_notify_xhci_reset(pci.bus << 20 | pci.dev << 15);
		for (int ms = 0; r32(cfg(pci.bus, pci.dev, VL805_VERSION)) == 0; ms++) {
			if (ms == 200) {
				step = asked ? "firmware" : "mailbox";
				return 0;
			}
			mdelay(1);
		}
	}
	return pci.win_cpu;
}

/* --- xHCI: memory and rings -------------------------------------------------- */

enum {
	CAP_HCSPARAMS1 = 0x04, CAP_HCSPARAMS2 = 0x08, CAP_HCCPARAMS1 = 0x10, CAP_DBOFF = 0x14, CAP_RTSOFF = 0x18,
	OP_USBCMD = 0x00, OP_USBSTS = 0x04, OP_CRCR = 0x18, OP_DCBAAP = 0x30, OP_CONFIG = 0x38, OP_PORTSC = 0x400,
	RT_IMAN = 0x20, RT_ERSTSZ = 0x28, RT_ERSTBA = 0x30, RT_ERDP = 0x38,

	USBCMD_RS = 1U << 0, USBCMD_HCRST = 1U << 1,
	USBSTS_HCH = 1U << 0, USBSTS_CNR = 1U << 11,
	PORTSC_CCS = 1U << 0, PORTSC_PED = 1U << 1, PORTSC_PR = 1U << 4, PORTSC_PP = 1U << 9, PORTSC_CSC = 1U << 17,
	PORTSC_PRC = 1U << 21, PORTSC_CHANGES = 0x00fe0000,

	TRB_CYCLE = 1U << 0, TRB_TOGGLE = 1U << 1, TRB_ISP = 1U << 2, TRB_IOC = 1U << 5, TRB_IDT = 1U << 6, TRB_IN = 1U << 16,
	TRB_NORMAL = 1, TRB_SETUP = 2, TRB_DATA = 3, TRB_STATUS = 4, TRB_LINK = 6, TRB_ENABLE_SLOT = 9, TRB_DISABLE_SLOT = 10,
	TRB_ADDRESS_DEVICE = 11, TRB_CONFIGURE_EP = 12, TRB_EVALUATE_CONTEXT = 13, TRB_RESET_EP = 14, TRB_STOP_EP = 15,
	TRB_SET_TR_DEQUEUE = 16, TRB_EV_TRANSFER = 32, TRB_EV_COMMAND = 33,
	CC_NONE = 0, CC_SUCCESS = 1, CC_SHORT_PACKET = 13,

	SPEED_FULL = 1, SPEED_LOW = 2, SPEED_HIGH = 3,
};

struct trb {
	uint64_t param;
	uint32_t status;
	uint32_t control;
};

struct ring {
	volatile struct trb *trbs;
	uint32_t at, cycle;
};

#define RING            64              /* TRBs, 1 KB */
#define SLOTS           16
#define HUB_PORTS       15
#define EP0_BUFFER      1024
#define SCAN_MS         120             /* so long must something be plugged in before it is asked anything */
#define KEYS            16

struct device {
	bool used, hub, keyboard, lost;
	uint8_t port, speed, depth;     /* port: of the controller */
	uint8_t parent;                 /* the hub's slot, 0: none */
	uint8_t tt_slot, tt_port;
	uint32_t route;
	uint8_t *out, *in, *buffer;
	struct ring ep0, keys;
	/* a hub */
	uint8_t ports;
	uint8_t child[HUB_PORTS + 1];   /* slot, or one of the values below */
	uint64_t ready;                 /* when its ports have power */
	/* a keyboard */
	uint8_t dci, retries;
	uint16_t report_length;
	uint8_t before[8];
};
enum { CHILD_NONE = 0, CHILD_SEEN = 0xfe, CHILD_IGNORED = 0xff };

/* 31 scratch pages for the VL805, then the rings and contexts of SLOTS devices. */
static uint8_t pool[448 * 1024] __attribute__((aligned(4096)));
static uint32_t pool_used;

static struct {
	uint64_t cap, op, rt, db;
	bool running, dead;
	uint32_t context;               /* bytes per context: 32 or 64 */
	uint32_t ports;
	uint8_t usb2[256 / 8];          /* the root ports for USB 2: a keyboard is never on another one */
	uint8_t child[256];             /* per root port, as in struct device */
	uint64_t *dcbaa;
	struct ring commands;
	volatile struct trb *events;
	uint32_t event_at, event_cycle;
	struct device devices[SLOTS + 1];
	uint64_t next_scan;
	/* the one command or transfer that something waits for */
	uint64_t wanted;
	uint32_t wanted_slot;           /* 0: a command */
	uint32_t code, slot, left;
} hc;

static char keys[KEYS];
static unsigned keys_in, keys_out;

static void *
dma_alloc(uint32_t size, uint32_t align)
{
	uint32_t at = (pool_used + align - 1) & ~(align - 1);
	if (at + size > sizeof(pool)) {
		return NULL;
	}
	pool_used = at + size;
	return pool + at;
}

static bool
ring_alloc(struct ring *r)
{
	if (!r->trbs) {
		r->trbs = dma_alloc(RING * sizeof(struct trb), RING * sizeof(struct trb));
	}
	return r->trbs != NULL;
}

static void
ring_init(struct ring *r)
{
	memset((void *)(uintptr_t)r->trbs, 0, RING * sizeof(struct trb));
	r->trbs[RING - 1].param = (uint64_t)r->trbs;
	r->trbs[RING - 1].control = TRB_LINK << 10 | TRB_TOGGLE;
	r->at = 0;
	r->cycle = 1;
}

static uint64_t
ring_put(struct ring *r, uint64_t param, uint32_t status, uint32_t control)
{
	volatile struct trb *t = &r->trbs[r->at];
	t->param = param;
	t->status = status;
	dsb_sy();
	t->control = (control & ~(uint32_t)TRB_CYCLE) | r->cycle;
	dsb_sy();
	if (++r->at == RING - 1) {
		r->trbs[r->at].control = (r->trbs[r->at].control & ~(uint32_t)TRB_CYCLE) | r->cycle;
		dsb_sy();
		r->at = 0;
		r->cycle ^= 1;
	}
	return (uint64_t)t;
}

/* --- xHCI: events ------------------------------------------------------------ */

static void key_event(struct device *d, uint32_t code, uint32_t left);

/* All that the controller has reported since the last time. */
static void
take_events(void)
{
	bool any = false;
	for (;;) {
		volatile struct trb *e = &hc.events[hc.event_at];
		uint32_t control = e->control;
		if ((control & TRB_CYCLE) != hc.event_cycle) {
			break;
		}
		dsb_sy();
		uint64_t param = e->param;
		uint32_t status = e->status, type = (control >> 10) & 0x3f, slot = control >> 24, dci = (control >> 16) & 0x1f;
		any = true;
		if (++hc.event_at == RING) {
			hc.event_at = 0;
			hc.event_cycle ^= 1;
		}
		if (type == TRB_EV_COMMAND && hc.wanted_slot == 0 && param == hc.wanted) {
			hc.code = status >> 24;
			hc.slot = slot;
		} else if (type == TRB_EV_TRANSFER && slot != 0 && slot <= SLOTS) {
			struct device *d = &hc.devices[slot];
			uint32_t code = status >> 24;
			if (dci == 1 && hc.wanted_slot == slot) {
				if (code == CC_SHORT_PACKET && param != hc.wanted) {
					hc.left = status & 0xffffff;            /* the data; the status stage still comes */
				} else if (param == hc.wanted || code != CC_SUCCESS) {
					hc.code = code;
				}
			} else if (d->used && d->keyboard && dci == d->dci) {
				key_event(d, code, status & 0xffffff);
			}
		}
	}
	if (any) {
		w64(hc.rt + RT_ERDP, (uint64_t)&hc.events[hc.event_at] | 1U << 3);
	}
}

static uint32_t
wait_event(unsigned ms)
{
	uint64_t start = read_cntpct(), n = ticks(ms);
	do {
		take_events();
	} while (hc.code == CC_NONE && read_cntpct() - start < n);
	return hc.code;
}

/* Runs a command; the slot that an Enable Slot command gives in *slot. */
static bool
command(uint64_t param, uint32_t status, uint32_t control, uint32_t *slot)
{
	if (hc.dead) {
		return false;
	}
	hc.code = CC_NONE;
	hc.wanted_slot = 0;
	hc.wanted = ring_put(&hc.commands, param, status, control);
	w32(hc.db, 0);
	uint32_t code = wait_event(1000);
	hc.wanted = 0;
	if (code == CC_NONE) {
		hc.dead = true;                 /* its command ring is stuck: no keyboard, but the menu goes on */
		return false;
	}
	if (slot) {
		*slot = hc.slot;
	}
	return code == CC_SUCCESS;
}

/* An endpoint that stopped with an error, or that is stopped here, starts again behind all that it had to do. */
static bool
endpoint_restart(uint32_t slot, uint32_t dci, struct ring *r)
{
	uint32_t where = slot << 24 | dci << 16;
	if (!command(0, 0, TRB_RESET_EP << 10 | where, NULL)) {
		command(0, 0, TRB_STOP_EP << 10 | where, NULL);
	}
	return command((uint64_t)&r->trbs[r->at] | r->cycle, 0, TRB_SET_TR_DEQUEUE << 10 | where, NULL);
}

/* A control transfer through the device's buffer. Returns the number of bytes, or -1. */
static int
control(uint32_t slot, uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length)
{
	struct device *d = &hc.devices[slot];
	if (hc.dead || d->lost || length > EP0_BUFFER) {
		return -1;
	}
	bool in = (type & 0x80) != 0 && length != 0;
	hc.code = CC_NONE;
	hc.left = 0;
	hc.wanted_slot = slot;
	hc.wanted = 0;
	ring_put(&d->ep0, type | (uint32_t)request << 8 | (uint32_t)value << 16 | (uint64_t)index << 32 | (uint64_t)length << 48, 8,
	    TRB_SETUP << 10 | TRB_IDT | (length == 0 ? 0 : in ? 3U : 2U) << 16);
	if (length) {
		ring_put(&d->ep0, (uint64_t)d->buffer, length, TRB_DATA << 10 | TRB_ISP | (in ? TRB_IN : 0));
	}
	hc.wanted = ring_put(&d->ep0, 0, 0, TRB_STATUS << 10 | TRB_IOC | (in ? 0 : TRB_IN));
	w32(hc.db + slot * 4, 1);
	uint32_t code = wait_event(500);
	hc.wanted = 0;
	hc.wanted_slot = 0;
	if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
		if (!endpoint_restart(slot, 1, &d->ep0)) {
			d->lost = true;
		}
		return -1;
	}
	return (int)(length - (hc.left < length ? hc.left : length));
}

static bool
read_exactly(uint32_t slot, uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length)
{
	return control(slot, type, request, value, index, length) == (int)length;
}

/* --- devices ------------------------------------------------------------------ */

static uint32_t *
in_context(struct device *d, uint32_t index)    /* 0: which ones are meant, 1: the slot, 1 + DCI: an endpoint */
{
	return (uint32_t *)(void *)(d->in + index * hc.context);
}

static void
in_context_clear(struct device *d, uint32_t add)
{
	memset(d->in, 0, hc.context * 33);
	in_context(d, 0)[1] = add;
}

/* The slot's context as the controller has it, to be changed. */
static uint32_t *
in_context_slot(struct device *d)
{
	uint32_t *to = in_context(d, 1), *from = (uint32_t *)(void *)d->out;
	for (int i = 0; i < 4; i++) {
		to[i] = from[i];
	}
	to[3] = 0;
	return to;
}

static void
detach(uint32_t slot)
{
	if (slot == 0 || slot > SLOTS || !hc.devices[slot].used) {
		return;
	}
	for (uint32_t i = 1; i <= SLOTS; i++) {         /* whatever hangs on it, five levels at most */
		if (hc.devices[i].used && hc.devices[i].parent == slot && i != slot) {
			detach(i);
		}
	}
	command(0, 0, TRB_DISABLE_SLOT << 10 | slot << 24, NULL);
	hc.dcbaa[slot] = 0;
	hc.devices[slot].used = false;
	hc.devices[slot].hub = false;
	hc.devices[slot].keyboard = false;
}

static bool
hub_start(uint32_t slot)
{
	struct device *d = &hc.devices[slot];
	if (!read_exactly(slot, 0xa0, 6, 0x29 << 8, 0, 9) || d->buffer[1] != 0x29) {
		return false;
	}
	uint8_t ports = d->buffer[2] < HUB_PORTS ? d->buffer[2] : HUB_PORTS;
	uint32_t think = (d->buffer[3] >> 5) & 3, delay = d->buffer[5] * 2U;
	in_context_clear(d, 1U << 0);
	uint32_t *s = in_context_slot(d);
	s[0] |= 1U << 26;
	s[1] = (s[1] & 0x00ffffffU) | (uint32_t)ports << 24;
	if (d->speed == SPEED_HIGH) {
		s[2] = (s[2] & ~(3U << 16)) | think << 16;
	}
	if (!command((uint64_t)d->in, 0, TRB_CONFIGURE_EP << 10 | slot << 24, NULL)) {
		return false;
	}
	for (uint8_t p = 1; p <= ports; p++) {
		control(slot, 0x23, 3, 8, p, 0);                /* SetPortFeature(PORT_POWER) */
	}
	memset(d->child, CHILD_NONE, sizeof(d->child));
	d->ports = ports;
	d->ready = read_cntpct() + ticks(delay > 100 ? delay : 100);
	d->hub = true;
	return true;
}

static void
keyboard_ask(struct device *d, uint32_t slot)
{
	uint8_t *report = d->buffer + EP0_BUFFER;
	ring_put(&d->keys, (uint64_t)report, d->report_length, TRB_NORMAL << 10 | TRB_IOC | TRB_ISP);
	w32(hc.db + slot * 4, d->dci);
}

/* The boot protocol: eight bytes, the keys that are down in the last six. */
static bool
keyboard_start(uint32_t slot, uint8_t interface, const uint8_t *endpoint)
{
	struct device *d = &hc.devices[slot];
	uint16_t packet = le16(endpoint + 4) & 0x7ff;
	uint32_t interval = endpoint[6] ? endpoint[6] : 1;
	d->dci = (uint8_t)((endpoint[2] & 0xf) * 2 + 1);
	if (packet < 8 || (endpoint[2] & 0xf) == 0) {
		return false;
	}
	d->report_length = packet < 64 ? packet : 64;
	if (control(slot, 0x21, 11, 0, interface, 0) < 0) {     /* SetProtocol(boot) */
		return false;
	}
	control(slot, 0x21, 10, 0, interface, 0);               /* SetIdle(only changes); some keyboards refuse it */

	/* 2^exponent * 125 us, not longer than the keyboard asks for */
	uint32_t exponent = 0;
	if (d->speed == SPEED_HIGH) {
		exponent = (interval < 16 ? interval : 16) - 1;
	} else {
		for (exponent = 3; exponent < 10 && (2U << (exponent - 3)) <= interval; exponent++) {
		}
	}
	if (!ring_alloc(&d->keys)) {
		return false;
	}
	ring_init(&d->keys);
	in_context_clear(d, 1U << 0 | 1U << d->dci);
	uint32_t *s = in_context_slot(d);
	s[0] = (s[0] & ~(0x1fU << 27)) | (uint32_t)d->dci << 27;
	uint32_t *e = in_context(d, 1U + d->dci);
	e[0] = exponent << 16;
	e[1] = 3U << 1 | 7U << 3 | (uint32_t)packet << 16;      /* an interrupt endpoint to the host */
	e[2] = (uint32_t)(uint64_t)d->keys.trbs | 1;
	e[3] = (uint32_t)((uint64_t)d->keys.trbs >> 32);
	e[4] = (uint32_t)packet << 16 | packet;
	if (!command((uint64_t)d->in, 0, TRB_CONFIGURE_EP << 10 | slot << 24, NULL)) {
		return false;
	}
	memset(d->before, 0, sizeof(d->before));
	d->retries = 0;
	d->keyboard = true;
	keyboard_ask(d, slot);
	return true;
}

/* The endpoint for the keys of the first keyboard in a configuration, and its interface. */
static const uint8_t *
find_keyboard(const uint8_t *c, uint32_t length, uint8_t *interface)
{
	bool inside = false;
	for (uint32_t off = 0; off + 2 <= length && c[off] >= 2 && c[off] <= length - off; off += c[off]) {
		const uint8_t *p = c + off;
		if (p[1] == 4 && p[0] >= 9) {
			inside = p[3] == 0 && p[5] == 3 && p[6] == 1 && p[7] == 1;
			if (inside) {
				*interface = p[2];
			}
		} else if (inside && p[1] == 5 && p[0] >= 7 && (p[2] & 0x80) && (p[3] & 3) == 3) {
			return p;
		}
	}
	return NULL;
}

/* A device that has just been reset. Returns its slot if it is a hub or a keyboard, otherwise it is let go: CHILD_IGNORED. */
static uint8_t
attach(uint8_t port, uint32_t route, uint8_t depth, uint8_t speed, uint8_t parent, uint8_t parent_port)
{
	uint32_t slot = 0;
	if (!command(0, 0, TRB_ENABLE_SLOT << 10, &slot) || slot == 0 || slot > SLOTS) {
		return CHILD_IGNORED;
	}
	struct device *d = &hc.devices[slot];
	d->used = true;
	d->hub = d->keyboard = d->lost = false;
	d->port = port;
	d->route = route;
	d->depth = depth;
	d->speed = speed;
	d->parent = parent;
	d->tt_slot = d->tt_port = 0;
	if (parent) {           /* who translates for a slow device: the last fast hub above it */
		const struct device *h = &hc.devices[parent];
		bool here = speed != SPEED_HIGH && h->speed == SPEED_HIGH;
		d->tt_slot = here ? parent : h->tt_slot;
		d->tt_port = here ? parent_port : h->tt_port;
	}
	if (!d->out) {          /* kept for the next device in this slot */
		d->out = dma_alloc(hc.context * 32, 64 * 32);
		d->in = dma_alloc(hc.context * 33, 4096);
		d->buffer = dma_alloc(EP0_BUFFER + 64, 64);
	}
	if (!d->out || !d->in || !d->buffer || !ring_alloc(&d->ep0)) {
		detach(slot);
		return CHILD_IGNORED;
	}
	memset(d->out, 0, hc.context * 32);
	ring_init(&d->ep0);
	hc.dcbaa[slot] = (uint64_t)d->out;

	uint32_t packet = speed == SPEED_HIGH ? 64 : 8;
	in_context_clear(d, 1U << 0 | 1U << 1);
	uint32_t *s = in_context(d, 1), *e = in_context(d, 2);
	s[0] = (route & 0xfffff) | (uint32_t)speed << 20 | 1U << 27;
	s[1] = (uint32_t)port << 16;
	s[2] = d->tt_slot | (uint32_t)d->tt_port << 8;
	e[1] = 3U << 1 | 4U << 3 | packet << 16;
	e[2] = (uint32_t)(uint64_t)d->ep0.trbs | 1;
	e[3] = (uint32_t)((uint64_t)d->ep0.trbs >> 32);
	e[4] = 8;
	bool ok = command((uint64_t)d->in, 0, TRB_ADDRESS_DEVICE << 10 | slot << 24, NULL);
	mdelay(2);
	ok = ok && read_exactly(slot, 0x80, 6, 1 << 8, 0, 8) && d->buffer[1] == 1;
	if (ok && d->buffer[7] != packet && d->buffer[7] >= 8) {
		packet = d->buffer[7];
		in_context_clear(d, 1U << 1);
		in_context(d, 2)[1] = 3U << 1 | 4U << 3 | packet << 16;
		ok = command((uint64_t)d->in, 0, TRB_EVALUATE_CONTEXT << 10 | slot << 24, NULL);
	}
	ok = ok && read_exactly(slot, 0x80, 6, 1 << 8, 0, 18);
	uint8_t class = ok ? d->buffer[4] : 0;
	uint16_t vendor = ok ? le16(d->buffer + 8) : 0, product = ok ? le16(d->buffer + 10) : 0;
	ok = ok && read_exactly(slot, 0x80, 6, 2 << 8, 0, 9) && d->buffer[1] == 2;
	uint16_t total = ok ? le16(d->buffer + 2) : 0;
	total = total < EP0_BUFFER ? total : EP0_BUFFER;
	ok = ok && total >= 9 && read_exactly(slot, 0x80, 6, 2 << 8, 0, total);
	if (ok) {
		static uint8_t c[EP0_BUFFER];
		memcpy(c, d->buffer, total);
		uint8_t interface = 0;
		const uint8_t *endpoint = class == 9 ? NULL : find_keyboard(c, total, &interface);
		if (class == 9) {
			ok = depth < 5 && control(slot, 0x00, 9, c[5], 0, 0) >= 0 && hub_start(slot);
		} else {
			ok = endpoint && control(slot, 0x00, 9, c[5], 0, 0) >= 0 && keyboard_start(slot, interface, endpoint);
		}
		printf("pieboot: USB %x.%05x: %04x:%04x%s\n", port, route, vendor, product,
		    !ok ? "" : class == 9 ? ", a hub" : ", a keyboard");
	}
	if (!ok) {
		detach(slot);
		return CHILD_IGNORED;
	}
	return (uint8_t)slot;
}

/* What is plugged in at a place: seen once it is only noted, seen again after SCAN_MS it is the caller's turn. */
static bool
new_here(uint8_t *child, bool connected, bool changed)
{
	if (!connected || changed) {
		if (*child != CHILD_NONE && *child < CHILD_SEEN) {
			detach(*child);
		}
		*child = connected ? CHILD_SEEN : CHILD_NONE;
		return false;
	}
	if (*child == CHILD_NONE) {
		*child = CHILD_SEEN;
		return false;
	}
	return *child == CHILD_SEEN;
}

static void
scan_hub(uint32_t slot)
{
	struct device *d = &hc.devices[slot];
	for (uint8_t p = 1; p <= d->ports && d->used && !hc.dead && !d->lost; p++) {
		if (!read_exactly(slot, 0xa3, 0, 0, p, 4)) {
			continue;
		}
		uint16_t status = le16(d->buffer), change = le16(d->buffer + 2);
		if (change & 1) {
			control(slot, 0x23, 1, 16, p, 0);               /* ClearPortFeature(C_PORT_CONNECTION) */
		}
		if (!new_here(&d->child[p], status & 1, (change & 1) && d->child[p] != CHILD_NONE)) {
			continue;
		}
		control(slot, 0x23, 3, 4, p, 0);                        /* SetPortFeature(PORT_RESET) */
		for (int i = 0; i < 30; i++) {
			mdelay(10);
			if (read_exactly(slot, 0xa3, 0, 0, p, 4) && (le16(d->buffer + 2) & 1U << 4)) {
				break;
			}
		}
		control(slot, 0x23, 1, 20, p, 0);                       /* C_PORT_RESET */
		control(slot, 0x23, 1, 17, p, 0);                       /* C_PORT_ENABLE */
		mdelay(10);
		if (!read_exactly(slot, 0xa3, 0, 0, p, 4) || !(le16(d->buffer) & 1U << 1)) {
			d->child[p] = CHILD_IGNORED;
			continue;
		}
		status = le16(d->buffer);
		uint8_t speed = status & 1U << 9 ? SPEED_LOW : status & 1U << 10 ? SPEED_HIGH : SPEED_FULL;
		d->child[p] = attach(d->port, d->route | (uint32_t)p << (4 * d->depth), (uint8_t)(d->depth + 1), speed,
		    (uint8_t)slot, p);
	}
}

static void
scan(void)
{
	for (uint32_t port = 1; port <= hc.ports && !hc.dead; port++) {
		if (!(hc.usb2[port / 8] & 1U << port % 8)) {
			continue;
		}
		uint64_t sc = hc.op + OP_PORTSC + 0x10 * (port - 1);
		uint32_t v = r32(sc), keep = v & ~(uint32_t)(PORTSC_PED | PORTSC_CHANGES);
		if (v & PORTSC_CSC) {
			w32(sc, keep | PORTSC_CSC);
		}
		if (!new_here(&hc.child[port], v & PORTSC_CCS, (v & PORTSC_CSC) && hc.child[port] != CHILD_NONE)) {
			continue;
		}
		w32(sc, keep | PORTSC_PR);
		for (int i = 0; i < 50 && !(r32(sc) & PORTSC_PRC); i++) {
			mdelay(5);
		}
		w32(sc, (r32(sc) & ~(uint32_t)(PORTSC_PED | PORTSC_CHANGES)) | PORTSC_PRC);
		mdelay(10);
		v = r32(sc);
		uint8_t speed = (v >> 10) & 0xf;
		hc.child[port] = (v & PORTSC_PED) && speed >= SPEED_FULL && speed <= SPEED_HIGH ?
		    attach((uint8_t)port, 0, 0, speed, 0, 0) : CHILD_IGNORED;
	}
	for (uint32_t slot = 1; slot <= SLOTS && !hc.dead; slot++) {
		struct device *d = &hc.devices[slot];
		if (d->used && d->hub && (int64_t)(read_cntpct() - d->ready) >= 0) {
			scan_hub(slot);
		}
	}
}

/* --- keys --------------------------------------------------------------------- */

static char
key_char(uint8_t usage)
{
	if (usage >= 0x1e && usage <= 0x26) {           /* the row above the letters, whatever is printed on it */
		return (char)('1' + usage - 0x1e);
	}
	if (usage >= 0x59 && usage <= 0x61) {           /* the keypad */
		return (char)('1' + usage - 0x59);
	}
	switch (usage) {
	case 0x28:                                      /* Return */
	case 0x58:                                      /* Enter on the keypad */
		return '\r';
	case 0x51:
		return 'j';                             /* down */
	case 0x52:
		return 'k';                             /* up */
	}
	return 0;
}

static void
key_event(struct device *d, uint32_t code, uint32_t left)
{
	uint32_t slot = (uint32_t)(d - hc.devices);
	if (code != CC_SUCCESS && code != CC_SHORT_PACKET) {
		d->retries++;                           /* usbkbd_getc() asks again */
		return;
	}
	const uint8_t *r = d->buffer + EP0_BUFFER;
	if (d->report_length - left >= 8 && r[2] != 1) {        /* 1: too many keys at once */
		for (int i = 2; i < 8; i++) {
			bool was = false;
			for (int j = 2; j < 8; j++) {
				was = was || d->before[j] == r[i];
			}
			char c = was ? 0 : key_char(r[i]);
			if (c && keys_in - keys_out < KEYS) {
				keys[keys_in++ % KEYS] = c;
			}
		}
		memcpy(d->before, r, 8);
	}
	keyboard_ask(d, slot);
}

/* --- what the menu uses ------------------------------------------------------- */

static bool
xhci_start(uint64_t base)
{
	uint32_t word = r32(base);
	for (int i = 0; i < 100 && (word == 0xffffffff || word == 0); i++) {    /* just after its firmware has come */
		mdelay(1);
		word = r32(base);
	}
	if (word == 0xffffffff || (word & 0xff) < 0x20 || (word & 3)) {
		return false;
	}
	hc.cap = base;
	hc.op = base + (word & 0xff);
	hc.rt = base + (r32(base + CAP_RTSOFF) & ~0x1fU);
	hc.db = base + (r32(base + CAP_DBOFF) & ~0x3U);
	uint32_t p1 = r32(base + CAP_HCSPARAMS1), p2 = r32(base + CAP_HCSPARAMS2), c1 = r32(base + CAP_HCCPARAMS1);
	uint32_t slots = (p1 & 0xff) < SLOTS ? p1 & 0xff : SLOTS, scratch = ((p2 >> 21) & 0x1f) << 5 | p2 >> 27;
	hc.ports = p1 >> 24;
	hc.context = c1 & 1U << 2 ? 64 : 32;

	w32(hc.op + OP_USBCMD, r32(hc.op + OP_USBCMD) & ~USBCMD_RS);
	for (int i = 0; i < 50 && !(r32(hc.op + OP_USBSTS) & USBSTS_HCH); i++) {
		mdelay(1);
	}
	w32(hc.op + OP_USBCMD, USBCMD_HCRST);
	for (int i = 0; (r32(hc.op + OP_USBCMD) & USBCMD_HCRST) || (r32(hc.op + OP_USBSTS) & USBSTS_CNR); i++) {
		if (i == 1000) {
			return false;
		}
		mdelay(1);
	}

	/* Which root ports speak USB 2: "supported protocol", number 2 in the list of extended capabilities. */
	uint32_t off = (c1 >> 16) * 4;
	for (int i = 0; i < 64 && off && off < 0x10000; i++) {
		uint32_t v = r32(base + off);
		if ((v & 0xff) == 2 && v >> 24 == 2) {
			uint32_t w = r32(base + off + 8);
			for (uint32_t p = w & 0xff, n = (w >> 8) & 0xff; n && p < 256; p++, n--) {
				hc.usb2[p / 8] |= (uint8_t)(1U << p % 8);
			}
		}
		off = (v >> 8) & 0xff ? off + ((v >> 8) & 0xff) * 4 : 0;
	}

	hc.dcbaa = dma_alloc((SLOTS + 1) * 8, 64);
	hc.events = dma_alloc(RING * sizeof(struct trb), RING * sizeof(struct trb));
	uint64_t *table = dma_alloc(16, 64), *list = scratch ? dma_alloc(scratch * 8, 64) : NULL;
	if (!hc.dcbaa || !hc.events || !table || (scratch && !list) || !ring_alloc(&hc.commands)) {
		return false;
	}
	for (uint32_t i = 0; i < scratch; i++) {
		void *page = dma_alloc(4096, 4096);
		if (!page) {
			return false;
		}
		list[i] = (uint64_t)page;
	}
	hc.dcbaa[0] = (uint64_t)list;
	ring_init(&hc.commands);
	table[0] = (uint64_t)hc.events;
	table[1] = RING;
	hc.event_at = 0;
	hc.event_cycle = 1;
	w32(hc.op + OP_CONFIG, slots);
	w64(hc.op + OP_DCBAAP, (uint64_t)hc.dcbaa);
	w64(hc.op + OP_CRCR, (uint64_t)hc.commands.trbs | 1);
	w32(hc.rt + RT_ERSTSZ, 1);
	w64(hc.rt + RT_ERDP, (uint64_t)hc.events);
	w64(hc.rt + RT_ERSTBA, (uint64_t)table);
	w32(hc.op + OP_USBCMD, USBCMD_RS);              /* no interrupts: this polls */
	hc.running = true;
	for (uint32_t port = 1; port <= hc.ports; port++) {
		uint64_t sc = hc.op + OP_PORTSC + 0x10 * (port - 1);
		uint32_t v = r32(sc);
		if (!(v & PORTSC_PP)) {
			w32(sc, (v & ~(uint32_t)(PORTSC_PED | PORTSC_CHANGES)) | PORTSC_PP);
		}
	}
	hc.next_scan = read_cntpct() + ticks(50);
	return true;
}

static bool
enabled(const struct fdt_node *n)
{
	const char *status = n ? fdt_prop_str(n, "status") : NULL;
	return n && (!status || !strcmp(status, "okay") || !strcmp(status, "ok"));
}

bool
usbkbd_start(const struct fdt *fdt)
{
	struct fdt_node *n = fdt_find_compatible(fdt->root, "brcm,bcm2711-pcie");
	uint64_t size, base;
	pci.brcm = enabled(n);
	if (!pci.brcm) {
		n = fdt_find_compatible(fdt->root, "pci-host-ecam-generic");
		if (!enabled(n)) {
			return false;
		}
	}
	if (!fdt_reg(n, 0, &pci.regs, &size) || !pci_window(n) || (pci.brcm && (uint64_t)pool + sizeof(pool) > DMA_LIMIT)) {
		return false;
	}
	dcache_clean_invalidate((uint64_t)pool, (uint64_t)pool + sizeof(pool));
	memset(pool, 0, sizeof(pool));
	pool_used = 0;
	step = "link";
	if (pci.brcm && !brcm_start()) {
		printf("pieboot: USB: no PCIe link\n");
		brcm_reset();
		return false;
	}
	step = "controller";
	base = pci_find_xhci(fdt);
	if (base) {
		step = "start";
	}
	if (!base || !xhci_start(base)) {
		printf("pieboot: USB: %s (%s)\n", base ? "the controller does not start" : "no controller", step);
		usbkbd_stop();
		return false;
	}
	step = "ok";
	return true;
}

int
usbkbd_getc(void)
{
	if (!hc.running) {
		return -1;
	}
	take_events();
	for (uint32_t slot = 1; slot <= SLOTS; slot++) {
		struct device *d = &hc.devices[slot];
		if (d->used && d->keyboard && d->retries % 2) {         /* odd: an error not dealt with yet */
			if (d->retries < 20 && endpoint_restart(slot, d->dci, &d->keys)) {
				d->retries++;
				keyboard_ask(d, slot);
			} else {
				d->keyboard = false;
			}
		}
	}
	if (!hc.dead && keys_in == keys_out && (int64_t)(read_cntpct() - hc.next_scan) >= 0) {
		scan();
		hc.next_scan = read_cntpct() + ticks(SCAN_MS);
	}
	return keys_in != keys_out ? keys[keys_out++ % KEYS] : -1;
}

unsigned
usbkbd_count(void)
{
	unsigned n = 0;
	for (uint32_t slot = 1; slot <= SLOTS; slot++) {
		n += hc.devices[slot].used && hc.devices[slot].keyboard;
	}
	return n;
}

void
usbkbd_stop(void)
{
	if (hc.running) {
		w32(hc.op + OP_USBCMD, r32(hc.op + OP_USBCMD) & ~USBCMD_RS);
		for (int i = 0; i < 50 && !(r32(hc.op + OP_USBSTS) & USBSTS_HCH); i++) {
			mdelay(1);
		}
		w32(hc.op + OP_USBCMD, USBCMD_HCRST);
		for (int i = 0; i < 200 && (r32(hc.op + OP_USBCMD) & USBCMD_HCRST); i++) {
			mdelay(1);
		}
		hc.running = false;
	}
	if (pci.brcm) {
		w32(cfg(0, 0, PCI_COMMAND), r32(cfg(0, 0, PCI_COMMAND)) & 0xffff & ~(PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER));
		brcm_reset();
	} else if (pci.dev < 32) {
		uint64_t command_register = cfg(pci.bus, pci.dev, PCI_COMMAND);
		w32(command_register, r32(command_register) & 0xffff & ~(PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER));
	}
}

void
usbkbd_report(char *buf, size_t size)
{
	unsigned devices = 0;
	for (uint32_t slot = 1; slot <= SLOTS; slot++) {
		devices += hc.devices[slot].used;
	}
	if (step[0]) {
		snprintf(buf, size, "%s%s,%u,%u", step, hc.dead ? "-stuck" : "", usbkbd_count(), devices);
	} else if (size) {
		buf[0] = '\0';
	}
}
