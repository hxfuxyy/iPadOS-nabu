#ifndef HAKIOS_VENUS_ENC_UTIL_H
#define HAKIOS_VENUS_ENC_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct venus_annexb_scan {
	const uint8_t *sps;
	size_t sps_len;
	const uint8_t *pps;
	size_t pps_len;
	size_t avcc_bytes;
	bool has_idr;
	bool has_vcl;
};

static inline size_t
venus_find_annexb_start_code(const uint8_t *buf, size_t len, size_t from, size_t *sc_len)
{
	for (size_t i = from; i + 2 < len; i++) {
		if (buf[i] == 0 && buf[i + 1] == 0) {
			if (buf[i + 2] == 1) {
				*sc_len = 3;
				return i;
			}
			if (i + 3 < len && buf[i + 2] == 0 && buf[i + 3] == 1) {
				*sc_len = 4;
				return i;
			}
		}
	}
	*sc_len = 0;
	return len;
}

static inline void
venus_annexb_scan_nals(const uint8_t *annexb, size_t len, struct venus_annexb_scan *out)
{
	memset(out, 0, sizeof(*out));
	if (!annexb || !len) {
		return;
	}
	size_t sc_len = 0;
	size_t pos = venus_find_annexb_start_code(annexb, len, 0, &sc_len);
	while (pos < len) {
		size_t nal_start = pos + sc_len;
		size_t next_sc = 0;
		size_t next_pos = venus_find_annexb_start_code(annexb, len, nal_start, &next_sc);
		size_t nal_len = next_pos - nal_start;
		while (nal_len > 0 && annexb[nal_start + nal_len - 1] == 0) {
			nal_len--;
		}
		if (nal_len > 0) {
			uint8_t nal_type = annexb[nal_start] & 0x1fu;
			if (nal_type == 7) {
				out->sps = annexb + nal_start;
				out->sps_len = nal_len;
			} else if (nal_type == 8) {
				out->pps = annexb + nal_start;
				out->pps_len = nal_len;
			} else {
				if (nal_type >= 1 && nal_type <= 5) {
					out->has_vcl = true;
				}
				if (nal_type == 5) {
					out->has_idr = true;
				}
				out->avcc_bytes += 4 + nal_len;
			}
		}
		pos = next_pos;
		sc_len = next_sc;
	}
}

static inline bool
venus_annexb_to_avcc(const uint8_t *annexb, size_t len, uint8_t *dst, size_t dst_cap, size_t *written)
{
	if (written) {
		*written = 0;
	}
	if (!annexb || !len || !dst) {
		return false;
	}
	size_t out_off = 0;
	size_t sc_len = 0;
	size_t pos = venus_find_annexb_start_code(annexb, len, 0, &sc_len);
	while (pos < len) {
		size_t nal_start = pos + sc_len;
		size_t next_sc = 0;
		size_t next_pos = venus_find_annexb_start_code(annexb, len, nal_start, &next_sc);
		size_t nal_len = next_pos - nal_start;
		while (nal_len > 0 && annexb[nal_start + nal_len - 1] == 0) {
			nal_len--;
		}
		if (nal_len > 0) {
			uint8_t nal_type = annexb[nal_start] & 0x1fu;
			if (nal_type != 7 && nal_type != 8) {
				if (dst_cap - out_off < 4 || nal_len > dst_cap - out_off - 4) {
					return false;
				}
				uint32_t n = (uint32_t)nal_len;
				dst[out_off + 0] = (uint8_t)(n >> 24);
				dst[out_off + 1] = (uint8_t)(n >> 16);
				dst[out_off + 2] = (uint8_t)(n >> 8);
				dst[out_off + 3] = (uint8_t)n;
				memcpy(dst + out_off + 4, annexb + nal_start, nal_len);
				out_off += 4 + nal_len;
			}
		}
		pos = next_pos;
		sc_len = next_sc;
	}
	if (written) {
		*written = out_off;
	}
	return true;
}

static inline bool
venus_pack_nv12(const uint8_t *src_y, size_t src_y_stride, const uint8_t *src_uv, size_t src_uv_stride,
    uint32_t width, uint32_t height, uint32_t dst_stride, uint32_t dst_scanlines,
    uint8_t *dst, size_t dst_cap)
{
	if (!src_y || !src_uv || !dst || !width || !height || !dst_stride || !dst_scanlines ||
	    dst_stride < width || dst_scanlines < height) {
		return false;
	}
	size_t uv_row_bytes = ((size_t)width + 1u) & ~(size_t)1u;
	size_t uv_rows = ((size_t)height + 1u) / 2u;
	size_t uv_scanlines = (uv_rows + 15u) & ~(size_t)15u;
	if (src_y_stride < width || src_uv_stride < uv_row_bytes || dst_stride < uv_row_bytes) {
		return false;
	}
	size_t y_plane = (size_t)dst_stride * (size_t)dst_scanlines;
	size_t uv_plane = (size_t)dst_stride * uv_scanlines;
	if (y_plane / dst_stride != dst_scanlines || uv_plane / dst_stride != uv_scanlines ||
	    y_plane > dst_cap || uv_plane > dst_cap - y_plane) {
		return false;
	}
	size_t y_pad = (size_t)dst_stride - (size_t)width;
	for (uint32_t y = 0; y < height; y++) {
		uint8_t *row = dst + (size_t)y * dst_stride;
		memcpy(row, src_y + (size_t)y * src_y_stride, width);
		if (y_pad) {
			memset(row + width, 0, y_pad);
		}
	}
	if (dst_scanlines > height) {
		memset(dst + (size_t)height * dst_stride, 0,
		    (size_t)(dst_scanlines - height) * dst_stride);
	}
	uint8_t *dst_uv = dst + y_plane;
	size_t uv_pad = (size_t)dst_stride - uv_row_bytes;
	for (size_t y = 0; y < uv_rows; y++) {
		uint8_t *row = dst_uv + y * dst_stride;
		memcpy(row, src_uv + y * src_uv_stride, uv_row_bytes);
		if (uv_pad) {
			memset(row + uv_row_bytes, 0x80, uv_pad);
		}
	}
	if (uv_scanlines > uv_rows) {
		memset(dst_uv + uv_rows * dst_stride, 0x80, (uv_scanlines - uv_rows) * dst_stride);
	}
	return true;
}

static inline uint32_t
venus_h264_profile_from_level_name(const char *name)
{
	if (!name || strncmp(name, "H264_", 5) != 0) {
		return 0;
	}
	const char *p = name + 5;
	if (strncmp(p, "Baseline_", 9) == 0 || strncmp(p, "ConstrainedBaseline_", 20) == 0) {
		return 1;
	}
	if (strncmp(p, "Main_", 5) == 0 || strncmp(p, "Extended_", 9) == 0) {
		return 2;
	}
	if (strncmp(p, "High_", 5) == 0 || strncmp(p, "ConstrainedHigh_", 16) == 0) {
		return 3;
	}
	return 0;
}

#endif
