#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/hotspot_nat.h"
#include "../darwin/userland/hotspot_dhcp.h"
#include "../darwin/userland/hotspot_settings_logic.h"

static void
build_udp_frame(uint8_t *frame, const uint8_t dst_mac[6], const uint8_t src_mac[6],
    uint32_t src_ip, uint32_t dst_ip, uint16_t src_port, uint16_t dst_port,
    const uint8_t *payload, unsigned plen)
{
	memcpy(frame, dst_mac, 6);
	memcpy(frame + 6, src_mac, 6);
	frame[12] = 0x08u;
	frame[13] = 0x00u;
	uint8_t *ip = frame + 14u;
	unsigned ulen = 8u + plen;
	unsigned iplen = 20u + ulen;
	memset(ip, 0, iplen);
	ip[0] = 0x45u;
	hotspot_nat_put_be16(ip + 2u, (uint16_t)iplen);
	ip[8] = 64u;
	ip[9] = 17u;
	hotspot_nat_put_be32(ip + 12u, src_ip);
	hotspot_nat_put_be32(ip + 16u, dst_ip);
	hotspot_nat_put_be16(ip + 10u, hotspot_nat_ip_csum(ip, 20u));
	uint8_t *udp = ip + 20u;
	hotspot_nat_put_be16(udp, src_port);
	hotspot_nat_put_be16(udp + 2u, dst_port);
	hotspot_nat_put_be16(udp + 4u, (uint16_t)ulen);
	if (plen != 0u) {
		memcpy(udp + 8u, payload, plen);
	}
	hotspot_nat_put_be16(udp + 6u, hotspot_nat_l4_csum(ip, 17u, udp, ulen));
}

static void
test_nat_udp_and_icmp(void)
{
	const uint8_t up_mac[6] = { 0x34, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	const uint8_t ap_mac[6] = { 0x36, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	const uint8_t gw_mac[6] = { 0xc0, 0x25, 0x2f, 0xd2, 0x0e, 0xcd };
	const uint8_t cli_mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x02 };

	struct hotspot_nat nat;
	memset(&nat, 0, sizeof(nat));
	hotspot_nat_configure(&nat, true, 0u,
	    0xc0a8010au, 0xffffff00u, 0xc0a80101u,
	    0xac140a01u, 0xfffffff0u, up_mac, ap_mac);

	uint8_t snoop[64];
	const uint8_t probe = 0;
	build_udp_frame(snoop, gw_mac, up_mac, 0xc0a8010au, 0x01010101u, 12345u, 53u, &probe, 1u);
	hotspot_nat_snoop_tx(&nat, snoop, 14u + 20u + 9u);
	assert(nat.gateway_mac_valid && memcmp(nat.gateway_mac, gw_mac, 6) == 0);

	uint8_t frame[128];
	const uint8_t msg[] = "hello-nat";
	unsigned flen = 14u + 20u + 8u + sizeof(msg);
	build_udp_frame(frame, ap_mac, cli_mac, 0xac140a02u, 0x01010101u, 54321u, 53u, msg, sizeof(msg));

	assert(hotspot_nat_outbound(&nat, frame, flen, 100u));
	assert(memcmp(frame, gw_mac, 6) == 0);
	assert(memcmp(frame + 6, up_mac, 6) == 0);
	assert(hotspot_nat_be32(frame + 26u) == 0xc0a8010au);
	assert(frame[22] == 63u);
	uint16_t ext_port = hotspot_nat_be16(frame + 34u);
	assert(ext_port >= HOTSPOT_NAT_PORT_BASE);
	assert(hotspot_nat_ip_csum(frame + 14u, 20u) == 0u ||
	    hotspot_nat_fold(hotspot_nat_sum(frame + 14u, 20u)) == 0u);

	uint8_t reply[128];
	build_udp_frame(reply, up_mac, gw_mac, 0x01010101u, 0xc0a8010au, 53u, ext_port, msg, sizeof(msg));
	assert(hotspot_nat_inbound(&nat, reply, flen, 101u));
	assert(memcmp(reply, cli_mac, 6) == 0);
	assert(memcmp(reply + 6, ap_mac, 6) == 0);
	assert(hotspot_nat_be32(reply + 30u) == 0xac140a02u);
	assert(hotspot_nat_be16(reply + 36u) == 54321u);
	assert(hotspot_nat_fold(hotspot_nat_sum(reply + 14u, 20u)) == 0u);

	build_udp_frame(frame, ap_mac, cli_mac, 0xac140a02u, 0xac140a01u, 54321u, 53u, msg, sizeof(msg));
	assert(!hotspot_nat_outbound(&nat, frame, flen, 102u));
}

static void
test_dhcp_flow_and_conf(void)
{
	const uint8_t ap_mac[6] = { 0x36, 0x12, 0x78, 0x56, 0x9a, 0xbc };
	const uint8_t cli_mac[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x03 };
	const uint8_t bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

	struct hotspot_dhcp_server s;
	hotspot_dhcp_init(&s, ap_mac, 0xac140a01u, 0xfffffff0u);

	uint8_t bootp[300];
	memset(bootp, 0, sizeof(bootp));
	bootp[0] = 1u;
	bootp[1] = 1u;
	bootp[2] = 6u;
	bootp[4] = 0x12u;
	bootp[5] = 0x34u;
	bootp[6] = 0x56u;
	bootp[7] = 0x78u;
	memcpy(bootp + 28u, cli_mac, 6);
	bootp[236] = 99u;
	bootp[237] = 130u;
	bootp[238] = 83u;
	bootp[239] = 99u;
	bootp[240] = 53u;
	bootp[241] = 1u;
	bootp[242] = HOTSPOT_DHCP_DISCOVER;
	bootp[243] = 255u;

	uint8_t req_frame[400];
	build_udp_frame(req_frame, bcast, cli_mac, 0u, 0xffffffffu, 68u, 67u, bootp, sizeof(bootp));
	uint8_t out[HOTSPOT_DHCP_FRAME_MAX];
	unsigned olen = hotspot_dhcp_handle_frame(&s, req_frame, 14u + 20u + 8u + sizeof(bootp), 10u, out);
	assert(olen > 300u);
	const uint8_t *rbootp = out + 14u + 20u + 8u;
	assert(rbootp[0] == 2u);
	assert(hotspot_dhcp_be32(rbootp + 16u) == 0xac140a02u);
	assert(rbootp[242] == HOTSPOT_DHCP_OFFER);

	bootp[242] = HOTSPOT_DHCP_REQUEST;
	bootp[243] = 50u;
	bootp[244] = 4u;
	hotspot_dhcp_put_be32(bootp + 245u, 0xac140a02u);
	bootp[249] = 255u;
	build_udp_frame(req_frame, bcast, cli_mac, 0u, 0xffffffffu, 68u, 67u, bootp, sizeof(bootp));
	olen = hotspot_dhcp_handle_frame(&s, req_frame, 14u + 20u + 8u + sizeof(bootp), 11u, out);
	assert(olen > 300u);
	assert(rbootp[242] == HOTSPOT_DHCP_ACK);
	assert(hotspot_dhcp_be32(rbootp + 16u) == 0xac140a02u);

	struct hotspot_conf cfg;
	hotspot_conf_parse(&cfg, "enabled=1\nssid=TestAP\npassword=secret1234\nchannel=6\n");
	assert(cfg.enabled && strcmp(cfg.ssid, "TestAP") == 0 &&
	    strcmp(cfg.password, "secret1234") == 0 && cfg.channel == 6u);
}

static void
test_settings_mg_gate_and_conf_stamp(void)
{
	struct hotspot_mg_gate g;
	memset(&g, 0, sizeof(g));

	hotspot_mg_on_current_device(&g);
	assert(!hotspot_mg_allow_cellular_for_hotspot(&g, false));
	assert(hotspot_mg_allow_cellular_for_hotspot(&g, true));

	hotspot_mg_on_current_device(&g);
	hotspot_mg_on_is_simulator(&g);
	hotspot_mg_on_current_device(&g);
	assert(!hotspot_mg_allow_cellular_for_hotspot(&g, true));

	hotspot_mg_on_current_device(&g);
	assert(hotspot_mg_allow_cellular_for_hotspot(&g, true));

	assert(hotspot_netrb_service_state(false, false) == HOTSPOT_NETRB_STATE_UNAVAILABLE);
	assert(hotspot_netrb_service_state(false, true) == HOTSPOT_NETRB_STATE_UNAVAILABLE);
	assert(hotspot_netrb_service_state(true, false) == HOTSPOT_NETRB_STATE_OFF);
	assert(hotspot_netrb_service_state(true, true) == HOTSPOT_NETRB_STATE_ON);

	struct hotspot_conf_stamp st;
	memset(&st, 0, sizeof(st));
	assert(hotspot_conf_stamp_changed(&st, 100, 1000, 40, false));
	assert(!hotspot_conf_stamp_changed(&st, 100, 1000, 40, false));
	assert(hotspot_conf_stamp_changed(&st, 100, 2000, 40, false));
	assert(hotspot_conf_stamp_changed(&st, 100, 2000, 41, false));
	assert(hotspot_conf_stamp_changed(&st, 100, 2000, 41, true));
}

int
main(void)
{
	test_nat_udp_and_icmp();
	test_dhcp_flow_and_conf();
	test_settings_mg_gate_and_conf_stamp();
	printf("hotspot_nat_dhcp_test: ok\n");
	return 0;
}
