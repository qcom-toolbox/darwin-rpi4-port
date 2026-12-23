/* SPDX-License-Identifier: BSD-2-Clause */
/*
 * "Does this process fulfil that code requirement?" for the call 0x66 of the "AMFI" policy (kern_nosandbox.c).
 *
 * libxpc puts requirements on the other side of a connection ("has the entitlement X", "is Apple's program Y") and has
 * the kernel answer. AppleMobileFileIntegrity, which does that on XNU, is closed source; without an answer libxpc
 * aborts the program (the Dock and Spotlight do so at their start).
 *
 * A requirement ("lightweight code requirement") is a dictionary in DER, as entitlements are:
 *   [APPLICATION 16] { INTEGER 1, [CONTEXT 16] { SEQUENCE { UTF8String key, value } ... } }
 *   { vers, comp, ccat, reqs: { fact: value or { $operator: operand }, $and: {...}, $or-array: [[fact, value] ...] } }
 * The names of facts and operators are those of Apple's documentation of launch constraints and of
 * LightweightCodeRequirements; the entitlement queries those of EXTERNAL_HEADERS/CoreEntitlements. A fact that this
 * kernel does not know never matches. The upper part needs no kernel: tests/lwcr runs it on the build computer.
 */
#ifdef KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc_internal.h>
#include <sys/vnode_internal.h>
#include <sys/mount_internal.h>
#include <sys/codesign.h>
#include <sys/ubc_internal.h>
#include <sys/stat.h>
#include <kern/kalloc.h>
#include <kern/cs_blobs.h>
#else
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define scnprintf snprintf
#endif

enum { LWCR_MATCH = 0, LWCR_MISMATCH = 1, LWCR_INVALID = 2 };

struct lwcr_target {
	const char    *signing_id, *team, *caller_team;         /* or NULL */
	const uint8_t *cdhash;                                  /* 20 bytes, or NULL */
	const uint8_t *entitlements;                            /* DER, or NULL */
	size_t         entitlements_size;
	int64_t        platform, category, cs_flags;
	bool           sip, system_volume, init;
};

struct der {
	const uint8_t *p, *end;
};

struct item {
	uint8_t    tag;
	struct der in;                                          /* its content */
};

enum { T_BOOL = 0x01, T_INT = 0x02, T_DATA = 0x04, T_STRING = 0x0c, T_ARRAY = 0x30, T_SET = 0x31, T_TOP = 0x70, T_DICT = 0xb0 };

#define LWCR_DEPTH 8

static bool
der_next(struct der *d, struct item *i)
{
	size_t left = (size_t)(d->end - d->p), n, bytes = 0;
	if (left < 2 || (d->p[0] & 0x1f) == 0x1f) {
		return false;
	}
	n = d->p[1];
	if (n & 0x80) {
		bytes = n & 0x7f;
		if (bytes == 0 || bytes > 4 || left < 2 + bytes) {
			return false;
		}
		n = 0;
		for (size_t k = 0; k < bytes; k++) {
			n = n << 8 | d->p[2 + k];
		}
	}
	if (n > left - 2 - bytes) {
		return false;
	}
	i->tag = d->p[0];
	i->in.p = d->p + 2 + bytes;
	i->in.end = i->in.p + n;
	d->p = i->in.end;
	return true;
}

static bool
der_pair(struct der *d, struct item *key, struct item *value)
{
	struct item pair;
	return der_next(d, &pair) && pair.tag == T_ARRAY && der_next(&pair.in, key) && key->tag == T_STRING &&
	       der_next(&pair.in, value) && pair.in.p == pair.in.end;
}

static bool
is_dict(const struct item *i)
{
	return i->tag == T_DICT || i->tag == T_SET;
}

static bool
is_text(const struct item *i, const char *text)
{
	size_t n = (size_t)(i->in.end - i->in.p);
	return n == strlen(text) && !memcmp(i->in.p, text, n);
}

static bool
same(const struct item *a, const struct item *b)
{
	size_t n = (size_t)(a->in.end - a->in.p);
	return a->tag == b->tag && n == (size_t)(b->in.end - b->in.p) && !memcmp(a->in.p, b->in.p, n);
}

static bool
starts(const struct item *text, const struct item *start)
{
	size_t n = (size_t)(start->in.end - start->in.p);
	return text->tag == T_STRING && start->tag == T_STRING && n <= (size_t)(text->in.end - text->in.p) &&
	       !memcmp(text->in.p, start->in.p, n);
}

static bool
integer(const struct item *i, int64_t *out)
{
	size_t n = (size_t)(i->in.end - i->in.p);
	uint64_t v;
	if (i->tag == T_BOOL && n == 1) {
		*out = i->in.p[0] != 0;
		return true;
	}
	if (i->tag != T_INT || n == 0 || n > 9 || (n == 9 && i->in.p[0] != 0)) {
		return false;
	}
	v = i->in.p[0] & 0x80 ? ~0ull : 0;
	for (size_t k = 0; k < n; k++) {
		v = v << 8 | i->in.p[k];
	}
	*out = (int64_t)v;
	return true;
}

/* The dictionary inside the outer wrapping with the version number. */
static bool
der_top(const uint8_t *p, size_t size, struct item *dict)
{
	struct der d = {p, p + size};
	struct item outer, number;
	return der_next(&d, &outer) && outer.tag == T_TOP && der_next(&outer.in, &number) && number.tag == T_INT &&
	       der_next(&outer.in, dict) && is_dict(dict);
}

/* A list of CoreEntitlements operations, each [ number, operand ], on the entitlements. */
static int
query(const struct lwcr_target *t, struct item list, const char **why)
{
	struct item at, op, code, arg, k, v;
	*why = "entitlements";
	if (list.tag != T_ARRAY) {
		return LWCR_INVALID;
	}
	if (t->entitlements == NULL || !der_top(t->entitlements, t->entitlements_size, &at)) {
		return LWCR_MISMATCH;
	}
	while (list.in.p < list.in.end) {
		int64_t n, a = 0, b = 0;
		bool ok = false;
		struct der in = at.in;
		if (!der_next(&list.in, &op) || op.tag != T_ARRAY || !der_next(&op.in, &code) || !integer(&code, &n) ||
		    !der_next(&op.in, &arg)) {
			return LWCR_INVALID;
		}
		n &= ~(1ll << 62);                              /* "the operand is not a constant" */
		switch (n) {
		case 1: case 9:                                 /* go to the value of a key; or of a key that starts so */
			while (!ok && is_dict(&at) && in.p < in.end && der_pair(&in, &k, &v)) {
				if (n == 1 ? same(&k, &arg) : starts(&k, &arg)) {
					at = v;
					ok = true;
				}
			}
			break;
		case 2:                                         /* go to the n-th element */
			if (at.tag == T_ARRAY && integer(&arg, &a) && a >= 0) {
				while (der_next(&in, &v)) {
					if (a-- == 0) {
						at = v;
						ok = true;
						break;
					}
				}
			}
			break;
		case 3: ok = at.tag == T_STRING && same(&at, &arg); break;
		case 4: ok = starts(&at, &arg); break;
		case 5: ok = at.tag == T_BOOL && integer(&at, &a) && integer(&arg, &b) && a == b; break;
		case 7: ok = at.tag == T_INT && integer(&at, &a) && integer(&arg, &b) && a == b; break;
		case 12: ok = at.tag == T_DATA && same(&at, &arg); break;
		case 6: case 8: case 10: case 13:               /* the value is it, or a list that contains it */
			if (at.tag == T_ARRAY) {
				while (!ok && der_next(&in, &v)) {
					ok = n == 8 ? starts(&v, &arg) : same(&v, &arg);
				}
			} else {
				ok = n == 8 ? starts(&at, &arg) : same(&at, &arg);
			}
			break;
		case 11:
			ok = integer(&arg, &a) && a == (is_dict(&at) ? 1 : at.tag == T_ARRAY ? 2 : at.tag == T_INT ? 3 :
			    at.tag == T_STRING ? 4 : at.tag == T_BOOL ? 5 : at.tag == T_DATA ? 6 : 0);
			break;
		default:
			return LWCR_INVALID;
		}
		if (!ok) {
			return LWCR_MISMATCH;
		}
	}
	return LWCR_MATCH;
}

/* What is known about the process: a text, a number or bytes. */
struct fact {
	uint8_t        tag;                                     /* 0: this process has no such thing */
	int64_t        number;
	const void    *bytes;
	size_t         size;
};

static bool
find_fact(const struct lwcr_target *t, const struct item *key, struct fact *f)
{
	const char *text = NULL;
	*f = (struct fact){0};
	if (is_text(key, "signing-identifier")) {
		text = t->signing_id;
	} else if (is_text(key, "team-identifier")) {
		text = t->team;
	} else if (is_text(key, "cdhash")) {
		*f = (struct fact){t->cdhash ? T_DATA : 0, 0, t->cdhash, 20};
		return true;
	} else if (is_text(key, "validation-category")) {
		*f = (struct fact){T_INT, t->category, NULL, 0};
		return true;
	} else if (is_text(key, "platform-identifier")) {
		*f = (struct fact){T_INT, t->platform, NULL, 0};
		return true;
	} else if (is_text(key, "code-signing-flags")) {
		*f = (struct fact){T_INT, t->cs_flags, NULL, 0};
		return true;
	} else {
		bool b;
		if (is_text(key, "team-identifier-for-current-process")) {
			b = t->team && t->caller_team && !strcmp(t->team, t->caller_team);
		} else if (is_text(key, "is-sip-protected")) {
			b = t->sip;
		} else if (is_text(key, "on-system-volume")) {
			b = t->system_volume;
		} else if (is_text(key, "is-init-proc")) {
			b = t->init;
		} else if (is_text(key, "is-main-binary")) {
			b = true;
		} else if (is_text(key, "apple-internal")) {
			b = false;
		} else {
			return false;
		}
		*f = (struct fact){T_BOOL, b, NULL, 0};
		return true;
	}
	if (text) {
		*f = (struct fact){T_STRING, 0, text, strlen(text)};
	}
	return true;
}

static bool
equal(const struct fact *f, const struct item *v)
{
	int64_t n;
	if (f->tag == T_BOOL || f->tag == T_INT) {
		return integer(v, &n) && n == f->number;
	}
	return f->tag != 0 && v->tag == f->tag && (size_t)(v->in.end - v->in.p) == f->size && !memcmp(f->bytes, v->in.p, f->size);
}

static int
fact_matches(const struct lwcr_target *t, const struct item *key, struct item value, const char **why)
{
	struct fact f;
	struct item op, arg, one;
	int64_t n;
	if (is_text(key, "entitlements")) {
		*why = "entitlements";
		return !is_dict(&value) || !der_pair(&value.in, &op, &arg) ? LWCR_INVALID : is_text(&op, "$query") ? query(t, arg, why) :
		       LWCR_INVALID;
	}
	if (!find_fact(t, key, &f)) {
		*why = "a fact that this kernel does not know";
		return LWCR_MISMATCH;
	}
	*why = "a fact about the program";
	if (!is_dict(&value)) {
		return equal(&f, &value) ? LWCR_MATCH : LWCR_MISMATCH;
	}
	if (!der_pair(&value.in, &op, &arg) || value.in.p != value.in.end) {
		return LWCR_INVALID;
	}
	if (is_text(&op, "$in")) {
		if (arg.tag != T_ARRAY) {
			return LWCR_INVALID;
		}
		while (arg.in.p < arg.in.end) {
			if (!der_next(&arg.in, &one)) {
				return LWCR_INVALID;
			}
			if (equal(&f, &one)) {
				return LWCR_MATCH;
			}
		}
		return LWCR_MISMATCH;
	}
	if ((f.tag != T_INT && f.tag != T_BOOL) || !integer(&arg, &n)) {
		return LWCR_INVALID;
	}
	return (is_text(&op, "$lt") ? f.number < n : is_text(&op, "$lte") ? f.number <= n : is_text(&op, "$gt") ? f.number > n :
	       is_text(&op, "$gte") ? f.number >= n : is_text(&op, "$flag-check") ? (f.number & n) == n : false) ? LWCR_MATCH : LWCR_MISMATCH;
}

static int all(const struct lwcr_target *t, struct item list, bool any, int depth, const char **why);

static int
one(const struct lwcr_target *t, const struct item *key, struct item value, int depth, const char **why)
{
	struct item k, v;
	struct fact f;
	if (key->in.p == key->in.end || key->in.p[0] != '$') {
		return fact_matches(t, key, value, why);
	}
	if (is_text(key, "$and") || is_text(key, "$and-array")) {
		return all(t, value, false, depth + 1, why);
	}
	if (is_text(key, "$or") || is_text(key, "$or-array")) {
		return all(t, value, true, depth + 1, why);
	}
	if (is_text(key, "$optional") && is_dict(&value)) {     /* counts only where the kernel knows the fact */
		struct der in = value.in;
		if (!der_pair(&in, &k, &v)) {
			return LWCR_INVALID;
		}
		return k.in.p < k.in.end && k.in.p[0] != '$' && !is_text(&k, "entitlements") && !find_fact(t, &k, &f) ? LWCR_MATCH :
		       one(t, &k, v, depth + 1, why);
	}
	*why = "an operator that this kernel does not know";
	return LWCR_MISMATCH;
}

/* All (or any) of a dictionary { fact: value } or of an array [ [ fact, value ] ]. */
static int
all(const struct lwcr_target *t, struct item list, bool any, int depth, const char **why)
{
	struct item k, v;
	if (depth > LWCR_DEPTH || (!is_dict(&list) && list.tag != T_ARRAY) || list.in.p == list.in.end) {
		*why = "the form of the requirement";
		return LWCR_INVALID;
	}
	while (list.in.p < list.in.end) {
		int r = der_pair(&list.in, &k, &v) ? one(t, &k, v, depth, why) : LWCR_INVALID;
		if (r == LWCR_INVALID || (r == LWCR_MATCH) == any) {
			return r;
		}
	}
	return any ? LWCR_MISMATCH : LWCR_MATCH;
}

int pie_lwcr_check(const struct lwcr_target *t, const uint8_t *der, size_t size, const char **why);

int
pie_lwcr_check(const struct lwcr_target *t, const uint8_t *der, size_t size, const char **why)
{
	struct item top, k, v;
	int64_t written = 0, compatible = 0;
	int r = LWCR_INVALID;
	*why = "the form of the requirement";
	if (!der_top(der, size, &top)) {
		return LWCR_INVALID;
	}
	while (top.in.p < top.in.end) {
		if (!der_pair(&top.in, &k, &v)) {
			return LWCR_INVALID;
		}
		if (is_text(&k, "vers") && !integer(&v, &written)) {
			return LWCR_INVALID;
		}
		if (is_text(&k, "comp") && (!integer(&v, &compatible) || compatible > 1)) {
			return LWCR_INVALID;
		}
		if (is_text(&k, "reqs")) {
			if (!is_dict(&v)) {
				return LWCR_INVALID;
			}
			r = all(t, v, false, 0, why);
		}
	}
	return r;
}

#ifdef KERNEL
extern struct cs_blob *pie_trust_proc_blob(proc_t p);
int pie_lwcr_syscall(proc_t caller, user_addr_t arg);

/*
 * { audit_token_t process, const void *requirement, uint32_t size, result *, uint32_t size of that }
 * result: { uint32_t: 0 matches, 1 does not, 2 is not valid; char reason[1024] }
 */
struct lwcr_args {
	audit_token_t token;
	uint64_t      requirement;
	uint32_t      size, pad;
	uint64_t      result;
	uint32_t      result_size, pad2;
};

int
pie_lwcr_syscall(proc_t caller, user_addr_t arg)
{
	struct lwcr_args a;
	struct lwcr_target t = {0};
	struct { uint32_t code; char reason[1024]; } *r;
	const char *why = "there is no such process any more";
	const CS_GenericBlob *der = NULL;
	struct vnode_attr va;
	size_t der_size = 0;
	uint8_t *in;
	proc_t p;
	int error = copyin(arg, &a, sizeof(a));

	if (error || a.size == 0 || a.size > 0x4000 || a.result_size < sizeof(*r)) {
		return error ? error : EINVAL;
	}
	in = kalloc_data(a.size, Z_WAITOK | Z_NOFAIL);
	r = kalloc_data(sizeof(*r), Z_WAITOK | Z_ZERO | Z_NOFAIL);
	error = copyin(CAST_USER_ADDR_T(a.requirement), in, a.size);
	if (error == 0) {
		r->code = LWCR_MISMATCH;
		p = proc_find_audit_token(a.token);
		if (p != PROC_NULL) {
			struct cs_blob *blob = csproc_get_blob(p), *trusted = pie_trust_proc_blob(p);
			t.cs_flags = (int64_t)proc_getcsflags(p);
			t.init = proc_getpid(p) == 1;
			if (blob != NULL) {
				t.signing_id = csblob_get_identity(blob);
				t.team = csblob_get_teamid(blob);
				t.cdhash = csblob_get_cdhash(blob);
				t.platform = csblob_get_code_directory(blob)->platform;
			}
			/* Apple's own ("platform") or none that is known */
			t.category = (t.cs_flags & CS_PLATFORM_BINARY) ? CS_VALIDATION_CATEGORY_PLATFORM : CS_VALIDATION_CATEGORY_NONE;
			t.caller_team = csproc_get_teamid(caller);
			if (trusted != NULL && csblob_get_der_entitlements(trusted, &der, &der_size) == 0 && der != NULL &&
			    der_size > sizeof(CS_GenericBlob)) {
				t.entitlements = (const uint8_t *)der + sizeof(CS_GenericBlob);
				t.entitlements_size = der_size - sizeof(CS_GenericBlob);
			}
			if (p->p_textvp != NULLVP) {
				VATTR_INIT(&va);
				VATTR_WANTED(&va, va_flags);
				t.system_volume = vnode_mount(p->p_textvp) != NULL && (vnode_mount(p->p_textvp)->mnt_flag & MNT_ROOTFS);
				t.sip = vnode_getattr(p->p_textvp, &va, vfs_context_current()) == 0 && VATTR_IS_SUPPORTED(&va, va_flags) &&
				    (va.va_flags & SF_RESTRICTED);
			}
			r->code = (uint32_t)pie_lwcr_check(&t, in, a.size, &why);
			if (r->code != LWCR_MATCH) {
				static uint32_t told;
				if (os_atomic_inc_orig(&told, relaxed) < 40) {
					printf("lwcr: %s asks about %s (pid %d): %s: %s\n", proc_best_name(caller), proc_best_name(p), proc_getpid(p),
					    r->code == LWCR_MISMATCH ? "no" : "not valid", why);
				}
			}
			proc_rele(p);
		}
		if (r->code != LWCR_MATCH) {
			scnprintf(r->reason, sizeof(r->reason), "Constraint not matched: %s", why);
		}
		error = copyout(r, CAST_USER_ADDR_T(a.result), sizeof(*r));
	}
	kfree_data(in, a.size);
	kfree_data(r, sizeof(*r));
	return error;
}
#endif
