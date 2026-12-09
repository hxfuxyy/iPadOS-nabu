/* Host ASan/UBSan tests for WCN3990 WPA2-PSK/802.1X crypto, RSN IE, EAPOL 4-way, and WMI key commands. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../include/board/sta.h"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"
#include "../drivers/board/wcn3990_scan_wire.h"
#include "../drivers/board/wcn3990_mlme_wire.h"
#include "../drivers/board/wcn3990_peer_wire.h"
#include "../drivers/board/wcn3990_wpa_wire.h"

/* Minimal AES-128 Key Wrap (RFC 3394) used ONLY in the test fixture to simulate the AP sending M3. */
static void
test_aes128_encrypt_block(const uint8_t rk[176], const uint8_t in[16], uint8_t out[16])
{
	static const uint8_t sbox[256] = {
		0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
		0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
		0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
		0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
		0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
		0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
		0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
		0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
		0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
		0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
		0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
		0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
		0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
		0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
		0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
		0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
	};
	uint8_t s[16];
	for (unsigned i = 0; i < 16; i++) {
		s[i] = in[i] ^ rk[i];
	}
	for (unsigned r = 1; r <= 10; r++) {
		uint8_t t[16];
		t[0] = sbox[s[0]];
		t[4] = sbox[s[4]];
		t[8] = sbox[s[8]];
		t[12] = sbox[s[12]];
		t[1] = sbox[s[5]];
		t[5] = sbox[s[9]];
		t[9] = sbox[s[13]];
		t[13] = sbox[s[1]];
		t[2] = sbox[s[10]];
		t[6] = sbox[s[14]];
		t[10] = sbox[s[2]];
		t[14] = sbox[s[6]];
		t[3] = sbox[s[15]];
		t[7] = sbox[s[3]];
		t[11] = sbox[s[7]];
		t[15] = sbox[s[11]];
		if (r < 10) {
			for (unsigned c = 0; c < 4; c++) {
				uint8_t *col = t + c * 4u;
				uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
				col[0] = wcn3990_gf_mul(2, a0) ^ wcn3990_gf_mul(3, a1) ^ a2 ^ a3;
				col[1] = a0 ^ wcn3990_gf_mul(2, a1) ^ wcn3990_gf_mul(3, a2) ^ a3;
				col[2] = a0 ^ a1 ^ wcn3990_gf_mul(2, a2) ^ wcn3990_gf_mul(3, a3);
				col[3] = wcn3990_gf_mul(3, a0) ^ a1 ^ a2 ^ wcn3990_gf_mul(2, a3);
			}
		}
		for (unsigned i = 0; i < 16; i++) {
			s[i] = t[i] ^ rk[r * 16u + i];
		}
	}
	memcpy(out, s, 16);
}

static void
test_aes128_wrap(const uint8_t kek[16], const uint8_t *plain, unsigned n_blocks, uint8_t *out)
{
	static const uint8_t sbox[256] = {
		0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
		0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
		0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
		0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
		0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
		0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
		0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
		0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
		0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
		0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
		0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
		0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
		0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
		0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
		0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
		0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
	};
	static const uint8_t rcon[10] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36 };
	uint8_t rk[176];
	memcpy(rk, kek, 16);
	for (unsigned i = 4; i < 44; i++) {
		uint8_t tmp[4];
		memcpy(tmp, rk + (i - 1) * 4u, 4);
		if ((i & 3u) == 0) {
			uint8_t z = tmp[0];
			tmp[0] = sbox[tmp[1]] ^ rcon[i / 4u - 1u];
			tmp[1] = sbox[tmp[2]];
			tmp[2] = sbox[tmp[3]];
			tmp[3] = sbox[z];
		}
		for (unsigned b = 0; b < 4; b++) {
			rk[i * 4u + b] = rk[(i - 4u) * 4u + b] ^ tmp[b];
		}
	}
	memset(out, 0xa6, 8);
	memcpy(out + 8, plain, n_blocks * 8u);
	for (unsigned j = 0; j < 6; j++) {
		for (unsigned i = 1; i <= n_blocks; i++) {
			uint8_t blk[16];
			memcpy(blk, out, 8);
			memcpy(blk + 8, out + i * 8u, 8);
			test_aes128_encrypt_block(rk, blk, blk);
			uint64_t t = (uint64_t)n_blocks * j + i;
			for (unsigned b = 0; b < 8; b++) {
				out[b] = blk[b] ^ (uint8_t)(t >> (56u - b * 8u));
			}
			memcpy(out + i * 8u, blk + 8, 8);
		}
	}
}

static void
crypto_vectors(void)
{
	static const uint8_t pass[] = "password";
	static const uint8_t salt[] = "salt";
	static const uint8_t expect_pmk[32] = {
		0x4b, 0x00, 0x79, 0x01, 0xb7, 0x65, 0x48, 0x9a,
		0xbe, 0xad, 0x49, 0xd9, 0x26, 0xf7, 0x21, 0xd0,
		0x65, 0xa4, 0x29, 0xc1, 0x2e, 0x46, 0x3f, 0x6c,
		0x4c, 0xd7, 0x94, 0x01, 0x08, 0x5b, 0x03, 0xdb,
	};
	uint8_t pmk[32];
	wcn3990_wpa_pbkdf2_sha1(pass, 8, salt, 4, pmk);
	assert(memcmp(pmk, expect_pmk, 32) == 0);

	static const uint8_t ieee_expect[32] = {
		0xf4, 0x2c, 0x6f, 0xc5, 0x2d, 0xf0, 0xeb, 0xef,
		0x9e, 0xbb, 0x4b, 0x90, 0xb3, 0x8a, 0x5f, 0x90,
		0x2e, 0x83, 0xfe, 0x1b, 0x13, 0x5a, 0x70, 0xe2,
		0x3a, 0xed, 0x76, 0x2e, 0x97, 0x10, 0xa1, 0x2e,
	};
	wcn3990_wpa_pbkdf2_sha1((const uint8_t *)"password", 8, (const uint8_t *)"IEEE", 4, pmk);
	assert(memcmp(pmk, ieee_expect, 32) == 0);

	static const uint8_t kek[16] = {
		0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
		0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
	};
	static const uint8_t ct[24] = {
		0x1f, 0xa6, 0x8b, 0x0a, 0x81, 0x12, 0xb4, 0x47,
		0xae, 0xf3, 0x4b, 0xd8, 0xfb, 0x5a, 0x7b, 0x82,
		0x9d, 0x3e, 0x86, 0x23, 0x71, 0xd2, 0xcf, 0xe5,
	};
	static const uint8_t pt_expect[16] = {
		0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
		0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
	};
	uint8_t pt[16];
	unsigned pt_len = 0;
	assert(wcn3990_aes128_unwrap(kek, ct, sizeof(ct), pt, &pt_len) && pt_len == 16);
	assert(memcmp(pt, pt_expect, 16) == 0);

	uint8_t bad_kek[16];
	memcpy(bad_kek, kek, 16);
	bad_kek[0] ^= 1;
	assert(!wcn3990_aes128_unwrap(bad_kek, ct, sizeof(ct), pt, &pt_len));
}

static void
handshake_and_wmi(void)
{
	static const uint8_t station[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const uint8_t bssid[6] = { 0x04, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };
	struct hakios_sta_bss bss = {
		.ssid = "OnePlus Ace 6T", .ssid_length = 14, .capability = 0x431, .frequency = 2437,
		.elements_length = 42,
		.elements = {
			1, 8, 0x82, 0x84, 0x8b, 0x96, 12, 18, 24, 36,
			50, 4, 48, 72, 96, 108,
			48, 24, 1, 0,
			0x00, 0x0f, 0xac, 4,
			1, 0, 0x00, 0x0f, 0xac, 4,
			2, 0, 0x00, 0x0f, 0xac, 2, 0x00, 0x0f, 0xac, 8,
			0x80, 0x00,
		},
	};
	memcpy(bss.bssid, bssid, 6);

	struct wcn3990_rsn rsn;
	assert(wcn3990_wpa_select_rsn(&bss, &rsn));
	assert(rsn.group_cipher == WCN3990_CIPHER_AES_CCM && rsn.pairwise_cipher == WCN3990_CIPHER_AES_CCM);

	bss.elements[16 + 24] |= 0x40u;
	assert(!wcn3990_wpa_select_rsn(&bss, &rsn));
	bss.elements[16 + 24] &= (uint8_t)~0x40u;
	assert(wcn3990_wpa_select_rsn(&bss, &rsn));

	uint8_t assoc[WCN3990_ASSOC_RSN_LENGTH];
	unsigned assoc_len = wcn3990_mlme_assoc_with_rsn(assoc, station, &bss, 9, 10, rsn.ie, sizeof(rsn.ie));
	assert(assoc_len == 28 + 2 + 14 + 10 + 6 + WCN3990_RSN_IE_LENGTH);
	assert(memcmp(assoc + assoc_len - WCN3990_RSN_IE_LENGTH, rsn.ie, WCN3990_RSN_IE_LENGTH) == 0);

	uint8_t pmk[32], anonce[32], snonce[32], gtk[16];
	wcn3990_wpa_pbkdf2_sha1((const uint8_t *)"12345678", 8, bss.ssid, bss.ssid_length, pmk);
	for (unsigned i = 0; i < 32; i++) {
		anonce[i] = (uint8_t)(0x10 + i);
		snonce[i] = (uint8_t)(0x80 + i);
	}
	for (unsigned i = 0; i < 16; i++) {
		gtk[i] = (uint8_t)(0xa0 + i);
	}

	uint8_t m1[14 + 4 + 95] = { 0 };
	memcpy(m1, station, 6);
	memcpy(m1 + 6, bssid, 6);
	m1[12] = 0x88;
	m1[13] = 0x8e;
	m1[14] = 2;
	m1[15] = 3;
	wcn3990_put_be16(m1 + 16, 95);
	m1[18] = 2;
	wcn3990_put_be16(m1 + 19, 0x008a);
	wcn3990_put_be16(m1 + 21, 16);
	m1[30] = 1;
	memcpy(m1 + 31, anonce, 32);

	uint8_t rx_anonce[32], replay1[8], ptk[48];
	assert(wcn3990_wpa_parse_m1(m1, sizeof(m1), station, bssid, rx_anonce, replay1));
	assert(memcmp(rx_anonce, anonce, 32) == 0);
	wcn3990_wpa_derive_ptk(pmk, bssid, station, rx_anonce, snonce, ptk);

	uint8_t m2[WCN3990_EAPOL_M2_LENGTH];
	wcn3990_wpa_build_m2(m2, station, bssid, replay1, snonce, &rsn, ptk);
	assert(m2[12] == 0x88 && m2[13] == 0x8e && wcn3990_be16(m2 + 19) == 0x010a);

	uint8_t kd_plain[56] = { 0 };
	memcpy(kd_plain, rsn.ap_ie, rsn.ap_ie_length);
	unsigned kde_off = rsn.ap_ie_length;
	kd_plain[kde_off++] = 0xdd;
	kd_plain[kde_off++] = 22;
	kd_plain[kde_off++] = 0x00;
	kd_plain[kde_off++] = 0x0f;
	kd_plain[kde_off++] = 0xac;
	kd_plain[kde_off++] = 0x01;
	kd_plain[kde_off++] = 0x02;
	kd_plain[kde_off++] = 0x00;
	memcpy(kd_plain + kde_off, gtk, 16);
	kde_off += 16;
	kd_plain[kde_off] = 0xdd;

	uint8_t kd_wrapped[64];
	test_aes128_wrap(ptk + 16, kd_plain, 56 / 8, kd_wrapped);

	uint8_t m3[14 + 4 + 95 + sizeof(kd_wrapped)] = { 0 };
	memcpy(m3, station, 6);
	memcpy(m3 + 6, bssid, 6);
	m3[12] = 0x88;
	m3[13] = 0x8e;
	m3[14] = 2;
	m3[15] = 3;
	wcn3990_put_be16(m3 + 16, 95 + sizeof(kd_wrapped));
	m3[18] = 2;
	wcn3990_put_be16(m3 + 19, 0x13ca);
	wcn3990_put_be16(m3 + 21, 16);
	m3[30] = 2;
	memcpy(m3 + 31, anonce, 32);
	m3[79] = 0x44;
	wcn3990_put_be16(m3 + 18 + 93, sizeof(kd_wrapped));
	memcpy(m3 + 18 + 95, kd_wrapped, sizeof(kd_wrapped));
	uint8_t m3_mic[20];
	wcn3990_hmac_sha1(ptk, 16, m3 + 14, sizeof(m3) - 14, m3_mic);
	memcpy(m3 + 18 + 77, m3_mic, 16);

	uint8_t replay3[8], rx_gtk[32], rsc[8];
	unsigned rx_gtk_len = 0;
	uint8_t gtk_id = 0;
	assert(wcn3990_wpa_parse_m3(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &rsn,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc) == WCN3990_M3_OK);
	assert(rx_gtk_len == 16 && gtk_id == 2 && rsc[0] == 0x44 && memcmp(rx_gtk, gtk, 16) == 0);

	assert(rsn.m3_ie_length == rsn.ap_ie_length && wcn3990_rsn_ie_equal(&rsn));

	struct wcn3990_rsn other = rsn;
	unsigned caps = other.ap_ie_length - 2;
	other.ap_ie[caps] ^= 0x0c;
	assert(wcn3990_wpa_parse_m3(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &other,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc) == WCN3990_M3_OK && !wcn3990_rsn_ie_equal(&other));
	other.ap_ie[caps] ^= WCN3990_RSN_CAP_MFPC;
	assert(wcn3990_wpa_parse_m3(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &other,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc) == WCN3990_M3_BAD_RSN);
	other = rsn;
	other.ap_ie[caps - 1] = WCN3990_AKM_PSK;
	assert(wcn3990_wpa_parse_m3(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &other,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc) == WCN3990_M3_BAD_RSN);
	other = rsn;
	other.ap_ie[7] = WCN3990_CIPHER_TKIP;
	assert(wcn3990_wpa_parse_m3(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &other,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc) == WCN3990_M3_BAD_RSN);

	m3[sizeof(m3) - 1] ^= 1;
	assert(wcn3990_wpa_parse_m3(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &rsn,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc) == WCN3990_M3_BAD_MIC);

	uint8_t m4[WCN3990_EAPOL_M4_LENGTH];
	wcn3990_wpa_build_m4(m4, station, bssid, replay3, ptk);
	assert(wcn3990_be16(m4 + 19) == 0x030a && m4[30] == 2);

	uint8_t key_cmd[WCN3990_INSTALL_KEY_MAX];
	unsigned key_cmd_len = wcn3990_wmi_install_key(key_cmd, 0, bssid, 0, WCN3990_KEY_PAIRWISE,
	    WCN3990_CIPHER_AES_CCM, NULL, ptk + 32, 16);
	assert(key_cmd_len == 124);
	assert(wcn3990_le32(key_cmd) == ((96u << 16) | 100u));
	assert(memcmp(key_cmd + 8, bssid, 6) == 0);
	assert(wcn3990_le32(key_cmd + 16) == 0 && wcn3990_le32(key_cmd + 20) == 0 &&
	    wcn3990_le32(key_cmd + 24) == 4 && wcn3990_le32(key_cmd + 84) == 16);
	assert(wcn3990_le32(key_cmd + 104) == ((17u << 16) | 16u));
	assert(memcmp(key_cmd + 108, ptk + 32, 16) == 0);

	uint8_t auth_cmd[WCN3990_PEER_PARAM_SIZE];
	wcn3990_wmi_peer_authorize(auth_cmd, 0, bssid, 1);
	assert(wcn3990_le32(auth_cmd) == ((100u << 16) | 20u));
	assert(wcn3990_le32(auth_cmd + 16) == 3 && wcn3990_le32(auth_cmd + 20) == 1);
}

static void
test_unhex(uint8_t *out, const char *hex, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		unsigned hi = (unsigned)(hex[2 * i] <= '9' ? hex[2 * i] - '0' : (hex[2 * i] | 32) - 'a' + 10);
		unsigned lo = (unsigned)(hex[2 * i + 1] <= '9' ? hex[2 * i + 1] - '0' : (hex[2 * i + 1] | 32) - 'a' + 10);
		out[i] = (uint8_t)((hi << 4) | lo);
	}
}

static void
sae_crypto_vectors(void)
{
	uint8_t out32[32];

	uint8_t sha256_empty[32]; test_unhex(sha256_empty, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", 32);
	wcn3990_sha256((const uint8_t *)"", 0, out32);
	assert(memcmp(out32, sha256_empty, 32) == 0);

	uint8_t sha256_abc[32]; test_unhex(sha256_abc, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32);
	wcn3990_sha256((const uint8_t *)"abc", 3, out32);
	assert(memcmp(out32, sha256_abc, 32) == 0);

	uint8_t sha256_448[32]; test_unhex(sha256_448, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", 32);
	wcn3990_sha256((const uint8_t *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, out32);
	assert(memcmp(out32, sha256_448, 32) == 0);

	uint8_t k20[20];
	memset(k20, 0x0b, sizeof(k20));
	uint8_t hmac_tc1[32]; test_unhex(hmac_tc1, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7", 32);
	wcn3990_hmac_sha256(k20, sizeof(k20), (const uint8_t *)"Hi There", 8, out32);
	assert(memcmp(out32, hmac_tc1, 32) == 0);

	uint8_t hmac_tc2[32]; test_unhex(hmac_tc2, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", 32);
	wcn3990_hmac_sha256((const uint8_t *)"Jefe", 4,
	    (const uint8_t *)"what do ya want for nothing?", 28, out32);
	assert(memcmp(out32, hmac_tc2, 32) == 0);

	uint8_t k131[131];
	memset(k131, 0xaa, sizeof(k131));
	uint8_t hmac_tc6[32]; test_unhex(hmac_tc6, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54", 32);
	wcn3990_hmac_sha256(k131, sizeof(k131),
	    (const uint8_t *)"Test Using Larger Than Block-Size Key - Hash Key First", 54, out32);
	assert(memcmp(out32, hmac_tc6, 32) == 0);

	uint8_t cmac_key[16]; test_unhex(cmac_key, "2b7e151628aed2a6abf7158809cf4f3c", 16);
	uint8_t cmac_msg[64]; test_unhex(cmac_msg, "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710", 64);
	uint8_t cmac_e1[16]; test_unhex(cmac_e1, "bb1d6929e95937287fa37d129b756746", 16);
	uint8_t cmac_e2[16]; test_unhex(cmac_e2, "070a16b46b4d4144f79bdd9dd04a287c", 16);
	uint8_t cmac_e3[16]; test_unhex(cmac_e3, "dfa66747de9ae63030ca32611497c827", 16);
	uint8_t cmac_e4[16]; test_unhex(cmac_e4, "51f0bebf7e3b9d92fc49741779363cfe", 16);
	uint8_t mac[16];
	wcn3990_aes128_cmac(cmac_key, cmac_msg, 0, mac);
	assert(memcmp(mac, cmac_e1, 16) == 0);
	wcn3990_aes128_cmac(cmac_key, cmac_msg, 16, mac);
	assert(memcmp(mac, cmac_e2, 16) == 0);
	wcn3990_aes128_cmac(cmac_key, cmac_msg, 40, mac);
	assert(memcmp(mac, cmac_e3, 16) == 0);
	wcn3990_aes128_cmac(cmac_key, cmac_msg, 64, mac);
	assert(memcmp(mac, cmac_e4, 16) == 0);

	uint8_t pmk[32]; test_unhex(pmk, "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", 32);
	static const uint8_t aa[6] = { 0x04, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };
	static const uint8_t spa[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	uint8_t anonce[32], snonce[32], ptk[48];
	for (unsigned i = 0; i < 32; i++) {
		anonce[i] = (uint8_t)(0x10 + i);
		snonce[i] = (uint8_t)(0x80 + i);
	}
	uint8_t expect_ptk[48]; test_unhex(expect_ptk, "cefea87794ca1ce332c5ca3ef5fba0c371bc58bd8fbcbe3977a6930520a777ef09da7a2fd1ea8b3be3f776d719ae6ebd", 48);
	wcn3990_wpa_derive_ptk_sae(pmk, aa, spa, anonce, snonce, ptk);
	assert(memcmp(ptk, expect_ptk, 48) == 0);

	assert(wcn3990_p256_point_valid(&wcn3990_p256_g));
	struct wcn3990_p256_point q;
	wcn3990_p256_scalar_mul(&q, &wcn3990_p256_n, &wcn3990_p256_g);
	assert(q.inf);

	uint8_t k_vec_be[32]; test_unhex(k_vec_be, "70a12c2db16845ed56ff68cfc21a472b3f04d7d6851bf6349f2d7d5b3452b38a", 32);
	uint8_t qx_expect[32]; test_unhex(qx_expect, "8101ece47464a6ead70cf69a6e2bd3d88691a3262d22cba4f7635eaff26680a8", 32);
	uint8_t qy_expect[32]; test_unhex(qy_expect, "d8a12ba61d599235f67d9cb4d58f1783d3ca43e78f0a5abaa624079936c0c3a9", 32);
	struct wcn3990_u256 k_vec;
	wcn3990_u256_from_be(&k_vec, k_vec_be);
	wcn3990_p256_scalar_mul(&q, &k_vec, &wcn3990_p256_g);
	assert(wcn3990_p256_point_valid(&q));
	uint8_t qx[32], qy[32];
	wcn3990_u256_to_be(&q.x, qx);
	wcn3990_u256_to_be(&q.y, qy);
	assert(memcmp(qx, qx_expect, 32) == 0);
	assert(memcmp(qy, qy_expect, 32) == 0);

	struct wcn3990_p256_point pwe;
	assert(wcn3990_sae_derive_pwe(spa, aa, (const uint8_t *)"12345678", 8, &pwe));
	assert(wcn3990_p256_point_valid(&pwe));
	uint8_t pwe_x_expect[32]; test_unhex(pwe_x_expect, "b2f2f8b93024d3213f503a8d3a6c4eefe4bfb36909b4579af50b0c3b17b6dcae", 32);
	uint8_t pwe_y_expect[32]; test_unhex(pwe_y_expect, "38e2be432d3a25e38402f7841917e1c1df0c5ebcee33d6246b1c709910aa5f89", 32);
	wcn3990_u256_to_be(&pwe.x, qx);
	wcn3990_u256_to_be(&pwe.y, qy);
	assert(memcmp(qx, pwe_x_expect, 32) == 0);
	assert(memcmp(qy, pwe_y_expect, 32) == 0);
}

static void
sae_and_wpa3_handshake(void)
{
	static const uint8_t station[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const uint8_t bssid[6] = { 0x04, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };

	uint8_t r_sta[32], m_sta[32], r_ap[32], m_ap[32];
	for (unsigned i = 0; i < 32; i++) {
		r_sta[i] = (uint8_t)(0x21 + i);
		m_sta[i] = (uint8_t)(0x43 + i);
		r_ap[i] = (uint8_t)(0x65 + i);
		m_ap[i] = (uint8_t)(0x87 + i);
	}

	struct wcn3990_sae_ctx sta_sae, ap_sae;
	assert(wcn3990_sae_init_commit(&sta_sae, station, bssid, (const uint8_t *)"12345678", 8, r_sta, m_sta));
	assert(wcn3990_sae_init_commit(&ap_sae, bssid, station, (const uint8_t *)"12345678", 8, r_ap, m_ap));

	uint8_t sta_commit[WCN3990_SAE_COMMIT_MAX];
	unsigned sta_commit_len = wcn3990_sae_build_commit(sta_commit, station, bssid, 1, NULL, 0,
	    sta_sae.scalar_be, sta_sae.elem_x, sta_sae.elem_y);
	assert(sta_commit_len == WCN3990_SAE_COMMIT_MIN);

	uint8_t token_req[32 + 16] = { 0 };
	token_req[0] = 0xb0;
	memcpy(token_req + 4, station, 6);
	memcpy(token_req + 10, bssid, 6);
	memcpy(token_req + 16, bssid, 6);
	wcn3990_sae_put_le16(token_req + 24, WCN3990_AUTH_ALG_SAE);
	wcn3990_sae_put_le16(token_req + 26, WCN3990_SAE_SEQ_COMMIT);
	wcn3990_sae_put_le16(token_req + 28, WCN3990_STATUS_ANTI_CLOGGING_TOKEN_REQ);
	wcn3990_sae_put_le16(token_req + 30, WCN3990_SAE_GROUP_P256);
	for (unsigned i = 0; i < 16; i++) {
		token_req[32 + i] = (uint8_t)(0xd0 + i);
	}
	uint8_t rx_scalar[32], rx_x[32], rx_y[32], rx_token[WCN3990_SAE_TOKEN_MAX];
	unsigned rx_token_len = 0;
	uint16_t rx_status = 0;
	assert(wcn3990_sae_parse_commit(token_req, sizeof(token_req), station, bssid,
	    rx_scalar, rx_x, rx_y, rx_token, &rx_token_len, &rx_status) == WCN3990_SAE_RX_TOKEN_REQ);
	assert(rx_status == WCN3990_STATUS_ANTI_CLOGGING_TOKEN_REQ && rx_token_len == 16);
	assert(memcmp(rx_token, token_req + 32, 16) == 0);

	sta_commit_len = wcn3990_sae_build_commit(sta_commit, station, bssid, 2, rx_token, rx_token_len,
	    sta_sae.scalar_be, sta_sae.elem_x, sta_sae.elem_y);
	assert(sta_commit_len == WCN3990_SAE_COMMIT_MIN + 16);
	assert(memcmp(sta_commit + 32, rx_token, 16) == 0);

	uint8_t ap_commit[WCN3990_SAE_COMMIT_MAX];
	unsigned ap_commit_len = wcn3990_sae_build_commit(ap_commit, bssid, station, 1, NULL, 0,
	    ap_sae.scalar_be, ap_sae.elem_x, ap_sae.elem_y);
	memcpy(ap_commit + 16, bssid, 6);
	assert(ap_commit_len == WCN3990_SAE_COMMIT_MIN);
	assert(wcn3990_sae_parse_commit(ap_commit, ap_commit_len, station, bssid,
	    rx_scalar, rx_x, rx_y, rx_token, &rx_token_len, &rx_status) == WCN3990_SAE_RX_OK);
	assert(rx_status == 0);

	uint8_t bad_scalar[32] = { 0 };
	assert(!wcn3990_sae_process_commit(&sta_sae, bad_scalar, rx_x, rx_y));
	bad_scalar[31] = 1;
	assert(!wcn3990_sae_process_commit(&sta_sae, bad_scalar, rx_x, rx_y));

	assert(wcn3990_sae_process_commit(&sta_sae, rx_scalar, rx_x, rx_y));
	assert(wcn3990_sae_process_commit(&ap_sae, sta_sae.scalar_be, sta_sae.elem_x, sta_sae.elem_y));
	assert(memcmp(sta_sae.kck, ap_sae.kck, 32) == 0);
	assert(memcmp(sta_sae.pmk, ap_sae.pmk, 32) == 0);
	assert(memcmp(sta_sae.pmkid, ap_sae.pmkid, 16) == 0);

	uint8_t sta_conf_tok[32], ap_conf_tok[32];
	wcn3990_sae_compute_confirm(&sta_sae, 1, sta_conf_tok);
	wcn3990_sae_compute_confirm(&ap_sae, 1, ap_conf_tok);

	uint8_t sta_conf_frame[WCN3990_SAE_CONFIRM_LENGTH], ap_conf_frame[WCN3990_SAE_CONFIRM_LENGTH];
	assert(wcn3990_sae_build_confirm(sta_conf_frame, station, bssid, 3, 1, sta_conf_tok) ==
	    WCN3990_SAE_CONFIRM_LENGTH);
	assert(wcn3990_sae_build_confirm(ap_conf_frame, bssid, station, 2, 1, ap_conf_tok) ==
	    WCN3990_SAE_CONFIRM_LENGTH);
	memcpy(ap_conf_frame + 16, bssid, 6);

	uint16_t rx_sc = 0;
	uint8_t rx_conf[32];
	assert(wcn3990_sae_parse_confirm(ap_conf_frame, sizeof(ap_conf_frame), station, bssid,
	    &rx_sc, rx_conf, &rx_status) == WCN3990_SAE_RX_OK);
	assert(rx_sc == 1 && rx_status == 0);
	assert(wcn3990_sae_verify_confirm(&sta_sae, rx_sc, rx_conf));
	assert(wcn3990_sae_verify_confirm(&ap_sae, 1, sta_conf_tok));
	rx_conf[0] ^= 1;
	assert(!wcn3990_sae_verify_confirm(&sta_sae, rx_sc, rx_conf));

	struct hakios_sta_bss bss = {
		.ssid = "WPA3-Lab", .ssid_length = 8, .capability = 0x431, .frequency = 5180,
		.elements_length = 38,
		.elements = {
			1, 8, 0x8c, 18, 0x98, 36, 0xb0, 72, 96, 108,
			48, 26, 1, 0,
			0x00, 0x0f, 0xac, 4,
			1, 0, 0x00, 0x0f, 0xac, 4,
			1, 0, 0x00, 0x0f, 0xac, 8,
			0xc0, 0x00,
			0, 0,
			0x00, 0x0f, 0xac, 6,
		},
	};
	memcpy(bss.bssid, bssid, 6);

	struct wcn3990_rsn rsn;
	assert(!wcn3990_wpa_select_rsn(&bss, &rsn));
	assert(wcn3990_wpa_select_rsn_akm(&bss, &rsn, WCN3990_AKM_SAE));
	assert(rsn.akm == WCN3990_AKM_SAE && rsn.pmf && rsn.mgmt_cipher == WCN3990_CIPHER_AES_CMAC);
	assert(rsn.ie_length == WCN3990_RSN_IE_MAX);
	assert(rsn.rsn_ie[19] == 8 && rsn.rsn_ie[20] == 0xc0 && rsn.rsn_ie[27] == 6);

	bss.elements[10 + 20] = 0x00;
	assert(!wcn3990_wpa_select_rsn_akm(&bss, &rsn, WCN3990_AKM_SAE));
	bss.elements[10 + 20] = 0xc0;
	assert(wcn3990_wpa_select_rsn_akm(&bss, &rsn, 0));
	assert(rsn.akm == WCN3990_AKM_SAE);

	uint8_t anonce[32], snonce[32], gtk[16], igtk[16], ipn[6];
	for (unsigned i = 0; i < 32; i++) {
		anonce[i] = (uint8_t)(0x30 + i);
		snonce[i] = (uint8_t)(0x90 + i);
	}
	for (unsigned i = 0; i < 16; i++) {
		gtk[i] = (uint8_t)(0xb0 + i);
		igtk[i] = (uint8_t)(0xc0 + i);
	}
	for (unsigned i = 0; i < 6; i++) {
		ipn[i] = (uint8_t)(0x10 + i);
	}

	uint8_t m1[14 + 4 + 95] = { 0 };
	memcpy(m1, station, 6);
	memcpy(m1 + 6, bssid, 6);
	m1[12] = 0x88;
	m1[13] = 0x8e;
	m1[14] = 3;
	m1[15] = 3;
	wcn3990_put_be16(m1 + 16, 95);
	m1[18] = 2;
	wcn3990_put_be16(m1 + 19, 0x0088);
	wcn3990_put_be16(m1 + 21, 16);
	m1[30] = 1;
	memcpy(m1 + 31, anonce, 32);

	uint8_t rx_anonce[32], replay1[8], ptk[48];
	assert(!wcn3990_wpa_parse_m1(m1, sizeof(m1), station, bssid, rx_anonce, replay1));
	assert(wcn3990_wpa_parse_m1_akm(m1, sizeof(m1), station, bssid, WCN3990_AKM_SAE, rx_anonce, replay1));
	assert(memcmp(rx_anonce, anonce, 32) == 0);
	wcn3990_wpa_derive_ptk_rsn(&rsn, sta_sae.pmk, bssid, station, rx_anonce, snonce, ptk);

	uint8_t m2[WCN3990_EAPOL_M2_MAX];
	unsigned m2_len = wcn3990_wpa_build_m2_rsn(m2, station, bssid, replay1, snonce, &rsn, ptk);
	assert(m2_len == WCN3990_EAPOL_M2_MAX);
	assert(m2[14] == 3 && wcn3990_be16(m2 + 19) == 0x0108);
	uint8_t m2_copy[WCN3990_EAPOL_M2_MAX], m2_cmac[16];
	memcpy(m2_copy, m2, m2_len);
	memset(m2_copy + 18 + 77, 0, 16);
	wcn3990_aes128_cmac(ptk, m2_copy + 14, m2_len - 14, m2_cmac);
	assert(memcmp(m2_cmac, m2 + 18 + 77, 16) == 0);

	uint8_t kd_plain[88] = { 0 };
	memcpy(kd_plain, rsn.ap_ie, rsn.ap_ie_length);
	unsigned kde_off = rsn.ap_ie_length;
	kd_plain[kde_off++] = 0xdd;
	kd_plain[kde_off++] = 22;
	kd_plain[kde_off++] = 0x00;
	kd_plain[kde_off++] = 0x0f;
	kd_plain[kde_off++] = 0xac;
	kd_plain[kde_off++] = 0x01;
	kd_plain[kde_off++] = 0x01;
	kd_plain[kde_off++] = 0x00;
	memcpy(kd_plain + kde_off, gtk, 16);
	kde_off += 16;
	kd_plain[kde_off++] = 0xdd;
	kd_plain[kde_off++] = 28;
	kd_plain[kde_off++] = 0x00;
	kd_plain[kde_off++] = 0x0f;
	kd_plain[kde_off++] = 0xac;
	kd_plain[kde_off++] = 0x09;
	wcn3990_sae_put_le16(kd_plain + kde_off, 4);
	kde_off += 2;
	memcpy(kd_plain + kde_off, ipn, 6);
	kde_off += 6;
	memcpy(kd_plain + kde_off, igtk, 16);
	kde_off += 16;
	kd_plain[kde_off] = 0xdd;

	uint8_t kd_wrapped[96];
	test_aes128_wrap(ptk + 16, kd_plain, 88 / 8, kd_wrapped);

	uint8_t m3[14 + 4 + 95 + sizeof(kd_wrapped)] = { 0 };
	memcpy(m3, station, 6);
	memcpy(m3 + 6, bssid, 6);
	m3[12] = 0x88;
	m3[13] = 0x8e;
	m3[14] = 3;
	m3[15] = 3;
	wcn3990_put_be16(m3 + 16, 95 + sizeof(kd_wrapped));
	m3[18] = 2;
	wcn3990_put_be16(m3 + 19, 0x13c8);
	wcn3990_put_be16(m3 + 21, 16);
	m3[30] = 2;
	memcpy(m3 + 31, anonce, 32);
	m3[79] = 0x55;
	wcn3990_put_be16(m3 + 18 + 93, sizeof(kd_wrapped));
	memcpy(m3 + 18 + 95, kd_wrapped, sizeof(kd_wrapped));
	uint8_t m3_mic[16];
	wcn3990_aes128_cmac(ptk, m3 + 14, sizeof(m3) - 14, m3_mic);
	memcpy(m3 + 18 + 77, m3_mic, 16);

	uint8_t replay3[8], rx_gtk[32], rsc[8];
	unsigned rx_gtk_len = 0;
	uint8_t gtk_id = 0;
	struct wcn3990_igtk rx_igtk;
	assert(wcn3990_wpa_parse_m3_rsn(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &rsn,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc, &rx_igtk) == WCN3990_M3_OK);
	assert(rx_gtk_len == 16 && gtk_id == 1 && rsc[0] == 0x55 && memcmp(rx_gtk, gtk, 16) == 0);
	assert(rx_igtk.present && rx_igtk.key_id == 4 &&
	    memcmp(rx_igtk.ipn, ipn, 6) == 0 && memcmp(rx_igtk.key, igtk, 16) == 0);

	m3[sizeof(m3) - 1] ^= 1;
	struct wcn3990_igtk bad_igtk;
	assert(wcn3990_wpa_parse_m3_rsn(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &rsn,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc, &bad_igtk) == WCN3990_M3_BAD_MIC);
	assert(!bad_igtk.present);

	uint8_t m4[WCN3990_EAPOL_M4_LENGTH];
	wcn3990_wpa_build_m4_rsn(m4, station, bssid, replay3, &rsn, ptk);
	assert(m4[14] == 3 && wcn3990_be16(m4 + 19) == 0x0308 && m4[30] == 2);
	uint8_t m4_copy[WCN3990_EAPOL_M4_LENGTH], m4_cmac[16];
	memcpy(m4_copy, m4, sizeof(m4));
	memset(m4_copy + 18 + 77, 0, 16);
	wcn3990_aes128_cmac(ptk, m4_copy + 14, sizeof(m4) - 14, m4_cmac);
	assert(memcmp(m4_cmac, m4 + 18 + 77, 16) == 0);

	uint8_t igtk_rsc[8] = { 0 };
	memcpy(igtk_rsc, rx_igtk.ipn, 6);
	uint8_t key_cmd[WCN3990_INSTALL_KEY_MAX];
	unsigned key_cmd_len = wcn3990_wmi_install_key(key_cmd, 0, bssid, rx_igtk.key_id,
	    WCN3990_KEY_GROUP, WCN3990_CIPHER_AES_CMAC, igtk_rsc, rx_igtk.key, 16);
	assert(key_cmd_len == 124);
	assert(wcn3990_le32(key_cmd + 16) == 4 && wcn3990_le32(key_cmd + 20) == WCN3990_KEY_GROUP &&
	    wcn3990_le32(key_cmd + 24) == WCN3990_CIPHER_AES_CMAC && wcn3990_le32(key_cmd + 84) == 16);
	assert(memcmp(key_cmd + 108, igtk, 16) == 0);
	assert(wcn3990_wmi_install_key(key_cmd, 0, bssid, 4, WCN3990_KEY_GROUP,
	    WCN3990_CIPHER_AES_CMAC, igtk_rsc, rx_igtk.key, 32) == 0);

	assert(WCN3990_PEER_FLAG_PMF == 0x00000100u);
}

static void
enterprise_round(uint8_t akm, const uint8_t msk[64])
{
	static const uint8_t station[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
	static const uint8_t bssid[6] = { 0x04, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };
	struct hakios_sta_bss bss = {
		.ssid = "Corp", .ssid_length = 4, .capability = 0x431, .frequency = 5180,
		.elements_length = 36,
		.elements = {
			1, 8, 0x8c, 18, 0x98, 36, 0xb0, 72, 96, 108,
			48, 24, 1, 0,
			0x00, 0x0f, 0xac, 4,
			1, 0, 0x00, 0x0f, 0xac, 4,
			2, 0, 0x00, 0x0f, 0xac, 1, 0x00, 0x0f, 0xac, 5,
			0x80, 0x00,
		},
	};
	memcpy(bss.bssid, bssid, 6);
	if (akm == WCN3990_AKM_8021X_SHA256) {
		bss.elements[10 + 19] = 5;
	}

	struct wcn3990_rsn rsn;
	assert(!wcn3990_wpa_select_rsn(&bss, &rsn));
	assert(!wcn3990_wpa_select_rsn_akm(&bss, &rsn, WCN3990_AKM_SAE));
	assert(!wcn3990_wpa_select_rsn_akm(&bss, &rsn, 0));
	assert(wcn3990_wpa_select_rsn_akm(&bss, &rsn, WCN3990_AKM_8021X));
	assert(rsn.akm == akm && !rsn.pmf && rsn.mgmt_cipher == 0);
	assert(rsn.ie_length == WCN3990_RSN_IE_LENGTH && rsn.ie[19] == akm && rsn.ie[20] == 0 && rsn.ie[21] == 0);
	assert(memcmp(rsn.ie, rsn.rsn_ie, WCN3990_RSN_IE_LENGTH) == 0);
	bss.elements[10 + 24] |= 0x40u;
	assert(!wcn3990_wpa_select_rsn_akm(&bss, &rsn, WCN3990_AKM_8021X));
	bss.elements[10 + 24] &= (uint8_t)~0x40u;
	assert(wcn3990_wpa_select_rsn_akm(&bss, &rsn, WCN3990_AKM_8021X) && rsn.akm == akm);

	uint8_t assoc[WCN3990_ASSOC_RSN_LENGTH];
	unsigned assoc_len = wcn3990_mlme_assoc_with_rsn(assoc, station, &bss, 9, 10, rsn.ie, sizeof(rsn.ie));
	assert(memcmp(assoc + assoc_len - WCN3990_RSN_IE_LENGTH, rsn.ie, WCN3990_RSN_IE_LENGTH) == 0);

	uint16_t version = akm == WCN3990_AKM_8021X_SHA256 ? 3u : 2u;
	uint8_t anonce[32], snonce[32], gtk[16];
	for (unsigned i = 0; i < 32; i++) {
		anonce[i] = (uint8_t)(0x40 + i);
		snonce[i] = (uint8_t)(0xa0 + i);
	}
	for (unsigned i = 0; i < 16; i++) {
		gtk[i] = (uint8_t)(0xd0 + i);
	}

	uint8_t m1[14 + 4 + 95] = { 0 };
	memcpy(m1, station, 6);
	memcpy(m1 + 6, bssid, 6);
	m1[12] = 0x88;
	m1[13] = 0x8e;
	m1[14] = 2;
	m1[15] = 3;
	wcn3990_put_be16(m1 + 16, 95);
	m1[18] = 2;
	wcn3990_put_be16(m1 + 19, 0x0088u | version);
	wcn3990_put_be16(m1 + 21, 16);
	m1[30] = 1;
	memcpy(m1 + 31, anonce, 32);

	uint8_t rx_anonce[32], replay1[8], ptk[48], expect[48];
	assert(wcn3990_wpa_parse_m1_akm(m1, sizeof(m1), station, bssid, akm, rx_anonce, replay1));
	assert(!wcn3990_wpa_parse_m1_akm(m1, sizeof(m1), station, bssid,
	    akm == WCN3990_AKM_8021X ? WCN3990_AKM_8021X_SHA256 : WCN3990_AKM_8021X, rx_anonce, replay1));
	assert(wcn3990_wpa_parse_m1_akm(m1, sizeof(m1), station, bssid, akm, rx_anonce, replay1));
	wcn3990_wpa_derive_ptk_rsn(&rsn, msk, bssid, station, rx_anonce, snonce, ptk);
	if (akm == WCN3990_AKM_8021X_SHA256) {
		wcn3990_wpa_derive_ptk_sae(msk, bssid, station, anonce, snonce, expect);
	} else {
		wcn3990_wpa_derive_ptk(msk, bssid, station, anonce, snonce, expect);
	}
	assert(memcmp(ptk, expect, sizeof(ptk)) == 0);

	uint8_t m2[WCN3990_EAPOL_M2_MAX], copy[WCN3990_EAPOL_M2_MAX], mic[20];
	unsigned m2_len = wcn3990_wpa_build_m2_rsn(m2, station, bssid, replay1, snonce, &rsn, ptk);
	assert(m2_len == WCN3990_EAPOL_M2_LENGTH && m2[14] == 1 && wcn3990_be16(m2 + 19) == (0x0108u | version));
	assert(memcmp(m2 + 18 + 95, rsn.ie, WCN3990_RSN_IE_LENGTH) == 0);
	memcpy(copy, m2, m2_len);
	memset(copy + 18 + 77, 0, 16);
	if (akm == WCN3990_AKM_8021X_SHA256) {
		wcn3990_aes128_cmac(ptk, copy + 14, m2_len - 14, mic);
	} else {
		wcn3990_hmac_sha1(ptk, 16, copy + 14, m2_len - 14, mic);
	}
	assert(memcmp(mic, m2 + 18 + 77, 16) == 0);

	uint8_t kd_plain[56] = { 0 };
	memcpy(kd_plain, rsn.ap_ie, rsn.ap_ie_length);
	unsigned kde_off = rsn.ap_ie_length;
	kd_plain[kde_off++] = 0xdd;
	kd_plain[kde_off++] = 22;
	kd_plain[kde_off++] = 0x00;
	kd_plain[kde_off++] = 0x0f;
	kd_plain[kde_off++] = 0xac;
	kd_plain[kde_off++] = 0x01;
	kd_plain[kde_off++] = 0x01;
	kd_plain[kde_off++] = 0x00;
	memcpy(kd_plain + kde_off, gtk, 16);
	kde_off += 16;
	kd_plain[kde_off] = 0xdd;
	uint8_t kd_wrapped[64];
	test_aes128_wrap(ptk + 16, kd_plain, 56 / 8, kd_wrapped);

	uint8_t m3[14 + 4 + 95 + sizeof(kd_wrapped)] = { 0 };
	memcpy(m3, station, 6);
	memcpy(m3 + 6, bssid, 6);
	m3[12] = 0x88;
	m3[13] = 0x8e;
	m3[14] = 2;
	m3[15] = 3;
	wcn3990_put_be16(m3 + 16, 95 + sizeof(kd_wrapped));
	m3[18] = 2;
	wcn3990_put_be16(m3 + 19, 0x13c8u | version);
	wcn3990_put_be16(m3 + 21, 16);
	m3[30] = 2;
	memcpy(m3 + 31, anonce, 32);
	m3[79] = 0x66;
	wcn3990_put_be16(m3 + 18 + 93, sizeof(kd_wrapped));
	memcpy(m3 + 18 + 95, kd_wrapped, sizeof(kd_wrapped));
	if (akm == WCN3990_AKM_8021X_SHA256) {
		wcn3990_aes128_cmac(ptk, m3 + 14, sizeof(m3) - 14, mic);
	} else {
		wcn3990_hmac_sha1(ptk, 16, m3 + 14, sizeof(m3) - 14, mic);
	}
	memcpy(m3 + 18 + 77, mic, 16);

	uint8_t replay3[8], rx_gtk[32], rsc[8];
	unsigned rx_gtk_len = 0;
	uint8_t gtk_id = 0;
	assert(wcn3990_wpa_parse_m3_rsn(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &rsn,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc, NULL) == WCN3990_M3_OK);
	assert(rx_gtk_len == 16 && gtk_id == 1 && rsc[0] == 0x66 && memcmp(rx_gtk, gtk, 16) == 0);
	m3[sizeof(m3) - 2] ^= 1;
	assert(wcn3990_wpa_parse_m3_rsn(m3, sizeof(m3), station, bssid, replay1, anonce, ptk, &rsn,
	    replay3, rx_gtk, &rx_gtk_len, &gtk_id, rsc, NULL) == WCN3990_M3_BAD_MIC);

	uint8_t m4[WCN3990_EAPOL_M4_LENGTH];
	wcn3990_wpa_build_m4_rsn(m4, station, bssid, replay3, &rsn, ptk);
	assert(m4[14] == 1 && wcn3990_be16(m4 + 19) == (0x0308u | version) && m4[30] == 2);
	memcpy(copy, m4, sizeof(m4));
	memset(copy + 18 + 77, 0, 16);
	if (akm == WCN3990_AKM_8021X_SHA256) {
		wcn3990_aes128_cmac(ptk, copy + 14, sizeof(m4) - 14, mic);
	} else {
		wcn3990_hmac_sha1(ptk, 16, copy + 14, sizeof(m4) - 14, mic);
	}
	assert(memcmp(mic, m4 + 18 + 77, 16) == 0);
}

static void
enterprise_8021x(void)
{
	uint8_t msk[64];
	for (unsigned i = 0; i < 64; i++) {
		msk[i] = (uint8_t)(0x11 * i + 3);
	}
	enterprise_round(WCN3990_AKM_8021X, msk);
	enterprise_round(WCN3990_AKM_8021X_SHA256, msk);
	assert(wcn3990_akm_key_version(WCN3990_AKM_PSK) == 2 && wcn3990_akm_key_version(WCN3990_AKM_8021X) == 2 &&
	    wcn3990_akm_key_version(WCN3990_AKM_8021X_SHA256) == 3 && wcn3990_akm_key_version(WCN3990_AKM_SAE) == 0);

	uint8_t frame[64] = { 0 };
	frame[12] = 0x08;
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), true) == WCN3990_EAPOL_DATA);
	assert(wcn3990_eapol_rx_way(frame, 13, true) == WCN3990_EAPOL_DATA);
	frame[12] = 0x88;
	frame[13] = 0x8e;
	frame[14] = 1;
	frame[15] = 0;
	wcn3990_put_be16(frame + 16, 5);
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), true) == WCN3990_EAPOL_STACK);
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), false) == WCN3990_EAPOL_DROP);
	assert(wcn3990_eapol_rx_way(frame, 17, true) == WCN3990_EAPOL_DROP);
	wcn3990_put_be16(frame + 16, 47);
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), true) == WCN3990_EAPOL_DROP);
	wcn3990_put_be16(frame + 16, 46);
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), true) == WCN3990_EAPOL_STACK);
	frame[15] = 3;
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), true) == WCN3990_EAPOL_KEY);
	assert(wcn3990_eapol_rx_way(frame, sizeof(frame), false) == WCN3990_EAPOL_KEY);

	bool plain = true;
	assert(wcn3990_port_tx(frame, sizeof(frame), true, &plain) && plain);
	assert(wcn3990_port_tx(frame, sizeof(frame), false, &plain) && !plain);
	assert(!wcn3990_port_tx(frame, 17, true, &plain) && !plain);
	frame[12] = 0x08;
	frame[13] = 0x00;
	assert(!wcn3990_port_tx(frame, sizeof(frame), true, &plain) && !plain);
	assert(wcn3990_port_tx(frame, sizeof(frame), false, &plain) && !plain);
}

int
main(void)
{
	crypto_vectors();
	handshake_and_wmi();
	sae_crypto_vectors();
	sae_and_wpa3_handshake();
	enterprise_8021x();
	puts("WCN3990 WPA2-PSK, WPA3-SAE and 802.1X crypto, EAPOL, and WMI key tests passed");
	return 0;
}
