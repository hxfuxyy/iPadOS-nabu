#ifndef HAKIOS_HOTSPOT_DHCP_H
#define HAKIOS_HOTSPOT_DHCP_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
	HOTSPOT_DHCP_POOL = 13u,
	HOTSPOT_DHCP_LEASE_SEC = 3600u,
	HOTSPOT_DHCP_MIN_BOOTP = 240u,
	HOTSPOT_DHCP_FRAME_MAX = 600u,
	HOTSPOT_DHCP_DISCOVER = 1u,
	HOTSPOT_DHCP_OFFER = 2u,
	HOTSPOT_DHCP_REQUEST = 3u,
	HOTSPOT_DHCP_DECLINE = 4u,
	HOTSPOT_DHCP_ACK = 5u,
	HOTSPOT_DHCP_NAK = 6u,
	HOTSPOT_DHCP_RELEASE = 7u,
};

struct hotspot_dhcp_lease {
	bool used;
	uint8_t mac[6];
	uint32_t ip;
	uint64_t expires_sec;
};

struct hotspot_dhcp_server {
	uint32_t server_ip;
	uint32_t netmask;
	uint32_t pool_start;
	uint8_t server_mac[6];
	struct hotspot_dhcp_lease leases[HOTSPOT_DHCP_POOL];
};

struct hotspot_conf {
	bool enabled;
	uint32_t channel;
	char ssid[33];
	char password[64];
};

static inline uint16_t
hotspot_dhcp_be16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static inline uint32_t
hotspot_dhcp_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static inline void
hotspot_dhcp_put_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static inline void
hotspot_dhcp_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static inline uint16_t
hotspot_dhcp_csum(const uint8_t *p, unsigned len)
{
	uint32_t sum = 0u;
	while (len >= 2u) {
		sum += hotspot_dhcp_be16(p);
		p += 2;
		len -= 2u;
	}
	if (len != 0u) {
		sum += (uint32_t)p[0] << 8;
	}
	while (sum >> 16) {
		sum = (sum & 0xffffu) + (sum >> 16);
	}
	return (uint16_t)~sum;
}

static inline void
hotspot_dhcp_init(struct hotspot_dhcp_server *s, const uint8_t server_mac[6],
    uint32_t server_ip, uint32_t netmask)
{
	memset(s, 0, sizeof(*s));
	memcpy(s->server_mac, server_mac, 6);
	s->server_ip = server_ip;
	s->netmask = netmask;
	s->pool_start = server_ip + 1u;
}

static inline struct hotspot_dhcp_lease *
hotspot_dhcp_find_mac(struct hotspot_dhcp_server *s, const uint8_t mac[6], uint64_t now_sec)
{
	for (unsigned i = 0; i < HOTSPOT_DHCP_POOL; i++) {
		if (s->leases[i].used && now_sec >= s->leases[i].expires_sec) {
			s->leases[i].used = false;
		}
		if (s->leases[i].used && memcmp(s->leases[i].mac, mac, 6) == 0) {
			return &s->leases[i];
		}
	}
	return NULL;
}

static inline struct hotspot_dhcp_lease *
hotspot_dhcp_alloc(struct hotspot_dhcp_server *s, const uint8_t mac[6], uint32_t requested_ip, uint64_t now_sec)
{
	struct hotspot_dhcp_lease *existing = hotspot_dhcp_find_mac(s, mac, now_sec);
	if (existing != NULL) {
		return existing;
	}
	if (requested_ip >= s->pool_start && requested_ip < s->pool_start + HOTSPOT_DHCP_POOL) {
		unsigned idx = requested_ip - s->pool_start;
		if (!s->leases[idx].used) {
			s->leases[idx].used = true;
			memcpy(s->leases[idx].mac, mac, 6);
			s->leases[idx].ip = requested_ip;
			s->leases[idx].expires_sec = now_sec + HOTSPOT_DHCP_LEASE_SEC;
			return &s->leases[idx];
		}
	}
	for (unsigned i = 0; i < HOTSPOT_DHCP_POOL; i++) {
		if (!s->leases[i].used) {
			s->leases[i].used = true;
			memcpy(s->leases[i].mac, mac, 6);
			s->leases[i].ip = s->pool_start + i;
			s->leases[i].expires_sec = now_sec + HOTSPOT_DHCP_LEASE_SEC;
			return &s->leases[i];
		}
	}
	return NULL;
}

static inline unsigned
hotspot_dhcp_handle_frame(struct hotspot_dhcp_server *s, const uint8_t *frame, unsigned len,
    uint64_t now_sec, uint8_t out[HOTSPOT_DHCP_FRAME_MAX])
{
	if (len < 14u + 20u + 8u + HOTSPOT_DHCP_MIN_BOOTP) {
		return 0u;
	}
	if (frame[12] != 0x08u || frame[13] != 0x00u) {
		return 0u;
	}
	const uint8_t *ip = frame + 14u;
	if ((ip[0] >> 4) != 4u || ip[9] != 17u) {
		return 0u;
	}
	unsigned ihl = (unsigned)(ip[0] & 0x0fu) * 4u;
	if (ihl < 20u || 14u + ihl + 8u + HOTSPOT_DHCP_MIN_BOOTP > len) {
		return 0u;
	}
	const uint8_t *udp = ip + ihl;
	if (hotspot_dhcp_be16(udp + 2u) != 67u) {
		return 0u;
	}
	unsigned udp_len = hotspot_dhcp_be16(udp + 4u);
	if (udp_len < 8u + HOTSPOT_DHCP_MIN_BOOTP || 14u + ihl + udp_len > len) {
		return 0u;
	}
	const uint8_t *bootp = udp + 8u;
	unsigned bootp_len = udp_len - 8u;
	if (bootp[0] != 1u || bootp[1] != 1u || bootp[2] != 6u) {
		return 0u;
	}
	if (bootp[236] != 99u || bootp[237] != 130u || bootp[238] != 83u || bootp[239] != 99u) {
		return 0u;
	}

	uint8_t msg_type = 0u;
	uint32_t req_ip = 0u;
	uint32_t server_id = 0u;
	for (unsigned off = 240u; off < bootp_len;) {
		uint8_t opt = bootp[off++];
		if (opt == 0u) {
			continue;
		}
		if (opt == 255u) {
			break;
		}
		if (off >= bootp_len) {
			break;
		}
		uint8_t olen = bootp[off++];
		if (off + olen > bootp_len) {
			break;
		}
		if (opt == 53u && olen == 1u) {
			msg_type = bootp[off];
		} else if (opt == 50u && olen == 4u) {
			req_ip = hotspot_dhcp_be32(bootp + off);
		} else if (opt == 54u && olen == 4u) {
			server_id = hotspot_dhcp_be32(bootp + off);
		}
		off += olen;
	}
	if (server_id != 0u && server_id != s->server_ip) {
		return 0u;
	}

	const uint8_t *chaddr = bootp + 28u;
	if (msg_type == HOTSPOT_DHCP_RELEASE || msg_type == HOTSPOT_DHCP_DECLINE) {
		struct hotspot_dhcp_lease *l = hotspot_dhcp_find_mac(s, chaddr, now_sec);
		if (l != NULL) {
			l->used = false;
		}
		return 0u;
	}

	uint8_t reply_type = 0u;
	uint32_t yiaddr = 0u;
	if (msg_type == HOTSPOT_DHCP_DISCOVER) {
		struct hotspot_dhcp_lease *l = hotspot_dhcp_alloc(s, chaddr, req_ip, now_sec);
		if (l == NULL) {
			return 0u;
		}
		l->expires_sec = now_sec + 60u;
		yiaddr = l->ip;
		reply_type = HOTSPOT_DHCP_OFFER;
	} else if (msg_type == HOTSPOT_DHCP_REQUEST) {
		uint32_t ciaddr = hotspot_dhcp_be32(bootp + 12u);
		uint32_t want = req_ip != 0u ? req_ip : ciaddr;
		struct hotspot_dhcp_lease *l = hotspot_dhcp_alloc(s, chaddr, want, now_sec);
		if (l != NULL && (want == 0u || want == l->ip)) {
			l->expires_sec = now_sec + HOTSPOT_DHCP_LEASE_SEC;
			yiaddr = l->ip;
			reply_type = HOTSPOT_DHCP_ACK;
		} else {
			reply_type = HOTSPOT_DHCP_NAK;
		}
	} else {
		return 0u;
	}

	memset(out, 0, HOTSPOT_DHCP_FRAME_MAX);
	uint16_t flags = hotspot_dhcp_be16(bootp + 10u);
	bool bcast = (flags & 0x8000u) != 0u || reply_type == HOTSPOT_DHCP_NAK;
	if (bcast) {
		memset(out, 0xffu, 6);
	} else {
		memcpy(out, chaddr, 6);
	}
	memcpy(out + 6u, s->server_mac, 6);
	out[12] = 0x08u;
	out[13] = 0x00u;

	uint8_t *rip = out + 14u;
	uint8_t *rudp = rip + 20u;
	uint8_t *rbootp = rudp + 8u;
	rbootp[0] = 2u;
	rbootp[1] = 1u;
	rbootp[2] = 6u;
	memcpy(rbootp + 4u, bootp + 4u, 4);
	hotspot_dhcp_put_be16(rbootp + 10u, flags);
	hotspot_dhcp_put_be32(rbootp + 16u, yiaddr);
	hotspot_dhcp_put_be32(rbootp + 20u, s->server_ip);
	memcpy(rbootp + 28u, chaddr, 6);
	rbootp[236] = 99u;
	rbootp[237] = 130u;
	rbootp[238] = 83u;
	rbootp[239] = 99u;

	unsigned o = 240u;
	rbootp[o++] = 53u;
	rbootp[o++] = 1u;
	rbootp[o++] = reply_type;
	rbootp[o++] = 54u;
	rbootp[o++] = 4u;
	hotspot_dhcp_put_be32(rbootp + o, s->server_ip);
	o += 4u;
	if (reply_type != HOTSPOT_DHCP_NAK) {
		rbootp[o++] = 51u;
		rbootp[o++] = 4u;
		hotspot_dhcp_put_be32(rbootp + o, HOTSPOT_DHCP_LEASE_SEC);
		o += 4u;
		rbootp[o++] = 1u;
		rbootp[o++] = 4u;
		hotspot_dhcp_put_be32(rbootp + o, s->netmask);
		o += 4u;
		rbootp[o++] = 3u;
		rbootp[o++] = 4u;
		hotspot_dhcp_put_be32(rbootp + o, s->server_ip);
		o += 4u;
		rbootp[o++] = 6u;
		rbootp[o++] = 4u;
		hotspot_dhcp_put_be32(rbootp + o, s->server_ip);
		o += 4u;
	}
	rbootp[o++] = 255u;
	while (o < 300u) {
		rbootp[o++] = 0u;
	}

	unsigned rudp_len = 8u + o;
	unsigned rip_len = 20u + rudp_len;
	rip[0] = 0x45u;
	hotspot_dhcp_put_be16(rip + 2u, (uint16_t)rip_len);
	rip[8] = 64u;
	rip[9] = 17u;
	hotspot_dhcp_put_be32(rip + 12u, s->server_ip);
	hotspot_dhcp_put_be32(rip + 16u, bcast ? 0xffffffffu : yiaddr);
	hotspot_dhcp_put_be16(rip + 10u, hotspot_dhcp_csum(rip, 20u));

	hotspot_dhcp_put_be16(rudp, 67u);
	hotspot_dhcp_put_be16(rudp + 2u, 68u);
	hotspot_dhcp_put_be16(rudp + 4u, (uint16_t)rudp_len);
	uint32_t usum = 0u;
	for (unsigned i = 12u; i < 20u; i += 2u) {
		usum += hotspot_dhcp_be16(rip + i);
	}
	usum += 17u + rudp_len;
	for (unsigned i = 0u; i + 1u < rudp_len; i += 2u) {
		usum += hotspot_dhcp_be16(rudp + i);
	}
	if (rudp_len & 1u) {
		usum += (uint32_t)rudp[rudp_len - 1u] << 8;
	}
	while (usum >> 16) {
		usum = (usum & 0xffffu) + (usum >> 16);
	}
	uint16_t ucsum = (uint16_t)~usum;
	hotspot_dhcp_put_be16(rudp + 6u, ucsum != 0u ? ucsum : 0xffffu);

	return 14u + rip_len;
}

static inline void
hotspot_conf_defaults(struct hotspot_conf *cfg)
{
	memset(cfg, 0, sizeof(*cfg));
	cfg->enabled = false;
	cfg->channel = 0u;
	memcpy(cfg->ssid, "Xiaomi Pad 5", 13u);
	memcpy(cfg->password, "hakios2026", 11u);
}

static inline void
hotspot_conf_parse(struct hotspot_conf *cfg, const char *text)
{
	hotspot_conf_defaults(cfg);
	if (text == NULL) {
		return;
	}
	const char *p = text;
	while (*p != '\0') {
		const char *line = p;
		while (*p != '\0' && *p != '\n' && *p != '\r') {
			p++;
		}
		unsigned len = (unsigned)(p - line);
		while (*p == '\n' || *p == '\r') {
			p++;
		}
		if (len > 8u && memcmp(line, "enabled=", 8u) == 0) {
			cfg->enabled = line[8] == '1';
		} else if (len > 8u && memcmp(line, "channel=", 8u) == 0) {
			cfg->channel = (uint32_t)strtoul(line + 8, NULL, 10);
		} else if (len > 5u && memcmp(line, "ssid=", 5u) == 0) {
			unsigned vlen = len - 5u;
			if (vlen > 32u) {
				vlen = 32u;
			}
			if (vlen > 0u) {
				memcpy(cfg->ssid, line + 5u, vlen);
				cfg->ssid[vlen] = '\0';
			}
		} else if (len > 9u && memcmp(line, "password=", 9u) == 0) {
			unsigned vlen = len - 9u;
			if (vlen > 63u) {
				vlen = 63u;
			}
			if (vlen >= 8u) {
				memcpy(cfg->password, line + 9u, vlen);
				cfg->password[vlen] = '\0';
			}
		}
	}
}

#endif
