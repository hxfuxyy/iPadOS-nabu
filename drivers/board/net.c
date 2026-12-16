/*
 * en0: a network interface that is Ethernet as far as the rest of the kernel and Darwin can tell.
 *
 * Darwin expects its interfaces from IONetworkingFamily, which this kernel does not have; the BSD
 * half of the kernel does not need it. The interface is made with the kernel's own interface
 * KPI, the way bsd/net/if_fake.c makes its "feth": family Ethernet, the stock Ethernet framing
 * and demultiplexing, one function that is given a frame to send and one call to hand a frame
 * that has arrived to the stack. What Darwin's user space makes of an interface that has no
 * IOKit object behind it is another matter: see userland/src/net_test.m.
 *
 * What carries the frames is a link driver's business; sys/board/net.h is all that the two
 * know of each other. Interfaces include en0 for Wi-Fi / USB networking and en1 for
 * packet links, each with its link, its state and its thread.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <net/bpf.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <net/if_ether.h>
#include <net/if_media.h>
#include <net/if_types.h>
#include <net/kpi_interface.h>
#include <netinet/in.h>
#include <pexpert/pexpert.h>
#include <sys/kern_event.h>
#include <sys/kpi_mbuf.h>
#include <sys/proc.h>
#include <sys/board/ap.h>
#include <sys/board/net.h>
#include <sys/board/sta.h>
#include <sys/sockio.h>
#include <sys/sysctl.h>
#include "hotspot_nat.h"

#include "display_power.h"
#include <sys/systm.h>

extern void HakiosWLANStart(const char *interface, const uint8_t *address);

SYSCTL_DECL(_kern_hakios);

static int
wifi_present_sysctl SYSCTL_HANDLER_ARGS
{
	int present = hakios_sta_present();
	return SYSCTL_OUT(req, &present, sizeof(present));
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, wifi_present, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, wifi_present_sysctl, "I", "A Wi-Fi station is attached");

static LCK_GRP_DECLARE(net_lck_grp, "hakios-net");
static LCK_MTX_DECLARE(ap_ops_lock, &net_lck_grp);
static LCK_MTX_DECLARE(nat_lock, &net_lck_grp);
static const struct hakios_ap_ops *ap_ops;
static struct hotspot_nat net_nat;
static uint8_t net_nat_scratch[HAKIOS_NET_FRAME_MAX];

#define NAT_QUEUE_LEN 32u

struct net_nat_slot {
	uint16_t len;
	uint8_t data[HAKIOS_NET_FRAME_MAX];
};

struct net_if {
	unsigned        unit;
	const struct hakios_net_link *link;
	bool            up;
	ifnet_t         ifp;
	lck_mtx_t       tx_lock;
	lck_spin_t      nat_q_lock;
	unsigned        nat_q_head;
	unsigned        nat_q_tail;
	struct net_nat_slot *nat_q;
	struct {
		uint64_t sent, received, sent_bytes, received_bytes, dropped_out, dropped_in;
	} count;
};
static struct net_if net_ifs[HAKIOS_NET_UNITS];

static uint64_t
net_now_sec(void)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_SEC;
}

void
hakios_ap_attach(const struct hakios_ap_ops *ops)
{
	lck_mtx_lock(&ap_ops_lock);
	ap_ops = ops;
	lck_mtx_unlock(&ap_ops_lock);
}

int
hakios_ap_configure(const struct hakios_ap_config *cfg)
{
	if (cfg == NULL) {
		return EINVAL;
	}
	lck_mtx_lock(&ap_ops_lock);
	const struct hakios_ap_ops *ops = ap_ops;
	lck_mtx_unlock(&ap_ops_lock);
	if (ops == NULL) {
		return ENXIO;
	}
	if (cfg->enable) {
		return ops->start(cfg);
	}
	return ops->stop();
}

void
hakios_ap_get_status(struct hakios_ap_status *st)
{
	bzero(st, sizeof(*st));
	lck_mtx_lock(&ap_ops_lock);
	const struct hakios_ap_ops *ops = ap_ops;
	lck_mtx_unlock(&ap_ops_lock);
	if (ops != NULL) {
		ops->status(st);
	}
}

static int
hotspot_cfg_sysctl SYSCTL_HANDLER_ARGS
{
	struct hakios_ap_config cfg;
	if (!req->newptr) {
		return EINVAL;
	}
	if (req->newlen != sizeof(cfg)) {
		return EINVAL;
	}
	int err = SYSCTL_IN(req, &cfg, sizeof(cfg));
	if (err != 0) {
		return err;
	}
	err = hakios_ap_configure(&cfg);
	bzero(&cfg, sizeof(cfg));
	return err;
}

static int
hotspot_state_sysctl SYSCTL_HANDLER_ARGS
{
	struct hakios_ap_status st;
	hakios_ap_get_status(&st);
	return SYSCTL_OUT(req, &st, sizeof(st));
}

static int
hotspot_nat_sysctl SYSCTL_HANDLER_ARGS
{
	struct hakios_hotspot_nat_cfg cfg;
	if (!req->newptr) {
		lck_mtx_lock(&nat_lock);
		cfg.enable = net_nat.enabled ? 1u : 0u;
		cfg.upstream_unit = net_nat.upstream_unit;
		cfg.upstream_ip = net_nat.upstream_ip;
		cfg.upstream_mask = net_nat.upstream_mask;
		cfg.gateway_ip = net_nat.gateway_ip;
		cfg.ap_ip = net_nat.ap_ip;
		cfg.ap_mask = net_nat.ap_mask;
		lck_mtx_unlock(&nat_lock);
		return SYSCTL_OUT(req, &cfg, sizeof(cfg));
	}
	if (req->newlen != sizeof(cfg)) {
		return EINVAL;
	}
	int err = SYSCTL_IN(req, &cfg, sizeof(cfg));
	if (err != 0) {
		return err;
	}
	if (cfg.upstream_unit >= 2u) {
		return EINVAL;
	}
	const uint8_t *up_mac = net_ifs[cfg.upstream_unit].link != NULL ?
	    net_ifs[cfg.upstream_unit].link->address : NULL;
	const uint8_t *ap_mac = net_ifs[2].link != NULL ? net_ifs[2].link->address : NULL;
	lck_mtx_lock(&nat_lock);
	hotspot_nat_configure(&net_nat, cfg.enable != 0u, cfg.upstream_unit,
	    cfg.upstream_ip, cfg.upstream_mask, cfg.gateway_ip,
	    cfg.ap_ip, cfg.ap_mask, up_mac, ap_mac);
	lck_mtx_unlock(&nat_lock);
	printf("net: hotspot NAT %s (upstream=en%u)\n", cfg.enable ? "enabled" : "disabled", cfg.upstream_unit);
	return 0;
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, hotspot_cfg, CTLTYPE_STRUCT | CTLFLAG_WR | CTLFLAG_LOCKED,
    NULL, 0, hotspot_cfg_sysctl, "S,hakios_ap_config", "Configure Wi-Fi Personal Hotspot");
SYSCTL_PROC(_kern_hakios, OID_AUTO, hotspot_state, CTLTYPE_STRUCT | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, hotspot_state_sysctl, "S,hakios_ap_status", "Wi-Fi Personal Hotspot status");
SYSCTL_PROC(_kern_hakios, OID_AUTO, hotspot_nat, CTLTYPE_STRUCT | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL, 0, hotspot_nat_sysctl, "S,hakios_hotspot_nat_cfg", "Personal Hotspot IPv4 NAT");

static inline struct net_if *
net_if_of(ifnet_t ifp)
{
	return ifnet_softc(ifp);
}

/* The interface on unit `unit`, once attached; NULL before. */
static struct net_if *
net_if_unit(unsigned unit)
{
	return unit < HAKIOS_NET_UNITS && net_ifs[unit].ifp != NULL ? &net_ifs[unit] : NULL;
}

/*
 * Boot-arg net_trace=N: a line in the log for each of the first N frames, either way.
 * Boot-arg net_names=1: a line for every name asked of a DNS server and for every TCP connection
 * begun from here -- which is how to see what a system that has just been given a network does
 * with it (up to NAMES_MAX lines).
 */
#define NAMES_MAX       3000
static uint32_t net_trace, net_names;

static void
trace_frame(const char *way, const uint8_t *frame, size_t length, size_t whole)
{
	static uint32_t said, names;
	const uint8_t *end = frame + length, *ip = frame + ETHER_HDR_LEN, *l4;
	uint16_t type;
	bool ports;

	if (length < ETHER_HDR_LEN + 28 || (said >= net_trace && (!net_names || names >= NAMES_MAX))) {
		return;
	}
	type = (uint16_t)(frame[12] << 8 | frame[13]);
	l4 = ip + 4 * (ip[0] & 0xf);
	ports = type == ETHERTYPE_IP && (ip[9] == IPPROTO_TCP || ip[9] == IPPROTO_UDP) && l4 + 4 <= end;
	if (net_names && names < NAMES_MAX && ports && way[0] == 'o') {
		if (ip[9] == IPPROTO_UDP && (l4[2] << 8 | l4[3]) == 53 && l4 + 8 + 12 < end) {
			char name[128];
			const uint8_t *label = l4 + 8 + 12;
			size_t n = 0;

			while (label < end && *label != 0 && *label < 64 && label + 1 + *label < end && n + *label + 2 < sizeof(name)) {
				memcpy(name + n, label + 1, *label);
				n += *label;
				name[n++] = '.';
				label += 1 + *label;
			}
			name[n ? n - 1 : 0] = 0;
			names++;
			printf("net: asks for the name %s (type %u)\n", name, label + 2 < end ? label[1] << 8 | label[2] : 0);
		} else if (ip[9] == IPPROTO_TCP && l4 + 14 <= end && (l4[13] & 0x12) == 0x02) {
			names++;
			printf("net: connects to %u.%u.%u.%u port %u\n", ip[16], ip[17], ip[18], ip[19], l4[2] << 8 | l4[3]);
		}
	}
	if (said >= net_trace) {
		return;
	}
	said++;
	if (type == ETHERTYPE_IP) {
		printf("net: %s %zu bytes: IPv4 %s %u.%u.%u.%u:%u -> %u.%u.%u.%u:%u%s\n", way, whole, ip[9] == IPPROTO_TCP ? "TCP" :
		    ip[9] == IPPROTO_UDP ? "UDP" : ip[9] == IPPROTO_ICMP ? "ICMP" : "protocol?", ip[12], ip[13], ip[14], ip[15],
		    ports ? l4[0] << 8 | l4[1] : 0, ip[16], ip[17], ip[18], ip[19], ports ? l4[2] << 8 | l4[3] : 0,
		    ip[9] == IPPROTO_TCP && ports && l4 + 14 <= end ? (l4[13] & 2 ? " SYN" : l4[13] & 1 ? " FIN" : l4[13] & 4 ? " RST" : "") : "");
	} else {
		printf("net: %s %zu bytes: %s (type %#x) to %02x:%02x:%02x:%02x:%02x:%02x\n", way, whole, type == ETHERTYPE_ARP ? "ARP" :
		    type == ETHERTYPE_IPV6 ? "IPv6" : "?", type, frame[0], frame[1], frame[2], frame[3], frame[4], frame[5]);
	}
}

/* ... of a frame on its way out: the start of it is enough */
static void
trace_packet(mbuf_t packet, size_t length)
{
	uint8_t start[192];
	size_t have = length < sizeof(start) ? length : sizeof(start);

	if ((net_trace || net_names) && mbuf_copydata(packet, 0, have, start) == 0) {
		trace_frame("out", start, have, length);
	}
}

/* ---- the interface -------------------------------------------------------------------------------- */

/* The stack has a frame to send (a chain of mbufs that starts with the Ethernet header). */
static errno_t
net_output(ifnet_t ifp, mbuf_t packet)
{
	struct net_if *n = net_if_of(ifp);
	size_t length = mbuf_pkthdr_len(packet);
	bool sent = false;

	if (length <= HAKIOS_NET_FRAME_MAX && n->up) {
		bpf_tap_out(ifp, DLT_EN10MB, packet, NULL, 0);
		trace_packet(packet, length);
		if (n->unit < 2u && net_nat.enabled && length >= 34u) {
			uint8_t hdr[34];
			if (mbuf_copydata(packet, 0, sizeof(hdr), hdr) == 0) {
				lck_mtx_lock(&nat_lock);
				if (net_nat.enabled && n->unit == net_nat.upstream_unit) {
					hotspot_nat_snoop_tx(&net_nat, hdr, sizeof(hdr));
				}
				lck_mtx_unlock(&nat_lock);
			}
		}
		lck_mtx_lock(&n->tx_lock);
		sent = n->link->transmit(packet, length);
		lck_mtx_unlock(&n->tx_lock);
	}
	if (sent) {
		n->count.sent++;
		n->count.sent_bytes += length;
		ifnet_stat_increment_out(ifp, 1, (uint32_t)length, 0);
	} else {
		n->count.dropped_out++;
		ifnet_stat_increment_out(ifp, 0, 0, 1);
	}
	mbuf_freem(packet);
	return 0;
}

static void
net_nat_enqueue(unsigned unit, const uint8_t *frame, size_t length)
{
	struct net_if *n = net_if_unit(unit);
	if (n == NULL || n->nat_q == NULL || !n->up || length > HAKIOS_NET_FRAME_MAX) {
		return;
	}
	lck_spin_lock(&n->nat_q_lock);
	unsigned next = (n->nat_q_head + 1u) % NAT_QUEUE_LEN;
	if (next != n->nat_q_tail) {
		n->nat_q[n->nat_q_head].len = (uint16_t)length;
		memcpy(n->nat_q[n->nat_q_head].data, frame, length);
		n->nat_q_head = next;
	}
	lck_spin_unlock(&n->nat_q_lock);
}

static unsigned
net_nat_drain(struct net_if *n)
{
	if (n->nat_q == NULL || !n->up) {
		return 0u;
	}
	unsigned drained = 0u;
	for (;;) {
		uint16_t len = 0u;
		uint8_t frame[HAKIOS_NET_FRAME_MAX];
		lck_spin_lock(&n->nat_q_lock);
		if (n->nat_q_tail != n->nat_q_head) {
			len = n->nat_q[n->nat_q_tail].len;
			memcpy(frame, n->nat_q[n->nat_q_tail].data, len);
			n->nat_q_tail = (n->nat_q_tail + 1u) % NAT_QUEUE_LEN;
		}
		lck_spin_unlock(&n->nat_q_lock);
		if (len == 0u) {
			break;
		}
		unsigned int chunks = 1;
		mbuf_t packet = NULL;
		if (mbuf_allocpacket(MBUF_DONTWAIT, len, &chunks, &packet) == 0) {
			if (mbuf_copyback(packet, 0, len, frame, MBUF_DONTWAIT) == 0) {
				lck_mtx_lock(&n->tx_lock);
				bool sent = n->link->transmit(packet, len);
				lck_mtx_unlock(&n->tx_lock);
				if (sent) {
					n->count.sent++;
					n->count.sent_bytes += len;
				} else {
					n->count.dropped_out++;
				}
			}
			mbuf_freem(packet);
		}
		drained++;
	}
	return drained;
}

/* A frame has arrived on unit `unit`. */
void
hakios_net_input_unit(unsigned unit, const uint8_t *frame, size_t length)
{
	struct net_if *n = net_if_unit(unit);
	struct ifnet_stat_increment_param stats = { .packets_in = 1, .bytes_in = (uint32_t)length };
	unsigned int chunks = 1;
	mbuf_t packet = NULL;
	char *header;

	if (n == NULL) {
		return;
	}
	if (net_nat.enabled && length >= ETHER_HDR_LEN && length <= HAKIOS_NET_FRAME_MAX) {
		if (unit == 2u) {
			bool forwarded = false;
			unsigned dst_unit = 0u;
			lck_mtx_lock(&nat_lock);
			if (net_nat.enabled) {
				memcpy(net_nat_scratch, frame, length);
				forwarded = hotspot_nat_outbound(&net_nat, net_nat_scratch, (unsigned)length, net_now_sec());
				dst_unit = net_nat.upstream_unit;
				if (forwarded) {
					net_nat_enqueue(dst_unit, net_nat_scratch, length);
				}
			}
			lck_mtx_unlock(&nat_lock);
			if (forwarded) {
				n->count.received++;
				n->count.received_bytes += length;
				return;
			}
		} else if (unit < 2u) {
			bool forwarded = false;
			lck_mtx_lock(&nat_lock);
			if (net_nat.enabled && unit == net_nat.upstream_unit) {
				hotspot_nat_snoop_arp(&net_nat, frame, (unsigned)length);
				if (length >= 34u && frame[12] == 0x08u && frame[13] == 0x00u &&
				    hotspot_nat_be32(frame + 30u) == net_nat.upstream_ip) {
					memcpy(net_nat_scratch, frame, length);
					forwarded = hotspot_nat_inbound(&net_nat, net_nat_scratch, (unsigned)length, net_now_sec());
					if (forwarded) {
						net_nat_enqueue(2u, net_nat_scratch, length);
					}
				}
			}
			lck_mtx_unlock(&nat_lock);
			if (forwarded) {
				n->count.received++;
				n->count.received_bytes += length;
				return;
			}
		}
	}
	trace_frame("in ", frame, length, length);
	if (length < ETHER_HDR_LEN || length > HAKIOS_NET_FRAME_MAX || mbuf_allocpacket(MBUF_DONTWAIT, length, &chunks, &packet) != 0) {
		n->count.dropped_in++;
		return;
	}
	if (mbuf_copyback(packet, 0, length, frame, MBUF_DONTWAIT) != 0) {
		mbuf_freem(packet);
		n->count.dropped_in++;
		return;
	}

	header = mbuf_data(packet);
	mbuf_pkthdr_setrcvif(packet, n->ifp);
	mbuf_pkthdr_setheader(packet, header);
	mbuf_pkthdr_adjustlen(packet, -ETHER_HDR_LEN);
	mbuf_setdata(packet, header + ETHER_HDR_LEN, length - ETHER_HDR_LEN);
	bpf_tap_in(n->ifp, DLT_EN10MB, packet, header, ETHER_HDR_LEN);
	n->count.received++;
	n->count.received_bytes += length;
	ifnet_input(n->ifp, packet, &stats);
}

void
hakios_net_input(const uint8_t *frame, size_t length)
{
	hakios_net_input_unit(0, frame, length);
}

static unsigned net_ioctls_said;

static errno_t
net_ioctl(ifnet_t ifp, u_long command, void *data)
{
	struct net_if *n = net_if_of(ifp);

	const int media[] = { (n->link->wireless ? IFM_IEEE80211 : IFM_ETHER) | IFM_AUTO };
	struct ifreq *request = data;
	struct ifmediareq *media_request = data;
	user_addr_t list;
	errno_t error = 0;

	if (n->link->wireless && !hakios_sta_present()) {
		if (command == SIOCSIFADDR || (command == SIOCSIFFLAGS && (ifnet_flags(ifp) & IFF_UP))) {
			return ENXIO;
		}
	} else if (n->link->wireless && net_ioctls_said < 80) {
		char who[32] = "?";

		proc_selfname(who, sizeof(who));
		if (strcmp(who, "configd") != 0) {
			net_ioctls_said++;
			printf("net: en0 is asked %#lx by %s\n", command, who);
		}
	}
	switch (command) {
	case SIOCSIFADDR:
		ifnet_set_flags(ifp, IFF_UP, IFF_UP);
		break;
	case SIOCSIFFLAGS:

		ifnet_set_flags(ifp, (ifnet_flags(ifp) & IFF_UP) ? IFF_RUNNING : 0, IFF_RUNNING);
		break;
	case SIOCGIFMEDIA32:
	case SIOCGIFMEDIA64:

		list = command == SIOCGIFMEDIA64 ? ((struct ifmediareq64 *)media_request)->ifmu_ulist :
		    CAST_USER_ADDR_T(((struct ifmediareq32 *)media_request)->ifmu_ulist);
		media_request->ifm_active = media_request->ifm_current = media[0];
		media_request->ifm_mask = 0;
		media_request->ifm_status = IFM_AVALID | (n->up ? IFM_ACTIVE : 0);
		if (list != USER_ADDR_NULL && media_request->ifm_count > 0) {
			error = copyout(media, list, sizeof(media));
		}
		media_request->ifm_count = 1;
		break;
	case SIOCGIFDEVMTU:
		request->ifr_devmtu.ifdm_current = ifnet_mtu(ifp);
		request->ifr_devmtu.ifdm_max = ETHERMTU;
		request->ifr_devmtu.ifdm_min = IF_MINMTU;
		break;
	case SIOCSIFMTU:
		error = request->ifr_mtu > ETHERMTU || request->ifr_mtu < IF_MINMTU ? EINVAL : ifnet_set_mtu(ifp, request->ifr_mtu);
		break;
	case SIOCADDMULTI:
	case SIOCDELMULTI:
		break;
	default:

		error = n->link->wireless ? hakios_apple80211_ioctl(command, data) : EOPNOTSUPP;
		break;
	}
	return error;
}

/* Tell whoever listens for kernel events (configd does) that the link is up, or down. */
static void
net_link_event(ifnet_t ifp, uint32_t code)
{
	_Alignas(struct kern_event_msg) char message[sizeof(struct kern_event_msg) + sizeof(struct net_event_data)] = { 0 };
	struct kern_event_msg *header = (struct kern_event_msg *)message;
	struct net_event_data *about = (struct net_event_data *)(header + 1);

	header->total_size = sizeof(message);
	header->vendor_code = KEV_VENDOR_APPLE;
	header->kev_class = KEV_NETWORK_CLASS;
	header->kev_subclass = KEV_DL_SUBCLASS;
	header->event_code = code;
	about->if_family = ifnet_family(ifp);
	about->if_unit = ifnet_unit(ifp);
	strlcpy(about->if_name, ifnet_name(ifp), IFNAMSIZ);
	ifnet_event(ifp, header);
}

void
hakios_net_link_state_unit(unsigned unit, bool up)
{
	struct net_if *n = net_if_unit(unit);

	if (n == NULL || up == n->up) {
		return;
	}
	n->up = up;
	printf("net: en%u's link (%s) is %s\n", n->unit, n->link->name, up ? "up" : "down");
	ifnet_set_link_quality(n->ifp, up ? IFNET_LQM_THRESH_GOOD : IFNET_LQM_THRESH_OFF);
	net_link_event(n->ifp, up ? KEV_DL_LINK_ON : KEV_DL_LINK_OFF);
}

void
hakios_net_link_state(bool up)
{
	hakios_net_link_state_unit(0, up);
}

/* The interface's own thread: for a link that wants to be asked, and for the minute's line in the log. */
static void
net_thread(void *parameter, __unused wait_result_t result)
{
	struct net_if *n = parameter;
	uint64_t said = 0, total;
	unsigned quiet = 0;
	uint64_t report_interval, next_report = 0;
	clock_interval_to_absolutetime_interval(60, NSEC_PER_SEC, &report_interval);

	for (unsigned tick = 1;; tick++) {
		unsigned work = net_nat_drain(n);
		if (n->link->poll != NULL) {
			work += n->link->poll();
		}
		quiet = work != 0 ? 0 : quiet + (quiet < 100);

		total = n->count.sent + n->count.received + n->count.dropped_out + n->count.dropped_in;
		if (total != said && (n->link->poll_fast_us ? mach_absolute_time() >= next_report : tick % 8192 == 0)) {
			said = total;
			next_report = mach_absolute_time() + report_interval;
			printf("net: en%u so far %llu frames sent (%llu bytes), %llu received (%llu bytes); dropped: %llu out, %llu in\n",
			    n->unit, n->count.sent, n->count.sent_bytes, n->count.received, n->count.received_bytes,
			    n->count.dropped_out, n->count.dropped_in);
		}

		if (n->link->poll_fast_us) {
			if (quiet) {
				if (quiet >= 100 && hakios_display_dark()) {
					hakios_display_sleep_ms(500);
				} else {
					delay_for_interval(quiet < 100 ? n->link->poll_fast_us : 2000, NSEC_PER_USEC);
				}
			}
		} else if (quiet >= 100 && hakios_display_dark()) {
			hakios_display_sleep_ms(500);
		} else {
			delay_for_interval(quiet == 0 ? 200 : quiet < 100 ? 2000 : 10000, NSEC_PER_USEC);
		}
	}
}

bool
hakios_net_attach(const struct hakios_net_link *link)
{
	unsigned unit = link->unit;
	struct net_if *n = unit < HAKIOS_NET_UNITS ? &net_ifs[unit] : NULL;
	char uniqueid[16];
	struct ifnet_init_eparams init = {
		.ver = IFNET_INIT_CURRENT_VERSION,
		.len = sizeof(init),

		.flags = IFNET_INIT_LEGACY | IFNET_INIT_NX_NOAUTO,
		.uniqueid = uniqueid,
		.uniqueid_len = 11,
		.name = "en",
		.unit = unit,
		.softc = n,
		.family = IFNET_FAMILY_ETHERNET,
		.subfamily = link->wireless ? IFNET_SUBFAMILY_WIFI : IFNET_SUBFAMILY_ANY,
		.type = IFT_ETHER,
		.output = net_output,
		.demux = ether_demux,
		.add_proto = ether_add_proto,
		.del_proto = ether_del_proto,
		.check_multi = ether_check_multi,
		.framer_extended = ether_frameout_extended,
		.ioctl = net_ioctl,
		.broadcast_addr = etherbroadcastaddr,
		.broadcast_len = ETHER_ADDR_LEN,
	};
	const uint8_t *address = link->address;
	ifnet_t ifp = NULL;
	thread_t thread;
	errno_t error;

	if (n == NULL) {
		printf("net: there is no unit %u for %s\n", unit, link->name);
		return false;
	}
	if (n->link != NULL) {
		printf("net: en%u is on %s already; %s is not attached\n", unit, n->link->name, link->name);
		return false;
	}
	snprintf(uniqueid, sizeof(uniqueid), "hakios-en%u", unit);
	n->unit = unit;
	n->link = link;
	n->up = link->up;
	lck_mtx_init(&n->tx_lock, &net_lck_grp, LCK_ATTR_NULL);
	lck_spin_init(&n->nat_q_lock, &net_lck_grp, LCK_ATTR_NULL);
	n->nat_q = kalloc_data(NAT_QUEUE_LEN * sizeof(*n->nat_q), Z_WAITOK | Z_ZERO);
	error = ifnet_allocate_extended(&init, &ifp);
	if (error != 0) {
		printf("net: the interface en%u cannot be made: error %d\n", unit, error);
		n->link = NULL;
		return false;
	}
	ifnet_set_capabilities_enabled(ifp, 0, -1);
	ifnet_set_addrlen(ifp, ETHER_ADDR_LEN);
	ifnet_set_baudrate(ifp, link->wireless ? 866 * 1000 * 1000 : 100 * 1000 * 1000);
	ifnet_set_mtu(ifp, ETHERMTU);
	ifnet_set_flags(ifp, IFF_BROADCAST | IFF_MULTICAST | IFF_SIMPLEX, 0xffff);
	ifnet_set_hdrlen(ifp, ETHER_HDR_LEN);
	ifnet_set_offload(ifp, 0);
	error = ifnet_attach(ifp, NULL);
	if (error != 0) {
		printf("net: the interface en%u cannot be attached: error %d\n", unit, error);
		ifnet_release(ifp);
		n->link = NULL;
		return false;
	}
	ifnet_set_lladdr(ifp, address, ETHER_ADDR_LEN);
	bpfattach(ifp, DLT_EN10MB, ETHER_HDR_LEN);
	n->ifp = ifp;
	if (n->up) {
		ifnet_set_link_quality(ifp, IFNET_LQM_THRESH_GOOD);
		net_link_event(ifp, KEV_DL_LINK_ON);
	}
	if (link->wireless) {
		printf("net: en%u attached on %s (a radio), link %s\n", unit, link->name, n->up ? "up" : "down");
		HakiosWLANStart(uniqueid + 7, address);
	} else {
		printf("net: en%u attached on %s, address %02x:%02x:%02x:%02x:%02x:%02x, link %s\n", unit, link->name, address[0],
		    address[1], address[2], address[3], address[4], address[5], n->up ? "up" : "down");
	}
	if (kernel_thread_start(net_thread, n, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
	return true;
}

void
hakios_net_init(void)
{
	PE_parse_boot_argn("net_trace", &net_trace, sizeof(net_trace));
	PE_parse_boot_argn("net_names", &net_names, sizeof(net_names));
}
