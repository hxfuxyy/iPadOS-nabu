#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/usb_uac.h"

static void
test_uac1_parse(void)
{
	static const uint8_t cfg[] = {
		9, 0x02, 192, 0, 3, 1, 0, 0x80, 50,

		9, 0x04, 0, 0, 0, 0x01, 0x01, 0x00, 0,
		10, 0x24, 0x01, 0x00, 0x01, 40, 0, 2, 1, 2,
		12, 0x24, 0x02, 1, 0x01, 0x01, 0, 2, 0x03, 0x00, 0, 0,
		9, 0x24, 0x06, 2, 1, 1, 0x01, 0x02, 0x02,
		9, 0x24, 0x03, 3, 0x02, 0x03, 0, 2, 0,

		9, 0x04, 1, 0, 0, 0x01, 0x02, 0x00, 0,

		9, 0x04, 1, 1, 1, 0x01, 0x02, 0x00, 0,
		7, 0x24, 0x01, 1, 1, 0x01, 0x00,
		11, 0x24, 0x02, 0x01, 2, 3, 24, 1, 0x80, 0xbb, 0x00,
		9, 0x05, 0x01, 0x09, 0x24, 0x01, 1, 0, 0,
		7, 0x25, 0x01, 0x01, 0, 0, 0,

		9, 0x04, 1, 2, 1, 0x01, 0x02, 0x00, 0,
		7, 0x24, 0x01, 1, 1, 0x01, 0x00,
		14, 0x24, 0x02, 0x01, 2, 2, 16, 2, 0x44, 0xac, 0x00, 0x80, 0xbb, 0x00,
		9, 0x05, 0x01, 0x09, 0xc8, 0x00, 1, 0, 0,
		7, 0x25, 0x01, 0x01, 0, 0, 0,

		9, 0x04, 2, 1, 1, 0x01, 0x02, 0x00, 0,
		7, 0x24, 0x01, 4, 1, 0x01, 0x00,
		11, 0x24, 0x02, 0x01, 2, 2, 16, 1, 0x80, 0xbb, 0x00,
		9, 0x05, 0x82, 0x05, 0xc8, 0x00, 1, 0, 0,
	};
	assert(sizeof(cfg) == 192u);

	struct usb_uac_stream s;
	assert(usb_uac_parse_config(cfg, sizeof(cfg), &s));
	assert(s.uac_ver == 1u);
	assert(s.ac_iface == 0u);
	assert(s.as_iface == 1u);
	assert(s.alt_setting == 2u);
	assert(s.clock_id == 0u);
	assert(s.fu_id == 2u);
	assert(s.ep_addr == 0x01u);
	assert(s.max_packet == 200u);
	assert(s.interval == 1u);
	assert(s.channels == 2u);
	assert(s.subslot_bytes == 2u);
	assert(s.bit_res == 16u);
	assert(s.rate == 48000u);
	assert(s.sync_type == USB_UAC_SYNC_ADAPTIVE);
	assert(s.ep_sample_rate_ctrl);
}

static void
test_uac1_continuous_rate(void)
{
	static const uint8_t cfg[] = {
		9, 0x02, 73, 0, 2, 1, 0, 0x80, 50,
		9, 0x04, 0, 0, 0, 0x01, 0x01, 0x00, 0,
		9, 0x24, 0x01, 0x00, 0x01, 9, 0, 1, 1,
		9, 0x04, 1, 1, 1, 0x01, 0x02, 0x00, 0,
		7, 0x24, 0x01, 1, 1, 0x01, 0x00,
		14, 0x24, 0x02, 0x01, 2, 3, 24, 0, 0x40, 0x1f, 0x00, 0x00, 0x77, 0x01,
		9, 0x05, 0x03, 0x05, 0x24, 0x01, 1, 0, 0,
		7, 0x25, 0x01, 0x00, 0, 0, 0,
	};
	assert(sizeof(cfg) == 73u);

	struct usb_uac_stream s;
	assert(usb_uac_parse_config(cfg, sizeof(cfg), &s));
	assert(s.uac_ver == 1u);
	assert(s.alt_setting == 1u);
	assert(s.ep_addr == 0x03u);
	assert(s.subslot_bytes == 3u);
	assert(s.bit_res == 24u);
	assert(s.rate == 48000u);
	assert(s.sync_type == USB_UAC_SYNC_ASYNC);
	assert(!s.ep_sample_rate_ctrl);
}

static void
test_uac2_parse(void)
{
	static const uint8_t cfg[] = {
		9, 0x02, 214, 0, 3, 1, 0, 0x80, 50,
		8, 0x0b, 0, 2, 0x01, 0x00, 0x20, 0,

		9, 0x04, 0, 0, 0, 0x01, 0x01, 0x20, 0,
		9, 0x24, 0x01, 0x00, 0x02, 0x01, 56, 0, 0x00,
		8, 0x24, 0x0a, 40, 0x03, 0x07, 0, 0,
		7, 0x24, 0x0b, 41, 1, 40, 0,
		17, 0x24, 0x02, 1, 0x01, 0x01, 0, 41, 2, 0x03, 0, 0, 0, 0, 0, 0, 0,
		18, 0x24, 0x06, 10, 1, 0x0f, 0, 0, 0, 0x0c, 0, 0, 0, 0x0c, 0, 0, 0, 0,
		12, 0x24, 0x03, 20, 0x02, 0x03, 0, 10, 41, 0, 0, 0,

		9, 0x04, 1, 0, 0, 0x01, 0x02, 0x20, 0,

		9, 0x04, 1, 1, 2, 0x01, 0x02, 0x20, 0,
		16, 0x24, 0x01, 1, 0x00, 0x01, 0x01, 0, 0, 0, 2, 0x03, 0, 0, 0, 0,
		6, 0x24, 0x02, 0x01, 4, 24,
		7, 0x05, 0x02, 0x05, 0x80, 0x01, 4,
		8, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
		7, 0x05, 0x82, 0x11, 0x04, 0x00, 4,

		9, 0x04, 1, 2, 1, 0x01, 0x02, 0x20, 0,
		16, 0x24, 0x01, 1, 0x00, 0x01, 0x01, 0, 0, 0, 2, 0x03, 0, 0, 0, 0,
		6, 0x24, 0x02, 0x01, 2, 16,
		7, 0x05, 0x02, 0x05, 0xc8, 0x00, 4,
		8, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,

		9, 0x04, 2, 0, 1, 0x03, 0x00, 0x00, 0,
	};
	assert(sizeof(cfg) == 214u);

	struct usb_uac_stream s;
	assert(usb_uac_parse_config(cfg, sizeof(cfg), &s));
	assert(s.uac_ver == 2u);
	assert(s.ac_iface == 0u);
	assert(s.as_iface == 1u);
	assert(s.alt_setting == 2u);
	assert(s.clock_id == 40u);
	assert(s.fu_id == 10u);
	assert(s.ep_addr == 0x02u);
	assert(s.max_packet == 200u);
	assert(s.interval == 4u);
	assert(s.channels == 2u);
	assert(s.subslot_bytes == 2u);
	assert(s.bit_res == 16u);
	assert(s.rate == 48000u);
	assert(s.sync_type == USB_UAC_SYNC_ASYNC);
}

static void
test_malformed_configs(void)
{
	struct usb_uac_stream s;
	const uint8_t tiny[4] = { 4, 2, 4, 0 };
	const uint8_t zero_len[12] = { 9, 2, 12, 0, 1, 1, 0, 0x80, 50, 0, 4, 0 };
	const uint8_t hid_only[18] = {
		9, 2, 18, 0, 1, 1, 0, 0x80, 50,
		9, 4, 0, 0, 0, 3, 1, 1, 0,
	};

	assert(!usb_uac_parse_config(NULL, 16, &s));
	assert(!usb_uac_parse_config(tiny, sizeof(tiny), &s));
	assert(!usb_uac_parse_config(zero_len, sizeof(zero_len), &s));
	assert(!usb_uac_parse_config(hid_only, sizeof(hid_only), &s));
}

static void
test_set_rate_requests(void)
{
	struct usb_uac_stream uac1 = {
		.uac_ver = 1u,
		.ep_addr = 0x01u,
	};
	struct usb_uac_stream uac2 = {
		.uac_ver = 2u,
		.ac_iface = 0u,
		.clock_id = 40u,
	};
	struct usb_uac_setup_req req;

	assert(usb_uac_build_set_rate(&uac1, 48000u, &req));
	assert(req.bm_request_type == 0x22u);
	assert(req.b_request == 0x01u);
	assert(req.w_value == 0x0100u);
	assert(req.w_index == 0x0001u);
	assert(req.w_length == 3u);
	assert(req.data[0] == 0x80u && req.data[1] == 0xbbu && req.data[2] == 0x00u);

	assert(usb_uac_build_set_rate(&uac2, 48000u, &req));
	assert(req.bm_request_type == 0x21u);
	assert(req.b_request == 0x01u);
	assert(req.w_value == 0x0100u);
	assert(req.w_index == ((40u << 8) | 0u));
	assert(req.w_length == 4u);
	assert(req.data[0] == 0x80u && req.data[1] == 0xbbu &&
	    req.data[2] == 0x00u && req.data[3] == 0x00u);

	assert(!usb_uac_build_set_rate(&uac1, 0u, &req));
	uac2.clock_id = 0u;
	assert(!usb_uac_build_set_rate(&uac2, 48000u, &req));
}

static void
test_pcm_conversion(void)
{
	const int16_t src[4] = { 32767, -32768, 1000, -1000 };
	uint8_t dst[32];

	assert(usb_uac_convert_pcm(src, 2, 2, 2, USB_UAC_Q15_UNITY, dst, sizeof(dst)) == 8u);
	const uint8_t exp16_unity[8] = {
		0xff, 0x7f, 0x00, 0x80, 0xe8, 0x03, 0x18, 0xfc,
	};
	assert(memcmp(dst, exp16_unity, 8) == 0);

	assert(usb_uac_convert_pcm(src, 2, 2, 2, 16384u, dst, sizeof(dst)) == 8u);
	int16_t out16[4];
	memcpy(out16, dst, 8);
	assert(out16[0] == 16384);
	assert(out16[1] == -16384);
	assert(out16[2] == 500);
	assert(out16[3] == -500);

	assert(usb_uac_convert_pcm(src, 2, 2, 3, USB_UAC_Q15_UNITY, dst, sizeof(dst)) == 12u);
	const uint8_t exp24_unity[12] = {
		0x00, 0xff, 0x7f,
		0x00, 0x00, 0x80,
		0x00, 0xe8, 0x03,
		0x00, 0x18, 0xfc,
	};
	assert(memcmp(dst, exp24_unity, 12) == 0);

	assert(usb_uac_convert_pcm(src, 2, 2, 3, 16384u, dst, sizeof(dst)) == 12u);
	const uint8_t exp24_half[12] = {
		0x80, 0xff, 0x3f,
		0x00, 0x00, 0xc0,
		0x00, 0xf4, 0x01,
		0x00, 0x0c, 0xfe,
	};
	assert(memcmp(dst, exp24_half, 12) == 0);

	assert(usb_uac_convert_pcm(src, 2, 2, 4, USB_UAC_Q15_UNITY, dst, sizeof(dst)) == 16u);
	const uint8_t exp32_unity[16] = {
		0x00, 0x00, 0xff, 0x7f,
		0x00, 0x00, 0x00, 0x80,
		0x00, 0x00, 0xe8, 0x03,
		0x00, 0x00, 0x18, 0xfc,
	};
	assert(memcmp(dst, exp32_unity, 16) == 0);

	assert(usb_uac_convert_pcm(src, 2, 2, 4, 16384u, dst, sizeof(dst)) == 16u);
	const uint8_t exp32_half[16] = {
		0x00, 0x80, 0xff, 0x3f,
		0x00, 0x00, 0x00, 0xc0,
		0x00, 0x00, 0xf4, 0x01,
		0x00, 0x00, 0x0c, 0xfe,
	};
	assert(memcmp(dst, exp32_half, 16) == 0);

	memset(dst, 0xaa, sizeof(dst));
	assert(usb_uac_convert_pcm(src, 2, 2, 4, 0u, dst, sizeof(dst)) == 16u);
	for (size_t i = 0; i < 16u; i++) {
		assert(dst[i] == 0u);
	}

	assert(usb_uac_convert_pcm(src, 2, 2, 4, USB_UAC_Q15_UNITY, dst, 15u) == 0u);
	assert(usb_uac_db_eighth_to_q15(0u, false) == USB_UAC_Q15_UNITY);
	assert(usb_uac_db_eighth_to_q15(48u, false) == 16384u);
	assert(usb_uac_db_eighth_to_q15(0u, true) == 0u);
	assert(usb_uac_db_eighth_to_q15(720u, false) == 0u);
}

int
main(void)
{
	test_uac1_parse();
	test_uac1_continuous_rate();
	test_uac2_parse();
	test_malformed_configs();
	test_set_rate_requests();
	test_pcm_conversion();
	printf("usb_uac_test: all tests passed\n");
	return 0;
}
