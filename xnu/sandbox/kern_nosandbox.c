/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The "Sandbox" MAC policy's system calls, WITHOUT a sandbox (darwin-rpi4-port, M12 U3).
 *
 * On XNU the Sandbox kernel extension (closed source) answers __mac_syscall("Sandbox", ...). Without
 * it the call fails with ENOPOLICY and libsystem_sandbox reports every sandbox_check() as denied, so
 * launchd refuses all service lookups and programs that enter a sandbox abort. This policy gives the
 * answers of a system whose sandboxes allow everything. It ENFORCES NOTHING: profiles are accepted and
 * ignored, and extension tokens carry no authority. Only that a process has accepted one is kept, and the
 * container folder that came with it: libxpc and PlugInKit stop an extension that hears "none" about either. File permissions, code signing and the checks in
 * xnu itself are not affected.
 *
 * Call numbers and argument layouts: from the calls that XNU 26.5's libsystem_sandbox makes
 * (docs/DEVLOG.md 2026-12-22). Every argument field is 8 bytes.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/priv.h>
#include <sys/proc.h>
#include <sys/proc_internal.h>
#include <sys/sysctl.h>
#include <sys/vnode.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <kern/startup.h>
#include <pexpert/pexpert.h>
#include <libkern/libkern.h>
#include <libkern/OSAtomic.h>
#include <security/mac.h>
#include <security/mac_framework.h>
#include <security/mac_policy.h>

#define SB_LOG_MAX 48

static SInt64 sb_handles;
static SInt32 sb_logged;

static void
sb_log(proc_t p, int call, const char *what)
{
	if (OSIncrementAtomic(&sb_logged) < SB_LOG_MAX) {
		printf("nosandbox: %s (pid %d) call %d: %s\n", proc_best_name(p), proc_pid(p), call, what);
	}
}

/* The container folders of processes, until they exit. */
struct sb_container {
	LIST_ENTRY(sb_container) link;
	uint64_t        uniqueid;
	pid_t           pid;
	size_t          length;         /* with the final 0 */
	char            *path;
};
static LIST_HEAD(, sb_container) sb_containers = LIST_HEAD_INITIALIZER(sb_containers);
static LCK_GRP_DECLARE(sb_lock_group, "nosandbox");
static LCK_MTX_DECLARE(sb_lock, &sb_lock_group);

static void
sb_container_forget(proc_t p)
{
	struct sb_container *c, *next, *found = NULL;
	lck_mtx_lock(&sb_lock);
	LIST_FOREACH_SAFE(c, &sb_containers, link, next) {
		if (c->uniqueid == proc_uniqueid(p)) {
			LIST_REMOVE(c, link);
			found = c;
			break;
		}
	}
	lck_mtx_unlock(&sb_lock);
	if (found) {
		kfree_data(found->path, found->length);
		kfree_type(struct sb_container, found);
	}
}

/* Call 0: { profile, its length, container folder or 0, length of that with the final 0 } */
static int
sb_container_set(proc_t p, user_addr_t arg)
{
	uint64_t a[4];
	struct sb_container *c;
	int error = copyin(arg, a, sizeof(a));
	if (error || a[2] == 0 || a[3] < 2 || a[3] > MAXPATHLEN) {
		return error;
	}
	c = kalloc_type(struct sb_container, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	c->length = (size_t)a[3];
	c->path = kalloc_data(c->length, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	c->pid = proc_pid(p);
	c->uniqueid = proc_uniqueid(p);
	error = copyin(CAST_USER_ADDR_T(a[2]), c->path, c->length - 1);
	if (error) {
		kfree_data(c->path, c->length);
		kfree_type(struct sb_container, c);
		return error;
	}
	sb_container_forget(p);
	lck_mtx_lock(&sb_lock);
	LIST_INSERT_HEAD(&sb_containers, c, link);
	lck_mtx_unlock(&sb_lock);
	return 0;
}

static int
sb_container_get(pid_t pid, user_addr_t buffer, size_t size, size_t *length)
{
	struct sb_container *c;
	char *path = kalloc_data(MAXPATHLEN, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	int error = ENOENT;
	lck_mtx_lock(&sb_lock);
	LIST_FOREACH(c, &sb_containers, link) {
		if (c->pid == pid) {
			*length = c->length;
			bcopy(c->path, path, c->length);
			error = 0;
			break;
		}
	}
	lck_mtx_unlock(&sb_lock);
	if (error == 0) {
		error = *length > size ? ERANGE : copyout(path, buffer, *length);
	}
	kfree_data(path, MAXPATHLEN);
	return error;
}

/* Call 4: { pid, pidversion, buffer, its size, 1 when the version counts } */
static int
sb_container_path(user_addr_t arg)
{
	uint64_t a[4];
	size_t length;
	int error = copyin(arg, a, sizeof(a));
	return error ? error : sb_container_get((pid_t)a[0], CAST_USER_ADDR_T(a[2]), (size_t)a[3], &length);
}

/* Call 51: { 1 for the container, pid, pidversion, buffer, size_t *size } */
static int
sb_process_info(user_addr_t arg)
{
	uint64_t a[5], size;
	size_t length = 0;
	int error = copyin(arg, a, sizeof(a));
	if (error || a[0] != 1) {
		return error ? error : ENOENT;
	}
	error = copyin(CAST_USER_ADDR_T(a[4]), &size, sizeof(size));
	if (error == 0) {
		error = sb_container_get((pid_t)a[1], CAST_USER_ADDR_T(a[3]), (size_t)size, &length);
	}
	if (error == 0) {
		size = length;
		error = copyout(&size, CAST_USER_ADDR_T(a[4]), sizeof(size));
	}
	return error;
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

/*
 * Call 2: { uint64_t *result, pid, operation, filter type (1 path, 0xf0 descriptor), filter, flags, ... }
 * The caller presets the result to 0, "allowed", and that stays the answer, with two exceptions. No operation
 * is the question "is this process in a sandbox?": yes (1) for one that has accepted a profile. With flag
 * 0x20000000 rootless_check_trusted() asks whether SIP protects a file, as "may anyone write its data?".
 * SF_RESTRICTED is what marks such files, so "denied" (1) is the true answer for a file that has it.
 * Only the answer: writing to the file is not prevented here.
 * With a storage class the question is "may anyone but the owner of that class?". Metal asks so about the folder of a GPU
 * driver's plug-in, before it loads it ("KernelExtensionManagement"). Yes, denied, for a folder in
 * /System/Library/Extensions that belongs to root and that nobody else may write to.
 */
#define SB_CHECK_ROOTLESS 0x20000000ULL
#define SB_EXTENSIONS "/System/Library/Extensions/"

static int
sb_check(user_addr_t arg)
{
	uint64_t a[8], denied = 1;
	char op[24], class[32] = "", *path;
	size_t len;
	int plen = MAXPATHLEN;
	bool protected;
	struct vnode_attr va;
	vnode_t vp = NULLVP;
	int error = copyin(arg, a, 6 * sizeof(a[0]));
	if (error == 0 && a[2] == 0) {
		proc_t t = proc_find((int)a[1]);
		if (t != PROC_NULL) {
			if (os_atomic_load(&t->p_ladvflag, relaxed) & P_PIE_SANDBOX) {
				error = copyout(&denied, CAST_USER_ADDR_T(a[0]), sizeof(denied));
			}
			proc_rele(t);
		}
		return error;
	}
	if (error || !(a[5] & SB_CHECK_ROOTLESS)) {
		return 0;
	}
	if (copyin(arg, a, sizeof(a)) != 0 ||
	    (a[7] != 0 && (copyinstr(CAST_USER_ADDR_T(a[7]), class, sizeof(class), &len) != 0 ||
	    strcmp(class, "KernelExtensionManagement") != 0)) ||
	    copyinstr(CAST_USER_ADDR_T(a[2]), op, sizeof(op), &len) != 0 || strcmp(op, "file-write-data") != 0) {
		return 0;
	}
	if (a[3] == 1) {
		path = zalloc_flags(ZV_NAMEI, Z_WAITOK | Z_ZERO);
		error = copyinstr(CAST_USER_ADDR_T(a[4]), path, MAXPATHLEN, &len);
		if (error == 0) {
			error = vnode_lookup(path, 0, &vp, vfs_context_current());
		}
		zfree(ZV_NAMEI, path);
	} else if (a[3] == 0xf0) {
		error = file_vnode((int)a[4], &vp);
		if (error == 0) {
			error = vnode_getwithref(vp);
			file_drop((int)a[4]);
		}
	} else {
		return 0;
	}
	if (error) {
		return error;
	}
	VATTR_INIT(&va);
	VATTR_WANTED(&va, va_flags);
	VATTR_WANTED(&va, va_uid);
	VATTR_WANTED(&va, va_mode);
	error = vnode_getattr(vp, &va, vfs_context_current());
	if (class[0] != 0) {
		path = zalloc_flags(ZV_NAMEI, Z_WAITOK | Z_ZERO);
		protected = error == 0 && vn_getpath(vp, path, &plen) == 0 &&
		    strncmp(path, SB_EXTENSIONS, sizeof(SB_EXTENSIONS) - 1) == 0 && vnode_isdir(vp) &&
		    va.va_uid == 0 && !(va.va_mode & (S_IWGRP | S_IWOTH));
		zfree(ZV_NAMEI, path);
	} else {
		protected = error == 0 && VATTR_IS_SUPPORTED(&va, va_flags) && (va.va_flags & SF_RESTRICTED);
	}
	vnode_put(vp);
	if (protected) {
		error = copyout(&denied, CAST_USER_ADDR_T(a[0]), sizeof(denied));
	}
	return error;
}

extern bool pie_macos12;                /* boot argument macos12, osfmk/ipc/ipc_policy.c */

static int
sb_syscall(proc_t p, int call, user_addr_t arg)
{
	switch (call) {
	case 0:         /* apply a compiled profile */
	case 1:         /* apply a named profile */
	case 30:        /* take the profile of another process */
		sb_log(p, call, "sandbox profile accepted, NOT enforced");
		os_atomic_or(&p->p_ladvflag, P_PIE_SANDBOX, relaxed);
		return call == 0 ? sb_container_set(p, arg) : 0;
	case 2:         /* check */
		return sb_check(arg);
	case 21:        /* check, several at once */
	case 52:        /* message filter check */
	case 77:        /* protected app container check */
	case 87:        /* storage class check */
		return 0;
	case 4:         /* container path */
		return sb_container_path(arg);
	case 51:        /* profile name or container of a process */
		return sb_process_info(arg);
	case 67:        /* container expected */
		return ENOENT;
	case 5:
		return sb_extension_issue(arg);
	case 6:
		return sb_extension_consume(arg);
	case 3: case 7: case 8: case 10: case 11: case 12: case 13:
	case 22: case 29: case 46: case 53: case 59: case 61: case 62: case 63: case 65: case 66: case 68:
	case 69: case 71: case 75: case 76: case 79: case 80: case 82: case 85: case 86:
	case 261:       /* give a folder a storage class (protected folder, data vault) */
		return 0;       /* notes, releases and registrations: nothing to keep */
	case 260:       /* the same, XNU 12 */
		if (pie_macos12) {
			return 0;
		}
		OS_FALLTHROUGH;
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

/*
 * Privileges that programs without root have on XNU, where Apple's policies grant them.
 * Only what turned out to be needed is here.
 */
extern boolean_t IOCurrentTaskHasEntitlement(const char *entitlement);

static int
sb_priv_grant(kauth_cred_t cred __unused, int priv)
{
	/*
	 * Telling the scheduler about frames: WindowServer (user 88) does, and AppKit in every program from its first
	 * scrolling on (WORK_INTERVAL_TYPE_CA_CLIENT). Both crash when they may not. It is a hint, so everybody may.
	 */
	if (priv == PRIV_WORK_INTERVAL) {
		return 0;
	}
	return EPERM;
}

SECURITY_READ_ONLY_EARLY(static struct mac_policy_ops) sb_ops = {
	.mpo_policy_syscall = sb_syscall,
	.mpo_priv_grant = sb_priv_grant,
	.mpo_proc_notify_exit = sb_container_forget,
};

SECURITY_READ_ONLY_LATE(static struct mac_policy_conf) sb_conf = {
	.mpc_name = "Sandbox",
	.mpc_fullname = "No sandbox: accepts everything, enforces nothing (darwin-rpi4-port)",
	.mpc_ops = &sb_ops,
	.mpc_loadtime_flags = 0,
	.mpc_runtime_flags = 0,
};

SECURITY_READ_ONLY_LATE(static mac_policy_handle_t) sb_handle;

/*
 * The "Quarantine" policy's calls about processes. On XNU Quarantine.kext marks the files that a
 * quarantined process writes. Daemons ask for that at their start, and cfprefsd exits when the call fails,
 * which stops powerd, opendirectoryd and login. Accepted here, and no file is ever marked. The same for
 * "process A is responsible for process B" (privacy prompts): xpcproxy aborts when that fails; nothing
 * keeps it. All other calls (labels of files, asking who is responsible) still fail with ENOPOLICY: "Quarantine is unavailable".
 * Numbers: XNU 26.5's libquarantine (docs/DEVLOG.md 2026-12-23).
 */
static int
qtn_syscall(proc_t p, int call, user_addr_t arg __unused)
{
	switch (call) {
	case 0x54:      /* quarantine state of this process */
	case 0x55:      /* and of another one */
		return ENOATTR;         /* not quarantined */
	case 0x57:      /* set it */
		sb_log(p, call, "quarantine state accepted, NO file will be marked");
		return 0;
	case 0xb5: case 0xb7: case 0xb8: case 0xba: case 0xbb:  /* set who is responsible */
		sb_log(p, call, "responsible process accepted, NOT recorded");
		return 0;
	default:
		return ENOPOLICY;
	}
}

SECURITY_READ_ONLY_EARLY(static struct mac_policy_ops) qtn_ops = {
	.mpo_policy_syscall = qtn_syscall,
};

SECURITY_READ_ONLY_LATE(static struct mac_policy_conf) qtn_conf = {
	.mpc_name = "Quarantine",
	.mpc_fullname = "No quarantine: accepts process states, marks no files (darwin-rpi4-port)",
	.mpc_ops = &qtn_ops,
	.mpc_loadtime_flags = 0,
	.mpc_runtime_flags = 0,
};

SECURITY_READ_ONLY_LATE(static mac_policy_handle_t) qtn_handle;

/*
 * Two questions of the "AMFI" policy. "Does a process fulfil this code requirement?": kern_pie_lwcr.c.
 * And: which DYLD_ variables may this process use? { input flags, uint64_t *output }.
 * Without an answer dyld ignores DYLD_INSERT_LIBRARIES. Two programs, and only with the boot argument macgfx=1, may
 * insert a library of userland/wsnogpu, while there is no GPU driver: WindowServer (for the software compositor) and
 * the icon service (for CoreImage on the CPU). An entitlement tells each from another program of the same name.
 * Everyone else gets ENOPOLICY, as before.
 */
#define AMFI_CHECK_DYLD_POLICY  0x5a
#define AMFI_CHECK_REQUIREMENT  0x66
#define AMFI_ALLOW_PATH_VARS    0x2ULL

extern int pie_lwcr_syscall(proc_t caller, user_addr_t arg);

static int
amfi_syscall(proc_t p, int call, user_addr_t arg)
{
	uint64_t a[2], allowed = AMFI_ALLOW_PATH_VARS;
	int on = 0, error;
	if (call == AMFI_CHECK_REQUIREMENT) {
		return pie_lwcr_syscall(p, arg);
	}
	if (call != AMFI_CHECK_DYLD_POLICY || !PE_parse_boot_argn("macgfx", &on, sizeof(on)) || !on) {
		return ENOPOLICY;
	}
	if (!(strcmp(proc_best_name(p), "WindowServer") == 0 &&
	    IOCurrentTaskHasEntitlement("com.apple.private.kernel.work-interval")) &&
	    !(strcmp(proc_best_name(p), "iconservicesagent") == 0 &&
	    IOCurrentTaskHasEntitlement("com.apple.iconservices.allow-add-store-data"))) {
		return ENOPOLICY;
	}
	error = copyin(arg, a, sizeof(a));
	return error ? error : copyout(&allowed, CAST_USER_ADDR_T(a[1]), sizeof(allowed));
}

SECURITY_READ_ONLY_EARLY(static struct mac_policy_ops) amfi_ops = {
	.mpo_policy_syscall = amfi_syscall,
};

SECURITY_READ_ONLY_LATE(static struct mac_policy_conf) amfi_conf = {
	.mpc_name = "AMFI",
	.mpc_fullname = "Not Apple's AMFI: checks code requirements, lets two programs insert a library (darwin-rpi4-port)",
	.mpc_ops = &amfi_ops,
	.mpc_loadtime_flags = 0,
	.mpc_runtime_flags = 0,
};

SECURITY_READ_ONLY_LATE(static mac_policy_handle_t) amfi_handle;

__startup_func
static void
sb_init(void)
{
	if (mac_policy_register(&sb_conf, &sb_handle, NULL) != 0 ||
	    mac_policy_register(&qtn_conf, &qtn_handle, NULL) != 0 ||
	    mac_policy_register(&amfi_conf, &amfi_handle, NULL) != 0) {
		panic("nosandbox: the MAC policy did not register");
	}
	printf("nosandbox: there is NO sandbox on this system; profiles are accepted and ignored\n");
}
STARTUP(SYSCTL, STARTUP_RANK_LAST, sb_init);
