#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/usb_dma_layout.h"
#include "../drivers/board/usb_uac.h"
#include "../drivers/board/xhci_usb.h"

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
test_uac1_speaker_path(void)
{
	static const uint8_t cfg[] = {
		9, 0x02, 0, 0, 3, 1, 0, 0x80, 50,
		9, 0x04, 0, 0, 0, 1, 1, 0, 0,
		10, 0x24, 1, 0, 1, 0, 0, 2, 1, 2,
		12, 0x24, 2, 1, 1, 1, 0, 2, 3, 0, 0, 0,
		12, 0x24, 2, 2, 1, 2, 0, 1, 0, 0, 0, 0,
		10, 0x24, 6, 9, 2, 1, 3, 3, 3, 0,
		9, 0x24, 3, 3, 1, 1, 0, 9, 0,
		8, 0x24, 5, 4, 2, 2, 1, 0,
		10, 0x24, 6, 5, 4, 1, 1, 2, 2, 0,
		12, 0x24, 4, 6, 1, 5, 2, 3, 0, 0, 0, 0,
		10, 0x24, 6, 7, 6, 1, 3, 0, 0, 0,
		9, 0x24, 3, 8, 2, 4, 0, 7, 0,
		9, 0x04, 1, 1, 1, 1, 2, 0, 0,
		7, 0x24, 1, 1, 1, 1, 0,
		11, 0x24, 2, 1, 2, 3, 24, 1, 0x80, 0xbb, 0,
		9, 0x05, 1, 9, 0x20, 1, 1, 0, 0,
		9, 0x04, 2, 1, 1, 1, 2, 0, 0,
		7, 0x24, 1, 3, 1, 1, 0,
		11, 0x24, 2, 1, 1, 3, 24, 1, 0x80, 0xbb, 0,
		9, 0x05, 0x81, 5, 144, 0, 1, 0, 0,
	};
	struct usb_uac_device_streams ds;
	assert(usb_uac_parse_config_full(cfg, sizeof(cfg), 48000, &ds));
	assert(ds.has_out && ds.has_in);
	assert(ds.out.terminal_link == 1 && ds.out.output_terminal == 8);
	assert(ds.out.fu_id == 7 && ds.in.fu_id == 9);
	assert(ds.out.path_fu_count == 2);
	assert(ds.out.path_fu[0].id == 5);
	assert(ds.out.path_fu[0].mute_mask == 1 && ds.out.path_fu[0].vol_mask == 6);
	assert(ds.out.path_fu[1].id == 7);
	assert(ds.out.selector_count == 1);
	assert(ds.out.selectors[0].id == 4 && ds.out.selectors[0].pin == 2);
	struct usb_uac_setup_req req = usb_uac_build_set_selector(&ds.out, &ds.out.selectors[0]);
	assert(req.bm_request_type == 0x21 && req.b_request == 1);
	assert(req.w_value == 0 && req.w_index == 0x0400 && req.w_length == 1 && req.data[0] == 2);

	uint8_t disconnected[sizeof(cfg)];
	memcpy(disconnected, cfg, sizeof(cfg));
	for (size_t off = 0; off < sizeof(cfg); off += disconnected[off]) {
		uint8_t *d = disconnected + off;
		if (d[1] == 0x24 && d[2] == 5 && d[3] == 4)
			d[6] = 4;
	}
	assert(usb_uac_parse_config_full(disconnected, sizeof(disconnected), 48000, &ds));
	assert(ds.out.fu_id == 0 && ds.out.path_fu_count == 0 && ds.out.selector_count == 0);
	assert(ds.in.fu_id == 9);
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

static void
test_mute_and_packet_sizing(void)
{
	struct usb_uac_stream uac1 = {
		.uac_ver = 1u,
		.ac_iface = 0u,
		.fu_id = 2u,
		.ep_addr = 0x01u,
		.max_packet = 200u,
		.interval = 1u,
		.channels = 2u,
		.subslot_bytes = 2u,
		.rate = 48000u,
	};
	struct usb_uac_stream uac2 = {
		.uac_ver = 2u,
		.ac_iface = 0u,
		.fu_id = 10u,
		.ep_addr = 0x02u,
		.max_packet = 64u,
		.interval = 1u,
		.channels = 2u,
		.subslot_bytes = 4u,
		.rate = 48000u,
	};
	struct usb_uac_setup_req req;

	assert(usb_uac_build_set_mute(&uac1, false, &req));
	assert(req.bm_request_type == 0x21u);
	assert(req.b_request == 0x01u);
	assert(req.w_value == 0x0100u);
	assert(req.w_index == ((2u << 8) | 0u));
	assert(req.w_length == 1u && req.data[0] == 0u);

	assert(usb_uac_build_set_mute(&uac2, true, &req));
	assert(req.w_index == ((10u << 8) | 0u));
	assert(req.w_length == 1u && req.data[0] == 1u);

	uac1.fu_id = 0u;
	assert(!usb_uac_build_set_mute(&uac1, false, &req));

	uint8_t fs_iv = xhci_iso_ep_interval(XHCI_SPEED_FULL, uac1.interval);
	assert(fs_iv == 3u);
	assert(usb_uac_packet_frames(&uac1, fs_iv) == 48u);
	assert(usb_uac_target_inflight(fs_iv, 64u) == 16u);

	uint8_t hs_iv = xhci_iso_ep_interval(XHCI_SPEED_HIGH, uac2.interval);
	assert(hs_iv == 0u);
	assert(usb_uac_packet_frames(&uac2, hs_iv) == 6u);
	assert(usb_uac_target_inflight(hs_iv, 64u) == 64u);

	uac2.max_packet = 32u;
	assert(usb_uac_packet_frames(&uac2, hs_iv) == 4u);
}

static void
test_xhci_isoch_primitives(void)
{
	assert(xhci_iso_ep_interval(XHCI_SPEED_FULL, 1u) == 3u);
	assert(xhci_iso_ep_interval(XHCI_SPEED_FULL, 2u) == 4u);
	assert(xhci_iso_ep_interval(XHCI_SPEED_HIGH, 1u) == 0u);
	assert(xhci_iso_ep_interval(XHCI_SPEED_HIGH, 4u) == 3u);

	struct xhci_trb set_if = xhci_trb_set_interface(1u, 2u);
	assert(xhci_trb_type(&set_if) == XHCI_TRB_TYPE_SETUP_STAGE);
	assert((set_if.param & 0xffu) == 0x01u);
	assert(((set_if.param >> 8) & 0xffu) == USB_REQ_SET_INTERFACE);
	assert(((set_if.param >> 16) & 0xffffu) == 2u);
	assert(((set_if.param >> 32) & 0xffffu) == 1u);

	struct xhci_trb iso = xhci_trb_isoch(0x80029000ull, 192u, true);
	assert(iso.param == 0x80029000ull);
	assert((iso.status & 0x1ffffu) == 192u);
	assert(xhci_trb_type(&iso) == XHCI_TRB_TYPE_ISOCH);
	assert((iso.control & XHCI_TRB_SIA) != 0u);
	assert((iso.control & XHCI_TRB_IOC) != 0u);

	uint8_t ctx[33 * 64];
	struct xhci_dev_route route = {
		.root_port = 1u,
		.speed = XHCI_SPEED_HIGH,
	};
	struct xhci_ep_cfg iso_ep = {
		.ep_addr = 0x01u,
		.ep_type = XHCI_EP_TYPE_ISOCH_OUT,
		.max_packet_size = 200u,
		.bInterval = 4u,
		.ring_phys = 0x80028000ull,
	};
	assert(xhci_build_configure_eps_ctx_dci(ctx, true, &route, &iso_ep, 1u, 5u));
	uint32_t *icc = (uint32_t *)(void *)(ctx + 0u * 64u);
	uint32_t *slot = (uint32_t *)(void *)(ctx + 1u * 64u);
	uint32_t *ep2 = (uint32_t *)(void *)(ctx + 3u * 64u);
	assert(icc[1] == ((1u << 0) | (1u << 2)));
	assert((slot[0] >> 27) == 5u);
	assert(((ep2[0] >> 16) & 0xffu) == 3u);
	assert(((ep2[1] >> 1) & 0x3u) == 0u);
	assert(((ep2[1] >> 3) & 0x7u) == XHCI_EP_TYPE_ISOCH_OUT);
	assert((ep2[1] >> 16) == 200u);
	assert((ep2[4] & 0xffffu) == 200u);
	assert((ep2[4] >> 16) == 200u);
}

static void
test_isoch_completion_cursor(void)
{
	struct xhci_trb trbs[8];
	struct xhci_ring ring;
	const uint64_t base = 0x80028000ull;
	assert(xhci_ring_init(&ring, trbs, base, 8u));
	for (unsigned i = 0; i < 9u; i++) {
		assert(xhci_ring_push(&ring, xhci_trb_isoch(0x80029000ull, 288u, true)));
	}
	assert(ring.index == 2u);
	assert(xhci_isoch_completed_tds(&ring, 4u, 0u) == 0u);
	assert(xhci_isoch_completed_tds(&ring, 4u, base + 7u * 16u) == 0u);
	assert(xhci_isoch_completed_tds(&ring, 4u, base + 4u * 16u) == 0u);
	assert(xhci_isoch_completed_tds(&ring, 4u, base + 5u * 16u) == 1u);
	assert(xhci_isoch_completed_tds(&ring, 4u, base + 6u * 16u) == 2u);
	assert(xhci_isoch_completed_tds(&ring, 4u, base) == 3u);
	assert(xhci_isoch_completed_tds(&ring, 1u, base + 16u) == 1u);
	assert(xhci_isoch_completed_tds(&ring, 0u, base + 16u) == 0u);
}

static void
test_composite_cmedia_uac1_hid(void)
{
	static const uint8_t cfg[] = {
		9, 0x02, 238, 0, 4, 1, 0, 0x80, 50,

		9, 0x04, 0, 0, 1, 0x03, 0x00, 0x00, 0,
		9, 0x21, 0x11, 0x01, 0x00, 1, 0x22, 42, 0,
		7, 0x05, 0x83, 0x03, 2, 0, 10,

		8, 0x0b, 1, 3, 0x01, 0x00, 0x00, 0,

		9, 0x04, 1, 0, 0, 0x01, 0x01, 0x00, 0,
		10, 0x24, 0x01, 0x00, 0x01, 71, 0, 2, 2, 3,
		12, 0x24, 0x02, 1, 0x01, 0x01, 0, 2, 0x03, 0x00, 0, 0,
		10, 0x24, 0x06, 9, 1, 1, 0x01, 0x02, 0x02, 0,
		9, 0x24, 0x03, 6, 0x02, 0x03, 0, 9, 0,
		12, 0x24, 0x02, 2, 0x01, 0x02, 0, 1, 0x00, 0x00, 0, 0,
		9, 0x24, 0x06, 10, 2, 1, 0x03, 0x00, 0,
		9, 0x24, 0x03, 7, 0x01, 0x01, 0, 10, 0,

		9, 0x04, 2, 0, 0, 0x01, 0x02, 0x00, 0,
		9, 0x04, 2, 1, 2, 0x01, 0x02, 0x00, 0,
		7, 0x24, 0x01, 1, 1, 0x01, 0x00,
		14, 0x24, 0x02, 0x01, 2, 2, 16, 2, 0x44, 0xac, 0x00, 0x80, 0xbb, 0x00,
		9, 0x05, 0x01, 0x05, 0xc8, 0x00, 1, 0, 0x81,
		7, 0x25, 0x01, 0x01, 0, 0, 0,
		9, 0x05, 0x81, 0x11, 0x03, 0x00, 1, 2, 0,

		9, 0x04, 3, 0, 0, 0x01, 0x02, 0x00, 0,
		9, 0x04, 3, 1, 1, 0x01, 0x02, 0x00, 0,
		7, 0x24, 0x01, 7, 1, 0x01, 0x00,
		11, 0x24, 0x02, 0x01, 1, 2, 16, 1, 0x80, 0xbb, 0x00,
		9, 0x05, 0x82, 0x05, 0x64, 0x00, 1, 0, 0,
		7, 0x25, 0x01, 0x01, 0, 0, 0,
	};
	assert(sizeof(cfg) == 238u);

	struct usb_parsed_config parsed = usb_parse_config(cfg, sizeof(cfg));
	assert(parsed.primary_class == USB_CLASS_HID);
	assert(parsed.has_hid);

	struct usb_uac_device_streams ds;
	assert(usb_uac_parse_config_full(cfg, sizeof(cfg), USB_UAC_DEFAULT_RATE, &ds));
	assert(ds.has_out);
	assert(ds.out.uac_ver == 1u);
	assert(ds.out.ac_iface == 1u);
	assert(ds.out.as_iface == 2u);
	assert(ds.out.alt_setting == 1u);
	assert(ds.out.ep_addr == 0x01u);
	assert(ds.out.fb_ep_addr == 0x81u);
	assert(ds.out.synch_addr == 0x81u);
	assert(ds.out.fb_max_packet == 3u);
	assert(ds.out.fu_id == 9u);
	assert(ds.out.fu_has_mute && ds.out.fu_mute_ch_mask == 0x01u);
	assert(ds.out.fu_has_volume && ds.out.fu_vol_ch_mask == 0x06u);
	assert(ds.out.channels == 2u && ds.out.rate == 48000u);
	assert(ds.out.ep_sample_rate_ctrl);

	assert(ds.has_in);
	assert(ds.in.is_input);
	assert(ds.in.uac_ver == 1u);
	assert(ds.in.ac_iface == 1u);
	assert(ds.in.as_iface == 3u);
	assert(ds.in.alt_setting == 1u);
	assert(ds.in.ep_addr == 0x82u);
	assert(ds.in.fu_id == 10u);
	assert(ds.in.fu_has_mute && ds.in.fu_has_volume);
	assert(ds.in.channels == 1u && ds.in.rate == 48000u);
	assert(ds.in.ep_sample_rate_ctrl);

	struct usb_uac_setup_req req;
	int16_t vol_db = usb_uac_below_eighth_to_uac_db(48u, false);
	assert(vol_db == -1536);
	assert(usb_uac_build_set_volume(&ds.out, 1u, vol_db, &req));
	assert(req.bm_request_type == 0x21u);
	assert(req.b_request == USB_UAC1_REQ_SET_CUR);
	assert(req.w_value == ((USB_UAC_FU_VOLUME_CONTROL << 8) | 1u));
	assert(req.w_index == ((9u << 8) | 1u));
	assert(req.w_length == 2u);
	assert(req.data[0] == 0x00u && req.data[1] == 0xfau);

	const uint8_t in_s16[4] = { 0x34, 0x12, 0x00, 0x80 };
	int16_t mono[2] = { 0, 0 };
	assert(usb_uac_convert_pcm_in(in_s16, sizeof(in_s16), 1u, 2u, mono, 2u) == 2u);
	assert(mono[0] == 0x1234 && mono[1] == -32768);
}

static void
test_mchose_adaptive_headset(void)
{
	static const uint8_t cfg[] = {
		9, 2, 213, 0, 4, 1, 0, 0x80, 50,
		9, 4, 0, 0, 1, 3, 0, 0, 0,
		9, 0x21, 0x11, 1, 0, 1, 0x22, 42, 0,
		7, 5, 0x82, 3, 8, 0, 10,
		9, 4, 1, 0, 0, 1, 1, 0, 0,
		10, 0x24, 1, 0, 1, 0x46, 0, 2, 2, 3,
		12, 0x24, 2, 1, 1, 1, 0, 2, 3, 0, 0, 0,
		9, 0x24, 3, 3, 1, 3, 0, 9, 0,
		12, 0x24, 2, 2, 1, 2, 0, 1, 0, 0, 0, 0,
		9, 0x24, 3, 4, 1, 1, 0, 5, 0,
		10, 0x24, 6, 9, 1, 1, 3, 0, 0, 0,
		8, 0x24, 6, 5, 2, 1, 3, 0,
		9, 4, 2, 0, 0, 1, 2, 0, 0,
		9, 4, 2, 1, 1, 1, 2, 0, 0,
		7, 0x24, 1, 1, 1, 1, 0,
		11, 0x24, 2, 1, 2, 3, 24, 1, 0x80, 0xbb, 0,
		7, 5, 1, 9, 0x20, 1, 1,
		7, 0x25, 1, 1, 1, 1, 0,
		9, 4, 3, 0, 0, 1, 2, 0, 0,
		9, 4, 3, 1, 1, 1, 2, 0, 0,
		7, 0x24, 1, 4, 1, 1, 0,
		11, 0x24, 2, 1, 1, 3, 24, 1, 0x80, 0xbb, 0,
		7, 5, 0x81, 5, 0x90, 0, 1,
		7, 0x25, 1, 1, 1, 1, 0,
	};
	assert(sizeof(cfg) == 213u);
	struct usb_uac_device_streams ds;
	assert(usb_uac_parse_config_full(cfg, sizeof(cfg), 48000u, &ds));
	assert(ds.has_out && ds.has_in);
	assert(ds.out.ac_iface == 1u && ds.out.as_iface == 2u && ds.in.as_iface == 3u);
	assert(ds.out.fu_id == 9u && ds.in.fu_id == 5u);
	assert(ds.out.fu_mute_ch_mask == 1u && ds.out.fu_vol_ch_mask == 1u);
	assert(ds.out.sync_type == USB_UAC_SYNC_ADAPTIVE && ds.out.synch_addr == 0u);
	assert(ds.out.max_packet == 288u && ds.in.max_packet == 144u);
	assert(ds.out.subslot_bytes == 3u && ds.out.bit_res == 24u);
	assert(usb_uac_packet_frames(&ds.out, 3u) == 48u);
	struct usb_uac_setup_req req;
	assert(usb_uac_build_set_rate(&ds.out, 48000u, &req));
	assert(req.bm_request_type == 0x22u && req.w_index == 1u);
	assert(usb_uac_build_set_rate(&ds.in, 48000u, &req));
	assert(req.bm_request_type == 0x22u && req.w_index == 0x81u);
	assert(usb_uac_build_set_mute(&ds.out, false, &req));
	assert(req.bm_request_type == 0x21u && req.w_index == 0x0901u);
	assert(usb_uac_build_set_volume(&ds.out, 0u, -16, &req));
	assert(req.w_index == 0x0901u && req.w_value == 0x0200u);
	uint32_t q16 = 48u << 16;
	assert(!usb_uac_implicit_feedback_q16(&ds.out, &ds.in, 144u, 3u, 3u, &q16));
	assert(q16 == (48u << 16));
	struct xhci_trb zero = xhci_trb_set_interface(ds.out.as_iface, 0u);
	struct xhci_trb alt = xhci_trb_set_interface(ds.out.as_iface, ds.out.alt_setting);
	assert(zero.param == UINT64_C(0x0000000200000b01));
	assert(alt.param == UINT64_C(0x0000000200010b01));
}

static void
test_feature_unit_channel_mutes(void)
{
	const uint8_t uac1[] = { 10, 0x24, 0x06, 9, 1, 1, 0x01, 0x03, 0x03, 0 };
	const uint8_t uac2[] = { 18, 0x24, 0x06, 9, 1,
	    0x01, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0, 0, 0 };
	bool has_mute, has_volume;
	uint8_t mute_mask, vol_mask;
	usb_uac_parse_fu_controls(uac1, sizeof(uac1), 1u,
	    &has_mute, &has_volume, &mute_mask, &vol_mask);
	assert(has_mute && mute_mask == 0x07u);
	assert(has_volume && vol_mask == 0x06u);
	usb_uac_parse_fu_controls(uac2, sizeof(uac2), 2u,
	    &has_mute, &has_volume, &mute_mask, &vol_mask);
	assert(has_mute && mute_mask == 0x06u);
	assert(has_volume && vol_mask == 0x06u);
}

static void
test_hub_tt_isoch_contexts(void)
{
	uint8_t ctx[33 * 64];
	struct xhci_dev_route stt_route = {
		.root_port = 1u,
		.speed = XHCI_SPEED_FULL,
		.route_str = 0x11u,
		.tt_hub_slot = 2u,
		.tt_port = 1u,
		.mtt = false,
	};
	xhci_build_address_input_ctx_route(ctx, true, &stt_route, 64u, 0x8000d000ull);
	uint32_t *slot = (uint32_t *)(void *)(ctx + 1u * 64u);
	assert((slot[0] & 0xfffffu) == 0x11u);
	assert(((slot[0] >> 20) & 0xfu) == XHCI_SPEED_FULL);
	assert((slot[0] & (1u << 25)) == 0u);
	assert(slot[2] == (2u | (1u << 8)));

	struct xhci_dev_route mtt_route = {
		.root_port = 1u,
		.speed = XHCI_SPEED_FULL,
		.route_str = 0x31u,
		.tt_hub_slot = 2u,
		.tt_port = 3u,
		.mtt = true,
	};
	xhci_build_address_input_ctx_route(ctx, true, &mtt_route, 64u, 0x8000d000ull);
	assert((slot[0] & (1u << 25)) != 0u);
	assert(slot[2] == (2u | (3u << 8)));

	struct xhci_ep_cfg eps[3] = {
		{
			.ep_addr = 0x01u,
			.ep_type = XHCI_EP_TYPE_ISOCH_OUT,
			.max_packet_size = 200u,
			.bInterval = 1u,
			.ring_phys = 0x80028000ull,
		},
		{
			.ep_addr = 0x81u,
			.ep_type = XHCI_EP_TYPE_ISOCH_IN,
			.max_packet_size = 3u,
			.bInterval = 1u,
			.ring_phys = 0x80039400ull,
		},
		{
			.ep_addr = 0x82u,
			.ep_type = XHCI_EP_TYPE_ISOCH_IN,
			.max_packet_size = 100u,
			.bInterval = 1u,
			.ring_phys = 0x80039000ull,
		},
	};
	assert(xhci_build_configure_eps_ctx_dci(ctx, true, &mtt_route, eps, 3u, 7u));
	uint32_t *icc = (uint32_t *)(void *)(ctx + 0u * 64u);
	uint32_t *ep_out = (uint32_t *)(void *)(ctx + (1u + 2u) * 64u);
	uint32_t *ep_fb = (uint32_t *)(void *)(ctx + (1u + 3u) * 64u);
	uint32_t *ep_in = (uint32_t *)(void *)(ctx + (1u + 5u) * 64u);
	assert(icc[1] == ((1u << 0) | (1u << 2) | (1u << 3) | (1u << 5)));
	assert((slot[0] >> 27) == 7u);
	assert((slot[0] & (1u << 25)) != 0u);
	assert(slot[2] == (2u | (3u << 8)));
	assert(((ep_out[0] >> 16) & 0xffu) == 3u);
	assert(((ep_fb[0] >> 16) & 0xffu) == 3u);
	assert(((ep_in[0] >> 16) & 0xffu) == 3u);
	assert(((ep_in[1] >> 3) & 0x7u) == XHCI_EP_TYPE_ISOCH_IN);
	assert((ep_in[4] >> 16) == 100u);

	struct xhci_dev_route hs_route = {
		.root_port = 1u,
		.speed = XHCI_SPEED_HIGH,
	};
	struct xhci_ep_cfg hs_iso = {
		.ep_addr = 0x02u,
		.ep_type = XHCI_EP_TYPE_ISOCH_OUT,
		.max_packet_size = 512u,
		.max_burst = 1u,
		.bInterval = 1u,
		.ring_phys = 0x80028000ull,
	};
	assert(xhci_build_configure_eps_ctx_dci(ctx, true, &hs_route, &hs_iso, 1u, 1u));
	uint32_t *ep4 = (uint32_t *)(void *)(ctx + (1u + 4u) * 64u);
	assert(((ep4[1] >> 8) & 0xffu) == 1u);
	assert((ep4[4] >> 16) == 1024u);
	assert(xhci_build_drop_audio_ctx(ctx, true, &mtt_route, 9, 2, 3, 5));
	assert(icc[0] == ((1u << 2) | (1u << 3) | (1u << 5)));
	assert(icc[1] == 1 && (slot[0] >> 27) == 9);
	assert(xhci_build_drop_audio_ctx(ctx, false, &stt_route, 1, 30, 0, 0));
	assert(icc[0] == (1u << 30) && icc[1] == 1);
	assert(!xhci_build_drop_audio_ctx(ctx, false, &stt_route, 1, 1, 0, 0));
}

static void
test_feedback_and_24bit(void)
{
	uint32_t q16 = 0u;
	const uint8_t fs_48k[3] = { 0x00u, 0x00u, 0x0cu };
	assert(usb_uac_parse_feedback_q16(fs_48k, sizeof(fs_48k), false, 48000u, 3u, &q16));
	assert(q16 == (48u << 16));

	const uint8_t fs_fast[3] = { 0x00u, 0x04u, 0x0cu };
	assert(usb_uac_parse_feedback_q16(fs_fast, sizeof(fs_fast), false, 48000u, 3u, &q16));
	assert(q16 == ((48u << 16) + 0x1000u));

	uint32_t accum = 0u;
	uint32_t total = 0u;
	uint32_t seen49 = 0u;
	for (unsigned i = 0; i < 16u; i++) {
		uint32_t n = usb_uac_next_packet_frames(q16, &accum, 50u);
		assert(n == 48u || n == 49u);
		if (n == 49u) {
			seen49++;
		}
		total += n;
	}
	assert(seen49 == 1u);
	assert(total == 48u * 16u + 1u);

	const uint8_t fs_slow[3] = { 0x00u, 0xfcu, 0x0bu };
	assert(usb_uac_parse_feedback_q16(fs_slow, sizeof(fs_slow), false, 48000u, 3u, &q16));
	accum = 0u;
	total = 0u;
	uint32_t seen47 = 0u;
	for (unsigned i = 0; i < 16u; i++) {
		uint32_t n = usb_uac_next_packet_frames(q16, &accum, 50u);
		assert(n == 47u || n == 48u);
		if (n == 47u) {
			seen47++;
		}
		total += n;
	}
	assert(seen47 == 1u);
	assert(total == 48u * 16u - 1u);

	const uint8_t hs_48k[4] = { 0x00u, 0x00u, 0x06u, 0x00u };
	assert(usb_uac_parse_feedback_q16(hs_48k, sizeof(hs_48k), true, 48000u, 0u, &q16));
	assert(q16 == (6u << 16));
	assert(usb_uac_parse_feedback_q16(hs_48k, sizeof(hs_48k), true, 48000u, 3u, &q16));
	assert(q16 == (48u << 16));

	const uint8_t bogus[4] = { 0u, 0u, 0u, 0u };
	assert(!usb_uac_parse_feedback_q16(bogus, sizeof(bogus), false, 48000u, 3u, &q16));
	assert(!usb_uac_parse_feedback_q16(bogus, sizeof(bogus), true, 48000u, 0u, &q16));

	const int16_t edge_pcm[4] = { -1, 1, -32768, 32767 };
	uint8_t out24[12];
	assert(usb_uac_convert_pcm(edge_pcm, 2u, 2u, 3u, USB_UAC_Q15_UNITY, out24, sizeof(out24)) == 12u);
	const uint8_t exp_edge[12] = {
		0x00u, 0xffu, 0xffu,
		0x00u, 0x01u, 0x00u,
		0x00u, 0x00u, 0x80u,
		0x00u, 0xffu, 0x7fu,
	};
	assert(memcmp(out24, exp_edge, sizeof(exp_edge)) == 0);

	const struct usb_uac_stream fs24 = {
		.rate = 48000u, .channels = 2u, .subslot_bytes = 3u,
		.bit_res = 24u, .max_packet = 294u, .interval = 1u,
	};
	uint8_t interval = xhci_iso_ep_interval(XHCI_SPEED_FULL, fs24.interval);
	uint32_t frames = usb_uac_packet_frames(&fs24, interval);
	assert(interval == 3u && frames == 48u);
	int16_t stereo[96];
	for (size_t i = 0; i < 96u; i++) {
		stereo[i] = edge_pcm[i % 4u];
	}
	uint8_t packet[294];
	memset(packet, 0xa5, sizeof(packet));
	assert(usb_uac_convert_pcm(stereo, frames, 2u, 3u, USB_UAC_Q15_UNITY,
	    packet, sizeof(packet)) == 288u);
	for (size_t i = 0; i < 288u; i += sizeof(exp_edge)) {
		assert(memcmp(packet + i, exp_edge, sizeof(exp_edge)) == 0);
	}
	for (size_t i = 288u; i < sizeof(packet); i++) {
		assert(packet[i] == 0xa5u);
	}
	assert(usb_uac_convert_pcm(stereo, frames, 2u, 3u, USB_UAC_Q15_UNITY,
	    packet, 287u) == 0u);

	struct usb_uac_stream async_out = fs24;
	async_out.sync_type = USB_UAC_SYNC_ASYNC;
	async_out.synch_addr = 0x81u;
	struct usb_uac_stream input = {
		.ep_addr = 0x81u, .rate = 48000u, .channels = 1u, .subslot_bytes = 3u,
	};
	q16 = 48u << 16;
	assert(usb_uac_implicit_feedback_q16(&async_out, &input, 147u, 3u, 3u, &q16));
	assert(q16 == (48u << 16) + 8192u);
	assert(!usb_uac_implicit_feedback_q16(&async_out, &input, 146u, 3u, 3u, &q16));
	assert(!usb_uac_implicit_feedback_q16(&async_out, &input, 0u, 3u, 3u, &q16));
	async_out.synch_addr = 0u;
	assert(!usb_uac_implicit_feedback_q16(&async_out, &input, 147u, 3u, 3u, &q16));
}

static struct xhci_trb endpoint_commands[2];
static unsigned commands, fail_at;

static bool
send_endpoint_cmd(struct xhci_trb cmd, struct xhci_trb *out)
{
	assert(commands < 2 && out == NULL);
	assert(xhci_trb_slot_id(&cmd) == 3 && xhci_trb_ep_id(&cmd) == 5);
	endpoint_commands[commands++] = cmd;
	return commands != fail_at;
}

static void
test_endpoint_recovery(void)
{
	struct xhci_trb trbs[4];
	struct xhci_ring ring;
	assert(xhci_ring_init(&ring, trbs, 0x8000, 4));
	assert(xhci_ring_push(&ring, xhci_trb_normal(0x10000, 31, true)));
	assert(xhci_ring_push(&ring, xhci_trb_normal(0x10000, 31, true)));
	uint64_t td = xhci_ring_enqueue_phys(&ring);
	uint8_t cycle = ring.cycle;
	assert(xhci_ring_push(&ring, xhci_trb_normal(0x10000, 65536, true)));
	assert(ring.index == 0 && ring.cycle == 0);

	for (fail_at = 0; fail_at <= 2; fail_at++) {
		commands = 0;
		assert(xhci_retry_bulk_td(3, 5, XHCI_EP_HALTED, td, cycle, send_endpoint_cmd) == (fail_at == 0));
		assert(commands == (fail_at == 1 ? 1u : 2u));
		assert(xhci_trb_type(&endpoint_commands[0]) == XHCI_TRB_TYPE_RESET_EP);
		assert(endpoint_commands[0].control & (1u << 9));
		if (commands == 2) {
			assert(xhci_trb_type(&endpoint_commands[1]) == XHCI_TRB_TYPE_SET_TR_DEQ);
			assert(endpoint_commands[1].param == 0x8021);
		}

		for (enum xhci_ep_state state = XHCI_EP_RUNNING; state <= XHCI_EP_ERROR; state++) {
			commands = 0;
			bool first_cmd = state == XHCI_EP_RUNNING || state == XHCI_EP_HALTED;
			unsigned expected = first_cmd && fail_at != 1 ? 2u : 1u;
			assert(xhci_quiesce_endpoint(3, 5, state, &ring, send_endpoint_cmd) ==
			    (fail_at == 0 || fail_at > expected));
			assert(commands == expected);
			if (state == XHCI_EP_RUNNING) {
				assert(xhci_trb_type(&endpoint_commands[0]) == XHCI_TRB_TYPE_STOP_EP);
			} else if (state == XHCI_EP_HALTED) {
				assert(xhci_trb_type(&endpoint_commands[0]) == XHCI_TRB_TYPE_RESET_EP);
				assert(!(endpoint_commands[0].control & (1u << 9)));
			}
			if (!first_cmd || commands == 2) {
				assert(xhci_trb_type(&endpoint_commands[commands - 1]) == XHCI_TRB_TYPE_SET_TR_DEQ);
				assert(endpoint_commands[commands - 1].param == 0x8000);
			}
		}
	}

	fail_at = 0;
	for (enum xhci_ep_state state = XHCI_EP_STOPPED; state <= XHCI_EP_ERROR; state++) {
		commands = 0;
		assert(xhci_retry_bulk_td(3, 5, state, td, cycle, send_endpoint_cmd));
		assert(commands == 1);
		assert(xhci_trb_type(&endpoint_commands[0]) == XHCI_TRB_TYPE_SET_TR_DEQ);
		assert(endpoint_commands[0].param == 0x8021);
	}
	commands = 0;
	assert(!xhci_retry_bulk_td(3, 5, XHCI_EP_RUNNING, td, cycle, send_endpoint_cmd));
	assert(commands == 0);

	struct xhci_trb in = xhci_trb_bulk(0x10000, 512, true);
	struct xhci_trb out = xhci_trb_bulk(0x10000, 31, false);
	assert(in.status == 512 && out.status == 31);
	assert((in.control & (XHCI_TRB_IOC | XHCI_TRB_ISP)) == (XHCI_TRB_IOC | XHCI_TRB_ISP));
	assert((out.control & (XHCI_TRB_IOC | XHCI_TRB_ISP)) == XHCI_TRB_IOC);
	uint32_t actual = 0;
	assert(xhci_bulk_result(XHCI_TRB_COMP_SUCCESS, 512, 0, true, &actual) && actual == 512);
	assert(xhci_bulk_result(XHCI_TRB_COMP_SHORT_PACKET, 512, 499, true, &actual) && actual == 13);
	assert(!xhci_bulk_result(XHCI_TRB_COMP_SHORT_PACKET, 31, 1, false, &actual));
	assert(!xhci_bulk_result(XHCI_TRB_COMP_SHORT_PACKET, 512, 513, true, &actual));
	assert(!xhci_bulk_result(XHCI_TRB_COMP_SUCCESS, 512, 512, true, &actual));
	assert(!xhci_bulk_result(XHCI_TRB_COMP_USB_XACT_ERR, 512, 512, true, &actual));

	struct xhci_trb reset = xhci_trb_reset_device(3);
	assert(xhci_trb_type(&reset) == XHCI_TRB_TYPE_RESET_DEVICE);
	assert(xhci_trb_slot_id(&reset) == 3 && xhci_trb_ep_id(&reset) == 0);
	assert(xhci_bulk_can_retry(512, 512, 0));
	assert(!xhci_bulk_can_retry(512, 511, 0));
	assert(!xhci_bulk_can_retry(512, 0, 0));
	assert(!xhci_bulk_can_retry(512, 512, 2));
}

static void
test_storage_port_connection(void)
{
	assert(xhci_port_connected_unchanged(0x00000e03u));
	assert(!xhci_port_connected_unchanged(0x000202a0u));
	assert(!xhci_port_connected_unchanged(0x00000e03u | XHCI_PORTSC_CSC));
	assert(!xhci_port_connected_unchanged(0x00000e03u | XHCI_PORTSC_OCA));
	assert(usb_hub_port_connected_unchanged(0x0503, USB_HUB_CHG_RESET));
	assert(!usb_hub_port_connected_unchanged(0x0100, USB_HUB_CHG_CONNECTION));
	assert(!usb_hub_port_connected_unchanged(0x0503, USB_HUB_CHG_CONNECTION));
	assert(!usb_hub_port_connected_unchanged(0x0503, USB_HUB_CHG_OVER_CURRENT));
}

static void
test_composite_dma(void)
{
	assert(USB_SLOT_RING_OFF(USB_MAX_SLOTS, 0) <= USB_DMA_HID_BUF_BASE);
	assert(USB_SLOT_HID_BUF_OFF(USB_MAX_SLOTS, 0) <= USB_DMA_MSC_CBW_OFF);
	assert(USB_DMA_MSC_CSW_OFF + 64u <= USB_MSC_RING_OFF(0, 0));
	for (unsigned i = 0; i < USB_MAX_SLOTS; i++) {
		assert(USB_MSC_RING_OFF(i, 0) + USB_RING_TRBS * sizeof(struct xhci_trb) <= USB_MSC_RING_OFF(i, 1));
		assert(USB_MSC_RING_OFF(i, 1) + USB_RING_TRBS * sizeof(struct xhci_trb) <= USB_MSC_RING_OFF(i + 1, 0));
	}
	for (unsigned base = 0; base < 65536; base += 4096) {
		unsigned off = usb_msc_data_offset(base);
		assert(off >= USB_MSC_RING_OFF(USB_MAX_SLOTS, 0));
		assert(!((base + off) & 0xffffu));
		assert(off + USB_MSC_IO_BUF_SIZE <= USB_DMA_UAC_RING_OFF);
		assert(xhci_bulk_single_trb_fits(base + off, USB_MSC_IO_BUF_SIZE));
		assert(xhci_bulk_single_trb_fits(base + USB_DMA_MSC_CBW_OFF, 31));
		assert(xhci_bulk_single_trb_fits(base + USB_DMA_MSC_CSW_OFF, 13));
		assert(!xhci_bulk_single_trb_fits(base + off + 1, USB_MSC_IO_BUF_SIZE));
		assert(!xhci_bulk_single_trb_fits(base + off, USB_MSC_IO_BUF_SIZE + 1));
		assert(!xhci_bulk_single_trb_fits(base + off, 0));
	}
	assert(USB_UAC_PKT_OFF(USB_UAC_PKT_SLOTS) <= USB_DMA_UAC_IN_RING_OFF);
	assert(USB_UAC_IN_PKT_OFF(USB_UAC_IN_PKT_SLOTS) <= USB_DMA_TOTAL_SIZE);
}

static void
test_get_interface_request(void)
{
	struct usb_uac_setup_req req = usb_uac_build_get_interface(7);
	assert(req.bm_request_type == 0x81);
	assert(req.b_request == 0x0a);
	assert(req.w_value == 0);
	assert(req.w_index == 7);
	assert(req.w_length == 1);

	struct xhci_trb get = xhci_trb_setup_stage(req.bm_request_type, req.b_request,
	    req.w_value, req.w_index, req.w_length, XHCI_TRB_TRT_IN_DATA);
	assert(get.param == UINT64_C(0x0001000700000a81));
}

int
main(void)
{
	test_endpoint_recovery();
	test_composite_dma();
	test_storage_port_connection();
	test_uac1_parse();
	test_uac1_speaker_path();
	test_uac1_continuous_rate();
	test_uac2_parse();
	test_malformed_configs();
	test_set_rate_requests();
	test_get_interface_request();
	test_pcm_conversion();
	test_mute_and_packet_sizing();
	test_xhci_isoch_primitives();
	test_isoch_completion_cursor();
	test_composite_cmedia_uac1_hid();
	test_feature_unit_channel_mutes();
	test_mchose_adaptive_headset();
	test_hub_tt_isoch_contexts();
	test_feedback_and_24bit();
	printf("usb_uac_test: all tests passed\n");
	return 0;
}
