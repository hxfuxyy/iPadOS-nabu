#ifndef HAKIOS_FASTRPC_WIRE_H
#define HAKIOS_FASTRPC_WIRE_H

#include "sns_reg.h"

#define RPC_PAGE 4096u
#define RPC_ALIGNMENT 128u
#define RPC_METADATA_TAIL (16u * 8 + 64u * 4) /* fd list and CRC list */
#define RPC_INIT_HANDLE 1u
#define RPC_INIT_ATTACH 0u
#define RPC_SENSORS_PD 2u
#define RPC_PROCESS 0x534eu

struct rpc_message {
	uint32_t pid, tid;
	uint64_t context;
	uint32_t handle, scalars;
	uint64_t address, size;
};

struct rpc_response {
	uint64_t context;
	int32_t retval;
};

struct rpc_buf {
	uint64_t pointer, length;
};

struct rpc_phy_page {
	uint64_t address, size;
};

struct rpc_buf_pages {
	uint32_t count, index;
};

_Static_assert(sizeof(struct rpc_message) == 40, "FastRPC GLINK invoke size");
_Static_assert(offsetof(struct rpc_message, context) == 8 &&
    offsetof(struct rpc_message, handle) == 16 && offsetof(struct rpc_message, address) == 24 &&
    offsetof(struct rpc_message, size) == 32, "FastRPC GLINK invoke offsets");
_Static_assert(sizeof(struct rpc_buf) == 16 && sizeof(struct rpc_buf_pages) == 8 &&
    sizeof(struct rpc_phy_page) == 16, "FastRPC invoke metadata entries");
_Static_assert(offsetof(struct rpc_response, retval) == 8, "FastRPC reply retval offset");
#define RPC_RESPONSE_BYTES (offsetof(struct rpc_response, retval) + sizeof(int32_t))

static inline uint32_t
rpc_align(uint32_t n, uint32_t alignment)
{
	return (n + alignment - 1) & ~(alignment - 1);
}

static inline uint32_t
rpc_word(const uint8_t *at)
{
	uint32_t word;
	memcpy(&word, at, sizeof(word));
	return word;
}

static inline void
rpc_store(uint8_t *at, uint32_t word)
{
	memcpy(at, &word, sizeof(word));
}

/* All metadata is written by the AP. Save offsets locally for completion. */
static inline uint32_t
rpc_payload(uint8_t *arena, uint32_t capacity, uint64_t physical, uint32_t sc,
    const struct sns_reg_arg *args, uint32_t offsets[RPC_MAX_ARGS])
{
	unsigned ni = (sc >> 16) & 255, no = (sc >> 8) & 255;
	unsigned count = ni + no;
	if (count > RPC_MAX_ARGS || (count && !args) || (sc & 255)) {
		return 0;
	}
	struct rpc_buf *buffers = (void *)arena;
	struct rpc_buf_pages *list = (void *)(buffers + count);
	struct rpc_phy_page *pages = (void *)(list + count);
	uint32_t at = rpc_align(count * (sizeof(*buffers) + sizeof(*list) + sizeof(*pages)) +
	    RPC_METADATA_TAIL, RPC_ALIGNMENT);
	if (at > capacity) {
		return 0;
	}
	memset(arena, 0, capacity);
	for (unsigned i = 0; i < count; i++) {
		at = rpc_align(at, RPC_ALIGNMENT);
		uint32_t len = args[i].size;
		if (at > capacity || len > capacity - at) {
			return 0;
		}
		offsets[i] = at;
		list[i] = (struct rpc_buf_pages){ len != 0, i };
		if (!len) {
			continue;
		}
		/* Linux puts the AP buffer VA in pv and its DMA page in the page list. */
		buffers[i] = (struct rpc_buf){ (uintptr_t)(arena + at), len };
		pages[i] = (struct rpc_phy_page){ physical + (at & ~(RPC_PAGE - 1)),
		    rpc_align((at & (RPC_PAGE - 1)) + len, RPC_PAGE) };
		if (i < ni) {
			memcpy(arena + at, args[i].data, len);
		}
		at += len;
	}
	uint32_t rounded = rpc_align(at, RPC_PAGE);
	if (rounded > capacity) {
		return 0;
	}
	return rounded;
}

/* Listener next2 returns inline inputs (8-byte aligned) followed by output lengths. */
static inline bool
rpc_unpack(uint32_t sc, uint8_t *request, uint32_t size, struct sns_reg_arg *in,
    uint8_t *reply, uint32_t capacity, struct sns_reg_arg *out, uint32_t *used)
{
	unsigned ni = (sc >> 16) & 255, no = (sc >> 8) & 255;
	uint32_t rd = 0, wr = 0;
	if ((sc & 255) || ni > RPC_MAX_ARGS || no > RPC_MAX_ARGS) {
		return false;
	}
	for (unsigned i = 0; i < ni; i++) {
		if (size - rd < 4) {
			return false;
		}
		uint32_t len = rpc_word(request + rd);
		rd += 4;
		if (len) {
			rd = rpc_align(rd, 8);
		}
		if (rd > size || len > size - rd) {
			return false;
		}
		in[i] = (struct sns_reg_arg){ request + rd, len };
		rd += len;
	}
	if (size - rd != no * 4) {
		return false;
	}
	for (unsigned i = 0; i < no; i++) {
		if (capacity - wr < 4) {
			return false;
		}
		uint32_t len = rpc_word(request + rd + 4 * i);
		rpc_store(reply + wr, len);
		uint32_t start = wr + 4;
		if (len) {
			start = rpc_align(start, 8);
		}
		if (start > capacity || len > capacity - start) {
			return false;
		}
		memset(reply + wr + 4, 0, start - wr - 4 + len);
		out[i] = (struct sns_reg_arg){ reply + start, len };
		wr = start + len;
	}
	*used = wr;
	return true;
}

#endif
