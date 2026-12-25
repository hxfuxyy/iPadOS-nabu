/* A640 bring-up data and image validation. Register numbers are dwords.
 * Linux a6xx_catalog.c (a640_hwcg, a630_protect), a6xx_gpu.c and mdt_loader.c.
 * Kept separate so malformed private firmware can be tested on the host. */
#ifndef HAKIOS_ADRENO_A640_H
#define HAKIOS_ADRENO_A640_H
#include "mdt.h"

#define A640_LAST_STEP 21u
#define A640_ZAP_MEMORY 0x98f15000ull
#define A640_ZAP_SIZE 0x2000u
#define A640_ZAP_SEGMENTS 32u
#define A640_GMEM_IOVA 0x100000u

struct adreno_reg_value { uint32_t reg, value; };
static const struct adreno_reg_value a640_hwcg[] = {
	{ 0x0b0, 0x02222222 }, { 0x0b4, 0x02222220 }, { 0x0b8, 0x00000080 }, { 0x0bc, 0x0000f3cf },
	{ 0x0c0, 0x02222222 }, { 0x0c4, 0x22222222 }, { 0x0c8, 0x22222222 }, { 0x0cc, 0x00022222 },
	{ 0x0d0, 0x11111111 }, { 0x0d4, 0x11111111 }, { 0x0d8, 0x11111111 }, { 0x0dc, 0x00011111 },
	{ 0x0e0, 0x77777777 }, { 0x0e4, 0x77777777 }, { 0x0e8, 0x77777777 }, { 0x0ec, 0x00077777 },
	{ 0x0f0, 0x22222222 }, { 0x0f4, 0x01002222 }, { 0x0f8, 0x00002220 }, { 0x100, 0x00040f00 },
	{ 0x104, 0x05222022 }, { 0x105, 0x00005555 }, { 0x106, 0x00000011 }, { 0x107, 0x00445044 },
	{ 0x108, 0x04222222 }, { 0x111, 0x00002222 }, { 0x114, 0x00222222 }, { 0x117, 0x00000002 },
	{ 0x11b, 0x00002222 }, { 0x109, 0x00004000 }, { 0x112, 0x00002222 }, { 0x115, 0x00000200 },
	{ 0x11c, 0x00000000 }, { 0x10a, 0x00000000 }, { 0x113, 0x00000000 }, { 0x116, 0x04104004 },
	{ 0x11d, 0x00000000 }, { 0x120, 0x00000222 }, { 0x121, 0x00000111 }, { 0x122, 0x00000000 },
	{ 0x10b, 0x22222222 }, { 0x110, 0x00000004 }, { 0x10f, 0x00000002 }, { 0x533, 0x00000182 },
	{ 0x044, 0x00000000 }, { 0x042, 0x00000000 }, { 0x118, 0x00000222 }, { 0x119, 0x00000111 },
	{ 0x11a, 0x00000555 },
};
#define A640_RO(reg, len) (((uint32_t)(len) << 18) | (reg))
#define A640_NO(reg, len) (0x80000000u | A640_RO(reg, len))
static const uint32_t a630_protect[] = {
	A640_RO(0x00000, 0x04ff), A640_RO(0x00501, 0x0005), A640_RO(0x0050b, 0x02f4),
	A640_NO(0x0050e, 0), A640_NO(0x00510, 0), A640_NO(0x00534, 0),
	A640_NO(0x00800, 0x0082), A640_NO(0x008a0, 0x0008), A640_NO(0x008ab, 0x0024),
	A640_RO(0x008de, 0x00ae), A640_NO(0x00900, 0x004d), A640_NO(0x0098d, 0x0272),
	A640_NO(0x00e00, 1), A640_NO(0x00e03, 0x000c), A640_NO(0x03c00, 0x00c3),
	A640_RO(0x03cc4, 0x1fff), A640_NO(0x08630, 0x01cf), A640_NO(0x08e00, 0),
	A640_NO(0x08e08, 0), A640_NO(0x08e50, 0x001f), A640_NO(0x09624, 0x01db),
	A640_NO(0x09e70, 1), A640_NO(0x09e78, 0x0187), A640_NO(0x0a630, 0x01cf),
	A640_NO(0x0ae02, 0), A640_NO(0x0ae50, 0x032f), A640_NO(0x0b604, 0),
	A640_NO(0x0be02, 1), A640_NO(0x0be20, 0x17df), A640_NO(0x0f000, 0x0bff),
	A640_RO(0x0fc00, 0x1fff), A640_NO(0x11c00, 0),
};
#undef A640_RO
#undef A640_NO

/* Pick a free or exactly matching GPU stream slot; never steal the GMU or secure streams. */
static inline uint32_t
adreno_a640_core_match(const uint32_t *smr, const uint32_t *s2cr, uint32_t count, uint32_t gmu_match, uint32_t context)
{
	uint32_t match = ~0u, free_match = ~0u;
	for (uint32_t i = 0; i < count; i++) {
		if (!(smr[i] & (1u << 31))) {
			if (i != gmu_match && free_match == ~0u) { free_match = i; }
			continue;
		}
		uint32_t mask = smr[i] >> 16 & 0x7fff, sid = smr[i] & 0x7fff;
		if ((sid & ~(mask | 0x401u)) == 0) {
			if (sid != 0 || mask != 0x401 || match != ~0u || i == gmu_match) { return ~0u; }
			match = i;
		} else if (!(s2cr[i] & 0x30000) && (s2cr[i] & 0xff) == context) {
			return ~0u;
		}
	}
	return match == ~0u ? free_match : match;
}

struct a640_zap_layout {
	uint32_t count, span;
	uint64_t base;
	bool relocate;
};

static inline bool
adreno_a630_sqe_valid(const uint8_t *file, uint64_t size)
{
	uint32_t version, patch;
	if (file == NULL || size < 16 || size > 0x40000 || (size & 3)) { return false; }

	memcpy(&version, file + 4, 4);
	memcpy(&patch, file + 12, 4);
	return (version & 0xfff) >= 0x190 || ((version & 0xf) == 0xa && (patch & 0xf) >= 1);
}

/* Validate everything before PAS or reserved-memory access. Split files are checked by the caller. */
static inline bool
adreno_a640_zap_layout(const uint8_t *file, uint64_t size, uint64_t metadata_limit, struct a640_zap_layout *out)
{
	struct elf_segment s, other, hash;
	uint32_t phoff;
	uint64_t low = 1ull << 32, high = 0;
	struct a640_zap_layout l = { 0 };
	l.count = mdt_segment_count(file, size, A640_ZAP_SEGMENTS, metadata_limit);
	if (!l.count || file[5] != 1 || file[6] != 1 || file[40] != 52 || file[41] || file[42] != 32 || file[43]) { return false; }
	memcpy(&phoff, file + 28, 4);
	if (phoff != 52) { return false; }
	mdt_segment(file, 1, &hash);
	if (!MDT_HASH(hash.flags) || !mdt_header_whole(l.count, hash.file_size, size)) { return false; }
	for (uint32_t i = 0; i < l.count; i++) {
		mdt_segment(file, i, &s);
		if (!mdt_loaded(&s)) { continue; }
		uint64_t end = (uint64_t)s.paddr + s.memory_size;
		if (s.file_size > s.memory_size || end > (1ull << 32)) { return false; }
		if (s.paddr < low) { low = s.paddr; }
		if (end > high) { high = end; }
		l.relocate |= (s.flags & (1u << 27)) != 0;
		for (uint32_t j = 0; j < i; j++) {
			mdt_segment(file, j, &other);
			if (mdt_loaded(&other) && (uint64_t)s.paddr < (uint64_t)other.paddr + other.memory_size && other.paddr < end) { return false; }
		}
	}
	if (low >= high) { return false; }
	l.base = l.relocate ? low : A640_ZAP_MEMORY;
	high = (high + 4095) & ~4095ull;
	if (low < l.base || high <= l.base || high - l.base > A640_ZAP_SIZE) { return false; }
	l.span = (uint32_t)(high - l.base);
	*out = l;
	return true;
}

#define ADRENO_DCVS_WINDOW_NS       100000000ull
#define ADRENO_DCVS_UP_WINDOW_NS    16000000ull
#define ADRENO_DCVS_TARGET_PERCENT  60u
#define ADRENO_DCVS_FRAME_NS        4500000ull
#define ADRENO_DCVS_CALM_FRAME_NS   10000000ull
#define ADRENO_DCVS_DOWN_WINDOWS    3u

static inline uint32_t
adreno_dcvs_next_level(uint32_t current, uint32_t ceiling, const uint32_t *speeds_khz,
    uint64_t elapsed_ns, uint64_t busy_ticks, uint64_t peak_ticks, uint64_t frame_ns, uint32_t *down_windows, bool *reset_window)
{
	const uint64_t peak_ns = peak_ticks * 625 / 12;
	if (current > ceiling) {
		*down_windows = 0;
		*reset_window = true;
		return ceiling;
	}
	if (elapsed_ns < ADRENO_DCVS_WINDOW_NS) {
		const uint64_t work = (busy_ticks * 625 / 12) * speeds_khz[current];
		const uint64_t frame = peak_ns * speeds_khz[current];
		uint32_t level = current;
		while (level < ceiling && (frame > frame_ns * speeds_khz[level] ||
		    (elapsed_ns >= ADRENO_DCVS_UP_WINDOW_NS &&
		    work * 100 > ADRENO_DCVS_TARGET_PERCENT * elapsed_ns * speeds_khz[level]))) {
			level++;
		}
		*reset_window = level != current;
		if (*reset_window) {
			*down_windows = 0;
		}
		return level;
	}
	const uint64_t work = (busy_ticks * 625 / 12) * speeds_khz[current];
	const uint64_t frame = peak_ns * speeds_khz[current];
	uint32_t level = 1;
	while (level < ceiling && (work * 100 > ADRENO_DCVS_TARGET_PERCENT * elapsed_ns * speeds_khz[level] ||
	    frame > frame_ns * speeds_khz[level])) {
		level++;
	}
	*reset_window = true;
	if (level >= current) {
		*down_windows = 0;
		return level;
	}
	if (++(*down_windows) < ADRENO_DCVS_DOWN_WINDOWS) {
		return current;
	}
	*down_windows = 0;
	return current - 1;
}
#endif
