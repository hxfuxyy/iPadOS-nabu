/* Iris1/Venus HFI Gen1 wire layout. All lengths and ring indices are in words
 * except for the packet length, table metadata and device addresses.
 */
#ifndef HAKIOS_VENUS_HFI_H
#define HAKIOS_VENUS_HFI_H

#include <stdbool.h>
#include <stdint.h>
#include "cache.h"

enum {
	VENUS_CMD, VENUS_MSG, VENUS_DBG, VENUS_QUEUES,
	VENUS_RING_WORDS = 800 * 1024 / 4,
	VENUS_PACKET_WORDS = 12 * 1024 / 4,
	VENUS_UC_SIZE = 3 * 1024 * 1024,
	VENUS_IOVA = 0x25800000,
};

enum {
	VENUS_SYS_INIT = 0x10001,
	VENUS_SET_RESOURCE = 0x10003,
	VENUS_SET_PROPERTY = 0x10005,
	VENUS_GET_PROPERTY = 0x10006,
	VENUS_SESSION_INIT = 0x10007,
	VENUS_SESSION_END = 0x10008,
	VENUS_SESSION_SET_PROPERTY = 0x11001,
	VENUS_SESSION_GET_PROPERTY = 0x211009,
	VENUS_SYS_INIT_DONE = 0x20001,
	VENUS_SESSION_INIT_DONE = 0x20006,
	VENUS_SESSION_END_DONE = 0x20007,
	VENUS_PROPERTY_INFO = 0x2000a,
	VENUS_EVENT_NOTIFY = 0x21001,
	VENUS_SESSION_PROPERTY_INFO = 0x221009,
	VENUS_FRAME_SIZE = 0x1001,
	VENUS_BUFFER_REQUIREMENTS = 0x202001,
	VENUS_CODEC_POWER_CONTROL = 5,
	VENUS_IMAGE_VERSION = 6,
	VENUS_ARCH_OX = 1,
	VENUS_DECODER = 2,
	VENUS_H264 = 2,
};

struct venus_queue {
	uint32_t status, start, type, words, packet_size, drops;
	uint32_t rx_watermark, tx_watermark, rx_request, tx_request;
	uint32_t rx_irq, tx_irq, read, write;
};

struct venus_hfi {
	uint32_t version, table_size, first_queue, queue_size, count, active;
	uint64_t host_cookie;
	char name[256];
	struct venus_queue queue[VENUS_QUEUES];
	uint32_t ring[VENUS_QUEUES][VENUS_RING_WORDS];
};

_Static_assert(sizeof(struct venus_queue) == 56, "HFI queue header size");
_Static_assert(__builtin_offsetof(struct venus_hfi, ring) == 456, "HFI table size");

static inline void
venus_hfi_init(volatile struct venus_hfi *hfi)
{
	hfi->table_size = __builtin_offsetof(struct venus_hfi, ring);
	hfi->first_queue = __builtin_offsetof(struct venus_hfi, queue);
	hfi->queue_size = sizeof(struct venus_queue);
	hfi->count = hfi->active = VENUS_QUEUES;
	hfi->host_cookie = 1; /* A token, rather than sharing a host kernel pointer. */
	hfi->name[0] = 'v';
	hfi->name[1] = 'i';
	hfi->name[2] = 'd';
	hfi->name[3] = 'c';
	for (unsigned i = 0; i < VENUS_QUEUES; i++) {
		hfi->queue[i].status = 1;
		hfi->queue[i].start = VENUS_IOVA + hfi->table_size + i * sizeof(hfi->ring[i]);
		hfi->queue[i].type = 0x01010000 | i;
		hfi->queue[i].words = VENUS_RING_WORDS;
		hfi->queue[i].rx_watermark = hfi->queue[i].tx_watermark = 1;
		hfi->queue[i].rx_request = i != VENUS_DBG;
	}
	hakios_barrier();
}

static inline bool
venus_hfi_write(volatile struct venus_hfi *hfi, const uint32_t *packet, unsigned words)
{
	volatile struct venus_queue *q = &hfi->queue[VENUS_CMD];
	unsigned read = q->read, write = q->write;

	if (words < 2 || words > VENUS_PACKET_WORDS || packet[0] != words * 4 ||
	    read >= VENUS_RING_WORDS || write >= VENUS_RING_WORDS ||
	    (read + VENUS_RING_WORDS - write - 1) % VENUS_RING_WORDS < words) {
		return false;
	}
	for (unsigned i = 0; i < words; i++) {
		hfi->ring[VENUS_CMD][(write + i) % VENUS_RING_WORDS] = packet[i];
	}
	hakios_barrier();
	q->write = (write + words) % VENUS_RING_WORDS;
	hakios_barrier();
	return true;
}

/* Returns packet words, zero for empty and -1 for a malformed ring/packet. */
static inline int
venus_hfi_read(volatile struct venus_hfi *hfi, unsigned queue, uint32_t *packet, unsigned capacity)
{
	volatile struct venus_queue *q = &hfi->queue[queue];
	unsigned read = q->read, write = q->write;

	if (read >= VENUS_RING_WORDS || write >= VENUS_RING_WORDS) {
		return -1;
	}
	if (read == write) {
		if (queue == VENUS_MSG) {
			q->rx_request = 1;
			hakios_barrier();
		}
		return 0;
	}
	hakios_barrier();
	unsigned size = hfi->ring[queue][read], words = size / 4;
	if ((size & 3) || words < 2 || words > capacity ||
	    words > (write + VENUS_RING_WORDS - read) % VENUS_RING_WORDS) {
		return -1;
	}
	for (unsigned i = 0; i < words; i++) {
		packet[i] = hfi->ring[queue][(read + i) % VENUS_RING_WORDS];
	}
	hakios_barrier();
	q->read = (read + words) % VENUS_RING_WORDS;
	hakios_barrier();
	return (int)words;
}

#endif
