/* Host tests for the WCN3990 scan wire format. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../include/board/sta.h"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"
#include "../drivers/board/wcn3990_htt.h"
#include "../drivers/board/wcn3990_scan_wire.h"
#include "../drivers/board/wcn3990_join_wire.h"

static void
service_capabilities(void)
{
	uint8_t event[80 + 4 + 96 + 40] = { 0 };
	wcn3990_wmi_put32(event, (32u << 16) | 76);
	wcn3990_wmi_put32(event + 8, 0x01000000);
	wcn3990_wmi_put32(event + 16, 0x5f414351);
	wcn3990_wmi_put32(event + 20, 0x4c4d);
	wcn3990_wmi_put32(event + 40, 2);
	uint8_t *bitmap = wcn3990_put_tlv(event + 80, 16, 96);
	bitmap[64] = 2;
	bitmap[76] = 1 | 8;
	bitmap[92] = 1;
	uint8_t *reg = wcn3990_put_tlv(event + 180, 33, 36);
	wcn3990_wmi_put32(reg, 0x60);
	wcn3990_wmi_put32(reg + 4, 7);
	struct wcn3990_wmi_service service;
	assert(wcn3990_wmi_service_parse(event, sizeof(event), &service));
	assert(service.full_reorder && service.mgmt_tx_wmi && service.peer_assoc_conf && service.sync_delete);
	assert(service.reg_capabilities && service.eeprom_rd == 0x60 && service.eeprom_rd_ext == 7);
	assert(service.rf_chains == 2);

	wcn3990_put_tlv(event + 80, 16, 80);
	assert(wcn3990_wmi_service_parse(event, 84 + 80, &service));
	assert(service.full_reorder && service.mgmt_tx_wmi && !service.sync_delete);
	wcn3990_put_tlv(event + 80, 16, 68);
	assert(wcn3990_wmi_service_parse(event, 84 + 68, &service));
	assert(service.full_reorder && !service.mgmt_tx_wmi && !service.sync_delete);
	wcn3990_put_tlv(event + 80, 16, 96);
	assert(!wcn3990_wmi_service_parse(event, sizeof(event) - 1, &service));
}

static void
country_rules(void)
{
	uint8_t command[12], event[80] = { 0 };
	assert(wcn3990_country_code("UA") && !wcn3990_country_code("00"));
	wcn3990_set_country(command, "UA");
	assert(wcn3990_le32(command) == 0x025f0008 && wcn3990_le32(command + 4) == 1);
	assert(wcn3990_le32(command + 8) == 0x4155);
	wcn3990_put_tlv(event, WMI_TAG_COUNTRY_RULES, 56);
	wcn3990_wmi_put32(event + 12, 0x4155);
	wcn3990_wmi_put32(event + 16, 2);
	wcn3990_wmi_put32(event + 52, 1);
	uint8_t *rule = wcn3990_put_tlv(wcn3990_put_tlv(event + 60, WMI_ARRAY_STRUCT, 16), WMI_TAG_REG_RULE, 12);
	wcn3990_wmi_put32(rule, (uint32_t)2482 << 16 | 2402);
	wcn3990_wmi_put32(rule + 4, 20u << 16 | 20);
	assert(wcn3990_country_allows(event, sizeof(event), "UA", 2457));
	assert(!wcn3990_country_allows(event, sizeof(event), "CN", 2457));
	assert(!wcn3990_country_allows(event, sizeof(event), "UA", 2472));
	assert(!wcn3990_country_allows(event, sizeof(event) - 1, "UA", 2457));
	wcn3990_wmi_put32(rule + 8, 1);
	assert(!wcn3990_country_allows(event, sizeof(event), "UA", 2457));
	wcn3990_wmi_put32(rule + 8, 0);
	wcn3990_wmi_put32(rule + 4, 4u << 16 | 20);
	assert(!wcn3990_country_allows(event, sizeof(event), "UA", 2457));

	wcn3990_wmi_put32(event + 24, 0x52);
	wcn3990_wmi_put32(event + 28, 2);
	wcn3990_wmi_put32(event + 44, 20);
	wcn3990_wmi_put32(event + 48, 80);
	wcn3990_wmi_put32(event + 52, 0);
	wcn3990_wmi_put32(event + 56, 1);
	wcn3990_wmi_put32(rule, 5730u << 16 | 5490);
	wcn3990_wmi_put32(rule + 4, 20u << 16 | 80);
	wcn3990_wmi_put32(rule + 8, (1u << 1) | (1u << 3));
	assert(wcn3990_country_allows_sta(event, sizeof(event), "UA", 5720, true, false));
	assert(!wcn3990_country_allows(event, sizeof(event), "UA", 5720));
	assert(!wcn3990_country_allows_sta(event, sizeof(event), "UA", 5260, true, false));
	rule[9] = 2;
	assert(!wcn3990_country_allows_sta(event, sizeof(event), "UA", 5720, true, false));
	assert(wcn3990_country_allows_sta(event, sizeof(event), "UA", 5720, true, true));
	rule[8] |= 1;
	assert(!wcn3990_country_allows_sta(event, sizeof(event), "UA", 5720, true, true));

	struct hakios_sta_bss bss = {
		.frequency = 5720,
		.elements_length = 12,
		.elements = { 7, 10, 'U', 'A', ' ', 52, 4, 20, 100, 12, 20, 0 },
	};
	char cc[3];
	assert(wcn3990_bss_country(&bss, cc) && strcmp(cc, "UA") == 0);
	bss.frequency = 5320;
	assert(wcn3990_bss_country(&bss, cc));
	bss.frequency = 5500;
	bss.elements[10] = 4;
	assert(!wcn3990_bss_country(&bss, cc));
	bss.elements[10] = 20;
	bss.elements[11] = 1;
	assert(!wcn3990_bss_country(&bss, cc));
	bss.elements_length--;
	assert(!wcn3990_bss_country(&bss, cc));
}

static void
command_layout(void)
{
	uint8_t scan[WCN3990_SCAN_CMD_SIZE];
	uint16_t frequencies[] = { 2412, 5180 };
	unsigned length = wcn3990_start_scan(scan, 0xa042, frequencies, 2, 130);
	assert(length == 136);
	assert(wcn3990_le32(scan) == 0x004d0064);
	assert(wcn3990_le32(scan + 4) == 0xa042);
	assert(wcn3990_le32(scan + 8) == 0xa001);
	assert(wcn3990_le32(scan + 24) == 130);
	assert(wcn3990_le32(scan + 60) == 0x21);
	assert(wcn3990_le32(scan + 68) == 2);
	assert(wcn3990_le32(scan + 104) == 0x00100008);
	assert(wcn3990_le32(scan + 108) == 2412 && wcn3990_le32(scan + 112) == 5180);
	assert(wcn3990_le32(scan + 116) == 0x00130000 && wcn3990_le32(scan + 120) == 0x00130008);
	assert(scan[124] == 0xff && scan[129] == 0xff && scan[130] == 0 && scan[131] == 0);
	assert(wcn3990_le32(scan + 132) == 0x00110000);
	assert(wcn3990_start_scan(scan, 0xa042, frequencies, 0, 130) == 0);

	uint8_t probe[WCN3990_PROBE_CMD_SIZE];
	struct hakios_sta_bss target = { .frequency = 2412, .ssid = "test", .ssid_length = 4 };
	assert(wcn3990_start_probe(probe, 0xa042, &target) == sizeof(probe));
	assert(wcn3990_le32(probe) == 0x004d009c && wcn3990_le32(probe + 60) == 0x82c);
	assert(wcn3990_le32(probe + 68) == 1 && wcn3990_le32(probe + 80) == 0 && wcn3990_le32(probe + 84) == 2);
	assert(wcn3990_le32(probe + 160) == 0x00100004 && wcn3990_le32(probe + 164) == 2412);
	assert(wcn3990_le32(probe + 168) == 0x00130024 && wcn3990_le32(probe + 172) == 4);
	assert(memcmp(probe + 176, "test", 4) == 0 && wcn3990_le32(probe + 236) == 0x00130000);
	target.frequency = 2472;
	assert(wcn3990_start_probe(probe, 0xa042, &target) == 0);
	target.frequency = 5260;
	assert(wcn3990_start_probe(probe, 0xa042, &target) == 0);
	target.frequency = 5720;
	assert(wcn3990_start_probe(probe, 0xa042, &target) == 0);

	uint8_t channels[WCN3990_CHANNEL_LIST_SIZE];
	wcn3990_channel_list(channels, 0, false);
	assert(wcn3990_le32(channels) == 0x004f000c);
	assert(wcn3990_le32(channels + 4) == 22);
	assert(wcn3990_le32(channels + 8) == 0 && wcn3990_le32(channels + 12) == 0);
	assert(wcn3990_le32(channels + 20) == 0x00500018);
	assert(wcn3990_le32(channels + 24) == 2412 && wcn3990_le32(channels + 36) == 0x81);
	assert(wcn3990_le32(channels + 24 + 11 * 28) == 2467);
	assert(wcn3990_le32(channels + 24 + 12 * 28) == 2472);
	assert(wcn3990_le32(channels + 24 + 13 * 28) == 5180);
	assert(wcn3990_le32(channels + 36 + 13 * 28) == 0x80);

	assert(wcn3990_make_channel_list(channels, wcn3990_scan_frequencies,
	    WCN3990_SCAN_CHANNELS, 5260, false) == sizeof(channels));
	assert(wcn3990_le32(channels + 4) == 38);
	assert(wcn3990_le32(channels + 36 + 13 * 28) == 0x80);
	assert(wcn3990_le32(channels + 24 + 22 * 28) == 5260);
	assert(wcn3990_le32(channels + 24 + 25 * 28) == 5320);
	assert(wcn3990_le32(channels + 24 + 26 * 28) == 5500);
	assert(wcn3990_le32(channels + 24 + 37 * 28) == 5720);
	for (unsigned i = WCN3990_LEGACY_CHANNELS; i < WCN3990_SCAN_CHANNELS; i++) {
		assert(wcn3990_le32(channels + 36 + i * 28) == (WCN3990_CHAN_PASSIVE | WCN3990_CHAN_DFS));
	}
	assert(wcn3990_start_scan(scan, 0xa042, wcn3990_scan_frequencies,
	    WCN3990_SCAN_CHANNELS, 130) == sizeof(scan));
	assert(wcn3990_le32(scan + 60) == 0x21 && wcn3990_le32(scan + 68) == 38);

	wcn3990_channel_list(channels, 2412, false);
	assert(wcn3990_le32(channels + 36) == 1);
	assert(wcn3990_le32(channels + 40) == 0x00050500);
	assert(wcn3990_le32(channels + 36 + 10 * 28) == 0x81);
	assert(wcn3990_le32(channels + 36 + 11 * 28) == 0x81);
	assert(wcn3990_le32(channels + 36 + 13 * 28) == 0x80);
	uint8_t reg[WCN3990_PDEV_REGDOMAIN_SIZE];
	assert(!wcn3990_auth_regdomain(reg, 0));
	assert(wcn3990_auth_regdomain(reg, 0x809c));
	assert(wcn3990_le32(reg) == 0x00510040);
	assert(wcn3990_le32(reg + 4) == 0 && wcn3990_le32(reg + 8) == 0x52);
	assert(wcn3990_le32(reg + 12) == 0x52 && wcn3990_le32(reg + 16) == 0x52);
	assert(wcn3990_le32(reg + 20) == 0x30 && wcn3990_le32(reg + 24) == 0x10);
	for (unsigned i = 28; i < sizeof(reg); i += 4) {
		assert(wcn3990_le32(reg + i) == 0);
	}

	uint8_t bank[WCN3990_HTT_BANK_CMD_SIZE];
	wcn3990_htt_bank_command(bank, UINT64_C(0x2a01ec000));
	assert(wcn3990_le32(bank) == 0x48010006);
	assert(wcn3990_le32(bank + 4) == 0xa01ec000 && wcn3990_le32(bank + 8) == 2);
	assert(wcn3990_le32(bank + 36) == 1055u << 16);
	assert(wcn3990_le32(bank + 52) == 0 && wcn3990_le32(bank + 60) == 1);

	uint8_t ring[WCN3990_HTT_RING_CMD_SIZE];
	wcn3990_htt_ring_command(ring, 0xa0053000, 0xa0052000, 512, 255, 2048);
	assert(wcn3990_le32(ring) == 0x102 && wcn3990_le32(ring + 4) == 0xa0053000);
	assert(wcn3990_le32(ring + 8) == 0 && wcn3990_le32(ring + 12) == 0xa0052000);
	assert(wcn3990_le32(ring + 16) == 0 && wcn3990_le32(ring + 20) == 0x08000200);
	assert(wcn3990_le32(ring + 24) == 0x00ff0fff && wcn3990_le16(ring + 30) == 90);
}

static void
htt_data_tx(void)
{
	uint8_t packet[64], command[WCN3990_HTT_DATA_CMD_SIZE], fragment[WCN3990_HTT_FRAG_DESC_SIZE];
	const uint64_t fragment_iova = UINT64_C(0x1a01ec048), payload_iova = UINT64_C(0x1a01ff800);
	for (unsigned i = 0; i < sizeof(packet); ++i) {
		packet[i] = (uint8_t)(i + 1);
	}
	assert(wcn3990_htt_data_command(command, 1, 0, fragment_iova, packet, sizeof(packet)) == 72);
	assert(wcn3990_le32(command) == 0x0c004001);
	assert(wcn3990_le32(command + 4) == 0x00010040);
	assert(wcn3990_le32(command + 8) == (uint32_t)fragment_iova);
	assert(wcn3990_le32(command + 12) == 1 && wcn3990_le32(command + 16) == 0xffff);
	assert(memcmp(command + 20, packet, 50) == 0 && command[70] == 0 && command[71] == 0);
	assert(wcn3990_htt_data_command(command, 1, 0, fragment_iova, packet, 15) == 36 && command[35] == 0);
	assert(wcn3990_htt_data_command(command, 1, 0, fragment_iova, packet, 13) == 0);
	assert(wcn3990_htt_data_command(command, 1, 0, fragment_iova, packet, 1515) == 0);
	assert(wcn3990_htt_data_command(command, 1, 0, fragment_iova + 1, packet, 64) == 0);
	assert(wcn3990_htt_data_command(command, WCN3990_WMI_MSDUS, 0, fragment_iova, packet, 64) == 0);

	wcn3990_htt_tx_fragment(fragment, payload_iova, 64);
	assert(wcn3990_le32(fragment + 24) == (uint32_t)payload_iova);
	assert(wcn3990_le32(fragment + 28) == (64u << 16 | 1));
	for (unsigned i = 0; i < sizeof(fragment); ++i) {
		if (i < 24 || i >= 32) {
			assert(fragment[i] == 0);
		}
	}

	uint8_t done[] = { 7, 0x82, 2, 0, 9, 0, 1, 0 };
	unsigned status = 99;
	assert(!wcn3990_htt_data_completed(done, sizeof(done) - 1, 1, &status));
	assert(!wcn3990_htt_data_completed(done, sizeof(done), 2, &status) && status == 99);
	assert(wcn3990_htt_data_completed(done, sizeof(done), 1, &status) && status == 2);
}

static void
join_preparation(void)
{
	struct hakios_sta_bss bss[] = {
		{ .bssid = { 2, 1 }, .ssid = "test", .ssid_length = 4, .rssi = -70, .frequency = 2412 },
		{ .bssid = { 2, 2 }, .ssid = "test", .ssid_length = 4, .rssi = -55, .frequency = 5180 },
		{ .bssid = { 2, 3 }, .ssid = "test", .ssid_length = 4, .rssi = -40, .frequency = 2412,
		  .capability = 0x10, .beacon_interval = 100 },
		{ .bssid = { 2, 4 }, .ssid = "testing", .ssid_length = 7, .rssi = -30, .frequency = 2412 },
	};
	struct hakios_sta_join join = { .ssid = "test", .ssid_length = 4 };
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[1]);
	bss[1].frequency = 5260;
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[0]);
	memcpy(join.bssid, bss[1].bssid, 6);
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[1]);
	bss[1].frequency = 5180;
	memcpy(join.bssid, bss[0].bssid, 6);
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[0]);
	join.security = HAKIOS_STA_WPA2_PSK;
	assert(wcn3990_join_bss(bss, 4, &join) == NULL);
	memset(join.bssid, 0, 6);
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[2]);
	join.security = HAKIOS_STA_WPA2_8021X;
	assert(wcn3990_join_valid(&join) && wcn3990_join_bss(bss, 4, &join) == &bss[2]);
	join.security = HAKIOS_STA_WPA2_8021X + 1;
	assert(!wcn3990_join_valid(&join) && wcn3990_join_bss(bss, 4, &join) == NULL);
	join.security = HAKIOS_STA_WPA2_PSK;
	join.bssid[0] = 1;
	assert(wcn3990_join_bss(bss, 4, &join) == NULL);
	memset(join.bssid, 0, 6);
	join.ssid_length = 33;
	assert(wcn3990_join_bss(bss, 4, &join) == NULL);

	const uint8_t address[6] = { 2, 1, 2, 3, 4, 5 };
	uint8_t create[WCN3990_VDEV_CREATE_SIZE];
	assert(wcn3990_vdev_create(create, address, false) == 24);
	assert(wcn3990_le32(create) == 0x00560014 && memcmp(create + 16, address, 6) == 0);
	assert(wcn3990_vdev_create(create, address, true) == 76);
	assert(wcn3990_le32(create) == 0x00560024 && memcmp(create + 16, address, 6) == 0);
	assert(wcn3990_le32(create + 24) == 2 && wcn3990_le32(create + 28) == 1);
	assert(wcn3990_le32(create + 40) == 0x00120020);
	assert(wcn3990_le32(create + 44) == 0x019b000c && wcn3990_le32(create + 60) == 0x019b000c);
	assert(wcn3990_le32(create + 48) == 0 && wcn3990_le32(create + 64) == 1);
	assert(wcn3990_le32(create + 52) == 1 && wcn3990_le32(create + 56) == 1);
	assert(wcn3990_le32(create + 68) == 1 && wcn3990_le32(create + 72) == 1);
	assert(wcn3990_vdev_create_streams(create, address, true, 2) == 76);
	assert(wcn3990_le32(create + 52) == 2 && wcn3990_le32(create + 56) == 2);
	assert(wcn3990_le32(create + 68) == 2 && wcn3990_le32(create + 72) == 2);

	uint8_t start[WCN3990_VDEV_START_SIZE], stop[WCN3990_VDEV_STOP_SIZE];
	wcn3990_vdev_start(start, &bss[2], false, 0x52);
	assert(sizeof(start) == 140 && wcn3990_le32(start) == 0x00580068);
	assert(wcn3990_le32(start + 4) == 0 && wcn3990_le32(start + 8) == 0);
	assert(wcn3990_le32(start + 12) == 100 && wcn3990_le32(start + 72) == 1);
	assert(wcn3990_le32(start + 92) == 0 && wcn3990_le32(start + 108) == 0x00500018);
	assert(wcn3990_le32(start + 112) == 2412 && wcn3990_le32(start + 116) == 2412);
	assert(wcn3990_le32(start + 124) == 0x81 && wcn3990_le32(start + 136) == 0x00120000);
	wcn3990_vdev_start(start, &bss[2], true, 0x52);
	assert(wcn3990_le32(start + 16) == 1 && wcn3990_le32(start + 20) == 8);
	assert(wcn3990_le32(start + 24) == bss[2].ssid_length);
	assert(memcmp(start + 28, bss[2].ssid, bss[2].ssid_length) == 0);
	struct hakios_sta_bss invalid = bss[2];
	invalid.ssid_length = sizeof(invalid.ssid) + 1;
	uint8_t invalid_start[WCN3990_VDEV_START_SIZE];
	wcn3990_vdev_start(invalid_start, &invalid, true, 0x52);
	assert(wcn3990_le32(invalid_start + 24) == 0);
	assert(wcn3990_le32(start + 72) == 0 && wcn3990_le32(start + 124) == 1);
	assert(wcn3990_le32(start + 76) == 1 && wcn3990_le32(start + 80) == 1);
	assert(wcn3990_le32(start + 92) == 0x52);
	assert(wcn3990_le32(start + 128) == 0x00050500 && wcn3990_le32(start + 132) == 0x00000500);
	struct hakios_sta_bss ht = bss[2];
	memset(ht.elements, 0, sizeof(ht.elements));
	ht.elements[0] = 45;
	ht.elements[1] = 26;
	ht.elements[28] = 61;
	ht.elements[29] = 22;
	ht.elements[30] = (uint8_t)((ht.frequency - 2407) / 5);
	ht.elements_length = 52;
	assert(wcn3990_bss_ht20(&ht));
	wcn3990_vdev_start(start, &ht, true, 0x52);
	assert(wcn3990_le32(start + 124) == 0x805);
	ht.elements[30] ^= 1;
	assert(!wcn3990_bss_ht20(&ht));

	assert(wcn3990_auth_channel(2412) && wcn3990_auth_channel(2462));
	assert(wcn3990_auth_channel(5180) && wcn3990_auth_channel(5240) &&
	    wcn3990_auth_channel(5745) && wcn3990_auth_channel(5825));
	assert(!wcn3990_auth_channel(2463) && !wcn3990_auth_channel(2472) &&
	    !wcn3990_auth_channel(5260) && !wcn3990_auth_channel(5500));
	wcn3990_vdev_start(start, &bss[1], true, 0x52);
	assert(wcn3990_le32(start + 72) == 0);
	assert(wcn3990_le32(start + 112) == 5180 && wcn3990_le32(start + 124) == 0);
	struct hakios_sta_bss ht5 = bss[1];
	ht5.frequency = 5745;
	memset(ht5.elements, 0, sizeof(ht5.elements));
	ht5.elements[0] = 45;
	ht5.elements[1] = 26;
	ht5.elements[28] = 61;
	ht5.elements[29] = 22;
	ht5.elements[30] = 149;
	ht5.elements_length = 52;
	assert(wcn3990_bss_ht20(&ht5));
	wcn3990_vdev_start(start, &ht5, true, 0x52);
	assert(wcn3990_le32(start + 112) == 5745 && wcn3990_le32(start + 124) == 0x804);

	struct hakios_sta_bss vht80 = bss[1];
	vht80.frequency = 5220;
	memset(vht80.elements, 0, sizeof(vht80.elements));
	vht80.elements[0] = 45;
	vht80.elements[1] = 26;
	vht80.elements[2] = 0x6f;
	vht80.elements[3] = 0x01;
	vht80.elements[4] = 0x17;
	vht80.elements[5] = 0xff;
	vht80.elements[6] = 0xff;
	vht80.elements[28] = 61;
	vht80.elements[29] = 22;
	vht80.elements[30] = 44;
	vht80.elements[31] = 0x05;
	vht80.elements[52] = 191;
	vht80.elements[53] = 12;
	vht80.elements[54] = 0x32;
	vht80.elements[55] = 0x01;
	vht80.elements[58] = 0xfa;
	vht80.elements[59] = 0xff;
	vht80.elements[62] = 0xfa;
	vht80.elements[63] = 0xff;
	vht80.elements[66] = 192;
	vht80.elements[67] = 5;
	vht80.elements[68] = 1;
	vht80.elements[69] = 42;
	vht80.elements[73] = 221;
	vht80.elements[74] = 7;
	vht80.elements[75] = 0x00;
	vht80.elements[76] = 0x50;
	vht80.elements[77] = 0xf2;
	vht80.elements[78] = 0x02;
	vht80.elements_length = 82;
	struct wcn3990_bss_phy phy;
	wcn3990_bss_phy_parse(&vht80, 2, &phy);
	assert(phy.ht && phy.vht && phy.qos && phy.width == 80 && phy.nss == 2);
	assert(phy.center_freq1 == 5210 && phy.phymode == WCN3990_MODE_11AC_VHT80);
	wcn3990_vdev_start_sta_phy(start, &vht80, true, 0x52, false, &phy, 2);
	assert(wcn3990_le32(start + 76) == 2 && wcn3990_le32(start + 80) == 2);
	assert(wcn3990_le32(start + 112) == 5220 && wcn3990_le32(start + 116) == 5210);
	assert(wcn3990_le32(start + 124) == (WCN3990_MODE_11AC_VHT80 | WCN3990_CHAN_ALLOW_HT | WCN3990_CHAN_ALLOW_VHT));

	vht80.elements[68] = 0;
	wcn3990_bss_phy_parse(&vht80, 2, &phy);
	assert(phy.width == 40 && phy.center_freq1 == 5230 && phy.phymode == WCN3990_MODE_11AC_VHT40);

	vht80.elements_length = 52;
	wcn3990_bss_phy_parse(&vht80, 2, &phy);
	assert(phy.ht && !phy.vht && phy.width == 40 && phy.center_freq1 == 5230 && phy.phymode == WCN3990_MODE_11NA_HT40);
	struct hakios_sta_bss dfs = bss[1];
	dfs.frequency = 5260;
	wcn3990_vdev_start(start, &dfs, true, 0x52);
	assert(wcn3990_le32(start + 72) == 1 && wcn3990_le32(start + 124) == 0x80);
	wcn3990_vdev_stop(stop);
	assert(wcn3990_le32(stop) == 0x005d0004 && wcn3990_le32(stop + 4) == 0);
	uint8_t down[WCN3990_VDEV_DOWN_SIZE];
	wcn3990_vdev_down(down);
	assert(WCN3990_WMI_VDEV_DOWN == 0x5007);
	assert(wcn3990_le32(down) == 0x005e0004 && wcn3990_le32(down + 4) == WCN3990_SCAN_VDEV);

	uint8_t ps[WCN3990_STA_POWER_SAVE_SIZE];
	wcn3990_sta_power_save(ps, false);
	assert(wcn3990_le32(ps) == 0x006c0008 && wcn3990_le32(ps + 4) == 0);
	assert(wcn3990_le32(ps + 8) == 0);
	wcn3990_sta_power_save(ps, true);
	assert(wcn3990_le32(ps + 8) == 1);

	uint8_t response[20] = { 0 };
	uint32_t status = 0xfeedu;
	struct wcn3990_vdev_radio radio;
	wcn3990_put_tlv(response, 40, 16);
	assert(!wcn3990_vdev_event(0x5001, response, sizeof(response) - 1, &status, &radio));
	assert(!wcn3990_vdev_event(0x5002, response, sizeof(response), &status, &radio));
	wcn3990_wmi_put32(response + 4, 1);
	assert(!wcn3990_vdev_event(0x5001, response, sizeof(response), &status, &radio));
	wcn3990_wmi_put32(response + 4, 0);
	wcn3990_wmi_put32(response + 12, 1);
	assert(!wcn3990_vdev_event(0x5001, response, sizeof(response), &status, &radio));
	wcn3990_wmi_put32(response + 12, 0);
	wcn3990_wmi_put32(response + 16, 2);
	assert(wcn3990_vdev_event(0x5001, response, sizeof(response), &status, &radio) && status == 2);
	wcn3990_wmi_put32(response + 16, 0);
	assert(wcn3990_vdev_event(0x5001, response, sizeof(response), &status, &radio) && status == 0);
	wcn3990_put_tlv(response, 41, 4);
	assert(wcn3990_vdev_event(0x5002, response, 8, &status, &radio) && status == 0);
	assert(!wcn3990_vdev_event(0x5002, response, 7, &status, &radio));
	assert(!radio.present);
	uint8_t extended[44] = { 0 };
	wcn3990_put_tlv(extended, WMI_TAG_VDEV_START_RESPONSE, 40);
	wcn3990_wmi_put32(extended + 20, 3);
	wcn3990_wmi_put32(extended + 28, 1);
	wcn3990_wmi_put32(extended + 32, 1);
	wcn3990_wmi_put32(extended + 36, 2);
	wcn3990_wmi_put32(extended + 40, 5);
	assert(wcn3990_vdev_event(0x5001, extended, sizeof(extended), &status, &radio) && radio.present);
	assert(radio.chain_mask == 3 && radio.pdev == 1 && radio.tx_streams == 1 && radio.rx_streams == 2);
	assert(radio.max_power_dbm == 5);
}

static void
bss_parse(void)
{
	uint8_t event[92] = { 0 };
	uint8_t *header = wcn3990_put_tlv(event, 44, 40);
	uint8_t *frame = wcn3990_put_tlv(event + 44, 17, 44);
	wcn3990_wmi_put32(header, 36);
	wcn3990_wmi_put32(header + 4, 47);
	wcn3990_wmi_put32(header + 16, 44);
	const uint8_t bssid[6] = { 2, 1, 2, 3, 4, 5 };
	frame[0] = 0x80;
	memcpy(frame + 16, bssid, sizeof(bssid));
	frame[32] = 100;
	frame[34] = 0x11;
	const uint8_t ies[] = { 0, 3, 'A', 0, 'P', 1, 1, 0x82 };
	memcpy(frame + 36, ies, sizeof(ies));
	struct hakios_sta_bss bss;
	assert(wcn3990_scan_bss(event, sizeof(event), &bss));
	assert(bss.ssid_length == 3 && memcmp(bss.ssid, ies + 2, 3) == 0);
	assert(memcmp(bss.bssid, bssid, sizeof(bssid)) == 0);
	assert(bss.frequency == 5180 && bss.rssi == -48 && bss.capability == 0x11 && bss.beacon_interval == 100);
	assert(bss.elements_length == sizeof(ies) && memcmp(bss.elements, ies, sizeof(ies)) == 0);
	for (unsigned n = 0; n < sizeof(event); n++) {
		assert(!wcn3990_scan_bss(event, n, &bss));
	}
	const uint8_t station[6] = { 2, 7, 8, 9, 10, 11 };
	memcpy(frame + 4, station, 6);
	memcpy(frame + 10, bssid, 6);
	assert(!wcn3990_probe_reply(event, sizeof(event), station, bssid));
	frame[0] = 0x50;
	assert(wcn3990_probe_reply(event, sizeof(event), station, bssid));
	assert(!wcn3990_probe_reply(event, sizeof(event) - 1, station, bssid));
	assert(!wcn3990_probe_reply(event, sizeof(event), bssid, bssid));
	wcn3990_wmi_put32(header, 144);
	assert(!wcn3990_scan_bss(event, sizeof(event), &bss));
	frame[0] = 0x80;
	assert(wcn3990_scan_bss(event, sizeof(event), &bss) && bss.frequency == 5720);
	frame[0] = 0x50;
	wcn3990_wmi_put32(header, 2412);
	assert(wcn3990_scan_bss(event, sizeof(event), &bss) && bss.frequency == 2412);
	for (unsigned channel = 12; channel <= 13; channel++) {
		wcn3990_wmi_put32(header, channel);
		assert(wcn3990_scan_bss(event, sizeof(event), &bss) && bss.frequency == 2407 + 5 * channel);
	}
	frame[37] = 9;
	assert(!wcn3990_scan_bss(event, sizeof(event), &bss));
	frame[37] = 3;
	wcn3990_wmi_put32(header + 16, 45);
	assert(!wcn3990_scan_bss(event, sizeof(event), &bss));
	wcn3990_wmi_put32(header + 16, 44);
	wcn3990_wmi_put32(header + 20, 1);
	assert(!wcn3990_scan_bss(event, sizeof(event), &bss));

	uint8_t adjacent[96];
	memcpy(adjacent, event, sizeof(event));
	wcn3990_put_tlv(adjacent + 44, WMI_ARRAY_BYTE, 48);
	wcn3990_wmi_put32(adjacent + 4, 2452);
	wcn3990_wmi_put32(adjacent + 20, 47);
	wcn3990_wmi_put32(adjacent + 24, 0);
	memcpy(adjacent + 92, (uint8_t[]){ 3, 1, 10, 0 }, 4);
	assert(wcn3990_scan_bss(adjacent, sizeof(adjacent), &bss) && bss.frequency == 2457);
	wcn3990_wmi_put32(adjacent + 4, 36);
	assert(wcn3990_scan_bss(adjacent, sizeof(adjacent), &bss) && bss.frequency == 5180);
	wcn3990_wmi_put32(adjacent + 4, 2452);
	adjacent[94] = 14;
	assert(wcn3990_scan_bss(adjacent, sizeof(adjacent), &bss) && bss.frequency == 2452);
}

static void
htt_data_rx(void)
{
	const uint32_t base = 0xa0058000u;
	uint8_t slots[WCN3990_HTT_RX_SLOT_COUNT];
	uint8_t event[32] = { 0x12, 16, 42, 0, 0, 0, 2 };
	wcn3990_wmi_put32(event + 8, base + 254 * WCN3990_HTT_RX_STRIDE);
	wcn3990_wmi_put32(event + 20, base);
	assert(wcn3990_htt_rx_slots(event, sizeof(event), base, slots) == 2);
	assert(slots[0] == 254 && slots[1] == 0);
	assert(wcn3990_htt_rx_slots(event, sizeof(event) - 1, base, slots) == 0);
	wcn3990_wmi_put32(event + 20, base + 254 * WCN3990_HTT_RX_STRIDE);
	assert(wcn3990_htt_rx_slots(event, sizeof(event), base, slots) == 0);
	wcn3990_wmi_put32(event + 20, base + 255 * WCN3990_HTT_RX_STRIDE);
	assert(wcn3990_htt_rx_slots(event, sizeof(event), base, slots) == 0);
	wcn3990_wmi_put32(event + 20, base + 1);
	assert(wcn3990_htt_rx_slots(event, sizeof(event), base, slots) == 0);
	wcn3990_wmi_put32(event + 20, base);
	event[24] = 1;
	assert(wcn3990_htt_rx_slots(event, sizeof(event), base, slots) == 0);

	const uint8_t station[] = { 2, 2, 3, 4, 5, 6 }, bssid[] = { 2, 1, 3, 4, 5, 6 };
	const uint8_t source[] = { 2, 4, 3, 4, 5, 6 };
	const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, 0x86, 0xdd, 0x60 };
	uint8_t rx[WCN3990_HTT_RX_STRIDE] = { 0 }, eth[WCN3990_HTT_ETHER_MAX];
	wcn3990_wmi_put32(rx + WCN3990_HTT_RX_ATTENTION, WCN3990_HTT_RX_DONE);
	wcn3990_wmi_put32(rx + WCN3990_HTT_RX_MSDU_START + 8, 1u << 8);
	wcn3990_wmi_put32(rx + WCN3990_HTT_RX_MSDU_END + 16, 3u << 14);
	uint8_t *payload = rx + WCN3990_HTT_RX_PAYLOAD;
	payload[0] = 0x08;
	payload[1] = 0x02;
	memcpy(payload + 4, station, 6);
	memcpy(payload + 10, bssid, 6);
	memcpy(payload + 16, source, 6);
	memcpy(payload + 24, snap, sizeof(snap));
	assert(wcn3990_htt_rx_ethernet(rx, 33, station, bssid, eth) == 15);
	assert(memcmp(eth, station, 6) == 0 && memcmp(eth + 6, source, 6) == 0);
	assert(eth[12] == 0x86 && eth[13] == 0xdd && eth[14] == 0x60);
	assert(wcn3990_htt_rx_ethernet(rx, 31, station, bssid, eth) == 0);
	assert(wcn3990_htt_rx_ethernet(rx, 1800, station, bssid, eth) == 0);
	payload[10] ^= 4;
	assert(wcn3990_htt_rx_ethernet(rx, 33, station, bssid, eth) == 0);
	payload[10] ^= 4;
	payload[1] |= 0x40;
	assert(wcn3990_htt_rx_ethernet(rx, 33, station, bssid, eth) == 0);
	wcn3990_wmi_put32(rx + WCN3990_HTT_RX_MSDU_START + 8, 2u << 8);
	memcpy(payload, eth, 15);
	assert(wcn3990_htt_rx_ethernet(rx, 15, station, bssid, eth) == 15);
	wcn3990_wmi_put32(rx + WCN3990_HTT_RX_ATTENTION, WCN3990_HTT_RX_DONE | (1u << 30));
	assert(wcn3990_htt_rx_ethernet(rx, 15, station, bssid, eth) == 0);
	wcn3990_wmi_put32(rx + WCN3990_HTT_RX_ATTENTION, 0);
	assert(wcn3990_htt_rx_ethernet(rx, 15, station, bssid, eth) == 0);
}

static void
htt_txlog(void)
{
	uint8_t event[16] = { 1, 0, 0, 0, 2, 0, 4 };
	unsigned type, bytes;
	assert(wcn3990_htt_txlog_record(event, sizeof(event), &type, &bytes));
	assert(type == 2 && bytes == 4);
	assert(!wcn3990_htt_txlog_record(event, sizeof(event) - 1, &type, &bytes));
	assert(!wcn3990_htt_txlog_record(event, 11, &type, &bytes));
	event[4] = 0;
	assert(!wcn3990_htt_txlog_record(event, sizeof(event), &type, &bytes));
}

static void
pdev_stats(void)
{
	uint8_t command[WCN3990_PDEV_STATS_REQUEST_SIZE];
	wcn3990_pdev_stats_request(command);
	assert(wcn3990_le32(command) == 0x008f0014 && wcn3990_le32(command + 4) == 4);
	assert(wcn3990_le32(command + 20) == 1);
	uint8_t event[280] = { 0 };
	uint8_t *header = wcn3990_put_tlv(event, WMI_TAG_PDEV_STATS_EVENT, 32);
	wcn3990_wmi_put32(header, 4);
	wcn3990_wmi_put32(header + 4, 1);
	wcn3990_wmi_put32(header + 28, 1);
	uint8_t *data = wcn3990_put_tlv(event + 36, WMI_ARRAY_BYTE, 240);
	wcn3990_wmi_put32(data + 4, 50);
	wcn3990_wmi_put32(data + 48, 2);
	wcn3990_wmi_put32(data + 56, 3);
	wcn3990_wmi_put32(data + 60, 4);
	wcn3990_wmi_put32(data + 100, 5);
	wcn3990_wmi_put32(data + 64, 6);
	wcn3990_wmi_put32(data + 72, 7);
	wcn3990_wmi_put32(data + 108, 8);
	wcn3990_wmi_put32(data + 120, 9);
	struct wcn3990_tx_counters stats;
	assert(wcn3990_pdev_tx_counters(event, sizeof(event), &stats));
	assert(stats.pdev == 1 && stats.frames == 50 && stats.local_enqueued == 2 &&
	    stats.hw_queued == 3 && stats.hw_reaped == 4 && stats.illegal_rate == 5);
	assert(stats.underrun == 6 && stats.aborts == 7 && stats.timeout == 8 && stats.phy_underrun == 9);
	assert(!wcn3990_pdev_tx_counters(event, sizeof(event) - 1, &stats));
	wcn3990_wmi_put32(header + 4, 0);
	assert(!wcn3990_pdev_tx_counters(event, sizeof(event), &stats));
}

static void
credits_and_mac(void)
{
	uint8_t frame[] = { 2, 2, 12, 0, 12, 0, 0, 0, 1, 8, 0, 0, 1, 2, 0, 0, 2, 1, 0, 0 };
	assert(wcn3990_htc_credits(frame, sizeof(frame), 2) == 1);
	assert(wcn3990_htc_credits(frame, sizeof(frame), 1) == 2);
	assert(wcn3990_htc_credits(frame, sizeof(frame) - 1, 2) == 0);
	frame[9] = 7;
	assert(wcn3990_htc_credits(frame, sizeof(frame), 2) == 0);

	uint8_t mac[6], same[6], different[6];
	wcn3990_serial_mac(mac, (const uint8_t *)"unit-1", 6);
	wcn3990_serial_mac(same, (const uint8_t *)"unit-1", 6);
	wcn3990_serial_mac(different, (const uint8_t *)"unit-2", 6);
	assert(wcn3990_unicast(mac) && (mac[0] & 2));
	assert(memcmp(mac, same, 6) == 0 && memcmp(mac, different, 6) != 0);
}

static void
sta_power_save_wire(void)
{
	uint8_t vparam[WCN3990_STA_VDEV_SET_PARAM_SIZE];
	wcn3990_sta_vdev_set_param(vparam, WCN3990_VDEV_PARAM_LISTEN_INTERVAL, WCN3990_STA_LISTEN_INTERVAL_DARK);
	assert(wcn3990_le32(vparam) == ((uint32_t)WMI_TAG_STA_VDEV_SET_PARAM << 16 | 12u));
	assert(wcn3990_le32(vparam + 4) == WCN3990_SCAN_VDEV);
	assert(wcn3990_le32(vparam + 8) == WCN3990_VDEV_PARAM_LISTEN_INTERVAL);
	assert(wcn3990_le32(vparam + 12) == WCN3990_STA_LISTEN_INTERVAL_DARK);

	uint8_t psparam[WCN3990_STA_PS_PARAM_SIZE];
	wcn3990_sta_ps_param(psparam, WCN3990_STA_PS_PARAM_INACTIVITY_TIME, WCN3990_STA_PS_INACTIVITY_DARK_MS);
	assert(wcn3990_le32(psparam) == ((uint32_t)WMI_TAG_STA_PS_PARAM << 16 | 12u));
	assert(wcn3990_le32(psparam + 4) == WCN3990_SCAN_VDEV);
	assert(wcn3990_le32(psparam + 8) == WCN3990_STA_PS_PARAM_INACTIVITY_TIME);
	assert(wcn3990_le32(psparam + 12) == WCN3990_STA_PS_INACTIVITY_DARK_MS);
}

int
main(void)
{
	service_capabilities();
	country_rules();
	command_layout();
	htt_data_tx();
	htt_data_rx();
	pdev_stats();
	htt_txlog();
	join_preparation();
	bss_parse();
	credits_and_mac();
	sta_power_save_wire();
	puts("WCN3990 scan wire tests passed");
	return 0;
}
