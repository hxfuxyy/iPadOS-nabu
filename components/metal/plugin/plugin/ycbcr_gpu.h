#ifndef HAKIOS_METAL_YCBCR_GPU_H
#define HAKIOS_METAL_YCBCR_GPU_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "hakios-metal/hakios_metal.h"

struct hm_ycbcr_params {
	float m0[4];
	float m1[4];
	float m2[4];
	uint32_t max_cx;
	uint32_t max_cy;
	uint32_t pad[2];
};

static inline void
hm_ycbcr_fill_params(struct hm_ycbcr_params *p, int matrix, int full, unsigned format, unsigned cw, unsigned ch)
{
	memset(p, 0, sizeof(*p));
	p->max_cx = cw > 0 ? cw - 1 : 0;
	p->max_cy = ch > 0 ? ch - 1 : 0;
	if (format == 540) {
		p->m0[2] = 1.0f;
		p->m1[0] = 1.0f;
		p->m2[1] = 1.0f;
		return;
	}
	const float kr = matrix == 2 ? 0.2126f : 0.299f;
	const float kb = matrix == 2 ? 0.0722f : 0.114f;
	const float kg = 1.0f - kr - kb;
	const float ys = full ? 1.0f : 255.0f / 219.0f;
	const float cs = full ? 1.0f : 255.0f / 224.0f;
	const float yo = full ? 0.0f : 16.0f / 255.0f;
	const float co = 128.0f / 255.0f;
	const float rv = 2.0f * (1.0f - kr) * cs;
	const float bu = 2.0f * (1.0f - kb) * cs;
	const float gv = -2.0f * kr * (1.0f - kr) / kg * cs;
	const float gu = -2.0f * kb * (1.0f - kb) / kg * cs;

	p->m0[0] = ys;
	p->m0[1] = 0.0f;
	p->m0[2] = rv;
	p->m0[3] = -ys * yo - rv * co;

	p->m1[0] = ys;
	p->m1[1] = gu;
	p->m1[2] = gv;
	p->m1[3] = -ys * yo - gu * co - gv * co;

	p->m2[0] = ys;
	p->m2[1] = bu;
	p->m2[2] = 0.0f;
	p->m2[3] = -ys * yo - bu * co;
}

#include "ycbcr_bc.h"

static inline int
hm_ycbcr_gpu_draw(hakios_metal_cb *cb, hakios_metal_program *program, hakios_metal_texture *dst,
		  hakios_metal_texture *luma, hakios_metal_texture *chroma, hakios_metal_buffer *params)
{
	struct hakios_metal_render_pass pass;
	hakios_metal_buffer *fs_bufs[1] = { params };
	uint64_t fs_offs[1] = { 0 };
	hakios_metal_texture *fs_tex[2] = { luma, chroma };

	if (cb == NULL || program == NULL || dst == NULL || luma == NULL || chroma == NULL || params == NULL) {
		return -1;
	}
	memset(&pass, 0, sizeof(pass));
	pass.color0 = dst;
	pass.load_action = 0;
	pass.store_action = 1;
	return hakios_metal_cb_draw2(cb, program, &pass, NULL, NULL, 3, 0, 3, 1,
				     NULL, NULL, 0, fs_bufs, fs_offs, 1, fs_tex, 2, NULL, 0);
}

#endif
