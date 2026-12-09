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
#include "../drivers/board/wcn3990_wpa_wire.h"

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
static unsigned delivered, delivered_eapol;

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
	assert(memcmp(frame, wcn3990_net.address, 6) == 0);
	if (size == 22 && frame[12] == 0x88 && frame[13] == 0x8e && frame[15] == 0) {
		delivered_eapol++;
		return;
	}
	assert(size == 15 && frame[14] == 0x42);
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

static void complete_open_frame(unsigned slot);

static void
complete_eapol_frame(unsigned slot, uint8_t type)
{
	complete_open_frame(slot);
	uint8_t *payload = arena + WCN3990_HTT_BUFFERS + slot * WCN3990_RX_SIZE + WCN3990_HTT_RX_PAYLOAD;
	payload[12] = 0x88;
	payload[13] = 0x8e;
	payload[14] = 1;
	payload[15] = type;
	payload[16] = 0;
	payload[17] = 4;
	payload[18] = 1;
	payload[19] = 7;
	payload[20] = 0;
	payload[21] = 4;
}

static void
enterprise_port(void)
{
	const struct hakios_sta_bss corp = { .capability = 0x11 };
	uint32_t base = WCN3990_IOVA + WCN3990_HTT_BUFFERS;
	uint8_t event[44] = { WCN3990_HTT_RX_IN_ORDER, 16, 7, 0, 0, 0, 3 };
	wcn3990_wmi_put32(event + 8, base);
	wcn3990_wmi_put32(event + 20, base + WCN3990_RX_SIZE);
	wcn3990_wmi_put32(event + 32, base + 2 * WCN3990_RX_SIZE);
	event[16] = 22;
	event[28] = 22;
	event[40] = 15;

	wcn3990_auth.bss = &corp;
	wcn3990_auth.enterprise = true;
	wcn3990_auth.eapol_wait = true;
	wcn3990_auth.pmk_wait = true;
	wcn3990_auth.wpa_ready = false;
	wcn3990_auth.eapol_rx_len = 0;
	unsigned before = delivered;
	complete_eapol_frame(0, 0);
	complete_eapol_frame(1, 3);
	complete_open_frame(2);
	wcn3990_station_data_rx(event, sizeof(event));
	assert(!wcn3990_dma.htt_rx_fault && delivered_eapol == 1 && delivered == before);
	assert(wcn3990_auth.eapol_rx_len == 22 && wcn3990_auth.eapol_rx[15] == 3);

	complete_eapol_frame(0, 0);
	complete_eapol_frame(1, 3);
	complete_open_frame(2);
	wcn3990_auth.eapol_rx[15] = 9;
	wcn3990_station_data_rx(event, sizeof(event));
	assert(delivered_eapol == 2 && wcn3990_auth.eapol_rx[15] == 3 && delivered == before);

	wcn3990_auth.pmk_wait = false;
	wcn3990_auth.eapol_wait = false;
	wcn3990_auth.wpa_ready = true;
	complete_eapol_frame(0, 0);
	complete_eapol_frame(1, 3);
	complete_open_frame(2);
	wcn3990_auth.eapol_rx_len = 0;
	wcn3990_station_data_rx(event, sizeof(event));
	assert(delivered_eapol == 3 && wcn3990_auth.eapol_rx_len == 0 && delivered == before + 1);

	wcn3990_auth.enterprise = false;
	wcn3990_auth.wpa_ready = false;
	complete_eapol_frame(0, 0);
	complete_eapol_frame(1, 3);
	complete_open_frame(2);
	wcn3990_station_data_rx(event, sizeof(event));
	assert(delivered_eapol == 3 && delivered == before + 1);
	assert(!wcn3990_dma.htt_rx_fault);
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

	uint32_t busy = 0;
	for (unsigned i = 0; i < WCN3990_HTT_TX_SLOTS; ++i) {
		assert(wcn3990_htt_tx_alloc(&busy) == (int)i);
	}
	assert(busy == UINT32_MAX);
	assert(wcn3990_htt_tx_alloc(&busy) == -1);

	wcn3990_htt_tx_free(&busy, 31);
	wcn3990_htt_tx_free(&busy, WCN3990_HTT_TX_SLOTS);
	assert(busy == (UINT32_MAX & ~(1u << 31)));
	assert(wcn3990_htt_tx_alloc(&busy) == 31);
	assert(busy == UINT32_MAX);

	uint8_t single_compl[6] = { 7, 0x12, 1, 0, 17, 0 };
	unsigned tx_status = 99;
	assert(wcn3990_htt_tx_complete_mask(single_compl, sizeof(single_compl), &busy, &tx_status) == 1);
	assert(tx_status == 2 && (busy & (1u << 17)) == 0);
	assert(wcn3990_htt_tx_complete_mask(single_compl, sizeof(single_compl), &busy, &tx_status) == 0);
	assert(wcn3990_htt_tx_alloc(&busy) == 17 && busy == UINT32_MAX);

	uint8_t batch_compl[4 + 6 * 2] = { 7, 0x05, 6, 0 };
	const uint16_t batch_ids[6] = { 29, 3, 14, 0, 14, 99 };
	for (unsigned i = 0; i < 6; ++i) {
		batch_compl[4 + i * 2] = (uint8_t)batch_ids[i];
		batch_compl[5 + i * 2] = (uint8_t)(batch_ids[i] >> 8);
	}
	tx_status = 99;
	assert(wcn3990_htt_tx_complete_mask(batch_compl, sizeof(batch_compl), &busy, &tx_status) == 4);
	assert(tx_status == 5);
	assert((busy & ((1u << 0) | (1u << 3) | (1u << 14) | (1u << 29))) == 0);
	assert(wcn3990_htt_tx_alloc(&busy) == 0);
	assert(wcn3990_htt_tx_alloc(&busy) == 3);
	assert(wcn3990_htt_tx_alloc(&busy) == 14);
	assert(wcn3990_htt_tx_alloc(&busy) == 29);
	assert(busy == UINT32_MAX);

	assert(wcn3990_htt_tx_complete_mask(batch_compl, sizeof(batch_compl) - 1, &busy, &tx_status) == 0);
	batch_compl[0] = 8;
	assert(wcn3990_htt_tx_complete_mask(batch_compl, sizeof(batch_compl), &busy, &tx_status) == 0);
	assert(busy == UINT32_MAX);

	const uint8_t *ref = NULL;
	assert(wcn3990_htt_rx_ethernet_ref(native_buf, 35, wcn3990_net.address, bssid, eth_out, &ref) == 15);
	assert(ref == eth_out);
	complete_open_frame(3);
	const uint8_t *eth_buf = arena + WCN3990_HTT_BUFFERS + 3 * WCN3990_RX_SIZE;
	assert(wcn3990_htt_rx_ethernet_ref(eth_buf, 15, wcn3990_net.address, bssid, eth_out, &ref) == 15);
	assert(ref == eth_buf + WCN3990_HTT_RX_PAYLOAD);

	enterprise_port();
	wcn3990_auth.bss = &open;
	unsigned index_before = wcn3990_dma.htt_rx_index, delivered_before = delivered;

	complete_open_frame(0);
	wcn3990_station_data_rx(event, sizeof(event));
	assert(wcn3990_dma.htt_rx_fault && delivered == delivered_before && wcn3990_dma.htt_rx_index == index_before);
	assert(wcn3990_le32(arena + WCN3990_HTT_BUFFERS + WCN3990_HTT_RX_ATTENTION) == WCN3990_HTT_RX_DONE);

	puts("WCN3990 HTT RX ring publication and DMA-retention tests passed");
	return 0;
}
