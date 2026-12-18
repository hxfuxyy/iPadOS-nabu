/*
 * Bluetooth: the side bluetoothd talks to, for a controller a driver of ours has brought up (include/board/bt.h).
 *
 * What bluetoothd opens, without BT_HCI_TRANSPORT in its environment (Darwin 27's as 16.7's):
 *   - the IORegistry service "bluetooth" (iokit/Kernel/BoardBluetooth.cpp): the address, and transport-encoding 3,
 *     "H4BC";
 *   - for H4BC, the kernel control com.apple.uart.sk.bluetooth (PF_SYSTEM, SOCK_STREAM). On it: getsockopt
 *     0x40105412 gives the UUID of a Skywalk channel, which it opens (os_channel_create, port 0) and through which the
 *     packets go, whole H4 packets a slot each; then the UART's settings on the same socket, as if it were one
 *     (TIOCGETA, cfmakeraw, a speed, TIOCSETA: kept and given back);
 *   - /dev/btwake, /dev/btreset and /dev/btpoweroff, which it opens and writes to (nothing is behind them here).
 * A thread of ours carries the packets: what bluetoothd writes, a whole H4 packet at a time, to the controller --
 * or answered here instead (board/bt_hci.h: what a controller that is not Broadcom's or Apple's does not answer as
 * bluetoothd wants) -- and what the controller says, as bluetoothd is to see it, into the channel.
 *
 * Adapted under the Apple Public Source License 2.0.
 *
 * bt_quirks=BITS: what is answered or changed (board/bt_hci.h, default BT_Q_DEFAULT).
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <miscfs/devfs/devfs.h>
#include <os/atomic_private.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/ioctl.h>
#include <sys/kern_control.h>
#include <sys/kpi_mbuf.h>
#include <sys/proc.h>
#include <sys/random.h>
#include <sys/systm.h>
#include <sys/ttycom.h>
#include <sys/uio.h>
#include <sys/board/bt.h>
#include <skywalk/os_skywalk_private.h>

#include "bt_hci.h"
#include "bt_queue.h"
#include "display_power.h"
#include "log.h"

HAKIOS_DEFINE_SAY(ml_get_interrupts_enabled())

static const struct board_bt_controller *controller;
static uint32_t quirks = BT_Q_DEFAULT;

static LCK_GRP_DECLARE(bt_host_lck_grp, "board-bt");
static LCK_MTX_DECLARE(bt_host_lock, &bt_host_lck_grp);

/* what bluetoothd wrote, not sent yet (a line: whole packets, perhaps the start of one more), and the whole packets for
 * bluetoothd not in the channel yet (a ring): board/bt_queue.h, under bt_host_lock */
static uint8_t tx_bytes[65536], rx_bytes[65536];
static struct bt_line tx_line = { tx_bytes, sizeof(tx_bytes), 0 };
static struct bt_ring rx_ring_queue = { rx_bytes, sizeof(rx_bytes), 0, 0 };
static uint32_t tx_dropped, rx_dropped;

/* Per call site, with a separate budget for HCI commands and their replies. */
static bool
trace_allow(uint64_t *window, unsigned limit)
{
	uint64_t ns, old, next;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	uint64_t second = (ns / NSEC_PER_SEC) << 16;
	do {
		old = os_atomic_load(window, relaxed);
		uint64_t previous = old & ~0xffffULL;

		if (previous > second || (previous == second && (old & 0xffff) >= limit)) {
			return false;
		}
		next = previous == second ? old + 1 : second + 1;
	} while (!os_atomic_cmpxchg(window, old, next, relaxed));
	return true;
}

#define BT_TRACE(...) do { \
	static uint32_t seen; \
	if (seen < 8) { \
		seen++; \
		say("bt-darwin: " __VA_ARGS__); \
	} \
} while (0)

enum bt_trace_direction { BT_TRACE_LOCAL_TX, BT_TRACE_LOCAL_RX, BT_TRACE_UART_TX, BT_TRACE_UART_RX };

static const char *
command_stage(unsigned opcode)
{
	switch (opcode) {
	case 0x0405: case 0x0409: case 0x040a: case 0x200d: case 0x2043:
		return "connect";
	case 0x0406:
		return "disconnect";
	case 0x040b: case 0x040c: case 0x0415: case 0x0c0d: case 0x0c11: case 0x0c12:
		return "link-key";
	case 0x040d: case 0x040e:
		return "pin";
	case 0x0411:
		return "authenticate";
	case 0x0413: case 0x1408: case 0x2019:
		return "encryption";
	case 0x042b: case 0x0434:
		return "io-capability";
	case 0x042c: case 0x042d: case 0x042e: case 0x042f: case 0x0430: case 0x0433: case 0x0445:
		return "ssp-user";
	case 0x0c55: case 0x0c56:
		return "ssp-mode";
	case 0x0c79: case 0x0c7a: case 0x2025: case 0x2026: case 0x205e:
		return "secure-connections";
	case 0x201a: case 0x201b:
		return "le-ltk";
	case 0x0c01: case 0x0c63: case 0x2001:
		return "event-mask";
	case 0x0c31: case 0x0c33: case 0x0c35:
		return "host-flow-control";
	case 0x1005: case 0x2002: case 0x2060:
		return "acl-buffer-size";
	default:
		return NULL;
	}
}

static void
trace_h4(enum bt_trace_direction direction, const uint8_t *packet, unsigned length, const char *outcome, int error)
{
	static const char *const directions[] = { "Darwin->host", "host->Darwin", "Darwin->controller", "controller->Darwin" };
	enum { TRAFFIC, COMMAND, CAPABILITY, LINK, SIGNALING, SMP, ATT_TX, ATT_RX, ACL_TX, ACL_RX, ACL_CREDITS, TRACE_GROUPS };
	static uint64_t windows[TRACE_GROUPS];
	static uint32_t seen[TRACE_GROUPS];
	static const char hex[] = "0123456789abcdef";
	char bytes[21 * 3 + 1];
	const char *stage = NULL;
	unsigned preview = 1, group = TRAFFIC, opcode = 0;
	int status = -1, key_type = -1;

	if (packet[0] == BT_H4_ACL && length >= 5) {
		bool tx = direction == BT_TRACE_UART_TX;

		group = tx ? ACL_TX : ACL_RX;
		stage = tx ? "acl-tx" : "acl-rx";
		preview = 5;
		if (length >= 9 && (packet[2] & 0x30) != 0x10) {
			unsigned cid = packet[7] | ((unsigned)packet[8] << 8);

			preview = 9;
			if (cid == 1 || cid == 5) {
				group = SIGNALING;
				stage = "l2cap-signaling";
				if (length >= 10) {
					preview = 10;
					if (cid == 1 && length >= 13) {
						preview = packet[9] == 0x02 ? 17 : packet[9] == 0x03 ? 21 : 13;
					}
				}
			} else if (cid == 6 || cid == 7) {
				group = SMP;
				stage = "smp";
				preview = 10;
			} else if (cid == 4) {
				group = tx ? ATT_TX : ATT_RX;
				stage = "att";
				preview = 10;
			}
		}
	} else if (packet[0] == BT_H4_COMMAND && length >= 4) {
		opcode = bt_opcode(packet, length);
		group = COMMAND;
		preview = 4;
		if (opcode == 0x0c01 || opcode == 0x0c63 || opcode == 0x2001 ||
		    opcode == 0x0c31 || opcode == 0x0c33 || opcode == 0x0c35) {
			preview = 12;
		}
	} else if (packet[0] == BT_H4_EVENT && length >= 3) {
		preview = 3;
		switch (packet[1]) {
		case 0x0e:
		case 0x0f:
			group = COMMAND;
			if (packet[1] == 0x0f && length >= 7) {
				opcode = packet[5] | ((unsigned)packet[6] << 8);
				status = packet[3];
			} else if (packet[1] == 0x0e && length >= 6) {
				opcode = packet[4] | ((unsigned)packet[5] << 8);
				if (length >= 7 && opcode != 0) {
					status = packet[6];
				}
			}
			preview = 7;
			if (packet[1] == 0x0e && (opcode == 0x1005 || opcode == 0x2002 ||
			    opcode == 0x2060 || opcode == 0x2003)) {
				group = CAPABILITY;
				preview = 15;
			} else if (packet[1] == 0x0e && opcode == 0x1408) {
				preview = 10;
			}
			break;
		case 0x13:
			group = ACL_CREDITS;
			stage = "acl-credits";
			preview = 8;
			break;
		case 0x01:
		case 0x07:
			group = LINK;
			preview = 4;
			break;
		case 0x03:
			stage = "connect";
			preview = 6;
			break;
		case 0x04:
			stage = "connection-request";
			break;
		case 0x05:
			stage = "disconnect";
			preview = 7;
			break;
		case 0x06:
			stage = "authenticate";
			preview = 6;
			break;
		case 0x08: case 0x30: case 0x59:
			stage = "encryption";
			preview = packet[1] == 0x59 ? 8 : 7;
			break;
		case 0x09:
			stage = "link-key-change";
			preview = 6;
			break;
		case 0x15:
			stage = "stored-link-keys";
			preview = 4;
			break;
		case 0x16:
			stage = "pin-request";
			break;
		case 0x17:
			stage = "link-key-request";
			break;
		case 0x18:
			stage = "link-key-notification";
			if (length >= 26) {
				key_type = packet[25];
			}
			break;
		case 0x31: case 0x32:
			stage = "io-capability";
			break;
		case 0x33: case 0x34: case 0x35: case 0x3b: case 0x3c:
			stage = "ssp-user";
			break;
		case 0x36:
			stage = "ssp-complete";
			preview = 4;
			break;
		case 0x3e:
			preview = 4;
			if (length < 4) {
				break;
			}
			switch (packet[3]) {
			case 0x01: case 0x0a: case 0x29:
				stage = "le-connect";
				preview = 7;
				break;
			case 0x05:
				stage = "le-ltk-request";
				preview = 6;
				break;
			case 0x08: case 0x09:
				stage = "secure-connections";
				preview = 5;
				break;
			}
			if (length >= 5 && stage != NULL && packet[3] != 0x05) {
				status = packet[4];
			}
			break;
		}
		switch (packet[1]) {
		case 0x03: case 0x05: case 0x06: case 0x08: case 0x09: case 0x30: case 0x36: case 0x59:
			if (length >= 4) {
				status = packet[3];
			}
			break;
		}
	}
	if (opcode != 0) {
		stage = command_stage(opcode);
	}
	if ((group == TRAFFIC || group == COMMAND) && (stage != NULL || (opcode >> 10) == 1)) {
		group = LINK;
	}
	if (status == 0 && error == 0 && packet[0] == BT_H4_EVENT &&
	    (packet[1] == 0x03 || (packet[1] == 0x3e && (packet[3] == 0x01 || packet[3] == 0x0a || packet[3] == 0x29)))) {
		for (unsigned i = ATT_TX; i <= ACL_CREDITS; i++) {
			os_atomic_store(&seen[i], 0, relaxed);
		}
	}
	bool ongoing = group == LINK || group == SIGNALING || group == SMP;
	unsigned limit = group == LINK ? 32 : ongoing ? 16 : 4;

	if (!ongoing && error == 0 && os_atomic_load(&seen[group], relaxed) >= 8) {
		return;
	}
	if (!trace_allow(&windows[group], limit)) {
		return;
	}
	if (!ongoing && error == 0) {
		os_atomic_inc(&seen[group], relaxed);
	}
	preview = MIN(length, preview);
	for (unsigned i = 0; i < preview; i++) {
		bytes[3 * i] = hex[packet[i] >> 4];
		bytes[3 * i + 1] = hex[packet[i] & 15];
		bytes[3 * i + 2] = ' ';
	}
	bytes[3 * preview] = '\0';
	say("bt-darwin: HCI %s type=%#x len=%u %s error=%d stage=%s opcode=0x%04x status=%d key_type=%d bytes=%s\n",
	    directions[direction], packet[0], length, outcome, error, stage != NULL ? stage : "traffic",
	    opcode, status, key_type, bytes);
}

/* ---- the Skywalk pipe -------------------------------------------------------------------------------------- */

static nexus_controller_t pipe_controller;
static uuid_t pipe_domain, pipe_provider, pipe_instance;
static bool pipe_ready;
static uintptr_t pipe_context;
static kern_channel_ring_t tx_ring, rx_ring;
static kern_pbufpool_t tx_pool, rx_pool;
static bool channel_open;
static unsigned tx_waiting_bytes;

static errno_t pipe_domain_init(__unused kern_nexus_domain_provider_t d) { return 0; }
static void pipe_domain_fini(__unused kern_nexus_domain_provider_t d) { }

static errno_t
pipe_pre_connect(__unused kern_nexus_provider_t p, proc_t who, kern_nexus_t nexus, nexus_port_t port, kern_channel_t channel,
    void **context)
{
	errno_t error = kern_nexus_get_pbufpool(nexus, &tx_pool, &rx_pool);

	if (error == 0 && (tx_pool == NULL || rx_pool == NULL)) {
		error = ENOMEM;
	}
	*context = channel;
	BT_TRACE("Skywalk channel pre-connect pid=%d port=%u error=%d\n", proc_pid(who), port, error);
	return error;
}

/* a channel opened: a session of bluetoothd's begins, with nothing of the last one's (what the controller said for it, the
 * start of a packet it did not finish) */
static errno_t
pipe_connected(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, __unused kern_channel_t c)
{
	lck_mtx_lock(&bt_host_lock);
	rx_ring_queue.head = rx_ring_queue.count = 0;
	tx_line.count = 0;
	tx_waiting_bytes = 0;
	channel_open = true;
	thread_wakeup(&rx_ring_queue);
	lck_mtx_unlock(&bt_host_lock);
	BT_TRACE("Skywalk channel connected\n");
	return 0;
}
static void pipe_pre_disconnect(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, __unused kern_channel_t c) { }

static void
pipe_disconnected(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, __unused kern_channel_t c)
{
	lck_mtx_lock(&bt_host_lock);
	channel_open = false;
	thread_wakeup(&rx_ring_queue);
	lck_mtx_unlock(&bt_host_lock);
	BT_TRACE("Skywalk channel disconnected\n");
}

static errno_t
pipe_ring_init(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, __unused kern_channel_t c, kern_channel_ring_t ring,
    boolean_t is_tx, void **context)
{
	lck_mtx_lock(&bt_host_lock);
	if (is_tx) {
		tx_ring = ring;
	} else {
		rx_ring = ring;
	}
	lck_mtx_unlock(&bt_host_lock);
	*context = ring;
	BT_TRACE("Skywalk %s ring initialized\n", is_tx ? "TX" : "RX");
	return 0;
}

static void
pipe_ring_fini(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, kern_channel_ring_t ring)
{
	const char *direction = "unknown";

	lck_mtx_lock(&bt_host_lock);
	if (ring == tx_ring) {
		tx_ring = NULL;
		direction = "TX";
	} else if (ring == rx_ring) {
		rx_ring = NULL;
		direction = "RX";
	}
	lck_mtx_unlock(&bt_host_lock);
	BT_TRACE("Skywalk %s ring finalized\n", direction);
}

static errno_t
pipe_slot_init(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, __unused kern_channel_ring_t r, channel_slot_t slot,
    __unused uint32_t index, struct kern_slot_prop **properties, void **context)
{
	*properties = NULL;
	*context = slot;
	return 0;
}

static void pipe_slot_fini(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, __unused kern_channel_ring_t r,
    __unused channel_slot_t s, __unused uint32_t index) { }

/* bytes bluetoothd wrote into the line for the controller; false when there is no room for them (they are dropped) */
static bool
tx_put_locked(const uint8_t *bytes, size_t length)
{
	if (length > tx_line.size || !bt_line_put(&tx_line, bytes, (unsigned)length)) {
		tx_dropped += (uint32_t)length;
		return false;
	}
	if (quirks & BT_Q_SPLIT_IO) {
		thread_wakeup(&tx_line);
	}
	return true;
}

/*
 * What bluetoothd put into the channel's TX ring: into the line, its slots given back -- as far as the line has room. A
 * packet it has no room for yet is left in its slot, and those after it, in their order: the channel is told once the
 * line has drained (carry), and bluetoothd's next sync takes them. (One longer than the whole line could never go: it is
 * dropped.) A command or an ACL packet thrown away instead would leave bluetoothd waiting for an answer, or for the
 * credit of a packet, that never comes.
 */
static errno_t
pipe_sync_tx(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, kern_channel_ring_t ring, __unused uint32_t flags)
{
	kern_channel_slot_t slot = kern_channel_get_next_slot(ring, NULL, NULL), last = NULL;
	unsigned bytes = 0;

	while (slot != NULL) {
		kern_packet_t packet = kern_channel_slot_get_packet(ring, slot);

		if (packet != 0) {
			kern_buflet_t buflet = kern_packet_get_next_buflet(packet, NULL);
			uint8_t *base = buflet != NULL ? kern_buflet_get_data_address(buflet) : NULL;
			uint32_t length = base != NULL ? kern_buflet_get_data_length(buflet) : 0;
			bool room = true;

			if (length > 0) {
				lck_mtx_lock(&bt_host_lock);
				if (length <= tx_line.size && length > tx_line.size - tx_line.count) {
					room = false;
					tx_waiting_bytes = length;
				} else {
					if (tx_put_locked(base + kern_buflet_get_data_offset(buflet), length)) {
						bytes += length;
					}
				}
				lck_mtx_unlock(&bt_host_lock);
			}
			if (!room) {
				break;
			}
			(void)kern_channel_slot_detach_packet(ring, slot, packet);
			if (tx_pool != NULL) {
				kern_pbufpool_free(tx_pool, packet);
			}
		}
		last = slot;
		slot = kern_channel_get_next_slot(ring, slot, NULL);
	}
	if (last != NULL) {
		kern_channel_advance_slot(ring, last);
		BT_TRACE("Skywalk TX sync queued %u bytes\n", bytes);
	}
	(void)kern_channel_reclaim(ring);
	return 0;
}

/* the packets for bluetoothd into the RX ring's free slots, a packet a slot */
static errno_t
pipe_sync_rx(__unused kern_nexus_provider_t p, __unused kern_nexus_t n, kern_channel_ring_t ring, __unused uint32_t flags)
{
	kern_channel_slot_t slot, last = NULL;
	unsigned packets = 0;
	unsigned oversized = 0;
	errno_t error = 0;

	(void)kern_channel_reclaim(ring);
	slot = kern_channel_get_next_slot(ring, NULL, NULL);
	lck_mtx_lock(&bt_host_lock);
	while (slot != NULL && rx_ring_queue.count > 0 && rx_pool != NULL) {
		kern_packet_t packet = 0;
		kern_buflet_t buflet;
		uint8_t *base;
		unsigned length = bt_ring_next(&rx_ring_queue);

		if (length == 0 || length > rx_ring_queue.count) {
			(void)bt_ring_take(&rx_ring_queue, NULL);
			break;
		}
		error = kern_pbufpool_alloc_nosleep(rx_pool, 1, &packet);
		if (error != 0 || packet == 0) {
			break;
		}
		buflet = kern_packet_get_next_buflet(packet, NULL);
		base = buflet != NULL ? kern_buflet_get_data_address(buflet) : NULL;
		if (base == NULL || kern_buflet_get_data_limit(buflet) < length) {
			kern_pbufpool_free(rx_pool, packet);
			(void)bt_ring_take(&rx_ring_queue, NULL);
			rx_dropped++;
			oversized = length;
			continue;
		}
		error = kern_buflet_set_data_offset(buflet, 0);
		if (error == 0) {
			error = kern_buflet_set_data_length(buflet, length);
		}
		if (error == 0) {
			(void)bt_ring_peek(&rx_ring_queue, base);
			error = kern_packet_finalize(packet);
		}
		if (error == 0) {
			error = kern_channel_slot_attach_packet(ring, slot, packet);
		}
		if (error != 0) {
			kern_pbufpool_free(rx_pool, packet);
			break;
		}
		(void)bt_ring_take(&rx_ring_queue, NULL);
		packets++;
		last = slot;
		slot = kern_channel_get_next_slot(ring, slot, NULL);
	}
	if (packets > 0 || oversized != 0) {
		thread_wakeup(&rx_ring_queue);
	}
	lck_mtx_unlock(&bt_host_lock);
	if (last != NULL) {
		kern_channel_advance_slot(ring, last);
		BT_TRACE("Skywalk RX sync published %u packets\n", packets);
	}
	if (error != 0) {
		BT_TRACE("Skywalk RX sync error=%d, packet retained\n", error);
	}
	if (oversized != 0) {
		BT_TRACE("Skywalk RX slot cannot hold %u-byte H4 packet\n", oversized);
	}
	return 0;
}

static bool
deliver(const uint8_t *packet, unsigned length)
{
	uint64_t deadline = 0;

	lck_mtx_lock(&bt_host_lock);
	while (channel_open && length > 0 && length <= rx_ring_queue.size &&
	    length > rx_ring_queue.size - rx_ring_queue.count) {
		if (rx_ring != NULL) {
			(void)kern_channel_notify(rx_ring, 0);
		}
		if (deadline == 0) {
			clock_interval_to_deadline(50, NSEC_PER_MSEC, &deadline);
		}
		if (mach_absolute_time() >= deadline) {
			break;
		}
		lck_mtx_sleep_deadline(&bt_host_lock, LCK_SLEEP_DEFAULT, &rx_ring_queue, THREAD_UNINT, deadline);
	}
	bool queued = channel_open && bt_ring_put(&rx_ring_queue, packet, length);

	if (!queued) {
		rx_dropped++;
	} else if (rx_ring != NULL) {
		(void)kern_channel_notify(rx_ring, 0);
	}
	lck_mtx_unlock(&bt_host_lock);
	return queued;
}

/* what pipe_make made, taken away again, the last first (what it did not get to is null) */
static void
pipe_unmake(void)
{
	lck_mtx_lock(&bt_host_lock);
	pipe_ready = false;
	lck_mtx_unlock(&bt_host_lock);
	if (pipe_controller != NULL) {
		if (!uuid_is_null(pipe_instance)) {
			(void)kern_nexus_controller_free_provider_instance(pipe_controller, pipe_instance);
			uuid_clear(pipe_instance);
		}
		if (!uuid_is_null(pipe_provider)) {
			(void)kern_nexus_controller_deregister_provider(pipe_controller, pipe_provider);
			uuid_clear(pipe_provider);
		}
		kern_nexus_controller_destroy(pipe_controller);
		pipe_controller = NULL;
	}
	if (!uuid_is_null(pipe_domain)) {
		(void)kern_nexus_deregister_domain_provider(pipe_domain);
		uuid_clear(pipe_domain);
	}
}

static int
pipe_make(void)
{
	nexus_attr_t attributes = NULL;
	errno_t error;
	const char *stage = "domain registration";
	struct kern_nexus_domain_provider_init domain = {
		.nxdpi_version = KERN_NEXUS_DOMAIN_PROVIDER_CURRENT_VERSION, .nxdpi_flags = 0,
		.nxdpi_init = pipe_domain_init, .nxdpi_fini = pipe_domain_fini,
	};
	struct kern_nexus_provider_init provider = {
		.nxpi_version = KERN_NEXUS_DOMAIN_PROVIDER_CURRENT_VERSION, .nxpi_flags = NXPIF_VIRTUAL_DEVICE,
		.nxpi_pre_connect = pipe_pre_connect, .nxpi_connected = pipe_connected, .nxpi_pre_disconnect = pipe_pre_disconnect,
		.nxpi_disconnected = pipe_disconnected, .nxpi_ring_init = pipe_ring_init, .nxpi_ring_fini = pipe_ring_fini,
		.nxpi_slot_init = pipe_slot_init, .nxpi_slot_fini = pipe_slot_fini, .nxpi_sync_tx = pipe_sync_tx,
		.nxpi_sync_rx = pipe_sync_rx, .nxpi_tx_doorbell = NULL,
	};
	struct kern_nexus_init instance = { .nxi_version = KERN_NEXUS_CURRENT_VERSION, .nxi_flags = 0 };

	read_random(&pipe_context, sizeof(pipe_context));
	error = kern_nexus_register_domain_provider(NEXUS_TYPE_KERNEL_PIPE, (const uint8_t *)"board_bt", &domain, sizeof(domain),
	    &pipe_domain);
	if (error == 0) {
		stage = "controller creation";
		error = kern_nexus_controller_create(&pipe_controller);
	}
	if (error == 0) {
		stage = "attribute creation";
		error = kern_nexus_attr_create(&attributes);
	}
	if (error != 0) {
		goto fail;
	}
	(void)kern_nexus_attr_set(attributes, NEXUS_ATTR_ANONYMOUS, 1);
	(void)kern_nexus_attr_set(attributes, NEXUS_ATTR_TX_RINGS, 1);
	(void)kern_nexus_attr_set(attributes, NEXUS_ATTR_RX_RINGS, 1);
	(void)kern_nexus_attr_set(attributes, NEXUS_ATTR_TX_SLOTS, 64);
	(void)kern_nexus_attr_set(attributes, NEXUS_ATTR_RX_SLOTS, 128);
	(void)kern_nexus_attr_set(attributes, NEXUS_ATTR_SLOT_BUF_SIZE, 2048);
	stage = "provider registration";
	error = kern_nexus_controller_register_provider(pipe_controller, pipe_domain, (const uint8_t *)"com.apple.nexus.board_bt",
	    &provider, sizeof(provider), attributes, &pipe_provider);
	kern_nexus_attr_destroy(attributes);
	if (error == 0) {
		stage = "instance allocation";
		error = kern_nexus_controller_alloc_provider_instance(pipe_controller, pipe_provider, (const void *)pipe_context, NULL,
		    &pipe_instance, &instance);
	}
	if (error != 0) {
		goto fail;
	}
	uuid_string_t uuid;
	uuid_unparse(pipe_instance, uuid);
	say("bt-darwin: Skywalk nexus domain, controller and provider registered, instance=%s\n", uuid);
	lck_mtx_lock(&bt_host_lock);
	pipe_ready = true;
	lck_mtx_unlock(&bt_host_lock);
	return 0;
fail:
	say("bt-darwin: Skywalk nexus %s failed error=%d\n", stage, error);
	pipe_unmake();
	return error;
}

/* ---- the kernel control ------------------------------------------------------------------------------------ */

/* struct termios of an arm64 program: its flags and speeds 64 bits each, 20 control characters */
struct program_termios {
	uint64_t c_iflag, c_oflag, c_cflag, c_lflag;
	uint8_t c_cc[20];
	uint8_t padding[4];
	uint64_t c_ispeed, c_ospeed;
};
_Static_assert(sizeof(struct program_termios) == 72, "an arm64 program's termios");

#define OPTION_CHANNEL_UUID     0x40105412u     /* getsockopt: the Skywalk channel's UUID */
#define OPTION_CHANNEL_CONFIG   0x800c5414u     /* setsockopt: requested slot length and ring sizes */
#define OPTION_TIOCGETA         0x40487413u
#define OPTION_TIOCSETA         0x80487414u
#define OPTION_TIOCSETAW        0x80487415u
#define OPTION_TIOCSETAF        0x80487416u

static struct program_termios termios = { .c_cflag = CS8 | CREAD | CLOCAL };
static uint32_t physical_baud;
static kern_ctl_ref control;

static errno_t
control_connect(__unused kern_ctl_ref r, struct sockaddr_ctl *address, __unused void **context)
{
	char name[32] = "";

	lck_mtx_lock(&bt_host_lock);
	tx_line.count = 0;
	lck_mtx_unlock(&bt_host_lock);
	proc_selfname(name, sizeof(name));
	BT_TRACE("kctl connect com.apple.uart.sk.bluetooth pid=%d name=%s id=%u unit=%u\n",
	    proc_selfpid(), name, address->sc_id, address->sc_unit);
	return 0;
}

static errno_t
control_disconnect(__unused kern_ctl_ref r, u_int32_t unit, __unused void *context)
{
	lck_mtx_lock(&bt_host_lock);
	uint32_t tx = tx_dropped, rx = rx_dropped;
	lck_mtx_unlock(&bt_host_lock);
	BT_TRACE("kctl disconnect unit=%u tx_bytes_dropped=%u rx_packets_dropped=%u\n", unit, tx, rx);
	return 0;
}

/* (written to the socket itself: the same as into the channel) -- all of a write or none of it: the start of a packet
 * left in the line would have the next one's bytes taken for the rest of it */
static errno_t
control_send(__unused kern_ctl_ref r, __unused u_int32_t unit, __unused void *context, mbuf_t m, __unused int flags)
{
	errno_t error = 0;
	size_t total = 0;

	for (mbuf_t part = m; part != NULL; part = mbuf_next(part)) {
		total += mbuf_len(part);
	}
	lck_mtx_lock(&bt_host_lock);
	if (total > tx_line.size - tx_line.count) {
		tx_dropped += (uint32_t)total;
		error = ENOBUFS;
	} else {
		for (mbuf_t part = m; part != NULL; part = mbuf_next(part)) {
			(void)bt_line_put(&tx_line, mbuf_data(part), (unsigned)mbuf_len(part));
		}
		if (total != 0 && (quirks & BT_Q_SPLIT_IO)) {
			thread_wakeup(&tx_line);
		}
	}
	lck_mtx_unlock(&bt_host_lock);
	mbuf_freem(m);
	return error;
}

static errno_t
control_setopt(__unused kern_ctl_ref r, u_int32_t unit, __unused void *context, int option, void *data, size_t length)
{
	uint32_t o = (uint32_t)option;
	errno_t error = 0;

	if (o == OPTION_CHANNEL_CONFIG) {
		if (data != NULL && length == 3 * sizeof(uint32_t)) {
			const uint32_t *configuration = data;

			BT_TRACE("Skywalk channel configuration unit=%u slot_size=%u tx_slots=%u rx_slots=%u\n",
			    unit, configuration[0], configuration[1], configuration[2]);
		} else {
			error = EINVAL;
		}
	} else if (o == OPTION_TIOCSETA || o == OPTION_TIOCSETAW || o == OPTION_TIOCSETAF) {
		if (data != NULL && length == sizeof(termios)) {
			const struct program_termios *requested = data;

			lck_mtx_lock(&bt_host_lock);
			memcpy(&termios, requested, sizeof(termios));
			lck_mtx_unlock(&bt_host_lock);
			BT_TRACE("termios set option=%#x ispeed=%llu ospeed=%llu physical=%u\n", o,
			    (unsigned long long)requested->c_ispeed, (unsigned long long)requested->c_ospeed, physical_baud);
		} else {
			error = EINVAL;
		}
	}
	BT_TRACE("kctl setopt unit=%u option=%#x len=%zu error=%d\n", unit, o, length, error);
	return error;
}

static errno_t
control_getopt(__unused kern_ctl_ref r, u_int32_t unit, __unused void *context, int option, void *data, size_t *length)
{
	uint32_t o = (uint32_t)option;
	size_t requested = *length;
	errno_t error = 0;

	if (o == OPTION_CHANNEL_UUID) {
		uuid_string_t uuid = "-";

		lck_mtx_lock(&bt_host_lock);
		if (!pipe_ready) {
			error = ENXIO;
		} else if (data != NULL && requested < sizeof(uuid_t)) {
			error = EINVAL;
		} else if (data != NULL) {
			memcpy(data, pipe_instance, sizeof(uuid_t));
			uuid_unparse(pipe_instance, uuid);
		}
		lck_mtx_unlock(&bt_host_lock);
		*length = error == 0 ? sizeof(uuid_t) : 0;
		BT_TRACE("Skywalk UUID request 0x40105412 unit=%u instance=%s error=%d\n", unit, uuid, error);
	} else if (o == OPTION_TIOCGETA && data != NULL && *length >= sizeof(termios)) {
		lck_mtx_lock(&bt_host_lock);
		memcpy(data, &termios, sizeof(termios));
		lck_mtx_unlock(&bt_host_lock);
		*length = sizeof(termios);
		BT_TRACE("termios get option=%#x unit=%u\n", o, unit);
	} else {
		*length = 0;
	}
	BT_TRACE("kctl getopt unit=%u option=%#x requested=%zu returned=%zu error=%d\n",
	    unit, o, requested, *length, error);
	return error;
}

static int
control_register(void)
{
	struct kern_ctl_reg reg;
	errno_t error;

	bzero(&reg, sizeof(reg));
	strlcpy(reg.ctl_name, "com.apple.uart.sk.bluetooth", sizeof(reg.ctl_name));
	reg.ctl_flags = CTL_FLAG_REG_SOCK_STREAM;
	reg.ctl_sendsize = 65536;
	reg.ctl_recvsize = 65536;
	reg.ctl_connect = control_connect;
	reg.ctl_disconnect = control_disconnect;
	reg.ctl_send = control_send;
	reg.ctl_setopt = control_setopt;
	reg.ctl_getopt = control_getopt;
	if ((error = ctl_register(&reg, &control)) != 0) {
		say("bt-darwin: the kernel control com.apple.uart.sk.bluetooth cannot be registered (%d)\n", error);
		control = NULL;
	} else {
		say("bt-darwin: kctl registered %s id=%u\n", reg.ctl_name, reg.ctl_id);
	}
	return error;
}

/* ---- /dev/btwake, /dev/btreset, /dev/btpoweroff: opened and written to by bluetoothd; nothing behind them --------- */

static const char *const node_names[] = { "btwake", "btreset", "btpoweroff" };

static const char *
node_name(dev_t dev)
{
	return minor(dev) < 3 ? node_names[minor(dev)] : "?";
}

static int
node_open(dev_t d, __unused int f, __unused int t, struct proc *p)
{
	BT_TRACE("open /dev/%s pid=%d\n", node_name(d), proc_pid(p));
	return 0;
}
static int node_close(__unused dev_t d, __unused int f, __unused int t, __unused struct proc *p) { return 0; }
static int node_read(__unused dev_t d, __unused struct uio *u, __unused int f) { return 0; }

/* The controller stays powered. Record requests to its compatibility nodes. */
static int
node_write(dev_t dev, struct uio *uio, __unused int f)
{
	uint8_t byte;
	user_ssize_t length = uio_resid(uio);
	int error = 0;

	if (length > 0 && (error = uiomove((caddr_t)&byte, 1, uio)) == 0) {
		BT_TRACE("write /dev/%s len=%lld first=%02x\n", node_name(dev), (long long)length, byte);
	}
	uio_setresid(uio, 0);
	return error;
}
static int node_select(__unused dev_t d, __unused int w, __unused void *wql, __unused struct proc *p) { return 1; }

static int
node_ioctl(dev_t dev, u_long command, caddr_t data, __unused int flag, struct proc *p)
{
	BT_TRACE("ioctl /dev/%s pid=%d command=%#lx\n", node_name(dev), proc_pid(p), command);
	switch (command) {
	case TIOCGETA: {
		struct termios *t = (struct termios *)(void *)data;

		bzero(t, sizeof(*t));
		t->c_cflag = CS8 | CREAD | CLOCAL | HUPCL;
		t->c_ispeed = t->c_ospeed = physical_baud;
		return 0;
	}
	case TIOCSETA: case TIOCSETAW: case TIOCSETAF: case TIOCEXCL: case TIOCNXCL: case TIOCSDTR: case TIOCCDTR:
	case TIOCMBIS: case TIOCMBIC: case TIOCMSET: case TIOCFLUSH: case TIOCSBRK: case TIOCCBRK: case TIOCDRAIN:
	case FIONBIO: case FIOASYNC:
		return 0;
	case TIOCMGET:
		*(int *)(void *)data = TIOCM_CTS | TIOCM_DSR | TIOCM_CAR | TIOCM_RTS | TIOCM_DTR;
		return 0;
	case FIONREAD:
		*(int *)(void *)data = 0;
		return 0;
	default:
		return ENOTTY;
	}
}

static const struct cdevsw node_cdevsw = {
	.d_open = node_open, .d_close = node_close, .d_read = node_read, .d_write = node_write, .d_ioctl = node_ioctl,
	.d_stop = eno_stop, .d_reset = eno_reset, .d_select = node_select, .d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

static int node_major = -1;
static void *node_handles[3];

static void
nodes_remove(void)
{
	for (unsigned i = 0; i < 3; i++) {
		if (node_handles[i] != NULL) {
			devfs_remove(node_handles[i]);
			node_handles[i] = NULL;
		}
	}
	if (node_major >= 0) {
		(void)cdevsw_remove(node_major, &node_cdevsw);
		node_major = -1;
	}
}

static int
nodes_make(void)
{
	if ((node_major = cdevsw_add(-1, &node_cdevsw)) < 0) {
		say("bt-darwin: /dev/btwake and its fellows cannot be made\n");
		return ENXIO;
	}
	for (unsigned i = 0; i < 3; i++) {
		node_handles[i] = devfs_make_node(makedev(node_major, i), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "%s", node_names[i]);
		if (node_handles[i] == NULL) {
			say("bt-darwin: /dev/%s cannot be made\n", node_names[i]);
			nodes_remove();
			return ENXIO;
		}
	}
	return 0;
}

/* ---- the thread that carries the packets --------------------------------------------------------------------- */

static uint8_t to_controller[BT_H4_MOST], from_controller[BT_H4_MOST], answer[300];

static void
carry_tx(bool wait)
{
	for (;;) {
		lck_mtx_lock(&bt_host_lock);
		unsigned have = tx_line.count;
		uint8_t first = tx_bytes[0];
		int n = bt_line_take(&tx_line, to_controller, sizeof(to_controller), &tx_dropped);

		if (n != 0 && tx_waiting_bytes != 0 && tx_ring != NULL &&
		    (tx_line.count == 0 || tx_line.size - tx_line.count >= tx_waiting_bytes)) {
			tx_waiting_bytes = 0;
			(void)kern_channel_notify(tx_ring, 0);
		}
		if (n == 0 && wait) {
			lck_mtx_sleep(&bt_host_lock, LCK_SLEEP_DEFAULT, &tx_line, THREAD_UNINT);
		}
		lck_mtx_unlock(&bt_host_lock);

		if (n < 0) {
			BT_TRACE("dropped %u invalid H4 bytes from Darwin, first=%#x\n", have, first);
		}
		if (n <= 0) {
			if (wait) {
				continue;
			}
			return;
		}

		unsigned length = bt_answer_here(to_controller, (unsigned)n, quirks, answer, sizeof(answer));
		if (length > 0) {
			trace_h4(BT_TRACE_LOCAL_TX, to_controller, (unsigned)n, "local reply", 0);
			bool queued = deliver(answer, length);
			trace_h4(BT_TRACE_LOCAL_RX, answer, length, queued ? "queued" : "dropped", queued ? 0 : ENOBUFS);
		} else {
			if (to_controller[0] == BT_H4_ACL || to_controller[0] == BT_H4_SCO ||
			    to_controller[0] == BT_H4_ISO) {
				hakios_audio_activity();
			}
			int error = controller->send(to_controller, (unsigned)n);

			trace_h4(BT_TRACE_UART_TX, to_controller, (unsigned)n, error == 0 ? "sent" : "send failed", error);
			if (error != 0) {
				lck_mtx_lock(&bt_host_lock);
				tx_dropped += (unsigned)n;
				lck_mtx_unlock(&bt_host_lock);
			}
		}
	}
}

static void
tx_worker(__unused void *parameter, __unused wait_result_t result)
{
	carry_tx(true);
}

static void
carry(__unused void *parameter, __unused wait_result_t result)
{
	bool scan_logged = false, split = false, idle = false;
	thread_t thread;

	if (quirks & BT_Q_SPLIT_IO) {
		split = kernel_thread_start(tx_worker, NULL, &thread) == KERN_SUCCESS;
		if (split) {
			thread_deallocate(thread);
			say("bt-darwin: separate UART TX and RX workers active\n");
		} else {
			say("bt-darwin: could not start UART TX worker; using combined transport\n");
		}
	}

	for (;;) {
		int length;
		unsigned received = 0;

		if (!split) {
			carry_tx(false);
		}
		for (unsigned k = 0; k < 8; k++) {
			unsigned timeout_ms = (k == 0 && idle && hakios_audio_idle_dark()) ? 500 : 1;

			if ((length = controller->receive(from_controller, sizeof(from_controller), timeout_ms)) <= 0) {
				break;
			}
			received++;
			unsigned rewritten = bt_rewrite(from_controller, (unsigned)length, quirks);
			bool queued = rewritten != 0 && deliver(from_controller, rewritten);

			trace_h4(BT_TRACE_UART_RX, from_controller, (unsigned)length,
			    queued ? "queued" : rewritten == 0 ? "filtered" : "dropped",
			    rewritten != 0 && !queued ? ENOBUFS : 0);
			if (queued && !scan_logged && bt_scan_report(from_controller, rewritten)) {
				scan_logged = true;
				say("bt-darwin: scan result from controller queued for bluetoothd\n");
			}
		}
		idle = received == 0;
	}
}

/*
 * The Darwin side, made in the order bluetoothd comes to it backwards -- the nodes, the pipe, the kernel control, and
 * the service it looks for last -- and, should a step fail, what the steps before it made taken away again: the
 * controller's driver powers the controller down then, and bluetoothd is not to find a service with nothing behind it.
 * (A second start, or one after a failed start, is refused or tried afresh.)
 */
int
board_bt_start(const struct board_bt_controller *given)
{
	thread_t thread;
	int error;

	if (controller != NULL) {
		return EBUSY;
	}
	physical_baud = given->baud;
	termios.c_ispeed = termios.c_ospeed = physical_baud;
	PE_parse_boot_argn("bt_quirks", &quirks, sizeof(quirks));
	if ((error = nodes_make()) != 0) {
		return error;
	}
	if ((error = pipe_make()) != 0) {
		nodes_remove();
		return error;
	}
	if ((error = control_register()) != 0) {
		pipe_unmake();
		nodes_remove();
		return error;
	}
	if ((error = board_bt_prepare(given->address, physical_baud, given->chip_id, given->firmware_loaded)) != 0) {
		(void)ctl_deregister(control);
		control = NULL;
		pipe_unmake();
		nodes_remove();
		return error;
	}
	controller = given;
	if (kernel_thread_start(carry, NULL, &thread) != KERN_SUCCESS) {
		controller = NULL;
		board_bt_unpublish();
		(void)ctl_deregister(control);
		control = NULL;
		pipe_unmake();
		nodes_remove();
		return ENOMEM;
	}
	thread_deallocate(thread);
	board_bt_publish();
	say("bt-darwin: %s ready at %u baud via com.apple.uart.sk.bluetooth and Skywalk (bt_quirks=%#x, firmware_loaded=%u)\n",
	    controller->name, physical_baud, quirks, (unsigned)controller->firmware_loaded);
	return 0;
}
