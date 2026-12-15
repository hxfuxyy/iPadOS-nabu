#ifndef HAKIOS_HOTSPOT_NAT_H
#define HAKIOS_HOTSPOT_NAT_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
	HOTSPOT_NAT_ENTRIES = 128u,
	HOTSPOT_NAT_PORT_BASE = 50000u,
	HOTSPOT_NAT_PORT_SPAN = 10000u,
	HOTSPOT_NAT_TCP_TIMEOUT = 180u,
	HOTSPOT_NAT_UDP_TIMEOUT = 60u,
	HOTSPOT_NAT_ICMP_TIMEOUT = 30u,
};

struct hotspot_nat_entry {
	bool used;
	uint8_t proto;
	uint16_t client_port;
	uint16_t ext_port;
	uint16_t remote_port;
	uint32_t client_ip;
	uint32_t remote_ip;
	uint8_t client_mac[6];
	uint64_t last_sec;
};

struct hotspot_nat {
	bool enabled;
	bool gateway_mac_valid;
	uint32_t upstream_unit;
	uint32_t upstream_ip;
	uint32_t upstream_mask;
	uint32_t gateway_ip;
	uint32_t ap_ip;
	uint32_t ap_mask;
	uint8_t upstream_mac[6];
	uint8_t gateway_mac[6];
	uint8_t ap_mac[6];
	uint16_t next_port;
	uint64_t tx_packets;
	uint64_t rx_packets;
	struct hotspot_nat_entry entries[HOTSPOT_NAT_ENTRIES];
};

static inline uint16_t
hotspot_nat_be16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static inline uint32_t
hotspot_nat_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static inline void
hotspot_nat_put_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static inline void
hotspot_nat_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static inline uint32_t
hotspot_nat_sum(const uint8_t *p, unsigned len)
{
	uint32_t sum = 0u;
	while (len >= 2u) {
		sum += hotspot_nat_be16(p);
		p += 2;
		len -= 2u;
	}
	if (len != 0u) {
		sum += (uint32_t)p[0] << 8;
	}
	return sum;
}

static inline uint16_t
hotspot_nat_fold(uint32_t sum)
{
	while (sum >> 16) {
		sum = (sum & 0xffffu) + (sum >> 16);
	}
	return (uint16_t)~sum;
}

static inline uint16_t
hotspot_nat_ip_csum(const uint8_t *ip, unsigned ihl)
{
	uint32_t sum = hotspot_nat_sum(ip, 10u) + hotspot_nat_sum(ip + 12u, ihl - 12u);
	return hotspot_nat_fold(sum);
}

static inline uint16_t
hotspot_nat_l4_csum(const uint8_t *ip, uint8_t proto, const uint8_t *l4, unsigned l4_len)
{
	uint32_t sum = hotspot_nat_sum(ip + 12u, 8u) + (uint32_t)proto + l4_len;
	sum += hotspot_nat_sum(l4, l4_len);
	uint16_t res = hotspot_nat_fold(sum);
	if (proto == 17u && res == 0u) {
		res = 0xffffu;
	}
	return res;
}

static inline uint64_t
hotspot_nat_timeout(uint8_t proto)
{
	if (proto == 6u) {
		return HOTSPOT_NAT_TCP_TIMEOUT;
	}
	if (proto == 17u) {
		return HOTSPOT_NAT_UDP_TIMEOUT;
	}
	return HOTSPOT_NAT_ICMP_TIMEOUT;
}

static inline void
hotspot_nat_configure(struct hotspot_nat *nat, bool enabled, uint32_t upstream_unit,
    uint32_t upstream_ip, uint32_t upstream_mask, uint32_t gateway_ip,
    uint32_t ap_ip, uint32_t ap_mask, const uint8_t upstream_mac[6], const uint8_t ap_mac[6])
{
	bool gw_changed = nat->upstream_unit != upstream_unit || nat->gateway_ip != gateway_ip ||
	    nat->upstream_ip != upstream_ip;
	if (!enabled || gw_changed) {
		memset(nat->entries, 0, sizeof(nat->entries));
		nat->gateway_mac_valid = false;
	}
	nat->enabled = enabled;
	nat->upstream_unit = upstream_unit;
	nat->upstream_ip = upstream_ip;
	nat->upstream_mask = upstream_mask;
	nat->gateway_ip = gateway_ip;
	nat->ap_ip = ap_ip;
	nat->ap_mask = ap_mask;
	if (upstream_mac != NULL) {
		memcpy(nat->upstream_mac, upstream_mac, 6);
	}
	if (ap_mac != NULL) {
		memcpy(nat->ap_mac, ap_mac, 6);
	}
	if (nat->next_port < HOTSPOT_NAT_PORT_BASE ||
	    nat->next_port >= HOTSPOT_NAT_PORT_BASE + HOTSPOT_NAT_PORT_SPAN) {
		nat->next_port = HOTSPOT_NAT_PORT_BASE;
	}
}

static inline void
hotspot_nat_snoop_tx(struct hotspot_nat *nat, const uint8_t *frame, unsigned len)
{
	if (!nat->enabled || len < 34u || frame[12] != 0x08u || frame[13] != 0x00u || (frame[0] & 1u)) {
		return;
	}
	const uint8_t *ip = frame + 14u;
	if ((ip[0] >> 4) != 4u) {
		return;
	}
	uint32_t dst = hotspot_nat_be32(ip + 16u);
	if (dst == nat->gateway_ip ||
	    (nat->upstream_mask != 0u && (dst & nat->upstream_mask) != (nat->upstream_ip & nat->upstream_mask))) {
		memcpy(nat->gateway_mac, frame, 6);
		nat->gateway_mac_valid = true;
	}
}

static inline void
hotspot_nat_snoop_arp(struct hotspot_nat *nat, const uint8_t *frame, unsigned len)
{
	if (!nat->enabled || len < 42u || frame[12] != 0x08u || frame[13] != 0x06u) {
		return;
	}
	if (hotspot_nat_be16(frame + 14u) != 1u || hotspot_nat_be16(frame + 16u) != 0x0800u ||
	    frame[18] != 6u || frame[19] != 4u) {
		return;
	}
	uint32_t spa = hotspot_nat_be32(frame + 28u);
	if (spa == nat->gateway_ip && !(frame[22] & 1u)) {
		memcpy(nat->gateway_mac, frame + 22u, 6);
		nat->gateway_mac_valid = true;
	}
}

static inline uint16_t
hotspot_nat_alloc_port(struct hotspot_nat *nat, uint8_t proto)
{
	for (unsigned tries = 0; tries < HOTSPOT_NAT_PORT_SPAN; tries++) {
		uint16_t p = nat->next_port++;
		if (nat->next_port >= HOTSPOT_NAT_PORT_BASE + HOTSPOT_NAT_PORT_SPAN) {
			nat->next_port = HOTSPOT_NAT_PORT_BASE;
		}
		bool in_use = false;
		for (unsigned i = 0; i < HOTSPOT_NAT_ENTRIES; i++) {
			if (nat->entries[i].used && nat->entries[i].proto == proto &&
			    nat->entries[i].ext_port == p) {
				in_use = true;
				break;
			}
		}
		if (!in_use) {
			return p;
		}
	}
	return 0u;
}

static inline bool
hotspot_nat_outbound(struct hotspot_nat *nat, uint8_t *frame, unsigned len, uint64_t now_sec)
{
	if (!nat->enabled || !nat->gateway_mac_valid || len < 34u ||
	    frame[12] != 0x08u || frame[13] != 0x00u) {
		return false;
	}
	uint8_t *ip = frame + 14u;
	if ((ip[0] >> 4) != 4u) {
		return false;
	}
	unsigned ihl = (unsigned)(ip[0] & 0x0fu) * 4u;
	unsigned ip_len = hotspot_nat_be16(ip + 2u);
	if (ihl < 20u || ip_len < ihl || 14u + ip_len > len || ip[8] <= 1u) {
		return false;
	}
	uint32_t src_ip = hotspot_nat_be32(ip + 12u);
	uint32_t dst_ip = hotspot_nat_be32(ip + 16u);
	if ((src_ip & nat->ap_mask) != (nat->ap_ip & nat->ap_mask) || src_ip == nat->ap_ip) {
		return false;
	}
	if ((dst_ip & nat->ap_mask) == (nat->ap_ip & nat->ap_mask) ||
	    dst_ip == 0xffffffffu || (dst_ip >> 28) == 0xeu) {
		return false;
	}
	uint8_t proto = ip[9];
	uint8_t *l4 = ip + ihl;
	unsigned l4_len = ip_len - ihl;
	uint16_t src_port = 0u, dst_port = 0u;
	if (proto == 6u) {
		if (l4_len < 20u) {
			return false;
		}
		src_port = hotspot_nat_be16(l4);
		dst_port = hotspot_nat_be16(l4 + 2u);
	} else if (proto == 17u) {
		if (l4_len < 8u) {
			return false;
		}
		src_port = hotspot_nat_be16(l4);
		dst_port = hotspot_nat_be16(l4 + 2u);
	} else if (proto == 1u) {
		if (l4_len < 8u || l4[0] != 8u) {
			return false;
		}
		src_port = hotspot_nat_be16(l4 + 4u);
		dst_port = 0u;
	} else {
		return false;
	}

	struct hotspot_nat_entry *match = NULL;
	struct hotspot_nat_entry *free_slot = NULL;
	struct hotspot_nat_entry *oldest = NULL;
	for (unsigned i = 0; i < HOTSPOT_NAT_ENTRIES; i++) {
		struct hotspot_nat_entry *e = &nat->entries[i];
		if (e->used && now_sec > e->last_sec && now_sec - e->last_sec >= hotspot_nat_timeout(e->proto)) {
			e->used = false;
		}
		if (!e->used) {
			if (free_slot == NULL) {
				free_slot = e;
			}
			continue;
		}
		if (e->proto == proto && e->client_ip == src_ip && e->client_port == src_port &&
		    e->remote_ip == dst_ip && e->remote_port == dst_port) {
			match = e;
			break;
		}
		if (oldest == NULL || e->last_sec < oldest->last_sec) {
			oldest = e;
		}
	}
	if (match == NULL) {
		match = free_slot != NULL ? free_slot : oldest;
		if (match == NULL) {
			return false;
		}
		uint16_t ext = hotspot_nat_alloc_port(nat, proto);
		if (ext == 0u) {
			return false;
		}
		match->used = true;
		match->proto = proto;
		match->client_ip = src_ip;
		match->client_port = src_port;
		match->ext_port = ext;
		match->remote_ip = dst_ip;
		match->remote_port = dst_port;
	}
	memcpy(match->client_mac, frame + 6u, 6);
	match->last_sec = now_sec;

	memcpy(frame, nat->gateway_mac, 6);
	memcpy(frame + 6u, nat->upstream_mac, 6);
	ip[8]--;
	hotspot_nat_put_be32(ip + 12u, nat->upstream_ip);
	hotspot_nat_put_be16(ip + 10u, 0u);
	hotspot_nat_put_be16(ip + 10u, hotspot_nat_ip_csum(ip, ihl));

	if (proto == 6u) {
		hotspot_nat_put_be16(l4, match->ext_port);
		hotspot_nat_put_be16(l4 + 16u, 0u);
		hotspot_nat_put_be16(l4 + 16u, hotspot_nat_l4_csum(ip, 6u, l4, l4_len));
	} else if (proto == 17u) {
		hotspot_nat_put_be16(l4, match->ext_port);
		hotspot_nat_put_be16(l4 + 6u, 0u);
		hotspot_nat_put_be16(l4 + 6u, hotspot_nat_l4_csum(ip, 17u, l4, l4_len));
	} else {
		hotspot_nat_put_be16(l4 + 4u, match->ext_port);
		hotspot_nat_put_be16(l4 + 2u, 0u);
		hotspot_nat_put_be16(l4 + 2u, hotspot_nat_fold(hotspot_nat_sum(l4, l4_len)));
	}
	nat->tx_packets++;
	return true;
}

static inline bool
hotspot_nat_inbound(struct hotspot_nat *nat, uint8_t *frame, unsigned len, uint64_t now_sec)
{
	if (!nat->enabled || len < 34u || frame[12] != 0x08u || frame[13] != 0x00u) {
		return false;
	}
	uint8_t *ip = frame + 14u;
	if ((ip[0] >> 4) != 4u) {
		return false;
	}
	unsigned ihl = (unsigned)(ip[0] & 0x0fu) * 4u;
	unsigned ip_len = hotspot_nat_be16(ip + 2u);
	if (ihl < 20u || ip_len < ihl || 14u + ip_len > len || ip[8] <= 1u) {
		return false;
	}
	uint32_t src_ip = hotspot_nat_be32(ip + 12u);
	uint32_t dst_ip = hotspot_nat_be32(ip + 16u);
	if (dst_ip != nat->upstream_ip) {
		return false;
	}
	uint8_t proto = ip[9];
	uint8_t *l4 = ip + ihl;
	unsigned l4_len = ip_len - ihl;
	uint16_t src_port = 0u, ext_port = 0u;
	if (proto == 6u) {
		if (l4_len < 20u) {
			return false;
		}
		src_port = hotspot_nat_be16(l4);
		ext_port = hotspot_nat_be16(l4 + 2u);
	} else if (proto == 17u) {
		if (l4_len < 8u) {
			return false;
		}
		src_port = hotspot_nat_be16(l4);
		ext_port = hotspot_nat_be16(l4 + 2u);
	} else if (proto == 1u) {
		if (l4_len < 8u || l4[0] != 0u) {
			return false;
		}
		src_port = 0u;
		ext_port = hotspot_nat_be16(l4 + 4u);
	} else {
		return false;
	}

	struct hotspot_nat_entry *match = NULL;
	for (unsigned i = 0; i < HOTSPOT_NAT_ENTRIES; i++) {
		struct hotspot_nat_entry *e = &nat->entries[i];
		if (!e->used) {
			continue;
		}
		if (e->proto == proto && e->ext_port == ext_port &&
		    e->remote_ip == src_ip && e->remote_port == src_port) {
			match = e;
			break;
		}
	}
	if (match == NULL) {
		return false;
	}
	match->last_sec = now_sec;

	memcpy(frame, match->client_mac, 6);
	memcpy(frame + 6u, nat->ap_mac, 6);
	ip[8]--;
	hotspot_nat_put_be32(ip + 16u, match->client_ip);
	hotspot_nat_put_be16(ip + 10u, 0u);
	hotspot_nat_put_be16(ip + 10u, hotspot_nat_ip_csum(ip, ihl));

	if (proto == 6u) {
		hotspot_nat_put_be16(l4 + 2u, match->client_port);
		hotspot_nat_put_be16(l4 + 16u, 0u);
		hotspot_nat_put_be16(l4 + 16u, hotspot_nat_l4_csum(ip, 6u, l4, l4_len));
	} else if (proto == 17u) {
		hotspot_nat_put_be16(l4 + 2u, match->client_port);
		hotspot_nat_put_be16(l4 + 6u, 0u);
		hotspot_nat_put_be16(l4 + 6u, hotspot_nat_l4_csum(ip, 17u, l4, l4_len));
	} else {
		hotspot_nat_put_be16(l4 + 4u, match->client_port);
		hotspot_nat_put_be16(l4 + 2u, 0u);
		hotspot_nat_put_be16(l4 + 2u, hotspot_nat_fold(hotspot_nat_sum(l4, l4_len)));
	}
	nat->rx_packets++;
	return true;
}

#endif
