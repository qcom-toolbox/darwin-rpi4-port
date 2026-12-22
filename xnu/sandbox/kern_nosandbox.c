/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The "Sandbox" MAC policy's system calls, WITHOUT a sandbox (darwin-rpi4-port, M12 U3).
 *
 * On XNU the Sandbox kernel extension (closed source) answers __mac_syscall("Sandbox", ...). Without
 * it the call fails with ENOPOLICY and libsystem_sandbox reports every sandbox_check() as denied, so
 * launchd refuses all service lookups and programs that enter a sandbox abort. This policy gives the
 * answers of a system on which no process is sandboxed. It ENFORCES NOTHING: profiles are accepted and
 * ignored, and extension tokens carry no authority. File permissions, code signing and the checks in
 * xnu itself are not affected.
 *
 * Call numbers and argument layouts: from the calls that XNU 26.5's libsystem_sandbox makes
 * (docs/DEVLOG.md 2026-12-22). Every argument field is 8 bytes.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <kern/startup.h>
#include <libkern/libkern.h>
#include <libkern/OSAtomic.h>
#include <security/mac.h>
#include <security/mac_framework.h>
#include <security/mac_policy.h>

#define SB_LOG_MAX 64

static SInt64 sb_handles;
static SInt32 sb_logged;

static void
sb_log(proc_t p, int call, const char *what)
{
	if (OSIncrementAtomic(&sb_logged) < SB_LOG_MAX) {
		printf("nosandbox: %s (pid %d) call %d: %s\n", proc_best_name(p), proc_pid(p), call, what);
	}
}

/* Call 5: { class, type, data, flags, char *token (0x3ff0 bytes), pid, pidversion } */
static int
sb_extension_issue(user_addr_t arg)
{
	static const char token[] = "0000000000000000;nosandbox;no-authority";
	uint64_t a[5];
	int error = copyin(arg, a, sizeof(a));
	return error ? error : copyout(token, CAST_USER_ADDR_T(a[4]), sizeof(token));
}

/* Call 6: { token, length, int64_t *handle } */
static int
sb_extension_consume(user_addr_t arg)
{
	uint64_t a[3];
	int64_t h;
	int error = copyin(arg, a, sizeof(a));
	if (error) {
		return error;
	}
	h = OSIncrementAtomic64(&sb_handles) + 1;
	return copyout(&h, CAST_USER_ADDR_T(a[2]), sizeof(h));
}

static int
sb_syscall(proc_t p, int call, user_addr_t arg)
{
	switch (call) {
	case 0:         /* apply a compiled profile */
	case 1:         /* apply a named profile */
	case 30:        /* take the profile of another process */
		sb_log(p, call, "sandbox profile accepted, NOT enforced");
		return 0;
	case 2:         /* check: the caller presets the answer to 0, "allowed" */
	case 21:        /* check, several at once */
	case 52:        /* message filter check */
	case 77:        /* protected app container check */
	case 87:        /* storage class check */
		return 0;
	case 4:         /* container path: no process has a container */
	case 51:        /* profile name or container of a process */
	case 67:        /* container expected */
		return ENOENT;
	case 5:
		return sb_extension_issue(arg);
	case 6:
		return sb_extension_consume(arg);
	case 3: case 7: case 8: case 10: case 11: case 12: case 13:
	case 22: case 29: case 46: case 53: case 59: case 61: case 62: case 63: case 65: case 66: case 68:
	case 69: case 71: case 75: case 76: case 79: case 80: case 85: case 86:
		return 0;       /* notes, releases and registrations: nothing to keep */
	default:
		sb_log(p, call, "not implemented, ENOSYS");
		return ENOSYS;
	}
}

/* libsystem_sandbox's mkdtemp helper wants a name prefix; XNU uses .sb-<random> too. */
SYSCTL_DECL(_security_mac);
SYSCTL_NODE(_security_mac, OID_AUTO, sandbox, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "no sandbox (darwin-rpi4-port)");
static char sb_sentinel[] = ".sb-nosandbox";
SYSCTL_STRING(_security_mac_sandbox, OID_AUTO, sentinel, CTLFLAG_RD | CTLFLAG_LOCKED, sb_sentinel, 0, "");

SECURITY_READ_ONLY_EARLY(static struct mac_policy_ops) sb_ops = {
	.mpo_policy_syscall = sb_syscall,
};

SECURITY_READ_ONLY_LATE(static struct mac_policy_conf) sb_conf = {
	.mpc_name = "Sandbox",
	.mpc_fullname = "No sandbox: accepts everything, enforces nothing (darwin-rpi4-port)",
	.mpc_ops = &sb_ops,
	.mpc_loadtime_flags = 0,
	.mpc_runtime_flags = 0,
};

SECURITY_READ_ONLY_LATE(static mac_policy_handle_t) sb_handle;

__startup_func
static void
sb_init(void)
{
	if (mac_policy_register(&sb_conf, &sb_handle, NULL) != 0) {
		panic("nosandbox: the MAC policy did not register");
	}
	printf("nosandbox: there is NO sandbox on this system; profiles are accepted and ignored\n");
}
STARTUP(SYSCTL, STARTUP_RANK_LAST, sb_init);
