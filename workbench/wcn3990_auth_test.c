/* Exercise the production auth probe with synthetic firmware events. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../include/board/sta.h"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"
#include "../drivers/board/wcn3990_scan_wire.h"
#include "../drivers/board/wcn3990_join_wire.h"
#include "../drivers/board/wcn3990_mlme_wire.h"
#include "../drivers/board/wcn3990_peer_wire.h"

#define WCN3990_MGMT_DMA 0x1ff000u
#define WCN3990_IOVA 0xa0000000u
#define os_atomic_store(p, value, order) (*(p) = (value))
#define __unused __attribute__((unused))
#define tell(...) ((void)0)

typedef uintptr_t vm_offset_t;
static struct {
	vm_offset_t memory;
	uint32_t rf_chains;
	bool sync_delete, peer_assoc_conf;
} wcn3990_dma;
static struct {
	bool scan_blocked;
	uint32_t vdev_wait, vdev_status;
	enum hakios_sta_phase phase;
} wcn3990_sta;
static const struct {
	uint8_t address[6];
} wcn3990_net = { { 2, 1, 2, 3, 4, 5 } };
static const struct hakios_sta_bss ap = {
	.bssid = { 2, 2, 3, 4, 5, 6 }, .frequency = 2412, .capability = 1,
	.ssid = { 'a', 'p', '1' }, .ssid_length = 3, .elements = { 1, 1, 0x82 }, .elements_length = 3,
};
static uint8_t arena[WCN3990_MGMT_DMA + 4096];
static unsigned commands, polling;
static uint64_t time_us;
static uint32_t current_command, current_descriptor;
static unsigned completion_delay_ms;
static uint64_t command_time_us;
static bool give_completion, give_peer, give_start, give_delete, give_assoc_confirm, rx_first;
static unsigned suppressed_replies, start_status, assoc_status, tx_status, confirm_status, unacked_frames;

static uint64_t now_us(void) { return time_us; }
static void sleep_ms(unsigned ms) { time_us += ms * 1000; }
static void settle(void) {}
static void
FlushPoC_DcacheRegion(vm_offset_t address, unsigned length)
{
	assert(address == (vm_offset_t)(arena + WCN3990_MGMT_DMA) && (length == 30 || length == 36));
}

#include "auth_state.inc"
#include "auth_htt.inc"
#include "auth_wmi.inc"

static void
peer_event(bool create, uint16_t id)
{
	uint8_t event[12] = { create ? 3 : 4, 0, (uint8_t)id, (uint8_t)(id >> 8) };
	memcpy(event + 4, ap.bssid, 6);
	wcn3990_auth_htt_event(event, create ? sizeof(event) : 4);
}

static void
tx_complete(uint32_t descriptor)
{
	uint8_t body[20] = { 0 };
	uint8_t *p = wcn3990_put_tlv(body, WMI_TAG_MGMT_TX_COMPLETE, 16);
	uint32_t status = tx_status;
	if (descriptor == current_descriptor && unacked_frames != 0) {
		unacked_frames--;
		status = WCN3990_MGMT_TX_NO_ACK;
	}
	wcn3990_wmi_put32(p, descriptor);
	wcn3990_wmi_put32(p + 4, status);
	wcn3990_auth_wmi_event(WCN3990_WMI_MGMT_TX_COMPLETE, body, sizeof(body));
}

static void
management_reply(void)
{
	uint8_t body[80] = { 0 };
	uint8_t *p = wcn3990_put_tlv(body, WMI_TAG_MGMT_RX, 40);
	wcn3990_wmi_put32(p, 1);
	wcn3990_wmi_put32(p + 16, 30);
	uint8_t *frame = wcn3990_put_tlv(body + 44, 17, 32);
	bool assoc = wcn3990_auth.exchange == WCN3990_MLME_ASSOC;
	wcn3990_mlme_request(frame, assoc ? 0x10 : 0xb0, ap.bssid, wcn3990_net.address, 1);
	memcpy(frame + 16, ap.bssid, 6);
	wcn3990_mlme_put16(frame + 26, assoc ? assoc_status : 2);
	if (assoc && assoc_status == 0) {
		wcn3990_mlme_put16(frame + 28, 0xc123);
	}
	wcn3990_auth_wmi_event(WCN3990_WMI_MGMT_RX, body, sizeof(body));
}

static bool
wcn3990_station_poll(void)
{
	if (current_command == WCN3990_WMI_VDEV_START && give_start && polling++ == 0) {
		wcn3990_sta.vdev_status = start_status;
		wcn3990_sta.vdev_wait = 0;
	}
	if (current_command == WCN3990_WMI_VDEV_STOP && polling++ == 0) {
		wcn3990_sta.vdev_wait = 0;
	}
	if (current_command == WCN3990_WMI_PEER_CREATE && give_peer && polling++ == 0) {
		peer_event(true, 0);
		peer_event(true, 0);
		peer_event(true, 9);
	}
	if (current_command == WCN3990_WMI_MGMT_TX && polling < 2) {
		if ((polling == 0) != rx_first && time_us < command_time_us + completion_delay_ms * 1000u) {
			return true;
		}
		if ((polling++ == 0) == rx_first) {
			if (suppressed_replies == 0) {
				management_reply();
			} else {
				suppressed_replies--;
			}
		} else {
			tx_complete(current_descriptor + 1);
			assert(wcn3990_auth.pending);
			if (give_completion) {
				tx_complete(current_descriptor);
			}
		}
	}
	if (current_command == WCN3990_WMI_PEER_ASSOC && give_assoc_confirm && polling++ == 0) {
		uint8_t body[20];
		uint8_t *p = wcn3990_put_tlv(body, WMI_TAG_PEER_ASSOC_CONF, 16);
		memset(p, 0, 16);
		memcpy(p + 4, ap.bssid, 6);
		wcn3990_wmi_put32(p + 12, confirm_status);
		p[4] ^= 2;
		wcn3990_auth_wmi_event(WCN3990_WMI_PEER_ASSOC_CONF, body, sizeof(body));
		assert(!wcn3990_auth.assoc_confirmed);
		p[4] ^= 2;
		wcn3990_auth_wmi_event(WCN3990_WMI_PEER_ASSOC_CONF, body, sizeof(body));
	}
	if (current_command == WCN3990_WMI_PEER_DELETE && give_delete && polling++ == 0) {
		peer_event(false, 0);
		peer_event(false, 0);
		peer_event(false, 9);
		if (wcn3990_dma.sync_delete) {
			uint8_t body[16] = { 0 };
			uint8_t *p = wcn3990_put_tlv(body, WMI_TAG_PEER_DELETE_RESPONSE, 12);
			memcpy(p + 4, ap.bssid, 6);
			wcn3990_auth_wmi_event(WCN3990_WMI_PEER_DELETE_RESPONSE, body, sizeof(body));
		}
	}
	return true;
}

static bool
wcn3990_wmi_command(uint32_t id, const uint8_t *cmd, unsigned size)
{
	uint32_t previous = current_command;
	polling = 0;
	current_command = id;
	command_time_us = time_us;
	commands++;
	switch (id) {
	case WCN3990_WMI_PEER_CREATE:
		assert(previous == WCN3990_WMI_VDEV_START && wcn3990_sta.vdev_status == 0);
		assert(size == 20 && memcmp(cmd + 8, ap.bssid, 6) == 0);
		break;
	case WCN3990_WMI_VDEV_START:
		assert(previous == 0 && wcn3990_auth.peers == 0);
		assert(size == WCN3990_VDEV_START_SIZE && wcn3990_le32(cmd + 92) == 0x52);
		break;
	case WCN3990_WMI_VDEV_STOP:
		assert(previous == WCN3990_WMI_PEER_DELETE || previous == WCN3990_WMI_VDEV_START);
		break;
	case WCN3990_WMI_VDEV_DOWN:
		assert((previous == WCN3990_WMI_VDEV_STOP && wcn3990_auth.peers == 0) ||
		    (previous == WCN3990_WMI_VDEV_UP && wcn3990_auth.peers == 2));
		break;
	case WCN3990_WMI_MGMT_TX: {
		bool assoc = wcn3990_auth.exchange == WCN3990_MLME_ASSOC;
		unsigned length = assoc ? 36 : 30;
		assert(previous == WCN3990_WMI_MGMT_TX || (!assoc && previous == WCN3990_WMI_PEER_CREATE));
		assert(time_us >= 25000 && wcn3990_auth.peers == 2 && size == (assoc ? 80u : 76u));
		assert(wcn3990_le32(cmd + 16) == WCN3990_IOVA + WCN3990_MGMT_DMA);
		assert(cmd[44] == (assoc ? 0x00 : 0xb0));
		assert(memcmp(cmd + 44, arena + WCN3990_MGMT_DMA, length) == 0);
		current_descriptor = wcn3990_le32(cmd + 8);
		break;
	}
	case WCN3990_WMI_PEER_ASSOC:
		assert(previous == WCN3990_WMI_MGMT_TX && wcn3990_auth.aid == 0x123);
		assert(size == 208 && wcn3990_le32(cmd) == 0x006500a4);
		assert(memcmp(cmd + 4, ap.bssid, 6) == 0 && wcn3990_le32(cmd + 20) == 0x123);
		assert(wcn3990_le32(cmd + 72) == 1 && wcn3990_le32(cmd + 168) == 0x00110004);
		assert(wcn3990_le32(cmd + 172) == 2 && wcn3990_le32(cmd + 204) == 0x00120000);
		break;
	case WCN3990_WMI_VDEV_UP:
		assert(previous == WCN3990_WMI_PEER_ASSOC);
		assert(!wcn3990_dma.peer_assoc_conf || wcn3990_auth.assoc_confirmed);
		assert(size == 40 && wcn3990_le32(cmd) == 0x005c0024);
		assert(wcn3990_le32(cmd + 8) == 0x123 && memcmp(cmd + 12, ap.bssid, 6) == 0);
		break;
	case WCN3990_WMI_PEER_DELETE:
		assert(size == 16 && memcmp(cmd + 8, ap.bssid, 6) == 0);
		break;
	default:
		assert(false);
	}
	return true;
}

#include "auth_probe.inc"

static void
reset(void)
{
	memset(&wcn3990_auth, 0, sizeof(wcn3990_auth));
	wcn3990_sta.phase = HAKIOS_STA_IDLE;
	wcn3990_sta.scan_blocked = false;
	wcn3990_dma.memory = (vm_offset_t)arena;
	wcn3990_dma.sync_delete = wcn3990_dma.peer_assoc_conf = false;
	commands = 0;
	current_command = 0;
	suppressed_replies = start_status = assoc_status = tx_status = confirm_status = unacked_frames = 0;
	wcn3990_sta.vdev_wait = 0;
	polling = 0;
	time_us = 0;
	completion_delay_ms = 0;
	give_completion = give_peer = give_start = give_delete = give_assoc_confirm = true;
	rx_first = true;
}

int
main(void)
{
	reset();
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 6 && wcn3990_auth.peers == 2);
	assert(!wcn3990_sta.scan_blocked && wcn3990_auth.bss == &ap && wcn3990_auth.aid == 0x123);
	assert(wcn3990_join_cleanup(&ap, true, true, 0) == 0 && commands == 9);
	assert(wcn3990_auth.bss == NULL && wcn3990_auth.peers == 0);
	reset();
	assoc_status = 17;
	assert(wcn3990_join_probe(&ap, true, 0x52) == EACCES && commands == 7 && wcn3990_auth.aid == 0);
	reset();
	completion_delay_ms = 600;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 6);
	reset();
	rx_first = false;
	wcn3990_dma.sync_delete = wcn3990_dma.peer_assoc_conf = true;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 6);
	assert(wcn3990_join_cleanup(&ap, true, true, 0) == 0 && commands == 9 && wcn3990_auth.delete_response);
	reset();
	wcn3990_dma.peer_assoc_conf = true;
	confirm_status = 1;
	assert(wcn3990_join_probe(&ap, true, 0x52) == EIO && commands == 8);
	reset();
	wcn3990_dma.peer_assoc_conf = true;
	give_assoc_confirm = false;
	assert(wcn3990_join_probe(&ap, true, 0x52) == ETIMEDOUT && commands == 8);
	assert(!wcn3990_sta.scan_blocked && wcn3990_auth.bss == NULL);
	reset();
	suppressed_replies = 1;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 7);
	reset();
	suppressed_replies = 3;
	assert(wcn3990_join_probe(&ap, true, 0x52) == ETIMEDOUT && commands == 8 && !wcn3990_auth.pending);
	reset();
	tx_status = 1;
	assert(wcn3990_join_probe(&ap, true, 0x52) == EIO && commands == 6 && wcn3990_auth.aid == 0);
	assert(!wcn3990_auth.pending && wcn3990_auth.exchange == WCN3990_MLME_IDLE);
	reset();
	suppressed_replies = unacked_frames = 1;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 7 && wcn3990_auth.aid == 0x123);
	assert(time_us >= 25000 + WCN3990_MLME_RETRY_MS * 1000u);
	reset();
	rx_first = false;
	unacked_frames = 2;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 8 && wcn3990_auth.aid == 0x123);
	reset();
	suppressed_replies = unacked_frames = 3;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 9 && wcn3990_auth.aid == 0x123);
	assert(time_us >= 25000 + 7u * WCN3990_MLME_RETRY_MS * 1000u);
	reset();
	suppressed_replies = unacked_frames = WCN3990_MLME_NO_ACK_TRIES;
	assert(wcn3990_join_probe(&ap, true, 0x52) == EIO && commands == 5 + WCN3990_MLME_NO_ACK_TRIES &&
	    wcn3990_auth.aid == 0);
	assert(time_us >= 25000 + 31u * WCN3990_MLME_RETRY_MS * 1000u);
	assert(!wcn3990_auth.pending && wcn3990_auth.exchange == WCN3990_MLME_IDLE && !wcn3990_sta.scan_blocked);
	reset();
	suppressed_replies = 2;
	unacked_frames = 1;
	rx_first = true;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 8 && wcn3990_auth.aid == 0x123);
	reset();
	give_completion = false;
	assert(wcn3990_join_probe(&ap, true, 0x52) == ETIMEDOUT && commands == 6 && wcn3990_auth.pending);
	tx_complete(current_descriptor + 1);
	assert(wcn3990_auth.pending);
	tx_complete(current_descriptor);
	assert(!wcn3990_auth.pending);
	reset();
	give_peer = false;
	wcn3990_dma.sync_delete = true;
	assert(wcn3990_join_probe(&ap, true, 0x52) == ETIMEDOUT && commands == 5 && !wcn3990_sta.scan_blocked);
	reset();
	start_status = 1;
	assert(wcn3990_join_probe(&ap, true, 0x52) == EIO && commands == 1 && !wcn3990_sta.scan_blocked);
	assert(wcn3990_auth.peers == 0 && wcn3990_auth.bss == NULL);
	reset();
	give_start = false;
	assert(wcn3990_join_probe(&ap, true, 0x52) == ETIMEDOUT && commands == 3 && !wcn3990_sta.scan_blocked);
	assert(wcn3990_sta.vdev_wait == 0 && wcn3990_auth.peers == 0 && wcn3990_auth.bss == NULL);
	reset();
	give_delete = false;
	assert(wcn3990_join_probe(&ap, true, 0x52) == 0 && commands == 6);
	assert(wcn3990_join_cleanup(&ap, true, true, 0) == EIO && commands == 9 && wcn3990_sta.scan_blocked);
	assert(wcn3990_sta.phase == HAKIOS_STA_OFF && wcn3990_auth.bss == NULL);
	reset();
	uint8_t beacon[84] = { 0 };
	uint8_t *beacon_header = wcn3990_put_tlv(beacon, WMI_TAG_MGMT_RX, 40);
	uint8_t *beacon_frame = wcn3990_put_tlv(beacon + 44, WMI_ARRAY_BYTE, 36);
	wcn3990_wmi_put32(beacon_header, 1);
	wcn3990_wmi_put32(beacon_header + 16, 36);
	beacon_frame[0] = 0x80;
	memcpy(beacon_frame + 10, ap.bssid, 6);
	memcpy(beacon_frame + 16, ap.bssid, 6);
	wcn3990_auth.bss = &ap;
	wcn3990_auth.watch_beacon = true;
	beacon_frame[16] ^= 2;
	wcn3990_auth_wmi_event(WCN3990_WMI_MGMT_RX, beacon, sizeof(beacon));
	assert(!wcn3990_auth.saw_beacon);
	beacon_frame[16] ^= 2;
	wcn3990_auth_wmi_event(WCN3990_WMI_MGMT_RX, beacon, sizeof(beacon));
	assert(wcn3990_auth.saw_beacon && !wcn3990_auth.reply);
	reset();
	uint8_t debug[24] = { 0 };
	uint8_t *records = wcn3990_put_tlv(debug, WMI_ARRAY_BYTE, sizeof(debug) - 4);
	wcn3990_wmi_put32(records + 8, WCN3990_DEBUG_WAL << 10 | 85);
	wcn3990_wmi_put32(records + 16, 1u << 26 | WCN3990_DEBUG_MGMT_TXRX << 10 | 2);
	wcn3990_auth_wmi_event(WCN3990_WMI_DEBUG_MESG, debug, sizeof(debug));
	assert(wcn3990_auth.debug_events == 0);
	wcn3990_auth.tracing = true;
	for (unsigned i = 0; i < 30; ++i) {
		wcn3990_auth_wmi_event(WCN3990_WMI_DEBUG_MESG, debug, sizeof(debug));
	}
	assert(wcn3990_auth.debug_events == 30 && wcn3990_auth.debug_records == 24);
	puts("WCN3990 auth lifecycle and DMA-retention tests passed");
	return 0;
}
