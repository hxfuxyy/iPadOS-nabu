#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../include/board/sta.h"
#include "../include/board/ap.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"
#pragma clang diagnostic pop
#include "../drivers/board/wcn3990_htt.h"
#include "../drivers/board/wcn3990_scan_wire.h"
#include "../drivers/board/wcn3990_join_wire.h"
#include "../drivers/board/wcn3990_mlme_wire.h"
#include "../drivers/board/wcn3990_peer_wire.h"
#include "../drivers/board/wcn3990_wpa_wire.h"
#include "../drivers/board/wcn3990_ap_wire.h"

static void
test_ap_mac_and_wmi(void)
{
	const uint8_t sta_mac[6] = { 0x34, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	uint8_t ap_mac[6];
	wcn3990_ap_mac_from_sta(ap_mac, sta_mac);
	assert((ap_mac[0] & 0x03u) == 0x02u);
	assert(memcmp(ap_mac, sta_mac, 6) != 0);

	uint8_t vc[WCN3990_VDEV_CREATE_SIZE];
	unsigned vcl = wcn3990_ap_vdev_create(vc, ap_mac, true, 2u);
	assert(vcl == WCN3990_VDEV_CREATE_SIZE);
	assert(wcn3990_le32(vc + 4) == WCN3990_AP_VDEV);
	assert(wcn3990_le32(vc + 8) == WCN3990_WMI_VDEV_TYPE_AP);
	assert(memcmp(vc + 16, ap_mac, 6) == 0);

	uint8_t vs[WCN3990_VDEV_START_SIZE];
	const uint8_t ssid[] = "Xiaomi Pad 5";
	wcn3990_ap_vdev_start(vs, ssid, sizeof(ssid) - 1u, 2437u, 2437u, WCN3990_MODE_11NG_HT20, 0x52u, 2u);
	assert(wcn3990_le32(vs + 4) == WCN3990_AP_VDEV);
	assert(wcn3990_le32(vs + 24) == sizeof(ssid) - 1u);
	assert(memcmp(vs + 28, ssid, sizeof(ssid) - 1u) == 0);
	wcn3990_ap_vdev_start(vs, ssid, sizeof(ssid) - 1u, 5180u, 5210u, WCN3990_MODE_11AC_VHT80, 0x52u, 2u);
	assert(wcn3990_le32(vs + 92) == 0x52u);
	const uint8_t *chan = vs + 8u + WCN3990_VDEV_START_FIXED;
	assert(wcn3990_le32(chan) == 5180u);
	assert(wcn3990_le32(chan + 4) == 5210u);
	assert((wcn3990_le32(chan + 12) & 0x3fu) == WCN3990_MODE_11AC_VHT80);
	assert(!(wcn3990_le32(chan + 12) & WCN3990_CHAN_PASSIVE));

	uint8_t bcn[WCN3990_AP_BEACON_MAX];
	uint32_t tim_off = 0u;
	unsigned blen = wcn3990_ap_build_beacon(bcn, ap_mac, ssid, sizeof(ssid) - 1u, 2437u, &tim_off);
	assert(blen > 64u && tim_off > 36u && bcn[tim_off] == 5u);

	uint8_t tmpl[WCN3990_AP_TMPL_CMD_MAX];
	unsigned tlen = wcn3990_ap_bcn_tmpl(tmpl, bcn, blen, tim_off);
	assert(tlen > blen);
	assert(wcn3990_le16(tmpl) == WCN3990_AP_BCN_TMPL_FIXED);
	assert(wcn3990_le16(tmpl + 2) == WMI_TAG_BCN_TMPL);
	assert(wcn3990_le32(tmpl + 4) == WCN3990_AP_VDEV);
	assert(wcn3990_le32(tmpl + 8) == tim_off);
	assert(wcn3990_le32(tmpl + 12) == blen);
	assert(wcn3990_le16(tmpl + 4u + WCN3990_AP_BCN_TMPL_FIXED + 2u) == WMI_TAG_BCN_PRB_INFO);

	uint8_t sp[WCN3990_PEER_CREATE_SIZE];
	wcn3990_ap_peer_create(sp, ap_mac);
	assert(wcn3990_le16(sp + 2) == WMI_TAG_PEER_CREATE);
	assert(wcn3990_le32(sp + 4) == WCN3990_AP_VDEV);
	assert(memcmp(sp + 8, ap_mac, 6) == 0);

	uint8_t map_ev[12] = { WCN3990_HTT_PEER_MAP, WCN3990_AP_VDEV, 0x07u, 0x00u };
	memcpy(map_ev + 4, ap_mac, 6);
	uint8_t mapped_mac[6] = { 0 };
	uint16_t mapped_id = 0;
	assert(wcn3990_ap_peer_map(map_ev, sizeof(map_ev), mapped_mac, &mapped_id));
	assert(mapped_id == 7u && memcmp(mapped_mac, ap_mac, 6) == 0);

	uint8_t dp[WCN3990_PEER_DELETE_SIZE];
	wcn3990_ap_peer_delete(dp, ap_mac);
	assert(wcn3990_le16(dp + 2) == WMI_TAG_PEER_DELETE);
	assert(wcn3990_le32(dp + 4) == WCN3990_AP_VDEV);
	assert(memcmp(dp + 8, ap_mac, 6) == 0);

	uint8_t param[WCN3990_VDEV_SET_PARAM_SIZE];
	wcn3990_ap_vdev_set_param(param, 13u, 2u);
	assert(wcn3990_le16(param + 2) == WMI_TAG_VDEV_SET_PARAM);
	assert(wcn3990_le32(param + 4) == WCN3990_AP_VDEV);
	assert(wcn3990_le32(param + 8) == 13u && wcn3990_le32(param + 12) == 2u);
}

static void
test_ap_rx_queue(void)
{
	struct wcn3990_ap_rx_queue queue = { 0 };
	struct wcn3990_ap_rx_entry entry;
	uint8_t frame[WCN3990_AP_RX_MAX] = { 0 };
	assert(!wcn3990_ap_rx_dequeue(&queue, &entry));
	for (unsigned i = 0; i < WCN3990_AP_RX_QUEUE; i++) {
		frame[0] = (uint8_t)i;
		assert(wcn3990_ap_rx_enqueue(&queue, frame, sizeof(frame), false));
	}
	assert(!wcn3990_ap_rx_enqueue(&queue, frame, 24u, false));
	for (unsigned i = 0; i < WCN3990_AP_RX_QUEUE; i++) {
		assert(wcn3990_ap_rx_dequeue(&queue, &entry));
		assert(!entry.eapol && entry.length == sizeof(frame) && entry.frame[0] == i);
		frame[0] = (uint8_t)(i + 32u);
		assert(wcn3990_ap_rx_enqueue(&queue, frame, 113u, true));
	}
	for (unsigned i = 0; i < WCN3990_AP_RX_QUEUE; i++) {
		assert(wcn3990_ap_rx_dequeue(&queue, &entry));
		assert(entry.eapol && entry.length == 113u && entry.frame[0] == i + 32u);
	}
	assert(!wcn3990_ap_rx_enqueue(&queue, frame, WCN3990_EAPOL_MAX + 1u, true));
	assert(!wcn3990_ap_rx_dequeue(&queue, &entry));
}

static void
test_ap_mlme_flow(void)
{
	const uint8_t ap_mac[6] = { 0x36, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	const uint8_t sta_mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x01 };
	const uint8_t ssid[] = "NabuHotspot";
	const unsigned ssid_len = sizeof(ssid) - 1u;

	uint8_t probe[64];
	memset(probe, 0, sizeof(probe));
	probe[0] = 0x40u;
	memset(probe + 4, 0xffu, 6);
	memcpy(probe + 10, sta_mac, 6);
	memset(probe + 16, 0xffu, 6);
	probe[24] = 0u;
	probe[25] = (uint8_t)ssid_len;
	memcpy(probe + 26, ssid, ssid_len);
	uint8_t src[6];
	assert(wcn3990_ap_mgmt_for_bss(probe, 26u + ssid_len, ap_mac));
	assert(!wcn3990_ap_mgmt_for_bss(probe, 23u, ap_mac));
	memcpy(probe + 4, sta_mac, 6);
	assert(!wcn3990_ap_mgmt_for_bss(probe, 26u + ssid_len, ap_mac));
	memset(probe + 4, 0xffu, 6);
	assert(wcn3990_ap_parse_probe_req(probe, 26u + ssid_len, ssid, ssid_len, src));
	assert(memcmp(src, sta_mac, 6) == 0);

	uint8_t auth[WCN3990_AUTH_LENGTH];
	memset(auth, 0, sizeof(auth));
	auth[0] = 0xb0u;
	memcpy(auth + 4, ap_mac, 6);
	memcpy(auth + 10, sta_mac, 6);
	memcpy(auth + 16, ap_mac, 6);
	wcn3990_mlme_put16(auth + 24, 0u);
	wcn3990_mlme_put16(auth + 26, 1u);
	uint16_t alg = 99u, seq = 0u;
	assert(wcn3990_ap_mgmt_for_bss(auth, sizeof(auth), ap_mac));
	uint8_t event[4u + 40u + 4u + 32u] = { 0 };
	uint8_t *header = wcn3990_put_tlv(event, WMI_TAG_MGMT_RX, 40u);
	wcn3990_wmi_put32(header, 36u);
	wcn3990_wmi_put32(header + 16u, sizeof(auth));
	uint8_t *body = wcn3990_put_tlv(header + 40u, WMI_ARRAY_BYTE, 32u);
	memcpy(body, auth, sizeof(auth));
	unsigned rx_length = 0u;
	assert(wcn3990_ap_mgmt_rx(event, sizeof(event), 5180u, ap_mac, &rx_length) == body);
	assert(rx_length == sizeof(auth));
	assert(!wcn3990_ap_mgmt_rx(event, sizeof(event), 2437u, ap_mac, &rx_length));
	wcn3990_wmi_put32(header, 6u);
	assert(wcn3990_ap_mgmt_rx(event, sizeof(event), 2437u, ap_mac, &rx_length) == body);
	body[16] ^= 2u;
	assert(!wcn3990_ap_mgmt_rx(event, sizeof(event), 2437u, ap_mac, &rx_length));
	body[16] ^= 2u;
	wcn3990_wmi_put32(header + 20, 1u);
	assert(!wcn3990_ap_mgmt_rx(event, sizeof(event), 2437u, ap_mac, &rx_length));
	auth[16] ^= 2u;
	assert(!wcn3990_ap_mgmt_for_bss(auth, sizeof(auth), ap_mac));
	auth[16] ^= 2u;
	assert(wcn3990_ap_parse_auth_req(auth, sizeof(auth), ap_mac, src, &alg, &seq));
	assert(alg == 0u && seq == 1u && memcmp(src, sta_mac, 6) == 0);

	uint8_t assoc[128];
	memset(assoc, 0, sizeof(assoc));
	assoc[0] = 0x00u;
	memcpy(assoc + 4, ap_mac, 6);
	memcpy(assoc + 10, sta_mac, 6);
	memcpy(assoc + 16, ap_mac, 6);
	wcn3990_mlme_put16(assoc + 24, 0x0431u);
	unsigned off = 28u;
	assoc[off++] = 0u;
	assoc[off++] = (uint8_t)ssid_len;
	memcpy(assoc + off, ssid, ssid_len);
	off += ssid_len;
	assoc[off++] = 1u;
	assoc[off++] = 2u;
	assoc[off++] = 0x82u;
	assoc[off++] = 0x84u;
	wcn3990_ap_rsn_ie(assoc + off);
	off += WCN3990_RSN_IE_LENGTH;

	struct wcn3990_ap_assoc_req req;
	assert(wcn3990_ap_mgmt_for_bss(assoc, off, ap_mac));
	assert(wcn3990_ap_parse_assoc_req(assoc, off, ap_mac, ssid, ssid_len, &req));
	assert(req.has_rsn && req.rate_count == 2u && memcmp(req.sta_mac, sta_mac, 6) == 0);

	uint8_t aresp[WCN3990_AP_ASSOC_RESP_MAX];
	unsigned arlen = wcn3990_ap_build_assoc_resp(aresp, sta_mac, ap_mac, false, 0u, 1u, 2437u, true, true, 7u);
	assert(arlen > 40u && aresp[0] == 0x10u);
	assert(wcn3990_le16(aresp + 28) == 0xc001u);

	uint8_t deauth[WCN3990_AP_DEAUTH_LENGTH];
	unsigned dlen = wcn3990_ap_build_deauth(deauth, sta_mac, ap_mac, 3u, 1u);
	assert(dlen == WCN3990_AP_DEAUTH_LENGTH);
	memcpy(deauth + 4, ap_mac, 6);
	memcpy(deauth + 10, sta_mac, 6);
	assert(wcn3990_ap_parse_deauth_disassoc(deauth, dlen, ap_mac, src));
	assert(memcmp(src, sta_mac, 6) == 0);
}

static void
test_wpa2_4way_ap_sta_roundtrip(void)
{
	const uint8_t ap_mac[6] = { 0x36, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	const uint8_t sta_mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	const uint8_t ssid[] = "Xiaomi Pad 5";
	const uint8_t pass[] = "hakios2026";
	uint8_t pmk[32];
	wcn3990_wpa_pbkdf2_sha1(pass, sizeof(pass) - 1u, ssid, sizeof(ssid) - 1u, pmk);

	uint8_t anonce[32], snonce[32], gtk[16];
	for (unsigned i = 0; i < 32u; i++) {
		anonce[i] = (uint8_t)(0x10u + i);
		snonce[i] = (uint8_t)(0xa0u + i);
	}
	for (unsigned i = 0; i < 16u; i++) {
		gtk[i] = (uint8_t)(0x55u ^ i);
	}

	uint8_t m1[WCN3990_AP_EAPOL_M1_LENGTH];
	wcn3990_ap_eapol_m1(m1, sta_mac, ap_mac, 1u, anonce);

	uint8_t sta_anonce[32], sta_replay[8];
	assert(wcn3990_wpa_parse_m1(m1, sizeof(m1), sta_mac, ap_mac, sta_anonce, sta_replay));
	assert(memcmp(sta_anonce, anonce, 32) == 0);

	uint8_t sta_ptk[48];
	wcn3990_wpa_derive_ptk(pmk, sta_mac, ap_mac, sta_anonce, snonce, sta_ptk);

	uint8_t rsn_ie[WCN3990_RSN_IE_LENGTH];
	wcn3990_ap_rsn_ie(rsn_ie);
	struct wcn3990_rsn rsn;
	memset(&rsn, 0, sizeof(rsn));
	memcpy(rsn.ie, rsn_ie, sizeof(rsn_ie));
	memcpy(rsn.rsn_ie, rsn_ie, sizeof(rsn_ie));
	rsn.ie_length = sizeof(rsn_ie);
	memcpy(rsn.ap_ie, rsn_ie, sizeof(rsn_ie));
	rsn.ap_ie_length = sizeof(rsn_ie);
	rsn.group_cipher = WCN3990_CIPHER_AES_CCM;
	rsn.pairwise_cipher = WCN3990_CIPHER_AES_CCM;
	rsn.akm = WCN3990_AKM_PSK;

	uint8_t m2[WCN3990_EAPOL_M2_LENGTH];
	wcn3990_wpa_build_m2(m2, sta_mac, ap_mac, sta_replay, snonce, &rsn, sta_ptk);

	uint8_t ap_ptk[48], ap_snonce[32];
	assert(wcn3990_ap_eapol_parse_m2(m2, sizeof(m2), sta_mac, ap_mac, 1u, pmk, anonce, ap_ptk, ap_snonce));
	assert(memcmp(ap_ptk, sta_ptk, 48) == 0);
	assert(memcmp(ap_snonce, snonce, 32) == 0);

	uint8_t m3[WCN3990_AP_EAPOL_M3_MAX];
	unsigned m3_len = wcn3990_ap_eapol_m3(m3, sta_mac, ap_mac, 2u, anonce, ap_ptk, gtk, 1u);
	assert(m3_len > 14u + 4u + 95u);

	uint8_t sta_gtk[32], sta_replay3[8], sta_rsc[8];
	unsigned sta_gtk_len = 0u;
	uint8_t sta_gtk_id = 0u;
	assert(wcn3990_wpa_parse_m3_rsn(m3, m3_len, sta_mac, ap_mac, sta_replay, sta_anonce, sta_ptk, &rsn,
	    sta_replay3, sta_gtk, &sta_gtk_len, &sta_gtk_id, sta_rsc, NULL) == WCN3990_M3_OK);
	assert(sta_gtk_len == 16u && sta_gtk_id == 1u && memcmp(sta_gtk, gtk, 16) == 0);

	uint8_t m4[WCN3990_EAPOL_M4_LENGTH];
	wcn3990_wpa_build_m4(m4, sta_mac, ap_mac, sta_replay3, sta_ptk);
	assert(wcn3990_ap_eapol_parse_m4(m4, sizeof(m4), sta_mac, ap_mac, 2u, ap_ptk));
}

static void
test_ap_htt_rx_decap(void)
{
	const uint8_t ap_mac[6] = { 0x36, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	const uint8_t sta_mac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	uint8_t rxbuf[WCN3990_HTT_RX_STRIDE];
	memset(rxbuf, 0, sizeof(rxbuf));
	wcn3990_wmi_put32(rxbuf + WCN3990_HTT_RX_ATTENTION, WCN3990_HTT_RX_DONE);
	wcn3990_wmi_put32(rxbuf + WCN3990_HTT_RX_MSDU_START + 8, 2u << 8);

	uint8_t *eth = rxbuf + WCN3990_HTT_RX_PAYLOAD;
	memcpy(eth, ap_mac, 6);
	memcpy(eth + 6, sta_mac, 6);
	eth[12] = 0x08u;
	eth[13] = 0x00u;
	eth[14] = 0x45u;

	uint8_t scratch[WCN3990_HTT_ETHER_MAX];
	const uint8_t *out = NULL;
	unsigned len = wcn3990_ap_htt_rx_ethernet(rxbuf, 34u, ap_mac, scratch, &out);
	assert(len == 34u && out == eth);
}

int
main(void)
{
	test_ap_mac_and_wmi();
	test_ap_rx_queue();
	test_ap_mlme_flow();
	test_wpa2_4way_ap_sta_roundtrip();
	test_ap_htt_rx_decap();
	printf("wcn3990_ap_test: ok\n");
	return 0;
}
