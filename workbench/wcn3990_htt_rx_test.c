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
complete_open_frame_flags(unsigned slot, uint32_t msdu_end_flags)
{
	uint8_t *buffer = arena + WCN3990_HTT_BUFFERS + slot * WCN3990_RX_SIZE;
	wcn3990_wmi_put32(buffer + WCN3990_HTT_RX_ATTENTION, WCN3990_HTT_RX_DONE);
	wcn3990_wmi_put32(buffer + WCN3990_HTT_RX_MSDU_START + 8, 2u << 8);
	wcn3990_wmi_put32(buffer + WCN3990_HTT_RX_MSDU_END + 16, msdu_end_flags);
	uint8_t *payload = buffer + WCN3990_HTT_RX_PAYLOAD;
	memcpy(payload, wcn3990_net.address, 6);
	payload[6] = 2;
	payload[12] = 8;
	payload[14] = 0x42;
}

static void
complete_open_frame(unsigned slot)
{
	complete_open_frame_flags(slot, 3u << 14);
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

	uint8_t amsdu_event[44] = { WCN3990_HTT_RX_IN_ORDER, 0, 7, 0, 0, 0, 3 };
	wcn3990_wmi_put32(amsdu_event + 8, base);
	wcn3990_wmi_put32(amsdu_event + 20, base + WCN3990_RX_SIZE);
	wcn3990_wmi_put32(amsdu_event + 32, base + 2 * WCN3990_RX_SIZE);
	amsdu_event[16] = amsdu_event[28] = amsdu_event[40] = 15;
	complete_open_frame_flags(0, 1u << 14);
	complete_open_frame_flags(1, 0u);
	complete_open_frame_flags(2, 2u << 14);
	wcn3990_station_data_rx(amsdu_event, sizeof(amsdu_event));
	assert(!wcn3990_dma.htt_rx_fault && delivered == 5);
	assert(wcn3990_le32(arena + WCN3990_HTT_INDEX) == 4);

	uint8_t native_buf[WCN3990_HTT_RX_STRIDE] = { 0 };
	uint8_t eth_out[WCN3990_HTT_ETHER_MAX];
	static const uint8_t bssid[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
	wcn3990_wmi_put32(native_buf + WCN3990_HTT_RX_ATTENTION, WCN3990_HTT_RX_DONE);
	wcn3990_wmi_put32(native_buf + WCN3990_HTT_RX_MSDU_START + 8, 1u << 8);
	wcn3990_wmi_put32(native_buf + WCN3990_HTT_RX_MSDU_END + 16, 1u << 14);
	uint8_t *nf = native_buf + WCN3990_HTT_RX_PAYLOAD;
	nf[0] = 0x88;
	nf[1] = 0x02;
	memcpy(nf + 4, wcn3990_net.address, 6);
	memcpy(nf + 10, bssid, 6);
	nf[16] = 2;
	static const uint8_t snap[6] = { 0xaa, 0xaa, 3, 0, 0, 0 };
	memcpy(nf + 26, snap, sizeof(snap));
	nf[32] = 0x08;
	nf[33] = 0x00;
	nf[34] = 0x45;
	assert(wcn3990_htt_rx_ethernet(native_buf, 35, wcn3990_net.address, bssid, eth_out) == 0);
	wcn3990_wmi_put32(native_buf + WCN3990_HTT_RX_MSDU_END + 16, 3u << 14);
	assert(wcn3990_htt_rx_ethernet(native_buf, 35, wcn3990_net.address, bssid, eth_out) == 15);

	uint8_t tx_cmd[WCN3990_HTT_DATA_CMD_SIZE];
	uint8_t tx_eth[16] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x00, 0x45, 0x00 };
	assert(wcn3990_htt_data_command_tid(tx_cmd, 1, 0, 0xa01ec000ull, tx_eth, sizeof(tx_eth), WCN3990_HTT_TX_TID_QOS_BE) > 0);
	assert(((wcn3990_le16(tx_cmd + 2) >> 6) & 0x1fu) == WCN3990_HTT_TX_TID_QOS_BE);
	assert(wcn3990_htt_data_command(tx_cmd, 1, 0, 0xa01ec000ull, tx_eth, sizeof(tx_eth)) > 0);
	assert(((wcn3990_le16(tx_cmd + 2) >> 6) & 0x1fu) == WCN3990_HTT_TX_TID_NON_QOS);
	assert(wcn3990_htt_data_command_tid(tx_cmd, 1, 0, 0xa01ec000ull, tx_eth, sizeof(tx_eth), 32) == 0);

	complete_open_frame(0);
	wcn3990_station_data_rx(event, sizeof(event));
	assert(wcn3990_dma.htt_rx_fault && delivered == 5 && wcn3990_dma.htt_rx_index == 4);
	assert(wcn3990_le32(arena + WCN3990_HTT_BUFFERS + WCN3990_HTT_RX_ATTENTION) == WCN3990_HTT_RX_DONE);

	puts("WCN3990 HTT RX ring publication and DMA-retention tests passed");
	return 0;
}
