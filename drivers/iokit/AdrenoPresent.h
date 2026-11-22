/* Minimal linear RGBA8 bit-copy via the A6xx 2D engine. Both ends use the same
 * component order, so BGRA bytes are preserved too. Register/packet definitions:
 * Mesa 25.0.7 a6xx.xml, adreno_pm4.xml; sequence: render.cpp encodeBlit.
 * No shader, GMEM tiles, UBWC, scaling, blending or source overread. */
#pragma once
struct AdrenoPresentCommands {
	uint32_t words[256];
	uint32_t count = 0;
	static uint32_t parity(uint32_t v) {
		v ^= v >> 16; v ^= v >> 8; v ^= v >> 4;
		return (~0x6996u >> (v & 15)) & 1;
	}
	void cmd(uint32_t op, uint32_t n) {
		words[count++] = 0x70000000u | n | parity(n) << 15 | op << 16 | parity(op) << 23;
	}
	void reg(uint32_t r, uint32_t v) {
		words[count++] = 0x40000001u | parity(1) << 7 | r << 8 | parity(r) << 27;
		words[count++] = v;
	}
	void event(uint32_t v) { cmd(0x46, 1); words[count++] = v; }
	bool copy(uint64_t from, uint64_t to, uint64_t flush, uint32_t w, uint32_t h, uint32_t pitch) {
		count = 0;
		if (!w || !h || w > 16384 || h > 16384 || pitch < w * 4 || (pitch & 63) ||
		    (from & 63) || (to & 63) || (flush & 3) || pitch > 0x3fffc0) return false;
		cmd(0x63, 1); words[count++] = 0; /* CP_SET_MODE */
		event(25); event(24); event(0x31); /* CCU color/depth and UCHE invalidates */
		cmd(0x26, 0); /* CP_WAIT_FOR_IDLE */
		reg(0x8e07, 0x10000000); /* sysmem CCU */
		reg(0x8e04, 0x04100000); /* RB_DBG_ECO_CNTL, A640 */
		reg(0xb600, 0x8000); /* TPL1_DBG_ECO_CNTL, A640 */
		reg(0xae03, 0x420); /* SP_CHICKEN_BITS, A640 */
		const uint32_t br = (w - 1) | (h - 1) << 16;
		reg(0x80f0, 0); reg(0x80f1, br);
		reg(0x840a, 0); reg(0x840b, br);
		reg(0x8890, 0); reg(0x88d4, 0); reg(0xb4d1, 0); reg(0xb307, 0);
		reg(0x80a1, 0xc00000); reg(0x8800, 0xc00000); reg(0x88d3, 0);
		cmd(0x65, 1); words[count++] = 1; /* direct render */
		cmd(0x64, 1); words[count++] = 1; /* visibility override */
		reg(0x8c01, 0);
		reg(0x8c00, 0x10f03000); reg(0x8400, 0x10f03000); /* RGBA8, UNORM8, mask f */
		reg(0xacc0, 0xf180);
		reg(0x8401, 0); reg(0x8402, (w - 1) << 8);
		reg(0x8403, 0); reg(0x8404, (h - 1) << 8);
		reg(0x8405, 0); reg(0x8406, br);
		reg(0xb4c0, 0x500030); reg(0xb4c1, w | h << 15);
		reg(0xb4c2, (uint32_t)from); reg(0xb4c3, (uint32_t)(from >> 32)); reg(0xb4c4, (pitch >> 6) << 9);
		reg(0xb4ca, 0); reg(0xb4cb, 0); reg(0xb4cc, 0);
		reg(0x8c17, 48); reg(0x8c18, (uint32_t)to); reg(0x8c19, (uint32_t)(to >> 32)); reg(0x8c1a, pitch >> 6);
		reg(0x8c20, 0); reg(0x8c21, 0); reg(0x8c22, 0);
		cmd(0x2c, 1); words[count++] = 3; /* CP_BLIT SCALE, equal rectangles */
		cmd(0x46, 4); words[count++] = 29; /* CCU flush timestamp */
		words[count++] = (uint32_t)flush; words[count++] = (uint32_t)(flush >> 32); words[count++] = 1;
		/* CP_WAIT_REG_MEM: memory, ==, poll until color flush visible. */
		cmd(0x3c, 6); words[count++] = 0x13; words[count++] = (uint32_t)flush;
		words[count++] = (uint32_t)(flush >> 32); words[count++] = 1;
		words[count++] = 0xffffffff; words[count++] = 16;
		event(25); cmd(0x26, 0);
		return true; /* outer submit emits CACHE_FLUSH_TS and a unique fence */
	}
};
