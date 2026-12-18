/*
 * en0 and what stands behind it.
 *
 * The network interface Darwin uses is made in bsd/dev/board/net.c with the kernel's interface KPI:
 * Ethernet to the rest of the kernel and user space. The frames are carried by a link driver (the
 * radio, or USB); sys/board/net.h is all the two know of each other.
 *
 * A link driver:
 *
 * - fills in a struct hakios_net_link and calls hakios_net_attach() once, when it can carry frames
 * (for a radio: firmware up, not yet joined);
 *
 * - passes every received frame to hakios_net_input(), from its own thread or from the poll
 * function, never from interrupt context;
 *
 * - reports with hakios_net_link_state() when frames can pass (cable, or for a radio: associated
 * with keys set). configd starts DHCP on that.
 *
 * A frame is an Ethernet frame without the FCS: destination, source, type, payload, at most
 * HAKIOS_NET_FRAME_MAX bytes. A radio with 802.11 frames converts in its driver or firmware.
 */
#ifndef _SYS_HAKIOS_NET_H_
#define _SYS_HAKIOS_NET_H_

#ifdef KERNEL
#include <sys/kpi_mbuf.h>

#define HAKIOS_NET_FRAME_MAX   1514
#define HAKIOS_NET_UNITS       3

struct hakios_net_link {
	const char *    name;
	unsigned        unit;
	uint8_t         address[6];
	bool            wireless;

	bool            up;
	/*
	 * Send one frame: a chain of mbufs, `length` bytes in all, the Ethernet header first. The
	 * packet stays the caller's: copy it (mbuf_copydata()). Returns false if it had to be dropped.
	 * Called by one thread at a time, never from interrupt context.
	 */
	bool            (*transmit)(mbuf_t packet, size_t length);
	/*
	 * Optional. Look whether frames have arrived and call hakios_net_input() for each; returns
	 * how many there were. A link that has a thread or an interrupt of its own leaves it NULL.
	 */
	unsigned        (*poll)(void);
	/* If set, repoll immediately after work and use this delay while briefly idle. */
	unsigned        poll_fast_us;
};

/* Make en<unit> on top of that link (the structure must stay). One link per unit, once: false if there is one already. */
bool hakios_net_attach(const struct hakios_net_link *link);
/* A frame has arrived (on en0 / on en<unit>). Copied; the buffer is the caller's again on return. */
void hakios_net_input(const uint8_t *frame, size_t length);
void hakios_net_input_unit(unsigned unit, const uint8_t *frame, size_t length);
/* Frames can pass now / can no longer pass (on en0 / on en<unit>). */
void hakios_net_link_state(bool up);
void hakios_net_link_state_unit(unsigned unit, bool up);

void hakios_net_init(void);
/* an Apple80211 request (SIOCGA80211, SIOCSA80211) for the interface of a radio: board/apple80211.c */
errno_t hakios_apple80211_ioctl(u_long command, void *data);
#endif

#endif
