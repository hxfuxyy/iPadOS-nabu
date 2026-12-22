/* Host fixtures for open STA management frame and WMI-TLV encoding. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../include/board/sta.h"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"
#include "../drivers/board/wcn3990_scan_wire.h"
#include "../drivers/board/wcn3990_mlme_wire.h"
#include "../drivers/board/wcn3990_peer_wire.h"

static const uint8_t station[6] = { 2, 1, 2, 3, 4, 5 };
static const uint8_t ap[6] = { 4, 1, 2, 3, 4, 5 };

static void
receiver_header(uint8_t *frame, uint8_t type)
{
	wcn3990_mlme_request(frame, type, ap, station, 0x123);
	memcpy(frame + 16, ap, 6);
}

static void
auth_frames(void)
{
	uint8_t frame[WCN3990_AUTH_LENGTH];
	assert(wcn3990_mlme_auth(frame, station, station, 7) == 0);
	assert(wcn3990_mlme_auth(frame, station, ap, 4096) == 0);
	assert(wcn3990_mlme_auth(frame, station, ap, 0x123) == 30);
	assert(wcn3990_le16(frame) == 0xb0 && wcn3990_le16(frame + 2) == 0);
	assert(memcmp(frame + 4, ap, 6) == 0 && memcmp(frame + 10, station, 6) == 0);
	assert(memcmp(frame + 16, ap, 6) == 0 && wcn3990_le16(frame + 22) == 0x1230);
	assert(wcn3990_le16(frame + 24) == 0 && wcn3990_le16(frame + 26) == 1);
	assert(wcn3990_le16(frame + 28) == 0);

	receiver_header(frame, 0xb0);
	wcn3990_mlme_put16(frame + 26, 2);
	uint16_t status = 0xffff;
	for (unsigned size = 0; size < sizeof(frame); size++) {
		assert(!wcn3990_mlme_auth_reply(frame, size, station, ap, &status));
	}
	assert(status == 0xffff);
	assert(wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status) && status == 0);
	wcn3990_mlme_put16(frame + 28, 13);
	assert(wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status) && status == 13);
	frame[1] = 8;
	assert(wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status));
	frame[1] = 0x40;
	assert(!wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status));
	frame[1] = 0;
	frame[22] |= 1;
	assert(!wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status));
	frame[22] &= 0xf0;
	wcn3990_mlme_put16(frame + 24, 1);
	assert(!wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status));
	wcn3990_mlme_put16(frame + 24, 0);
	wcn3990_mlme_put16(frame + 26, 1);
	assert(!wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status));
	wcn3990_mlme_put16(frame + 26, 2);
	for (unsigned address = 4; address <= 16; address += 6) {
		frame[address] ^= 2;
		assert(!wcn3990_mlme_auth_reply(frame, sizeof(frame), station, ap, &status));
		frame[address] ^= 2;
	}
}

static void
association_frames(void)
{
	struct hakios_sta_bss bss = {
		.ssid = "test", .ssid_length = 4, .capability = 0x421, .frequency = 2412,
		.elements_length = 17,
		.elements = { 1, 8, 0x82, 4, 11, 22, 0x8c, 18, 24, 36,
		              50, 5, 48, 72, 96, 108, 12 },
	};
	memcpy(bss.bssid, ap, 6);
	uint8_t out[WCN3990_ASSOC_LENGTH];
	const uint8_t expected[] = { 0, 4, 't', 'e', 's', 't', 1, 8, 2, 4, 11, 22, 12, 18, 24, 36,
		                      50, 4, 48, 72, 96, 108 };
	assert(wcn3990_mlme_assoc(out, station, &bss, 7, 0) == 0);
	assert(wcn3990_mlme_assoc(out, station, &bss, 7, 3) == 28 + sizeof(expected));
	assert(wcn3990_le16(out) == 0 && wcn3990_le16(out + 22) == 0x70);
	assert(memcmp(out + 4, ap, 6) == 0 && memcmp(out + 10, station, 6) == 0);
	assert(wcn3990_le16(out + 24) == 0x421 && wcn3990_le16(out + 26) == 3);
	assert(memcmp(out + 28, expected, sizeof(expected)) == 0);
	bss.elements_length--;
	assert(wcn3990_mlme_assoc(out, station, &bss, 7, 3) == 0);
	bss.elements_length++;
	bss.frequency = 5180;
	assert(wcn3990_mlme_assoc(out, station, &bss, 7, 3) == 0);
	bss.elements[2] = 2;
	assert(wcn3990_mlme_assoc(out, station, &bss, 7, 3) == 44);
	assert(wcn3990_le16(out + 24) == 1);
	struct wcn3990_bss_phy phy = {
		.phymode = WCN3990_MODE_11AC_VHT80, .center_freq1 = 5210,
		.ht_caps = 0x016f, .vht_caps = 0x038001b2,
		.ht_mcs = { 0xff, 0xff }, .vht_rx_mcs_map = 0xfffa, .vht_tx_mcs_map = 0xfffa,
		.width = 80, .nss = 2, .ht = true, .vht = true, .qos = true,
	};
	uint8_t out_phy[WCN3990_ASSOC_MAX_LENGTH];
	unsigned phy_len = wcn3990_mlme_assoc_with_phy(out_phy, station, &bss, 7, 3, NULL, 0, &phy, 2);
	assert(phy_len == 44 + WCN3990_ASSOC_HT_LENGTH + WCN3990_ASSOC_VHT_LENGTH + WCN3990_ASSOC_WMM_LENGTH);
	assert(out_phy[44] == 45 && out_phy[45] == 26 && out_phy[49] == 0xff && out_phy[50] == 0xff);
	assert(out_phy[44 + 28] == 191 && out_phy[44 + 29] == 12);
	assert(out_phy[44 + 28 + 14] == 221 && out_phy[44 + 28 + 15] == 7);

	uint8_t peer_cmd[WCN3990_PEER_ASSOC_SIZE];
	uint8_t leg_rates[] = { 12, 18, 24, 36, 48, 72, 96, 108 };
	unsigned peer_len = wcn3990_peer_assoc_with_phy(peer_cmd, ap, 20, 0x0011, leg_rates, 8,
	    WCN3990_PEER_FLAG_NEED_PTK, WCN3990_MODE_11A, &phy);
	assert(peer_len == 204 + 8 + 16);
	assert(wcn3990_le32(peer_cmd + 24) & (WCN3990_PEER_FLAG_QOS | WCN3990_PEER_FLAG_HT |
	    WCN3990_PEER_FLAG_40MHZ | WCN3990_PEER_FLAG_VHT | WCN3990_PEER_FLAG_80MHZ | WCN3990_PEER_FLAG_SPATIAL_MUX));
	assert(wcn3990_le32(peer_cmd + 52) == 2);
	assert(wcn3990_le32(peer_cmd + 60) == WCN3990_MODE_11AC_VHT80);
	assert(wcn3990_le32(peer_cmd + 76) == 16);
	bss.capability |= 0x10;
	assert(wcn3990_mlme_assoc(out, station, &bss, 7, 3) == 0);

	uint8_t reply[33] = { 0 };
	receiver_header(reply, 0x10);
	wcn3990_mlme_put16(reply + 28, 0xc100);
	reply[30] = 1;
	reply[31] = 1;
	reply[32] = 12;
	uint16_t status = 1, aid = 0;
	assert(!wcn3990_mlme_assoc_reply(reply, sizeof(reply) - 1, station, ap, &status, &aid));
	assert(wcn3990_mlme_assoc_reply(reply, sizeof(reply), station, ap, &status, &aid));
	assert(status == 0 && aid == 0x100);
	wcn3990_mlme_put16(reply + 28, 0x100);
	assert(!wcn3990_mlme_assoc_reply(reply, sizeof(reply), station, ap, &status, &aid));
	wcn3990_mlme_put16(reply + 28, 0xc000 | 2008);
	assert(!wcn3990_mlme_assoc_reply(reply, sizeof(reply), station, ap, &status, &aid));
	wcn3990_mlme_put16(reply + 26, 17);
	assert(wcn3990_mlme_assoc_reply(reply, sizeof(reply), station, ap, &status, &aid));
	assert(status == 17 && aid == 0);
}

static void
wmi_transport(void)
{
	uint8_t auth[WCN3990_AUTH_LENGTH], tx[WCN3990_MGMT_TX_SIZE];
	const uint64_t addr = 0x1234567890ull;
	const uint32_t descriptor = 0xadbcu;
	assert(wcn3990_mlme_auth(auth, station, ap, 0) == sizeof(auth));
	memset(tx, 0xa5, sizeof(tx));
	assert(wcn3990_mlme_tx(tx, descriptor, 0, auth, sizeof(auth)) == 0);
	assert(wcn3990_mlme_tx(tx, descriptor, addr | 1, auth, sizeof(auth)) == 0);
	assert(wcn3990_mlme_tx(tx, descriptor, addr, auth, 23) == 0);
	assert(wcn3990_mlme_tx(tx, descriptor, addr, auth, sizeof(auth)) == 76);
	assert(wcn3990_le32(tx) == 0x01a60024 && wcn3990_le32(tx + 4) == 0);
	assert(wcn3990_le32(tx + 8) == descriptor && wcn3990_le32(tx + 12) == 0);
	assert(wcn3990_le32(tx + 16) == (uint32_t)addr && wcn3990_le32(tx + 20) == addr >> 32);
	assert(wcn3990_le32(tx + 24) == 30 && wcn3990_le32(tx + 28) == 30);
	assert(wcn3990_le32(tx + 32) == 0 && wcn3990_le32(tx + 36) == 0);
	assert(wcn3990_le32(tx + 40) == 0x00110020);
	assert(memcmp(tx + 44, auth, 30) == 0 && tx[74] == 0 && tx[75] == 0 && tx[76] == 0xa5);
	assert(wcn3990_mlme_tx(tx, descriptor, UINT64_C(1) << 37, auth, sizeof(auth)) == 0);
	uint8_t association[71];
	memset(association, 0x5a, sizeof(association));
	association[0] = 0;
	assert(wcn3990_mlme_tx(tx, descriptor, addr, association, sizeof(association)) == sizeof(tx));
	assert(wcn3990_le32(tx + 24) == 71 && wcn3990_le32(tx + 28) == 64);
	assert(memcmp(tx + 44, association, 64) == 0);

	uint8_t complete[20] = { 0 };
	struct wcn3990_mgmt_completion completion = { .status = 0xffff };
	uint8_t *p = wcn3990_put_tlv(complete, 423, 16);
	wcn3990_wmi_put32(p, descriptor);
	wcn3990_wmi_put32(p + 4, 2);
	assert(!wcn3990_mlme_tx_complete(complete, sizeof(complete) - 1, descriptor, &completion));
	assert(!wcn3990_mlme_tx_complete(complete, sizeof(complete), descriptor + 1, &completion));
	assert(completion.status == 0xffff);
	wcn3990_wmi_put32(complete + 16, 123);
	assert(wcn3990_mlme_tx_complete(complete, sizeof(complete), descriptor, &completion));
	assert(completion.ppdu == 123 && completion.status == 2 && !completion.extended);
	uint8_t extended[44] = { 0 };
	memcpy(extended, complete, sizeof(complete));
	wcn3990_put_tlv(extended, 423, 40);
	wcn3990_wmi_put32(extended + 12, 1);
	wcn3990_wmi_put32(extended + 24, 6000);
	wcn3990_wmi_put32(extended + 28, 5);
	wcn3990_wmi_put32(extended + 32, 1);
	wcn3990_wmi_put32(extended + 36, 23);
	wcn3990_wmi_put32(extended + 40, 2);
	assert(wcn3990_mlme_tx_complete(extended, sizeof(extended), descriptor, &completion));
	assert(completion.extended && completion.pdev == 1 && completion.rate == 6000);
	assert(completion.phy == 5 && completion.retries == 1 && completion.tsf == (UINT64_C(2) << 32 | 23));

	uint8_t message[80] = { 0 };
	uint8_t *header = wcn3990_put_tlv(message, 44, 40);
	uint8_t *frame = wcn3990_put_tlv(message + 44, 17, 32);
	memcpy(frame, auth, sizeof(auth));
	wcn3990_wmi_put32(header, 36);
	wcn3990_wmi_put32(header + 16, sizeof(auth));
	wcn3990_wmi_put32(header + 20, 0x40);
	unsigned length = 0;
	for (unsigned size = 0; size < sizeof(message); size++) {
		assert(wcn3990_mlme_rx(message, size, 5180, &length) == NULL);
	}
	assert(length == 0);
	assert(wcn3990_mlme_rx(message, sizeof(message), 5200, &length) == NULL);
	assert(wcn3990_mlme_rx(message, sizeof(message), 5180, &length) == frame && length == 30);
	wcn3990_wmi_put32(header, 5180);
	assert(wcn3990_mlme_rx(message, sizeof(message), 5180, &length) == frame && length == 30);
	wcn3990_wmi_put32(header + 20, 0x41);
	assert(wcn3990_mlme_rx(message, sizeof(message), 5180, &length) == NULL);
	wcn3990_wmi_put32(header + 20, 0);
	wcn3990_wmi_put32(header + 16, 33);
	assert(wcn3990_mlme_rx(message, sizeof(message), 5180, &length) == NULL);
}

static void
beacon_signal(void)
{
	uint8_t message[84] = { 0 };
	uint8_t *header = wcn3990_put_tlv(message, WMI_TAG_MGMT_RX, 40);
	uint8_t *frame = wcn3990_put_tlv(message + 44, WMI_ARRAY_BYTE, 36);
	wcn3990_wmi_put32(header, 36);
	wcn3990_wmi_put32(header + 4, 21);
	wcn3990_wmi_put32(header + 16, 36);
	frame[0] = 0x80;
	memcpy(frame + 10, ap, 6);
	memcpy(frame + 16, ap, 6);

	unsigned length;
	uint32_t snr;
	int16_t rssi;
	assert(wcn3990_mlme_rx_snr(message, sizeof(message), 5180, &length, &snr) == frame);
	assert(wcn3990_beacon_rssi(frame, length, ap, snr, &rssi) && rssi == -74);
	assert(wcn3990_mlme_rx_snr(message, sizeof(message), 5200, &length, &snr) == NULL);
	assert(!wcn3990_beacon_rssi(frame, length - 1, ap, snr, &rssi));
	assert(wcn3990_beacon_rssi(frame, length, ap, 0, &rssi) && rssi == -95);
	assert(wcn3990_beacon_rssi(frame, length, ap, 95, &rssi) && rssi == 0);
	assert(!wcn3990_beacon_rssi(frame, length, ap, 96, &rssi));
	frame[10] ^= 2;
	assert(!wcn3990_beacon_rssi(frame, length, ap, snr, &rssi));
	frame[10] ^= 2;
	frame[16] ^= 2;
	assert(!wcn3990_beacon_rssi(frame, length, ap, snr, &rssi));
	frame[16] ^= 2;
	frame[0] = 0x50;
	assert(!wcn3990_beacon_rssi(frame, length, ap, snr, &rssi));
}

static void
peer_lifecycle(void)
{
	uint8_t create[WCN3990_PEER_CREATE_SIZE], delete[WCN3990_PEER_DELETE_SIZE];
	wcn3990_peer_create(create, ap);
	assert(wcn3990_le32(create) == 0x00610010 && wcn3990_le32(create + 4) == 0);
	assert(memcmp(create + 8, ap, 6) == 0 && wcn3990_le16(create + 14) == 0);
	assert(wcn3990_le32(create + 16) == 0);
	wcn3990_peer_delete(delete, ap);
	assert(wcn3990_le32(delete) == 0x0062000c && wcn3990_le32(delete + 4) == 0);
	assert(memcmp(delete + 8, ap, 6) == 0 && wcn3990_le16(delete + 14) == 0);

	uint16_t peer = 0xffff;
	uint8_t map[12] = { 3, 0, 0x34, 0x12 };
	memcpy(map + 4, ap, 6);
	assert(!wcn3990_peer_map(map, sizeof(map) - 1, ap, &peer));
	assert(!wcn3990_peer_map(map, sizeof(map), station, &peer));
	map[1] = 1;
	assert(!wcn3990_peer_map(map, sizeof(map), ap, &peer));
	assert(peer == 0xffff);
	map[1] = 0;
	assert(wcn3990_peer_map(map, sizeof(map), ap, &peer) && peer == 0x1234);
	assert(!wcn3990_peer_unmap(map, sizeof(map), peer));
	uint8_t unmap[] = { 4, 0, 0x34, 0x12 };
	assert(!wcn3990_peer_unmap(unmap, sizeof(unmap) - 1, peer));
	assert(!wcn3990_peer_unmap(unmap, sizeof(unmap), peer + 1));
	assert(wcn3990_peer_unmap(unmap, sizeof(unmap), peer));

	uint8_t response[16] = { 0 };
	uint8_t *fixed = wcn3990_put_tlv(response, 451, 12);
	memcpy(fixed + 4, ap, 6);
	assert(!wcn3990_peer_delete_response(response, sizeof(response) - 1, ap));
	assert(!wcn3990_peer_delete_response(response, sizeof(response), station));
	fixed[0] = 1;
	assert(!wcn3990_peer_delete_response(response, sizeof(response), ap));
	fixed[0] = 0;
	assert(wcn3990_peer_delete_response(response, sizeof(response), ap));
}

int
main(void)
{
	auth_frames();
	association_frames();
	wmi_transport();
	beacon_signal();
	peer_lifecycle();
	puts("WCN3990 open STA management wire tests passed");
	return 0;
}
