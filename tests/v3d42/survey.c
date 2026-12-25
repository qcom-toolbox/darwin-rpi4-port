/* SPDX-License-Identifier: BSD-2-Clause
 * M14, G6: do the shaders in a .metallib compile for the Pi 4's GPU? Runs on the PC: every function goes through
 * ProjectMalum's translator (AIR to NIR) and its pipelines, then through Mesa's compiler for V3D 4.2. No GPU, nothing drawn.
 *   survey FILE.metallib [NAME-PART]        SURVEY_JOBS=8 at a time, SURVEY_SECS=20 for each
 * One line for each function: kind, name, ok or the reason, size of the program. Function constants are left unset, so of a
 * shader that is specialised only the version with everything off is compiled.
 * The file is Apple's; so is what this prints about single functions: keep it out of the repository, only counts go in. */
#define MALUM_GRAPHICS_DIAGNOSTICS 0
#ifndef __APPLE__
#include <stdint.h>
#include <time.h>
static const char *getprogname(void) { return "survey"; }
static uint64_t
clock_gettime_nsec_np(clockid_t c)
{
	struct timespec t;
	clock_gettime(c, &t);
	return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
#endif
#include "mfcs.c"               /* its inner functions are used below */
#include "mfv3d_offline.h"
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>

/* The connection to XNU's kernel is not there on the PC, and nothing below gets as far as using it. */
#ifndef __APPLE__
const struct mf_backend_ops mf_iokit_ops;
bool mf_iokit_attach(struct mf_iokit *k, uint32_t c, FILE *l) { (void)k; (void)c; (void)l; return false; }
uint32_t mf_iokit_clean(uint32_t c, uint32_t h, uint32_t va, uint32_t n, enum mf_clean_caller w) { (void)c; (void)h; (void)va; (void)n; (void)w; return 1; }
bool mf_iokit_cleans_reads(void) { return false; }
void mf_iokit_set_cleaning(bool a, bool b) { (void)a; (void)b; }
void mf_iokit_describe_wait(const struct mf_iokit *k, char *b, size_t n) { (void)k; if (n) *b = 0; }
bool mf_iokit_finish_cl(struct mf_iokit *k, const struct mf_submit_cl *s, uint64_t q, bool p) { (void)k; (void)s; (void)q; (void)p; return false; }
uint64_t mf_iokit_submit_cl_async(struct mf_iokit *k, const struct mf_submit_cl *s, bool *p) { (void)k; (void)s; (void)p; return 0; }
uint64_t mf_iokit_submit_tfu_async(struct mf_iokit *k, const struct mf_submit_tfu *s) { (void)k; (void)s; return 0; }
bool mf_iokit_wait_seqno(struct mf_iokit *k, uint64_t q) { (void)k; (void)q; return false; }
#endif

static const uint8_t *file;
static uint64_t u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t be32(const uint8_t *p) { return __builtin_bswap32(u32(p)); }

struct function { const char *name; int type; const uint8_t *code; size_t size; };
static const char *kinds[] = {"vertex", "fragment", "kernel", "unqualified", "visible", "extern", "intersection", "mesh", "object"};

/* What a texture holds is not known here, so these are tried until one fits: RGBA16Float, RGBA8Uint, R32Uint, R32Float,
 * R16Uint, R8Unorm, Depth32Float. */
static const uint32_t formats[] = {115, 73, 53, 55, 23, 10, 252};
#define FORMATS (sizeof(formats) / sizeof(*formats))

/* Like rp_predict_key, but with something bound everywhere. */
static bool
key_for(struct mfrp_pipeline *p, uint32_t format, struct rp_key *key, char *err, size_t size)
{
	struct mfrp_stage_bindings *b = calloc(2, sizeof(*b));
	for (unsigned s = 0; s < 2; s++) {
		for (unsigned t = 0; t < MFCS_MAX_TEXTURES; t++) {
			b[s].textures[t].handle = 1;
			b[s].textures[t].pixel_format = format;
			b[s].textures[t].width = b[s].textures[t].height = 1;
			b[s].textures[t].pitch = 8;
			for (unsigned kind = 0; kind < 8; kind++) {              /* the first kind that the function takes */
				const char *want;
				if (t < 16 && tex_kind_ok((s ? &p->fs : &p->vs)->info.texture_dim[t], (uint8_t)kind, &want)) {
					b[s].textures[t].kind = (uint8_t)kind;
					b[s].textures[t].layers = 6;
					break;
				}
			}
		}
	}
	memset(key, 0, sizeof(*key));
	bool ok = rp_stage_key(p, &p->vs, &b[0], key->vertex.format, key->vertex.swizzle, key->vertex.sampler, "vertex", err, size) &&
	    rp_stage_key(p, &p->fs, &b[1], key->fs_tex, key->fs_swz, key->fs_smp, "fragment", err, size);
	rp_predict_prim(p, key);
	if (ok) {
		rp_canonical_key(p, key);
	}
	free(b);
	return ok;
}

static int
render(const struct function *f, const struct function *vertex, char *out, size_t size)
{
	struct mfrp_pipeline_desc d = {.vs_bitcode = vertex->code, .vs_size = vertex->size, .vs_name = vertex->name,
	    .rasterization_enabled = 1, .sample_count = 1, .topology_class = 3};
	if (f != vertex) {
		d.fs_bitcode = f->code; d.fs_size = f->size; d.fs_name = f->name;
	}
	for (unsigned i = 0; i < (getenv("SURVEY_TARGETS") ? 4 : 1); i++) {
		d.color[i].pixel_format = 80;                                  /* BGRA8Unorm */
		d.color[i].write_mask = 15;
	}
	char err[512] = "";
	struct mfrp_pipeline *p = mfrp_pipeline_create(&d, err, sizeof(err));
	if (!p) {                                                               /* with a description of vertices, then */
		d.has_vertex_desc = 1;
		for (unsigned i = 0; i < MFRP_MAX_ATTRS; i++) {
			d.attr[i].format = 31;                                  /* Float4 */
			d.attr[i].buffer = 30;
			d.attr[i].offset = i * 16;
		}
		d.layout[30].stride = 256;
		d.layout[30].step_function = 1;
		d.layout[30].step_rate = 1;
		char second[512] = "";
		p = mfrp_pipeline_create(&d, second, sizeof(second));
	}
	if (!p) {
		snprintf(out, size, "translate: %s", err);
		return 1;
	}
	struct rp_variant *v = NULL;
	for (unsigned i = 0; i < FORMATS && !v; i++) {
		struct rp_key key;
		char why[512] = "";
		if (key_for(p, formats[i], &key, why, sizeof(why))) {
			v = rp_get_variant(p, &key, why, sizeof(why));
		}
		if (!i) {
			memcpy(err, why, sizeof(err));
		}
	}
	if (!v) {
		snprintf(out, size, "compile: %s", err);
		return 1;
	}
	snprintf(out, size, "%u instructions, spills %u", f == vertex ? v->rp.vs.qpu_count : v->rp.fs.qpu_count,
	    v->rp.spill_size_per_thread);
	return 0;
}

static int
kernel(const struct function *f, char *out, size_t size)
{
	char err[512] = "";
	struct mfcs_pipeline *p = mfcs_pipeline_create(f->code, f->size, f->name, NULL, err, sizeof(err));
	if (!p) {
		snprintf(out, size, "translate: %s", err);
		return 1;
	}
	struct variant_key k;
	memset(&k, 0, sizeof(k));
	for (unsigned i = 0; i < 3; i++) {
		k.local[i] = k.whole[i] = i == 2 ? 1 : 8;
	}
	for (unsigned i = 0; i < MFCS_MAX_SAMPLERS; i++) {
		k.smp[i] = (struct sampler_key){.used = p->smp_mask >> i & 1, .normalized = p->smp_mask >> i & 1};
	}
	for (unsigned i = 0; i < p->info.inline_sampler_count && i < MF_AIR_MAX_INLINE_SAMPLERS; i++) {
		decode_inline_sampler(p->info.inline_sampler_bits[i], &k.smp[MFCS_MAX_SAMPLERS + i]);
	}
	for (unsigned n = 0; n < MFCS_MAX_TG_BUFFERS; n++) {
		k.tg_len[n] = p->info.tg_buffer_mask >> n & 1 ? 1024 : 0;
	}
	if (p->info.imageblock_pixel_bytes) {
		k.ib_w = k.ib_h = 16;
	}
	struct variant *v = NULL;
	for (unsigned f = 0; f < FORMATS && !v; f++) {
		for (unsigned t = 0; t < MFCS_MAX_TEXTURES; t++) {
			for (unsigned i = 0; (p->tex_read_mask | p->tex_write_mask | p->tex_query_mask) >> t & 1 && i < sizeof(k_formats) / sizeof(*k_formats); i++) {
				if (k_formats[i].mtl == formats[f]) {
					k.tex_fmt[t] = (uint8_t)(i + 1);
				}
			}
		}
		char why[512] = "";
		v = get_variant(p, &k, why, sizeof(why));
		if (!f) {
			memcpy(err, why, sizeof(err));
		}
	}
	if (!v) {
		snprintf(out, size, "compile: %s", err);
		return 1;
	}
	snprintf(out, size, "%u instructions", v->cp.cs.qpu_count);
	return 0;
}

int
main(int argc, char **argv)
{
	struct stat st;
	int fd = argc > 1 ? open(argv[1], O_RDONLY) : -1;
	if (fd < 0 || fstat(fd, &st) || (file = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0)) == MAP_FAILED) {
		return fprintf(stderr, "survey FILE.metallib [NAME-PART]\n"), 2;
	}
	const uint8_t *b = file;
	if (be32(b) == 0xcafebabe) {                                            /* several files in one: the one with AIR */
		uint32_t n = be32(b + 4);
		for (uint32_t i = 0; i < n; i++) {
			const uint8_t *part = file + be32(file + 8 + 20 * i + 8);
			if (!memcmp(part, "MTLB", 4)) {
				b = part;
				break;
			}
		}
	}
	if (memcmp(b, "MTLB", 4)) {
		return fprintf(stderr, "no AIR in %s\n", argv[1]), 2;
	}
	const uint8_t *list = b + u64(b + 0x18), *codes = b + u64(b + 0x48);
	uint32_t count = u32(list), n = 0;
	struct function *fs = calloc(count, sizeof(*fs));
	list += 4;
	for (uint32_t i = 0; i < count; i++, list += u32(list)) {
		struct function f = {.type = -1};
		for (const uint8_t *p = list + 4; p < list + u32(list) && memcmp(p, "ENDT", 4); p += 6 + (p[4] | p[5] << 8)) {
			const uint8_t *v = p + 6;
			if (!memcmp(p, "NAME", 4)) f.name = (const char *)v;
			else if (!memcmp(p, "TYPE", 4)) f.type = v[0];
			else if (!memcmp(p, "MDSZ", 4)) f.size = u64(v);
			else if (!memcmp(p, "OFFT", 4)) f.code = codes + u64(v + 16);
		}
		if (f.name && f.code) {
			fs[n++] = f;
		}
	}
	static struct mf_offline off;
	mf_offline_init(&off);
#if V3D_VERSION == 42                                                           /* else the Pi 5's, for comparison */
	off.core_ident0 = 0x04443356;
	off.core_ident1 = 0x81001422;
	off.hub_ident3 = 0x00000e00;
#endif
	if (!mfcs_init_backend(&mf_offline_ops, &off)) {
		return fprintf(stderr, "no device\n"), 2;
	}
	const struct function *vertex = NULL;                                   /* for the fragment functions: a small one */
	for (uint32_t i = 0; i < n; i++) {
		char out[600];
		if (fs[i].type == 0 && (!vertex || fs[i].size < vertex->size) && !render(&fs[i], &fs[i], out, sizeof(out))) {
			vertex = &fs[i];
		}
	}
	fprintf(stderr, "%s: %u functions, vertex function %s\n", argv[1], n, vertex ? vertex->name : "none");
	unsigned jobs = getenv("SURVEY_JOBS") ? (unsigned)atoi(getenv("SURVEY_JOBS")) : 8, running = 0;
	unsigned secs = getenv("SURVEY_SECS") ? (unsigned)atoi(getenv("SURVEY_SECS")) : 20;
	pid_t *pids = calloc(n, sizeof(*pids));
	for (uint32_t i = 0; i < n || running;) {
		if (i < n && running < jobs) {
			const struct function *f = &fs[i];
			if ((argc > 2 && !strstr(f->name, argv[2])) || f->type < 0 || f->type > 2 || (f->type == 1 && !vertex)) {
				i++;
				continue;
			}
			fflush(stdout);
			if (!(pids[i] = fork())) {                              /* Mesa ends the program when it meets what it does not know */
				alarm(secs);
				char out[600];
				if (!getenv("SURVEY_LOUD")) dup2(open("/dev/null", O_WRONLY), 2);
				int bad = f->type == 2 ? kernel(f, out, sizeof(out)) : render(f, f->type ? vertex : f, out, sizeof(out));
				for (char *c = out; *c; c++) if (*c == '\n') *c = ' ';
				char line[900];
				int len = snprintf(line, sizeof(line), "%s\t%s\t%s\t%s\n", kinds[f->type], f->name, bad ? "NO" : "ok", out);
				if (write(1, line, (size_t)len) != len) _exit(3);
				_exit(0);
			}
			i++;
			running++;
			continue;
		}
		int status;
		pid_t pid = wait(&status);
		running--;
		for (uint32_t k = 0; k < n; k++) {
			if (pids[k] == pid && WIFSIGNALED(status)) {
				printf("%s\t%s\tNO\tended by signal %d%s\n", kinds[fs[k].type], fs[k].name, WTERMSIG(status),
				    WTERMSIG(status) == SIGALRM ? " (time)" : "");
				fflush(stdout);
			}
		}
	}
	return 0;
}
