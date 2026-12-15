#ifndef HAKIOS_REFIND_CORE_H
#define HAKIOS_REFIND_CORE_H

#include <stdint.h>
#include <stddef.h>

#define HAKIOS_XNUP_MAGIC          0x50554E58U
#define HAKIOS_DEFAULT_PAYLOAD_PA  0xF0000000ULL
#define HAKIOS_PREFERRED_PAYLOAD   0xA4000000ULL
#define HAKIOS_PAYLOAD_WINDOW_SIZE 0x04000000ULL
#define HAKIOS_CMDLINE_MAX         1023U

static inline void
hakios_mem_zero(void *dst, size_t n)
{
	volatile uint8_t *p = (volatile uint8_t *)dst;
	while (n >= 8) {
		*(volatile uint64_t *)p = 0;
		p += 8;
		n -= 8;
	}
	while (n--) {
		*p++ = 0;
	}
}

static inline void
hakios_mem_copy(void *dst, const void *src, size_t n)
{
	uint8_t *d = (uint8_t *)dst;
	const uint8_t *s = (const uint8_t *)src;
	while (n >= 8) {
		*(uint64_t *)d = *(const uint64_t *)s;
		d += 8;
		s += 8;
		n -= 8;
	}
	while (n--) {
		*d++ = *s++;
	}
}

static inline uint16_t
hakios_rd16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t
hakios_rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t
hakios_rd64(const uint8_t *p)
{
	return (uint64_t)hakios_rd32(p) | ((uint64_t)hakios_rd32(p + 4) << 32);
}

static inline void
hakios_wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffU);
	p[1] = (uint8_t)((v >> 8) & 0xffU);
	p[2] = (uint8_t)((v >> 16) & 0xffU);
	p[3] = (uint8_t)((v >> 24) & 0xffU);
}

static inline void
hakios_wr64(uint8_t *p, uint64_t v)
{
	hakios_wr32(p, (uint32_t)(v & 0xffffffffULL));
	hakios_wr32(p + 4, (uint32_t)(v >> 32));
}

static inline int
hakios_name_eq16(const uint8_t *name16, const char *lit)
{
	for (size_t i = 0; i < 16; i++) {
		uint8_t c = (uint8_t)lit[i];
		if (name16[i] != c) {
			return 0;
		}
		if (c == 0) {
			return 1;
		}
	}
	return lit[16] == 0;
}

static inline int
hakios_xnup_validate(const uint8_t *buf, size_t file_size, uint32_t *out_body_size)
{
	if (!buf || file_size < 32) {
		return 0;
	}
	uint32_t magic = hakios_rd32(buf);
	uint32_t body_size = hakios_rd32(buf + 4);
	if (magic != HAKIOS_XNUP_MAGIC || body_size < 24 || (size_t)body_size > file_size - 8) {
		return 0;
	}
	if (out_body_size) {
		*out_body_size = body_size;
	}
	return 1;
}

static inline int
hakios_xnup_find_entry(const uint8_t *buf, size_t file_size, const char *name,
                       size_t *out_data_off, uint32_t *out_size)
{
	uint32_t body_size = 0;
	if (!hakios_xnup_validate(buf, file_size, &body_size)) {
		return 0;
	}
	size_t pos = 8;
	size_t limit = 8 + (size_t)body_size;
	while (pos + 24 <= limit) {
		const uint8_t *ename = buf + pos;
		if (ename[0] == 0) {
			break;
		}
		uint32_t esz = hakios_rd32(buf + pos + 16);
		size_t data_off = pos + 24;
		if ((size_t)esz > limit - data_off) {
			return 0;
		}
		if (hakios_name_eq16(ename, name)) {
			if (out_data_off) {
				*out_data_off = data_off;
			}
			if (out_size) {
				*out_size = esz;
			}
			return 1;
		}
		size_t aligned = ((size_t)esz + 15U) & ~(size_t)15U;
		if (aligned > limit - data_off) {
			return 0;
		}
		pos = data_off + aligned;
	}
	return 0;
}

static inline size_t
hakios_normalize_cmdline(const uint8_t *raw, size_t raw_len, uint8_t *out, size_t out_cap)
{
	if (!raw || !out || out_cap == 0) {
		return 0;
	}
	size_t w = 0;
	int need_space = 0;
	for (size_t i = 0; i < raw_len; i++) {
		uint8_t c = raw[i];
		if (c == 0) {
			break;
		}
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			if (w > 0) {
				need_space = 1;
			}
			continue;
		}
		if (need_space) {
			if (w + 1 >= out_cap) {
				break;
			}
			out[w++] = ' ';
			need_space = 0;
		}
		if (w + 1 >= out_cap) {
			break;
		}
		out[w++] = c;
	}
	out[w] = 0;
	return w;
}

static inline int
hakios_xnup_apply_cmdline(uint8_t *buf, size_t window_cap, const uint8_t *raw, size_t raw_len)
{
	uint32_t body_size = 0;
	if (!hakios_xnup_validate(buf, window_cap, &body_size)) {
		return 0;
	}
	uint8_t norm[HAKIOS_CMDLINE_MAX + 1];
	size_t nlen = hakios_normalize_cmdline(raw, raw_len, norm, sizeof(norm));
	if (nlen == 0) {
		return 0;
	}

	size_t pos = 8;
	size_t limit = 8 + (size_t)body_size;
	size_t last_cmd_off = 0;
	uint32_t last_cmd_sz = 0;
	while (pos + 24 <= limit) {
		const uint8_t *ename = buf + pos;
		if (ename[0] == 0) {
			break;
		}
		uint32_t esz = hakios_rd32(buf + pos + 16);
		size_t data_off = pos + 24;
		if ((size_t)esz > limit - data_off) {
			return 0;
		}
		if (hakios_name_eq16(ename, "cmdline")) {
			last_cmd_off = data_off;
			last_cmd_sz = esz;
		}
		size_t aligned = ((size_t)esz + 15U) & ~(size_t)15U;
		if (aligned > limit - data_off) {
			return 0;
		}
		pos = data_off + aligned;
	}

	if (last_cmd_off != 0 && nlen < (size_t)last_cmd_sz) {
		hakios_mem_zero(buf + last_cmd_off, last_cmd_sz);
		hakios_mem_copy(buf + last_cmd_off, norm, nlen);
		return 1;
	}

	size_t data_sz = nlen + 1;
	size_t aligned = (data_sz + 15U) & ~(size_t)15U;
	if (pos > window_cap || 24U + aligned + 24U > window_cap - pos) {
		return 0;
	}
	hakios_mem_zero(buf + pos, 24U + aligned + 24U);
	hakios_mem_copy(buf + pos, "cmdline", 7);
	hakios_wr32(buf + pos + 16, (uint32_t)data_sz);
	hakios_wr32(buf + pos + 20, 0);
	hakios_mem_copy(buf + pos + 24, norm, data_sz);
	size_t new_body = (pos + 24U + aligned + 24U) - 8U;
	hakios_wr32(buf + 4, (uint32_t)new_body);
	return 1;
}

static inline uint32_t
hakios_pe_checksum(const uint8_t *buf, size_t len, size_t chk_off)
{
	uint64_t sum = 0;
	for (size_t i = 0; i < len; i += 2) {
		if (i == chk_off || i == chk_off + 2) {
			continue;
		}
		uint16_t word = (uint16_t)buf[i] | ((i + 1 < len) ? ((uint16_t)buf[i + 1] << 8) : 0);
		sum += word;
		sum = (sum & 0xffffULL) + (sum >> 16);
	}
	sum = (sum & 0xffffULL) + (sum >> 16);
	return (uint32_t)(sum + len);
}

static inline int
hakios_pe_patch_payload_at(uint8_t *pe, size_t pe_size, uint64_t new_payload_pa)
{
	if (!pe || pe_size < 0x100 || pe[0] != 'M' || pe[1] != 'Z') {
		return 0;
	}
	if (new_payload_pa == 0 || new_payload_pa == HAKIOS_DEFAULT_PAYLOAD_PA) {
		return 0;
	}
	uint32_t pe_off = hakios_rd32(pe + 0x3c);
	if (pe_off > pe_size - 24 || pe[pe_off] != 'P' || pe[pe_off + 1] != 'E' ||
	    pe[pe_off + 2] != 0 || pe[pe_off + 3] != 0) {
		return 0;
	}
	uint16_t nsec = hakios_rd16(pe + pe_off + 6);
	uint16_t opt_sz = hakios_rd16(pe + pe_off + 20);
	if (opt_sz < 68 || (size_t)pe_off + 24U + (size_t)opt_sz > pe_size) {
		return 0;
	}
	if (hakios_rd16(pe + pe_off + 24) != 0x020BU) {
		return 0;
	}
	size_t chksum_off = (size_t)pe_off + 24U + 64U;
	size_t sec_off = (size_t)pe_off + 24U + (size_t)opt_sz;

	size_t data_off = 0;
	size_t data_sz = 0;
	for (uint16_t si = 0; si < nsec && sec_off + 40U <= pe_size; si++, sec_off += 40U) {
		if (pe[sec_off + 0] == '.' && pe[sec_off + 1] == 'd' &&
		    pe[sec_off + 2] == 'a' && pe[sec_off + 3] == 't' &&
		    pe[sec_off + 4] == 'a' && pe[sec_off + 5] == 0) {
			data_sz = hakios_rd32(pe + sec_off + 16);
			data_off = hakios_rd32(pe + sec_off + 20);
			break;
		}
	}
	if (data_off == 0 || data_sz < 8 || data_off > pe_size || data_sz > pe_size - data_off) {
		return 0;
	}

	size_t found_off = 0;
	unsigned matches = 0;
	for (size_t off = 0; off + 8 <= data_sz; off += 8) {
		if (hakios_rd64(pe + data_off + off) == HAKIOS_DEFAULT_PAYLOAD_PA) {
			found_off = data_off + off;
			matches++;
		}
	}
	if (matches != 1) {
		return 0;
	}

	hakios_wr64(pe + found_off, new_payload_pa);
	hakios_wr32(pe + chksum_off, 0);
	hakios_wr32(pe + chksum_off, hakios_pe_checksum(pe, pe_size, chksum_off));
	return 1;
}

static inline size_t
hakios_dir_from_device_path(const uint8_t *dp, size_t max_bytes, uint16_t *out, size_t out_chars)
{
	if (!dp || !out || out_chars < 2) {
		return 0;
	}
	size_t pos = 0;
	size_t w = 0;
	while (pos + 4 <= max_bytes) {
		uint8_t type = dp[pos];
		uint8_t subtype = dp[pos + 1];
		uint16_t len = hakios_rd16(dp + pos + 2);
		if (type == 0x7f && subtype == 0xff) {
			break;
		}
		if (len < 4 || len > max_bytes - pos) {
			break;
		}
		if (type == 4 && subtype == 4 && len > 4) {
			size_t nchars = (size_t)(len - 4) / 2U;
			const uint8_t *s = dp + pos + 4;
			if (w > 0 && out[w - 1] != '\\') {
				uint16_t first = hakios_rd16(s);
				if (first != 0 && first != '\\' && first != '/') {
					if (w + 1 >= out_chars) {
						return 0;
					}
					out[w++] = '\\';
				}
			}
			for (size_t i = 0; i < nchars; i++) {
				uint16_t ch = hakios_rd16(s + i * 2U);
				if (ch == 0) {
					break;
				}
				if (ch == '/') {
					ch = '\\';
				}
				if (w + 1 >= out_chars) {
					return 0;
				}
				out[w++] = ch;
			}
		}
		pos += len;
	}
	if (w == 0) {
		return 0;
	}
	size_t last_sep = w;
	for (size_t i = w; i > 0; i--) {
		if (out[i - 1] == '\\') {
			last_sep = i;
			break;
		}
	}
	if (last_sep == w) {
		out[0] = '\\';
		out[1] = 0;
		return 1;
	}
	out[last_sep] = 0;
	return last_sep;
}

static inline size_t
hakios_join_path16(const uint16_t *dir, const uint16_t *leaf, uint16_t *out, size_t out_chars)
{
	if (!dir || !leaf || !out || out_chars < 2) {
		return 0;
	}
	size_t w = 0;
	for (size_t i = 0; dir[i] != 0; i++) {
		if (w + 1 >= out_chars) {
			return 0;
		}
		out[w++] = dir[i];
	}
	if (w > 0 && out[w - 1] != '\\') {
		if (w + 1 >= out_chars) {
			return 0;
		}
		out[w++] = '\\';
	}
	for (size_t i = 0; leaf[i] != 0; i++) {
		if (w + 1 >= out_chars) {
			return 0;
		}
		out[w++] = leaf[i];
	}
	out[w] = 0;
	return w;
}

#endif
