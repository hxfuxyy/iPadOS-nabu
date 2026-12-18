#ifndef HAKIOS_OSLOG_QUEUE_H
#define HAKIOS_OSLOG_QUEUE_H

struct hk_oslog_queue {
	unsigned head, used;
	uint64_t dropped;
	char data[2u << 20];
};

static inline void
hk_oslog_push(struct hk_oslog_queue *q, const char *src, unsigned n)
{
	unsigned cap = sizeof(q->data);
	if (n > cap - q->used) {
		q->dropped += n;
		return;
	}
	unsigned at = (q->head + q->used) % cap;
	unsigned first = n < cap - at ? n : cap - at;
	memcpy(q->data + at, src, first);
	memcpy(q->data, src + first, n - first);
	q->used += n;
}

static inline unsigned
hk_oslog_pop(struct hk_oslog_queue *q, char *dst, unsigned n)
{
	unsigned cap = sizeof(q->data);
	if (n > q->used) n = q->used;
	unsigned first = n < cap - q->head ? n : cap - q->head;
	memcpy(dst, q->data + q->head, first);
	memcpy(dst + first, q->data, n - first);
	q->head = (q->head + n) % cap;
	q->used -= n;
	return n;
}
#endif
