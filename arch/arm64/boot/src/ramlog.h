/* Part of the loader (included by loader.c, not compiled alone): persistent RAM boot/panic log layout and serialization. */
#ifndef HAKIOS_BOOT_RAMLOG_H
#define HAKIOS_BOOT_RAMLOG_H

#define HK_RAMLOG_MAGIC         0x474f4c524b48414bULL
#define HK_RAMLOG_MAGIC_END     0x444e454c4b48414bULL
#define HK_RAMLOG_VERSION       1u
#define HK_RAMLOG_SIZE          0x200000u
#define HK_RAMLOG_HEADER_SIZE   0x1000u
#define HK_RAMLOG_HEAD_SIZE     (256u * 1024u)
#define HK_RAMLOG_PANIC_SIZE    (64u * 1024u)
#define HK_RAMLOG_RING_SIZE     (HK_RAMLOG_SIZE - HK_RAMLOG_HEADER_SIZE - HK_RAMLOG_HEAD_SIZE - HK_RAMLOG_PANIC_SIZE)

#define HK_RAMLOG_FLAG_WRAPPED  (1u << 0)
#define HK_RAMLOG_FLAG_PANIC    (1u << 1)
#define HK_RAMLOG_FLAG_CLEAN    (1u << 2)
#define HK_RAMLOG_FLAG_ACTIVE   (1u << 3)

#define HK_EMBEDDED_PANIC_MAGIC 0x46554e4bu

struct hakios_ramlog_header {
	uint64_t magic;
	uint32_t version;
	uint32_t flags;
	uint32_t boot_seq;
	uint32_t head_len;
	uint32_t ring_pos;
	uint32_t ring_len;
	uint32_t panic_len;
	uint32_t header_crc;
	uint64_t boot_epoch;
	uint64_t magic_end;
};

static inline uint32_t
hk_ramlog_crc32(const void *data, uint64_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	uint32_t c = 0xffffffffu;

	for (uint64_t i = 0; i < len; i++) {
		c ^= p[i];
		for (int b = 0; b < 8; b++) {
			c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
		}
	}
	return ~c;
}

static inline uint32_t
hk_ramlog_header_crc(const struct hakios_ramlog_header *h)
{
	uint64_t fixed[4] = {
		h->magic,
		((uint64_t)h->boot_seq << 32) | (uint64_t)h->version,
		h->boot_epoch,
		h->magic_end,
	};
	return hk_ramlog_crc32(fixed, sizeof(fixed));
}

static inline int
hk_ramlog_valid(const struct hakios_ramlog_header *h)
{
	if (h == NULL) {
		return 0;
	}
	if (h->magic != HK_RAMLOG_MAGIC || h->magic_end != HK_RAMLOG_MAGIC_END || h->version != HK_RAMLOG_VERSION) {
		return 0;
	}
	if (h->header_crc != hk_ramlog_header_crc(h)) {
		return 0;
	}
	if (h->head_len > HK_RAMLOG_HEAD_SIZE || h->ring_pos >= HK_RAMLOG_RING_SIZE ||
	    h->ring_len > HK_RAMLOG_RING_SIZE || h->panic_len > HK_RAMLOG_PANIC_SIZE) {
		return 0;
	}
	if (h->head_len == 0 && h->ring_len == 0 && h->panic_len == 0) {
		return 0;
	}
	return 1;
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
hk_ramlog_putc(void *region, char c)
{
	struct hakios_ramlog_header *h = (struct hakios_ramlog_header *)region;
	char *head = (char *)region + HK_RAMLOG_HEADER_SIZE;
	char *ring = head + HK_RAMLOG_HEAD_SIZE;

	if (c == '\r') {
		return;
	}
	if (h->head_len < HK_RAMLOG_HEAD_SIZE) {
		head[h->head_len++] = c;
		return;
	}
	ring[h->ring_pos++] = c;
	if (h->ring_pos == HK_RAMLOG_RING_SIZE) {
		h->ring_pos = 0;
		h->flags |= HK_RAMLOG_FLAG_WRAPPED;
	}
	if (h->flags & HK_RAMLOG_FLAG_WRAPPED) {
		h->ring_len = HK_RAMLOG_RING_SIZE;
	} else {
		h->ring_len = h->ring_pos;
	}
}

static inline void
hk_ramlog_append_bytes(void *region, const char *data, uint64_t len)
{
	for (uint64_t i = 0; i < len; i++) {
		hk_ramlog_putc(region, data[i]);
	}
}

static inline void
hk_ramlog_record_panic(void *region, const char *data, uint64_t len)
{
	struct hakios_ramlog_header *h = (struct hakios_ramlog_header *)region;
	char *panic_buf = (char *)region + HK_RAMLOG_HEADER_SIZE + HK_RAMLOG_HEAD_SIZE + HK_RAMLOG_RING_SIZE;
	uint32_t take = len > HK_RAMLOG_PANIC_SIZE ? HK_RAMLOG_PANIC_SIZE : (uint32_t)len;

	for (uint32_t i = 0; i < take; i++) {
		panic_buf[i] = data[i];
	}
	h->panic_len = take;
	h->flags |= HK_RAMLOG_FLAG_PANIC;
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
	const char *head = (const char *)region + HK_RAMLOG_HEADER_SIZE;
	const char *ring = head + HK_RAMLOG_HEAD_SIZE;
	const char *panic_buf = ring + HK_RAMLOG_RING_SIZE;
	uint64_t n = 0;

	if (!hk_ramlog_valid(h) || cap < 2) {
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
		n = hk_ramlog_copy_bytes(dst, n, cap, ring + h->ring_pos, HK_RAMLOG_RING_SIZE - h->ring_pos);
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
	const char *panic_buf = (const char *)region + HK_RAMLOG_HEADER_SIZE + HK_RAMLOG_HEAD_SIZE + HK_RAMLOG_RING_SIZE;
	uint64_t n = 0;

	if (!hk_ramlog_valid(h) || h->panic_len == 0 || cap < 2) {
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
