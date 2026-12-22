/* Part of the loader (included by loader.c, not compiled alone): persistent RAM boot/panic log layout and serialization. */
#ifndef HAKIOS_BOOT_RAMLOG_H
#define HAKIOS_BOOT_RAMLOG_H

#include "../../kernel/ramlog_layout.h"

static inline uint32_t
hk_ramlog_next_seq(uint32_t previous)
{
	return previous == 0xffffffffu ? 1 : previous + 1;
}

static inline void
hk_ramlog_init(void *region, uint32_t boot_seq, uint64_t boot_epoch)
{
	struct hakios_ramlog_header *h = (struct hakios_ramlog_header *)region;
	uint8_t *p = (uint8_t *)region;

	for (uint32_t i = 0; i < HK_RAMLOG_HEADER_SIZE; i++) {
		p[i] = 0;
	}
	h->magic = HK_RAMLOG_MAGIC;
	h->version = HK_RAMLOG_VERSION;
	h->flags = HK_RAMLOG_FLAG_ACTIVE;
	h->boot_seq = boot_seq;
	h->head_len = 0;
	h->ring_pos = 0;
	h->ring_len = 0;
	h->panic_len = 0;
	h->boot_epoch = boot_epoch;
	h->magic_end = HK_RAMLOG_MAGIC_END;
	h->header_crc = hk_ramlog_header_crc(h);
}

static inline void
hk_ramlog_append_bytes(void *region, const char *data, uint64_t len)
{
	for (uint64_t i = 0; i < len; i++) {
		hk_ramlog_putc(region, data[i]);
	}
}

static inline uint64_t
hk_ramlog_put_str(char *dst, uint64_t n, uint64_t cap, const char *s)
{
	while (*s != 0 && n + 1 < cap) {
		dst[n++] = *s++;
	}
	return n;
}

static inline uint64_t
hk_ramlog_put_u64(char *dst, uint64_t n, uint64_t cap, uint64_t v)
{
	char digits[24];
	int k = 0;

	do {
		digits[k++] = (char)('0' + (v % 10));
		v /= 10;
	} while (v != 0);
	while (k > 0 && n + 1 < cap) {
		dst[n++] = digits[--k];
	}
	return n;
}

static inline uint64_t
hk_ramlog_copy_bytes(char *dst, uint64_t n, uint64_t cap, const char *src, uint64_t len)
{
	if (n + 1 >= cap) {
		return n;
	}
	uint64_t room = cap - 1 - n;
	uint64_t take = len < room ? len : room;
	for (uint64_t i = 0; i < take; i++) {
		dst[n + i] = src[i];
	}
	return n + take;
}

static inline uint64_t
hk_ramlog_extract_log(const void *region, char *dst, uint64_t cap)
{
	const struct hakios_ramlog_header *h = (const struct hakios_ramlog_header *)region;
	uint32_t ring_size = h->version == 1 ? HK_RAMLOG_RING_SIZE - (HK_RAMLOG_SIZE - HK_RAMLOG_V1_SIZE) : HK_RAMLOG_RING_SIZE;
	const char *head = (const char *)region + HK_RAMLOG_HEADER_SIZE;
	const char *ring = head + HK_RAMLOG_HEAD_SIZE;
	const char *panic_buf = ring + ring_size;
	uint64_t n = 0;

	if (!hk_ramlog_header_valid_for(h, h->version == 1 ? 1 : HK_RAMLOG_VERSION, ring_size) || cap < 2) {
		if (cap > 0) {
			dst[0] = 0;
		}
		return 0;
	}
	n = hk_ramlog_put_str(dst, n, cap, "== PREVIOUS BOOT LOG (source=ramlog seq=");
	n = hk_ramlog_put_u64(dst, n, cap, h->boot_seq);
	n = hk_ramlog_put_str(dst, n, cap, " epoch=");
	n = hk_ramlog_put_u64(dst, n, cap, h->boot_epoch);
	n = hk_ramlog_put_str(dst, n, cap, " status=");
	if (h->flags & HK_RAMLOG_FLAG_PANIC) {
		n = hk_ramlog_put_str(dst, n, cap, "panic");
	} else if (h->flags & HK_RAMLOG_FLAG_CLEAN) {
		n = hk_ramlog_put_str(dst, n, cap, "clean");
	} else {
		n = hk_ramlog_put_str(dst, n, cap, "unclean");
	}
	n = hk_ramlog_put_str(dst, n, cap, ") ==\n");
	n = hk_ramlog_copy_bytes(dst, n, cap, head, h->head_len);
	if (h->flags & HK_RAMLOG_FLAG_WRAPPED) {
		n = hk_ramlog_put_str(dst, n, cap, "\n[... ramlog ring wrapped ...]\n");
		n = hk_ramlog_copy_bytes(dst, n, cap, ring + h->ring_pos, ring_size - h->ring_pos);
		n = hk_ramlog_copy_bytes(dst, n, cap, ring, h->ring_pos);
	} else if (h->ring_len > 0) {
		n = hk_ramlog_copy_bytes(dst, n, cap, ring, h->ring_len);
	}
	if (h->panic_len > 0) {
		n = hk_ramlog_put_str(dst, n, cap, "\n== PANIC LOG ==\n");
		n = hk_ramlog_copy_bytes(dst, n, cap, panic_buf, h->panic_len);
	}
	dst[n] = 0;
	return n;
}

static inline uint64_t
hk_ramlog_extract_panic(const void *region, char *dst, uint64_t cap)
{
	const struct hakios_ramlog_header *h = (const struct hakios_ramlog_header *)region;
	uint32_t ring_size = h->version == 1 ? HK_RAMLOG_RING_SIZE - (HK_RAMLOG_SIZE - HK_RAMLOG_V1_SIZE) : HK_RAMLOG_RING_SIZE;
	const char *panic_buf = (const char *)region + HK_RAMLOG_HEADER_SIZE + HK_RAMLOG_HEAD_SIZE + ring_size;
	uint64_t n = 0;

	if (!hk_ramlog_header_valid_for(h, h->version == 1 ? 1 : HK_RAMLOG_VERSION, ring_size) || h->panic_len == 0 || cap < 2) {
		if (cap > 0) {
			dst[0] = 0;
		}
		return 0;
	}
	n = hk_ramlog_copy_bytes(dst, n, cap, panic_buf, h->panic_len);
	dst[n] = 0;
	return n;
}

static inline uint64_t
hk_pram_extract_panic(const void *pram, uint64_t pram_size, char *dst, uint64_t cap)
{
	const uint8_t *p = (const uint8_t *)pram;
	uint32_t magic, off, len;
	uint64_t n = 0;

	if (pram == NULL || pram_size < 0x20 || cap < 2) {
		if (cap > 0) {
			dst[0] = 0;
		}
		return 0;
	}
	magic = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	if (magic != HK_EMBEDDED_PANIC_MAGIC) {
		dst[0] = 0;
		return 0;
	}
	off = (uint32_t)p[0x14] | ((uint32_t)p[0x15] << 8) | ((uint32_t)p[0x16] << 16) | ((uint32_t)p[0x17] << 24);
	len = (uint32_t)p[0x18] | ((uint32_t)p[0x19] << 8) | ((uint32_t)p[0x1a] << 16) | ((uint32_t)p[0x1b] << 24);
	if (off < 0x1c || off >= pram_size || len == 0 || len > pram_size - off) {
		dst[0] = 0;
		return 0;
	}
	n = hk_ramlog_copy_bytes(dst, n, cap, (const char *)(p + off), len);
	dst[n] = 0;
	return n;
}

#endif
