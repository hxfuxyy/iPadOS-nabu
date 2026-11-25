/* Exercise HTT RX ring ownership and publication through the production handler. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../include/board/sta.h"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"
#include "../drivers/board/wcn3990_htt.h"
#include "../drivers/board/wcn3990_scan_wire.h"
#include "../drivers/board/wcn3990_join_wire.h"

#define WCN3990_HTT_ENTRIES 512u
#define WCN3990_HTT_FILL WCN3990_HTT_RX_SLOT_COUNT
#define WCN3990_RX_SIZE WCN3990_HTT_RX_STRIDE
#define WCN3990_IOVA 0xa0000000u
#define WCN3990_HTT_RING 0u
#define WCN3990_HTT_INDEX 4096u
#define WCN3990_HTT_BUFFERS 8192u
#define os_atomic_load(p, order) (*(p))
#define tell(...) ((void)0)

typedef uintptr_t vm_offset_t;
static struct {
	vm_offset_t memory;
	unsigned htt_rx_index, htt_rx_events;
	bool htt_rx_ready, htt_rx_fault;
} wcn3990_dma;
static struct {
	enum hakios_sta_phase phase;
	unsigned received_frames;
} wcn3990_sta;
static const struct {
	uint8_t address[6];
} wcn3990_net = { { 2, 3, 4, 5, 6, 7 } };
static _Alignas(4096) uint8_t arena[WCN3990_HTT_BUFFERS + WCN3990_HTT_FILL * WCN3990_RX_SIZE];
static bool published;
static unsigned delivered;

#include "auth_state.inc"

static void
settle(void)
{
	published = true;
}

static void
FlushPoC_DcacheRegion(vm_offset_t address, unsigned size)
{
	if (address == (vm_offset_t)(arena + WCN3990_HTT_INDEX)) {
		assert(size == sizeof(uint32_t) && published);
		published = false;
	}
}

static void
hakios_net_input(const uint8_t *frame, size_t size)
{
	assert(size == 15 && memcmp(frame, wcn3990_net.address, 6) == 0 && frame[14] == 0x42);
	delivered++;
}

#include "htt_rx_ring.inc"

static void
complete_open_frame(unsigned slot)
{
	uint8_t *buffer = arena + WCN3990_HTT_BUFFERS + slot * WCN3990_RX_SIZE;
	wcn3990_wmi_put32(buffer + WCN3990_HTT_RX_ATTENTION, WCN3990_HTT_RX_DONE);
	wcn3990_wmi_put32(buffer + WCN3990_HTT_RX_MSDU_START + 8, 2u << 8);
	wcn3990_wmi_put32(buffer + WCN3990_HTT_RX_MSDU_END + 16, 3u << 14);
	uint8_t *payload = buffer + WCN3990_HTT_RX_PAYLOAD;
	memcpy(payload, wcn3990_net.address, 6);
	payload[6] = 2;
	payload[12] = 8;
	payload[14] = 0x42;
}

int
main(void)
{
	const struct hakios_sta_bss open = { .capability = 1 };
	wcn3990_dma.memory = (vm_offset_t)arena;
	wcn3990_dma.htt_rx_ready = true;
	wcn3990_dma.htt_rx_index = WCN3990_HTT_ENTRIES - 1;
	wcn3990_auth.bss = &open;
	wcn3990_auth.peer_map[0] = 1u << 7;
	wcn3990_sta.phase = HAKIOS_STA_JOINED;

	uint32_t base = WCN3990_IOVA + WCN3990_HTT_BUFFERS;
	uint8_t event[32] = { WCN3990_HTT_RX_IN_ORDER, 16, 7, 0, 0, 0, 2 };
	wcn3990_wmi_put32(event + 8, base);
	wcn3990_wmi_put32(event + 20, base + WCN3990_RX_SIZE);
	event[16] = event[28] = 15;
	complete_open_frame(0);
	complete_open_frame(1);
	wcn3990_station_data_rx(event, sizeof(event));
	assert(!wcn3990_dma.htt_rx_fault && delivered == 2);
	assert(wcn3990_le32(arena + WCN3990_HTT_INDEX) == 1);
	assert(wcn3990_le32(arena + 8 * (WCN3990_HTT_ENTRIES - 1)) == base);
	assert(wcn3990_le32(arena) == base + WCN3990_RX_SIZE);
	assert(wcn3990_le32(arena + WCN3990_HTT_BUFFERS + WCN3990_HTT_RX_ATTENTION) == 0);

	complete_open_frame(0);
	wcn3990_station_data_rx(event, sizeof(event)); /* slot 1 still has no DONE bit */
	assert(wcn3990_dma.htt_rx_fault && delivered == 2 && wcn3990_dma.htt_rx_index == 1);
	assert(wcn3990_le32(arena + WCN3990_HTT_BUFFERS + WCN3990_HTT_RX_ATTENTION) == WCN3990_HTT_RX_DONE);

	puts("WCN3990 HTT RX ring publication and DMA-retention tests passed");
	return 0;
}
