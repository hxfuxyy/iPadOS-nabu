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

	uint8_t channels[WCN3990_CHANNEL_LIST_SIZE];
	wcn3990_channel_list(channels);
	assert(wcn3990_le32(channels + 4) == 22);
	assert(wcn3990_le32(channels + 12) == 0x00500018);
	assert(wcn3990_le32(channels + 16) == 2412 && wcn3990_le32(channels + 28) == 0x81);
	assert(wcn3990_le32(channels + 16 + 11 * 28) == 2467);
	assert(wcn3990_le32(channels + 16 + 12 * 28) == 2472);
	assert(wcn3990_le32(channels + 16 + 13 * 28) == 5180);
	assert(wcn3990_le32(channels + 28 + 13 * 28) == 0x80);

	uint8_t ring[WCN3990_HTT_RING_CMD_SIZE];
	wcn3990_htt_ring_command(ring, 0xa0053000, 0xa0052000, 512, 255, 2048);
	assert(wcn3990_le32(ring) == 0x102 && wcn3990_le32(ring + 4) == 0xa0053000);
	assert(wcn3990_le32(ring + 8) == 0 && wcn3990_le32(ring + 12) == 0xa0052000);
	assert(wcn3990_le32(ring + 16) == 0 && wcn3990_le32(ring + 20) == 0x08000200);
	assert(wcn3990_le32(ring + 24) == 0x00ff03ff && wcn3990_le16(ring + 30) == 90);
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
	memcpy(join.bssid, bss[0].bssid, 6);
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[0]);
	join.security = HAKIOS_STA_WPA2_PSK;
	assert(wcn3990_join_bss(bss, 4, &join) == NULL);
	memset(join.bssid, 0, 6);
	assert(wcn3990_join_bss(bss, 4, &join) == &bss[2]);
	join.bssid[0] = 1;
	assert(wcn3990_join_bss(bss, 4, &join) == NULL);
	memset(join.bssid, 0, 6);
	join.ssid_length = 33;
	assert(wcn3990_join_bss(bss, 4, &join) == NULL);

	uint8_t start[WCN3990_VDEV_START_SIZE], stop[WCN3990_VDEV_STOP_SIZE];
	wcn3990_vdev_start(start, &bss[2]);
	assert(sizeof(start) == 108 && wcn3990_le32(start) == 0x00580048);
	assert(wcn3990_le32(start + 4) == 0 && wcn3990_le32(start + 8) == 0);
	assert(wcn3990_le32(start + 12) == 100 && wcn3990_le32(start + 72) == 1);
	assert(wcn3990_le32(start + 76) == 0x00500018);
	assert(wcn3990_le32(start + 80) == 2412 && wcn3990_le32(start + 84) == 2412);
	assert(wcn3990_le32(start + 92) == 0x81 && wcn3990_le32(start + 104) == 0x00120000);
	wcn3990_vdev_start(start, &bss[1]);
	assert(wcn3990_le32(start + 80) == 5180 && wcn3990_le32(start + 92) == 0x80);
	wcn3990_vdev_stop(stop);
	assert(wcn3990_le32(stop) == 0x005d0004 && wcn3990_le32(stop + 4) == 0);

	uint8_t response[20] = { 0 };
	uint32_t status = 0xfeedu;
	wcn3990_put_tlv(response, 40, 16);
	assert(!wcn3990_vdev_event(0x5001, response, sizeof(response) - 1, &status));
	assert(!wcn3990_vdev_event(0x5002, response, sizeof(response), &status));
	wcn3990_wmi_put32(response + 4, 1);
	assert(!wcn3990_vdev_event(0x5001, response, sizeof(response), &status));
	wcn3990_wmi_put32(response + 4, 0);
	wcn3990_wmi_put32(response + 12, 1);
	assert(!wcn3990_vdev_event(0x5001, response, sizeof(response), &status)); /* restart */
	wcn3990_wmi_put32(response + 12, 0);
	wcn3990_wmi_put32(response + 16, 2);
	assert(wcn3990_vdev_event(0x5001, response, sizeof(response), &status) && status == 2);
	wcn3990_wmi_put32(response + 16, 0);
	assert(wcn3990_vdev_event(0x5001, response, sizeof(response), &status) && status == 0);
	wcn3990_put_tlv(response, 41, 4);
	assert(wcn3990_vdev_event(0x5002, response, 8, &status) && status == 0);
	assert(!wcn3990_vdev_event(0x5002, response, 7, &status));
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

int
main(void)
{
	command_layout();
	join_preparation();
	bss_parse();
	credits_and_mac();
	puts("WCN3990 scan wire tests passed");
	return 0;
}
