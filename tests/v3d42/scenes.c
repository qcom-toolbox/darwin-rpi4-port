/* SPDX-License-Identifier: BSD-2-Clause
 * M14: pictures for the Pi's GPU, made on the PC. The graphics layer of ProjectMalum, changed for V3D 4.2, compiles
 * the shaders with Mesa's compiler and writes the command lists; this program turns them into a script for
 * userland/gpurun, which runs them on the Pi and prints the picture.
 *   scenes NAME BASE     the script for the scene, with all buffers in one block at the GPU address BASE
 * The block's real address is only known on the Pi. make.sh runs this twice with different bases: where the two
 * scripts differ, there is an address (relocate.py writes it as @A+offset).
 * Scenes: triangle (colours between the corners, on a cleared picture), depth (two triangles that cut each other, with
 * a depth buffer), texture (a texture with a different value in every pixel, magnified without smoothing). */
#include "mfv3d.h"
#include "mfv3d_offline.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "broadcom/common/v3d_device_info.h"
#include "broadcom/common/v3d_tiling.h"
#include "compiler/glsl_types.h"
#include "compiler/nir/nir.h"
#include "compiler/nir/nir_builder.h"
#include "pipe/p_state.h"

enum { W = 128, H = 128, TW = 32, TH = 32 };

static uint32_t base;
static struct mf_offline off;

static nir_shader *vertex(struct mf_device *dev, unsigned n)         /* position, and n components that are handed on */
{
	nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_VERTEX, mf_nir_options(dev), "vertex");
	nir_variable *at = nir_variable_create(b.shader, nir_var_shader_in, glsl_vec_type(3), "at");
	nir_variable *in = nir_variable_create(b.shader, nir_var_shader_in, glsl_vec_type(n), "in");
	nir_variable *position = nir_variable_create(b.shader, nir_var_shader_out, glsl_vec4_type(), "position");
	nir_variable *out = nir_variable_create(b.shader, nir_var_shader_out, glsl_vec_type(n), "out");
	at->data.location = VERT_ATTRIB_GENERIC0;
	in->data.location = VERT_ATTRIB_GENERIC1;
	position->data.location = VARYING_SLOT_POS;
	out->data.location = VARYING_SLOT_VAR0;
	nir_def *p = nir_load_var(&b, at);
	nir_store_var(&b, position, nir_vec4(&b, nir_channel(&b, p, 0), nir_channel(&b, p, 1), nir_channel(&b, p, 2), nir_imm_float(&b, 1)), 15);
	nir_store_var(&b, out, nir_load_var(&b, in), (1 << n) - 1);
	return b.shader;
}

static nir_shader *fragment(struct mf_device *dev, unsigned n)       /* 4: the colour; 2: where in the texture */
{
	nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT, mf_nir_options(dev), "fragment");
	nir_variable *in = nir_variable_create(b.shader, nir_var_shader_in, glsl_vec_type(n), "in");
	nir_variable *out = nir_variable_create(b.shader, nir_var_shader_out, glsl_vec4_type(), "colour");
	in->data.location = VARYING_SLOT_VAR0;
	in->data.interpolation = INTERP_MODE_SMOOTH;
	out->data.location = FRAG_RESULT_DATA0;
	nir_def *v = nir_load_var(&b, in);
	if (n == 2) {
		nir_tex_instr *t = nir_tex_instr_create(b.shader, 1);
		t->sampler_dim = GLSL_SAMPLER_DIM_2D;
		t->op = nir_texop_tex;
		t->dest_type = nir_type_float32;
		t->coord_components = 2;
		t->src[0] = nir_tex_src_for_ssa(nir_tex_src_coord, v);
		nir_def_init(&t->instr, &t->def, 4, 32);
		nir_builder_instr_insert(&b, &t->instr);
		v = &t->def;
	}
	nir_store_var(&b, out, v, 15);
	return b.shader;
}

/* Writes what is not zero in the buffers, 32 bytes a line. */
static void script(const struct mf_submit_cl *s, const struct mf_bo *picture)
{
	uint32_t end = off.next_va - base;
	printf("buffer A %u\n", (end + 16383) & ~16383u);
	for (uint32_t i = 0; i < off.bo_count; i++) {
		const struct mf_bo *o = off.bos[i];
		const uint8_t *m = o->map;
		if (!m || o == picture) continue;
		for (uint32_t at = 0; at < o->size; at += 32) {
			uint32_t n = o->size - at < 32 ? o->size - at : 32, any = 0;
			for (uint32_t k = 0; k < n; k++) any |= m[at + k];
			if (!any) continue;
			printf("bytes A %u", o->offset - base + at);
			for (uint32_t k = 0; k < n; k++) printf(" %02x", m[at + k]);
			printf("\n");
		}
	}
	uint32_t w[] = {s->bcl_start, s->bcl_end, s->rcl_start, s->rcl_end, s->qma, s->qms, s->qts};
	printf("render");
	for (int i = 0; i < 7; i++) printf(i == 5 ? " %u" : " %08x", w[i]);
	printf("\nprint A %u %u\n", picture->offset - base, W * H * 4);
}

int main(int argc, char **argv)
{
	if (argc != 3) return 2;
	const char *scene = argv[1];
	int textured = !strcmp(scene, "texture"), deep = !strcmp(scene, "depth");
	base = strtoul(argv[2], 0, 0);
	mf_offline_init(&off);
	off.next_va = base;
	off.core_ident0 = 0x04443356;                                /* read on the Pi: V3D 4.2.14, 2 slices of 4 QPUs */
	off.core_ident1 = 0x81001422;
	off.hub_ident3 = 0x00000e00;
	static struct mf_device dev;
	if (!mf_device_init(&dev, &mf_offline_ops, &off)) { fprintf(stderr, "no device\n"); return 1; }
	fprintf(stderr, "V3D %u.%u, %u QPUs, vpm %u\n", dev.devinfo->ver, dev.devinfo->rev, dev.devinfo->qpu_count, dev.devinfo->vpm_size);

	static const uint8_t parts[2] = {3, 4}, parts2[2] = {3, 2};
	static struct mf_render_pipeline p;
	unsigned n = textured ? 2 : 4;
	if (!mf_pipeline_compile(&dev, vertex(&dev, n), fragment(&dev, n), 2, textured ? parts2 : parts, false, false, &p, stderr)) return 1;
	if (getenv("DISASM")) { mf_shader_disasm(&dev, &p.cs, stderr); mf_shader_disasm(&dev, &p.vs, stderr); mf_shader_disasm(&dev, &p.fs, stderr); }

	static const float one[] = {
		-0.75f, -0.75f, 0.5f, 1, 0, 0, 1,    0.75f, -0.75f, 0.5f, 0, 1, 0, 1,    0, 0.75f, 0.5f, 0, 0, 1, 1,
	}, two[] = {                                                 /* red falls away to the right, green to the left */
		-0.75f, -0.75f, 0.1f, 1, 0, 0, 1,    0.75f, 0, 0.9f, 1, 0, 0, 1,    -0.75f, 0.75f, 0.1f, 1, 0, 0, 1,
		0.75f, -0.75f, 0.1f, 0, 1, 0, 1,    0.75f, 0.75f, 0.1f, 0, 1, 0, 1,    -0.75f, 0, 0.9f, 0, 1, 0, 1,
	}, square[] = {
		-1, 1, 0, 0, 0,    1, 1, 0, 1, 0,    -1, -1, 0, 0, 1,    1, 1, 0, 1, 0,    1, -1, 0, 1, 1,    -1, -1, 0, 0, 1,
	};
	const float *v = textured ? square : deep ? two : one;
	uint32_t vertices = textured || deep ? 6 : 3, bytes = vertices * (3 + n) * 4;
	struct mf_bo *corners = mf_bo_create(&dev, bytes, "vertices");
	memcpy(corners->map, v, bytes);

	struct mf_bo *picture = mf_bo_create(&dev, W * H * 4, "picture");
	struct mf_surface to, depth, texture;
	mf_surface_init_raster(&to, picture, 0, W, H, W * 4, MF_FORMAT_BGRA8_UNORM);

	static struct mf_job job;
	static const float grey[4] = {0.2f, 0.4f, 0.6f, 1};
	if (!mf_job_begin(&dev, &job, &to, MF_LOAD_CLEAR, grey)) return 1;
	if (deep) mf_job_set_zs(&job, NULL, MF_FORMAT_D32F, MF_LOAD_CLEAR, false, 1, 0);
	struct mf_draw d = {.pipeline = &p, .vb = {.bo = corners, .stride = (3 + n) * 4}, .attr_offsets = {0, 12},
	    .vertex_count = vertices, .vp_w = W, .vp_h = H};
	if (deep) { d.depth_enable = d.depth_write = true; d.depth_func = MF_COMPARE_LESS; }
	if (textured) {
		uint32_t texels = mf_surface_uif_size(TW, TH);
		struct mf_bo *t = mf_bo_create(&dev, texels, "texture");
		mf_surface_init_uif(&texture, t, 0, TW, TH, MF_FORMAT_BGRA8_UNORM);
		static uint32_t px[TW * TH];
		for (uint32_t y = 0; y < TH; y++) for (uint32_t x = 0; x < TW; x++) px[y * TW + x] = 0xff000000 | (x ^ y) << 19 | y << 11 | x << 3;
		struct pipe_box box = {.width = TW, .height = TH, .depth = 1};
		v3d_store_tiled_image(t->map, texture.stride, px, TW * 4,
		    texture.tiling == MF_TILING_UIF_XOR ? V3D_TILING_UIF_XOR : V3D_TILING_UIF_NO_XOR, 4, texture.padded_height_ub * 8, &box);
		d.textures[0] = (struct mf_texture_binding){.surface = &texture, .clamp_to_edge = true};
		d.num_textures = 1;
	}
	struct mf_submit_cl s;
	if (!mf_job_draw(&job, &d) || !mf_job_end(&job, &s)) { fprintf(stderr, "job refused\n"); return 1; }
	script(&s, picture);
	return 0;
}
