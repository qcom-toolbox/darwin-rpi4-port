/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * M8 PID 1 (/sbin/launchd): static, raw syscalls, like M7's. It runs each
 * program in PROGRAMS with fork + execve + wait4 on /dev/console and reports
 * how it ended, then idles (PID 1 must not exit).
 *
 * Darwin's fork returns in x1 whether this is the child (1) or the parent (0).
 */
#include <stdint.h>

#define SYS_exit         1
#define SYS_fork         2
#define SYS_write        4
#define SYS_open         5
#define SYS_close        6
#define SYS_wait4        7
#define SYS_sync         36
#define SYS_dup2         90
#define SYS_select       93
#define SYS_execve       59
#define SYS_ioctl        54
#define SYS_setsid       147
#define SYS_mount        167
#define SYS_statfs64     345
/* struct statfs (64-bit inode layout, <sys/mount.h>): f_mntfromname is at byte 1112
 * (after 4+4 + 5*8 + 8 fsid + 4 owner + 4 type + 4 flags + 4 fssubtype + 16 fstypename
 * + 1024 f_mntonname); the struct is 2168 bytes. */
#define STATFS64_SIZE        2168
#define STATFS64_MNTFROMNAME 1112
#define MNT_UPDATE       0x00010000
#define TIOCSCTTY        0x20007461UL     /* _IO('t', 97) */
#define O_RDWR           0x0002
#define O_NOCTTY         0x20000

struct timeval32 { int64_t tv_sec; int32_t tv_usec; };
struct ret { long x0, x1, err; };

static struct ret sys(long n, long a, long b, long c, long d)
{
	register long x16 __asm__("x16") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = 0;
	long carry;
	__asm__ volatile("svc #0x80\n\tcset %5, cs"
	    : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "=r"(carry)
	    : "r"(x16)
	    : "memory", "cc", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
	      "x13", "x14", "x15", "x17");
	return (struct ret){ x0, x1, carry };
}

static unsigned long slen(const char *s)
{
	unsigned long n = 0;
	while (s[n]) {
		n++;
	}
	return n;
}

static void puts_(const char *s)
{
	sys(SYS_write, 1, (long)s, (long)slen(s), 0);
}

static void putdec(long v)
{
	char b[24];
	int i = 23;
	int neg = v < 0;
	unsigned long u = neg ? (unsigned long)-v : (unsigned long)v;
	b[i] = 0;
	do {
		b[--i] = (char)('0' + u % 10);
		u /= 10;
	} while (u);
	if (neg) {
		b[--i] = '-';
	}
	puts_(&b[i]);
}

static void sleep_s(int s)
{
	struct timeval32 tv = { s, 0 };
	register long x16 __asm__("x16") = SYS_select;
	register long x0 __asm__("x0") = 0;
	register long x1 __asm__("x1") = 0;
	register long x2 __asm__("x2") = 0;
	register long x3 __asm__("x3") = 0;
	register long x4 __asm__("x4") = (long)&tv;
	__asm__ volatile("svc #0x80"
	    : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4)
	    : "r"(x16)
	    : "memory", "cc", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
	      "x13", "x14", "x15", "x17");
}

/*
 * A static PIE has no dyld to apply rebases, so pointer data the compiler would
 * put in __DATA,__const (an initialised table of string pointers) keeps its
 * link-time, unslid values: execve then fails with EFAULT. Build such tables at
 * run time from PC-relative addresses; the empty asm stops clang from folding
 * them back into a constant initialiser.
 */
static const char *here(const char *s)
{
	__asm__("" : "+r"(s));
	return s;
}

/*
 * xnu mounts the root read-only; on XNU launchd remounts it ("mount -uw /").
 * mount(2) with MNT_UPDATE and without MNT_RDONLY does the same for our HFS+ md0.
 * For a local filesystem the kernel first reads a char *fspec from the argument
 * block and steps over it (vfs_syscalls.c mount_common), then passes the rest to
 * hfs_mount, which asserts it is present on an update (hfs_vfsops.c). The rest is a
 * zeroed struct hfs_mount_args: no options. The pointer is set at run time (see
 * here()).
 */
static void remount_root_rw(void)
{
	struct {
		const char *fspec;
		uint8_t hfs_args[56];       /* struct hfs_mount_args without fspec: 40 bytes, zeroed */
	} args;
	for (unsigned i = 0; i < sizeof(args.hfs_args); i++) {
		args.hfs_args[i] = 0;
	}
	/*
	 * fspec: mount_common() namei()s any non-NULL device path, even on MNT_UPDATE
	 * (vfs_syscalls.c "Lookup device and authorize access to it"). "/dev/md0" only worked
	 * because the RAM disk node exists; on a disk root the root mount's f_mntfromname is the
	 * placeholder "root_device", and both failed with ENOENT (M9). An update needs no device,
	 * so pass NULL, which skips the lookup. statfs64 is printed only as a diagnostic.
	 */
	static uint8_t sfs[STATFS64_SIZE];
	struct ret st = sys(SYS_statfs64, (long)"/", (long)sfs, 0, 0);
	if (st.err) {
		puts_("M8: init: statfs64(/) failed, errno ");
		putdec(st.x0);
		puts_("\n");
		return;
	}
	const char *dev = (const char *)&sfs[STATFS64_MNTFROMNAME];
	puts_("M8: init: root mounted from ");
	puts_(dev);
	puts_("\n");
	args.fspec = 0;
	struct ret r = sys(SYS_mount, (long)"hfs", (long)"/", MNT_UPDATE, (long)&args);
	if (r.err) {
		puts_("M8: init: remount / read-write failed, errno ");
		putdec(r.x0);
		puts_("\n");
	} else {
		puts_("M8: init: remounted / read-write\n");
	}
}

/* /dev/console on fds 0-2, without making it our controlling terminal. */
static void open_console(void)
{
	struct ret c = sys(SYS_open, (long)"/dev/console", O_RDWR | O_NOCTTY, 0, 0);
	if (!c.err) {
		sys(SYS_dup2, c.x0, 0, 0, 0);
		sys(SYS_dup2, c.x0, 1, 0, 0);
		sys(SYS_dup2, c.x0, 2, 0, 0);
		if (c.x0 > 2) {
			sys(SYS_close, c.x0, 0, 0, 0);
		}
	}
}

/*
 * Run path with one optional argument. With tty set, the child becomes a session
 * leader with /dev/console as its controlling terminal (for an interactive shell).
 */
static void run(const char *path, const char *arg, int tty)
{
	const char *argv[3], *envp[4];
	argv[0] = here(path);
	argv[1] = arg ? here(arg) : 0;
	argv[2] = 0;
	envp[0] = here("PATH=/bin:/usr/bin:/sbin:/usr/sbin");
	envp[1] = here("HOME=/");
	envp[2] = here("PS1=darwin-rpi4# ");
	envp[3] = 0;

	puts_("M8: init: running ");
	puts_(path);
	if (arg) {
		puts_(" ");
		puts_(arg);
	}
	puts_("\n");
	struct ret f = sys(SYS_fork, 0, 0, 0, 0);
	if (f.err) {
		puts_("M8: init: fork failed, errno ");
		putdec(f.x0);
		puts_("\n");
		return;
	}
	if (f.x1) {                              /* child */
		if (tty) {
			sys(SYS_setsid, 0, 0, 0, 0);
			struct ret c = sys(SYS_open, (long)"/dev/console", O_RDWR, 0, 0);
			if (!c.err) {
				sys(SYS_ioctl, c.x0, TIOCSCTTY, 0, 0);
				sys(SYS_dup2, c.x0, 0, 0, 0);
				sys(SYS_dup2, c.x0, 1, 0, 0);
				sys(SYS_dup2, c.x0, 2, 0, 0);
			}
		}
		struct ret e = sys(SYS_execve, (long)path, (long)argv, (long)envp, 0);
		puts_("M8: init: execve failed, errno ");
		putdec(e.x0);
		puts_("\n");
		sys(SYS_exit, 127, 0, 0, 0);
	}
	int status = 0;
	struct ret w = sys(SYS_wait4, f.x0, (long)&status, 0, 0);
	/*
	 * When a session leader with a controlling terminal exits, the kernel revokes
	 * that terminal: init's own /dev/console descriptors stop working too. Open it
	 * again, as init(8) and launchd do, before reporting.
	 */
	if (tty) {
		open_console();
	}
	if (w.err) {
		puts_("M8: init: wait4 failed, errno ");
		putdec(w.x0);
		puts_("\n");
		return;
	}
	if ((status & 0x7f) == 0) {
		puts_("M8: init: ");
		puts_(path);
		puts_(" exited ");
		putdec((status >> 8) & 0xff);
	} else {
		puts_("M8: init: ");
		puts_(path);
		puts_(" killed by signal ");
		putdec(status & 0x7f);
	}
	puts_("\n");
}

/*
 * update(8): a child that calls sync() every 30 s for the whole uptime. xnu itself does
 * not flush dirty file data periodically. Without this, data written while the shell
 * was running never reached the disk root: after a power cut a file written minutes
 * earlier came back with size 0 (real Pi 4 and QEMU, M9, DEVLOG 2026-12-17).
 */
static void start_update(void)
{
	struct ret f = sys(SYS_fork, 0, 0, 0, 0);
	if (f.err) {
		puts_("M8: init: cannot start update (fork errno ");
		putdec(f.x0);
		puts_(")\n");
		return;
	}
	if (f.x1) {                              /* child: the update daemon */
		for (;;) {
			sleep_s(30);
			sys(SYS_sync, 0, 0, 0, 0);
		}
	}
	puts_("M8: init: update started (sync every 30 s), pid ");
	putdec(f.x0);
	puts_("\n");
}

void start(void) __attribute__((noreturn, used));
void start(void)
{
	open_console();
	puts_("\nM8: init (static PID 1) started\n");
	remount_root_rw();
	start_update();
#ifdef U3
	/* M12 U3: Apple's /bin/sh as the console shell (tests/qemu/mk-u3-sd.sh; launchdsuffix=pie). */
	for (;;) {
		run("/bin/sh", "-i", 1);
		sys(SYS_sync, 0, 0, 0, 0);
		puts_("M8: init: shell ended; synced; starting a new one\n");
		sleep_s(1);
	}
#endif
#ifdef U2
	/* M12 U2: Apple's own programs (XNU 26.5, arm64e), easiest first; tests/qemu/mk-u2-sd.sh. */
	run("/usr/bin/true", 0, 0);
	run("/bin/echo", "U2: hello from Apple's echo", 0);
	run("/usr/bin/uname", "-a", 0);
	run("/bin/ls", "-la", 0);
	puts_("U2: init: end of the list\n");
	for (;;) {
		sleep_s(60);
	}
#endif
	run("/bin/hello", 0, 0);
	/*
	 * The console shell is respawned when it exits, like getty: a PID 1 that only idled
	 * after the shell left a console that merely echoed input.
	 */
	for (;;) {
		run("/bin/sh", "-i", 1);
		sys(SYS_sync, 0, 0, 0, 0);
		puts_("M8: init: shell ended; synced; starting a new one\n");
		sleep_s(1);
	}
}
