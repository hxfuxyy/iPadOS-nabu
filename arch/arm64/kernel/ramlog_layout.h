#ifndef HAKIOS_RAMLOG_LAYOUT_H
#define HAKIOS_RAMLOG_LAYOUT_H

#define HK_RAMLOG_MAGIC         0x474f4c524b48414bULL
#define HK_RAMLOG_MAGIC_END     0x444e454c4b48414bULL
#define HK_RAMLOG_VERSION       2u
#define HK_RAMLOG_SIZE          0x400000u
#define HK_RAMLOG_V1_SIZE       0x200000u
#define HK_RAMLOG_HEADER_SIZE   0x1000u
#define HK_RAMLOG_HEAD_SIZE     (256u * 1024u)
#define HK_RAMLOG_PANIC_SIZE    (64u * 1024u)
#define HK_LIVE_RING_SIZE       (3u << 20)
#define HK_LIVE_LOG_SIZE        (HK_RAMLOG_HEAD_SIZE + HK_LIVE_RING_SIZE + (256u << 10))
#define HK_RAMLOG_RING_SIZE     (HK_RAMLOG_SIZE - HK_RAMLOG_HEADER_SIZE - HK_RAMLOG_HEAD_SIZE - HK_RAMLOG_PANIC_SIZE)

#define HK_RAMLOG_FLAG_WRAPPED  (1u << 0)
#define HK_RAMLOG_FLAG_PANIC    (1u << 1)
#define HK_RAMLOG_FLAG_CLEAN    (1u << 2)
#define HK_RAMLOG_FLAG_ACTIVE   (1u << 3)

#define HK_EMBEDDED_PANIC_MAGIC 0x46554e4bu

static inline uint64_t
hk_live_read(const char *log, uint64_t end, char *dst, uint64_t cap, uint64_t *cursor)
{
	uint64_t copied = 0;
	while (*cursor < end && copied < cap) {
		uint64_t at = *cursor, limit = HK_RAMLOG_HEAD_SIZE;
		if (at >= HK_RAMLOG_HEAD_SIZE) {
			if (end - at > HK_LIVE_RING_SIZE) *cursor = end - HK_LIVE_RING_SIZE;
			at = HK_RAMLOG_HEAD_SIZE + (*cursor - HK_RAMLOG_HEAD_SIZE) % HK_LIVE_RING_SIZE;
			limit += HK_LIVE_RING_SIZE;
		}
		uint64_t n = end - *cursor;
		if (n > limit - at) n = limit - at;
		if (n > cap - copied) n = cap - copied;
		__builtin_memcpy(dst + copied, log + at, n);
		*cursor += n;
		copied += n;
	}
	return copied;
}

struct hakios_ramlog_header {
	uint64_t magic;
	uint32_t version;
	uint32_t flags;
	uint32_t boot_seq;
	uint32_t head_len;
	union {
		struct {
			uint32_t ring_pos;
			uint32_t ring_len;
		};
		uint64_t ring_state;
	};
	uint32_t panic_len;
	uint32_t header_crc;
	uint64_t boot_epoch;
	uint64_t magic_end;
};

_Static_assert(sizeof(struct hakios_ramlog_header) == 56, "ramlog v2 header");
_Static_assert(__builtin_offsetof(struct hakios_ramlog_header, ring_state) == 24, "ramlog v2 cursor");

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
hk_ramlog_header_crc(const volatile struct hakios_ramlog_header *h)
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
hk_ramlog_header_valid_for(const volatile struct hakios_ramlog_header *h, uint32_t version, uint32_t ring_size)
{
	if (h == NULL) {
		return 0;
	}
	if (h->magic != HK_RAMLOG_MAGIC || h->magic_end != HK_RAMLOG_MAGIC_END || h->version != version) {
		return 0;
	}
	if (h->header_crc != hk_ramlog_header_crc(h)) {
		return 0;
	}
	if (h->head_len > HK_RAMLOG_HEAD_SIZE || h->ring_pos >= ring_size ||
	    h->ring_len > ring_size || h->panic_len > HK_RAMLOG_PANIC_SIZE) {
		return 0;
	}
	if (!h->boot_seq || !(h->flags & HK_RAMLOG_FLAG_ACTIVE) ||
	    (h->flags & ~(HK_RAMLOG_FLAG_ACTIVE | HK_RAMLOG_FLAG_WRAPPED | HK_RAMLOG_FLAG_CLEAN | HK_RAMLOG_FLAG_PANIC)) ||
	    (h->ring_len && h->head_len != HK_RAMLOG_HEAD_SIZE) ||
	    (h->panic_len && !(h->flags & HK_RAMLOG_FLAG_PANIC))) {
		return 0;
	}
	return h->ring_len == ((h->flags & HK_RAMLOG_FLAG_WRAPPED) ? ring_size : h->ring_pos);
}

static inline int
hk_ramlog_header_valid(const volatile struct hakios_ramlog_header *h)
{
	return hk_ramlog_header_valid_for(h, HK_RAMLOG_VERSION, HK_RAMLOG_RING_SIZE);
}

static inline int
hk_ramlog_valid(const volatile struct hakios_ramlog_header *h)
{
	return hk_ramlog_header_valid(h) && (h->head_len || h->ring_len || h->panic_len);
}

static inline int
hk_ramlog_range_valid(uint64_t base, uint64_t managed, uint64_t total, uint64_t pa, uint64_t size)
{
	return managed && managed < total && total - managed == HK_RAMLOG_SIZE + 0x100000u &&
	       base <= ~0ULL - total && pa == base + managed && size == HK_RAMLOG_SIZE;
}

static inline void
hk_ramlog_putc(volatile void *region, char c)
{
	volatile struct hakios_ramlog_header *h = region;
	volatile char *head = (volatile char *)region + HK_RAMLOG_HEADER_SIZE;
	uint32_t len = h->head_len;

	if (c == '\r') {
		return;
	}
	if (len < HK_RAMLOG_HEAD_SIZE) {
		head[len] = c;
		h->head_len = len + 1;
		return;
	}
	uint32_t pos = h->ring_pos;
	if (len != HK_RAMLOG_HEAD_SIZE || pos >= HK_RAMLOG_RING_SIZE) {
		return;
	}
	head[HK_RAMLOG_HEAD_SIZE + pos] = c;
	if (++pos == HK_RAMLOG_RING_SIZE) {
		pos = 0;
		h->flags |= HK_RAMLOG_FLAG_WRAPPED;
	}
	uint32_t used = (h->flags & HK_RAMLOG_FLAG_WRAPPED) ? HK_RAMLOG_RING_SIZE : pos;
	h->ring_state = ((uint64_t)used << 32) | pos;
}

static inline void
hk_ramlog_record_panic(volatile void *region, const char *data, uint64_t len)
{
	volatile struct hakios_ramlog_header *h = region;
	volatile char *panic_buf = (volatile char *)region + HK_RAMLOG_HEADER_SIZE + HK_RAMLOG_HEAD_SIZE + HK_RAMLOG_RING_SIZE;
	uint32_t take = len > HK_RAMLOG_PANIC_SIZE ? HK_RAMLOG_PANIC_SIZE : (uint32_t)len;

	for (uint32_t i = 0; i < take; i++) {
		panic_buf[i] = data[i];
	}
	h->flags |= HK_RAMLOG_FLAG_PANIC;
	h->panic_len = take;
}

#endif
