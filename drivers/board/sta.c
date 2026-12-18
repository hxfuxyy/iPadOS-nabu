/*
 * HakiOS: what stands between the two sides of the station boundary
 * (sys/board/sta.h).
 *
 * Whoever wants a network asks from wherever it happens to be: an ioctl of wifid's, the thread
 * that brings the radio up. The station side wants to be called by one thread, one call at a
 * time, and a scan or a join takes seconds. So what is asked for is noted here and done by a
 * thread of this file's; the asker returns at once and hears the outcome as an event. One
 * request of each kind can wait: a second scan asked for while the first has not begun
 * replaces it, as does a second join.
 *
 * What the last scan heard is kept here, so that it can be read without entering the station
 * side, and so is the list of channels.
 *
 * The network the kernel was given in a file is a standing request: joined at the start, and
 * again whenever the radio is turned back on (Settings' switch), until somebody asks for
 * another network -- as Darwin itself rejoins the networks it knows. If that other network cannot
 * be joined (a wrong passphrase), the standing one is joined again. And when the access point sends
 * the station away (a router restarting, or dropping a station it thinks idle: deauthentication),
 * the standing network is joined again after a moment, then less and less often while that fails:
 * wifid does not, since it never joined that network itself.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <sys/errno.h>
#include <sys/board/input.h>
#include <sys/board/sta.h>
#include <sys/systm.h>

#include "kernel.h"

#define HEARD_MOST      128
#define CHANNELS_MOST   96
#define SIGNAL_FIRST_MS 3000
#define SIGNAL_EVERY_MS 15000

static LCK_GRP_DECLARE(sta_lock_group, "hakios-sta");
static LCK_MTX_DECLARE(sta_lock, &sta_lock_group);

static const struct hakios_sta_ops *sta_ops;
static bool sta_thread_made;
static bool sta_calls;
static unsigned sta_reads;
static bool sta_on;

/* what has been asked for and not begun */
static bool asked_power, asked_power_on, asked_scan, asked_join, asked_leave, asked_pmk;
static uint8_t asked_pmk_what[32];
static struct hakios_sta_scan asked_scan_what;
static struct hakios_sta_join asked_join_what;
static struct hakios_sta_join standing;
static bool save_join, restore_join;
static uint64_t rejoin_at;
static unsigned rejoin_tries;
static bool rejoining;
static uint64_t signal_at;

static struct hakios_sta_bss *heard;
static unsigned heard_count;
static struct hakios_sta_channel channels[CHANNELS_MOST];
static unsigned channel_count;

static void
heard_one(const struct hakios_sta_bss *bss, __unused void *context)
{
	if (heard_count < HEARD_MOST) {
		lck_mtx_lock(&sta_lock);
		heard[heard_count++] = *bss;
		lck_mtx_unlock(&sta_lock);
	}
}

/*
 * The standing network to be joined again (sta_lock held): after 2 s, three times, then after 30 s, as long as it
 * is the standing one and nobody asks for anything else.
 */
static void
rejoin_later(void)
{
	uint64_t deadline;

	if (standing.ssid_length == 0 || !sta_on || asked_join || asked_leave) {
		return;
	}
	clock_interval_to_deadline(rejoin_tries < 3 ? 2000 : 30000, NSEC_PER_MSEC, &deadline);
	rejoin_tries++;
	rejoin_at = deadline;
}

static void
join_dropped(bool dropped, const char *why)
{
	if (dropped) {
		hakios_wifi_tell("sta: queued join dropped: %s\n", why);
		hakios_apple80211_event(HAKIOS_STA_JOIN_DONE, ECANCELED);
	}
}

static void
signal_later(uint32_t ms)
{
	clock_interval_to_deadline(ms, NSEC_PER_MSEC, &signal_at);
}

static uint64_t
next_deadline(void)
{
	if (rejoin_at == 0 || (signal_at != 0 && signal_at < rejoin_at)) {
		return signal_at;
	}
	return rejoin_at;
}

static bool
heard_standing(void)
{
	bool any_bssid = (standing.bssid[0] | standing.bssid[1] | standing.bssid[2] |
	    standing.bssid[3] | standing.bssid[4] | standing.bssid[5]) == 0;

	for (unsigned i = 0; i < heard_count; i++) {
		if (heard[i].ssid_length == standing.ssid_length &&
		    memcmp(heard[i].ssid, standing.ssid, standing.ssid_length) == 0 &&
		    (any_bssid || memcmp(heard[i].bssid, standing.bssid, sizeof(standing.bssid)) == 0)) {
			return true;
		}
	}
	return false;
}

static void
sta_runs(__unused void *parameter, __unused wait_result_t result)
{
	static struct hakios_sta_scan scan;
	static struct hakios_sta_join join;
	static uint8_t pmk[32];

	for (;;) {
		const struct hakios_sta_ops *ops;
		bool power = false, power_on = false, leave = false, do_join = false, do_rejoin = false, do_scan = false;
		bool do_pmk = false, save = false, restore = false, do_signal = false;
		int error = 0;

		lck_mtx_lock(&sta_lock);
		while (sta_ops == NULL || !(asked_power || asked_leave || asked_pmk || asked_join || asked_scan || do_signal)) {
			if (signal_at != 0 && sta_ops != NULL && mach_absolute_time() >= signal_at) {
				signal_at = 0;
				do_signal = sta_on;
				continue;
			}
			if (rejoin_at != 0 && sta_ops != NULL && mach_absolute_time() >= rejoin_at) {
				rejoin_at = 0;
				if (standing.ssid_length != 0 && sta_on) {
					save_join = restore_join = false;
					asked_join_what = standing;
					asked_join = rejoining = true;
				}
				continue;
			}
			if (next_deadline() != 0) {
				lck_mtx_sleep_deadline(&sta_lock, LCK_SLEEP_DEFAULT, (event_t)&sta_ops, THREAD_UNINT, next_deadline());
			} else {
				lck_mtx_sleep(&sta_lock, LCK_SLEEP_DEFAULT, (event_t)&sta_ops, THREAD_UNINT);
			}
		}
		ops = sta_ops;

		if (asked_power) {
			power = true;
			power_on = asked_power_on;
			asked_power = false;
		} else if (asked_leave) {
			leave = true;
			asked_leave = false;
		} else if (asked_pmk) {
			do_pmk = true;
			memcpy(pmk, asked_pmk_what, sizeof(pmk));
			bzero(asked_pmk_what, sizeof(asked_pmk_what));
			asked_pmk = false;
		} else if (asked_join) {
			do_join = true;
			do_rejoin = rejoining;
			rejoining = false;
			save = save_join;
			restore = restore_join;
			join = asked_join_what;
			bzero(&asked_join_what, sizeof(asked_join_what));
			asked_join = false;
		} else if (asked_scan) {
			do_scan = true;
			scan = asked_scan_what;
			asked_scan = false;
		}
		if (do_signal && (power || leave || do_pmk || do_join || do_scan)) {
			if (do_pmk || do_scan) {
				signal_later(SIGNAL_FIRST_MS);
			}
			do_signal = false;
		}
		sta_calls = true;
		lck_mtx_unlock(&sta_lock);

		if (power) {
			struct hakios_sta_state *state = kalloc_data(sizeof(*state), Z_WAITOK | Z_ZERO);
			bool was_joined = false, phase_known = state != NULL;

			if (phase_known) {
				ops->state(state);
				was_joined = state->phase == HAKIOS_STA_JOINED;
				kfree_data(state, sizeof(*state));
			}
			error = ops->power(power_on);
			if ((!power_on && (was_joined || error == 0)) || (power_on && phase_known && !was_joined && error == 0)) {
				hakios_apple80211_event(HAKIOS_STA_LINK, 0);
			}
			lck_mtx_lock(&sta_lock);
			if (!power_on) {
				signal_at = 0;
			}
			if (!power_on && error == 0) {
				heard_count = 0;
			}
			if (!asked_power && error != 0) {
				sta_on = !power_on;
			}
			if (!asked_power && error == 0 && power_on && standing.ssid_length != 0 && !asked_join && !asked_leave) {
				save_join = restore_join = false;
				asked_join_what = standing;
				asked_join = rejoining = true;
			}
			lck_mtx_unlock(&sta_lock);
			hakios_apple80211_event(HAKIOS_STA_POWER, error == 0 ? power_on : !power_on);
		} else if (leave) {
			ops->leave();
			lck_mtx_lock(&sta_lock);
			signal_at = 0;
			lck_mtx_unlock(&sta_lock);
			hakios_apple80211_event(HAKIOS_STA_LINK, 0);
		} else if (do_pmk) {
			hakios_wifi_tell("sta: 802.1X PMK handshake start\n");
			error = ops->pmk != NULL ? ops->pmk(pmk) : EOPNOTSUPP;
			bzero(pmk, sizeof(pmk));
			hakios_wifi_tell("sta: 802.1X PMK handshake finished (error=%d)\n", error);
			hakios_apple80211_event(HAKIOS_STA_PORT, error);
			if (error != 0) {
				hakios_apple80211_event(HAKIOS_STA_LINK, error);
			}
		} else if (do_join) {
			hakios_wifi_tell("sta: join start (sec=%d, ssid_len=%u)\n", (int)join.security, join.ssid_length);
			error = ops->join(&join);
			hakios_wifi_tell("sta: join finished (error=%d)\n", error);
			hakios_apple80211_event(HAKIOS_STA_JOIN_DONE, error);
			if (error == 0) {
				hakios_apple80211_event(HAKIOS_STA_LINK, 1);
			}

			lck_mtx_lock(&sta_lock);
			if (error == 0) {
				signal_later(SIGNAL_FIRST_MS);
				if (save) {
					standing = join;
				} else if (restore) {
					bzero(&standing, sizeof(standing));
				}
				rejoin_tries = 0;
			} else if (restore && standing.ssid_length != 0 && sta_on && !asked_join && !asked_leave && !asked_power) {
				save_join = restore_join = false;
				asked_join_what = standing;
				asked_join = true;
			} else if (do_rejoin) {
				rejoin_later();
			}
			bzero(&join, sizeof(join));
			lck_mtx_unlock(&sta_lock);
			if (do_rejoin && error == 0) {
				hakios_wifi_tell("wifi: THE NETWORK OF THE FILE IS JOINED AGAIN after it was lost\n");
			} else if (do_rejoin) {
				hakios_wifi_tell("wifi: the network of the file was lost and is not joined again yet (%d): it is tried "
				    "again later\n", error);
			}
		} else if (do_scan) {
			error = ops->scan(&scan);
			lck_mtx_lock(&sta_lock);
			heard_count = 0;
			lck_mtx_unlock(&sta_lock);
			ops->heard(heard_one, NULL);
			hakios_apple80211_event(HAKIOS_STA_SCAN_DONE, error);
			if (error == 0) {
				lck_mtx_lock(&sta_lock);
				if (rejoin_at != 0 && standing.ssid_length != 0 && sta_on &&
				    !asked_join && !asked_leave && !asked_power && heard_standing()) {
					rejoin_at = 0;
					rejoin_tries = 0;
					save_join = restore_join = false;
					asked_join_what = standing;
					asked_join = rejoining = true;
				}
				lck_mtx_unlock(&sta_lock);
			}
		} else if (do_signal) {
			struct hakios_sta_state *state = kalloc_data(sizeof(*state), Z_WAITOK | Z_ZERO);
			bool joined = false;

			if (state != NULL) {
				ops->state(state);
				joined = state->phase == HAKIOS_STA_JOINED;
				kfree_data(state, sizeof(*state));
			}
			if (joined) {
				hakios_apple80211_event(HAKIOS_STA_SIGNAL, 0);
			}
			lck_mtx_lock(&sta_lock);
			if (joined && signal_at == 0 && sta_on) {
				signal_later(SIGNAL_EVERY_MS);
			}
			lck_mtx_unlock(&sta_lock);
		}

		lck_mtx_lock(&sta_lock);
		sta_calls = false;
		lck_mtx_unlock(&sta_lock);
		thread_wakeup((event_t)&sta_calls);
	}
}

/* ---- the station side ---------------------------------------------------------------------------------- */

void
hakios_sta_attach(const struct hakios_sta_ops *ops)
{
	thread_t thread;

	if (ops == NULL) {
		bool dropped;

		lck_mtx_lock(&sta_lock);
		dropped = asked_join && !rejoining;
		__atomic_store_n(&sta_ops, NULL, __ATOMIC_RELEASE);
		asked_power = asked_scan = asked_join = asked_leave = asked_pmk = false;
		bzero(&asked_join_what, sizeof(asked_join_what));
		bzero(asked_pmk_what, sizeof(asked_pmk_what));
		rejoin_at = 0;
		rejoin_tries = 0;
		rejoining = false;
		signal_at = 0;
		while (sta_calls || sta_reads != 0) {
			lck_mtx_sleep(&sta_lock, LCK_SLEEP_DEFAULT, (event_t)&sta_calls, THREAD_UNINT);
		}
		heard_count = channel_count = 0;
		lck_mtx_unlock(&sta_lock);
		join_dropped(dropped, "the station went away");
		return;
	}
	if (heard == NULL) {
		heard = kalloc_data(HEARD_MOST * sizeof(*heard), Z_WAITOK | Z_ZERO);
	}
	if (heard == NULL) {
		hakios_wifi_tell("wifi: no memory for what a scan hears: nobody can ask the radio for a network\n");
		return;
	}
	if (!sta_thread_made) {
		if (kernel_thread_start(sta_runs, NULL, &thread) != KERN_SUCCESS) {
			hakios_wifi_tell("wifi: no thread for the station: nobody can ask the radio for a network\n");
			return;
		}
		thread_set_thread_name(thread, "wifi-station");
		thread_deallocate(thread);
		sta_thread_made = true;
	}
	ops->heard(heard_one, NULL);
	channel_count = ops->channels(channels, CHANNELS_MOST);
	if (channel_count > CHANNELS_MOST) {
		channel_count = CHANNELS_MOST;
	}
	lck_mtx_lock(&sta_lock);
	sta_on = true;
	__atomic_store_n(&sta_ops, ops, __ATOMIC_RELEASE);
	if (standing.ssid_length != 0 && !asked_join && !asked_leave && !asked_power) {
		save_join = restore_join = false;
		asked_join_what = standing;
		asked_join = rejoining = true;
	}
	lck_mtx_unlock(&sta_lock);
	thread_wakeup((event_t)&sta_ops);
	hakios_apple80211_event(HAKIOS_STA_POWER, 1);
}

void
hakios_sta_lost(int error)
{
	hakios_apple80211_event(HAKIOS_STA_LINK, error != 0 ? error : ECONNRESET);
	lck_mtx_lock(&sta_lock);
	if (sta_ops != NULL) {
		rejoin_later();
	}
	lck_mtx_unlock(&sta_lock);
	thread_wakeup((event_t)&sta_ops);
}

/* ---- who wants a network ------------------------------------------------------------------------------- */

bool
hakios_sta_present(void)
{
	return __atomic_load_n(&sta_ops, __ATOMIC_ACQUIRE) != NULL;
}

bool
hakios_sta_powered(void)
{
	bool on;

	lck_mtx_lock(&sta_lock);
	on = sta_ops != NULL && sta_on;
	lck_mtx_unlock(&sta_lock);
	return on;
}

bool
hakios_sta_busy(void)
{
	bool busy;

	lck_mtx_lock(&sta_lock);
	busy = sta_ops != NULL && (sta_calls || asked_power || asked_leave || asked_pmk || asked_join || asked_scan);
	lck_mtx_unlock(&sta_lock);
	return busy;
}

int
hakios_sta_ask_power(bool on)
{
	lck_mtx_lock(&sta_lock);
	if (sta_ops == NULL) {
		lck_mtx_unlock(&sta_lock);
		return ENXIO;
	}

	if (sta_on == on) {
		lck_mtx_unlock(&sta_lock);
		return 0;
	}
	bool dropped = !on && asked_join && !rejoining;

	sta_on = on;
	asked_power = true;
	asked_power_on = on;
	if (!on) {
		asked_scan = asked_join = asked_leave = asked_pmk = false;
		bzero(&asked_join_what, sizeof(asked_join_what));
		bzero(asked_pmk_what, sizeof(asked_pmk_what));
		rejoin_at = 0;
		rejoin_tries = 0;
		rejoining = false;
	}
	lck_mtx_unlock(&sta_lock);
	thread_wakeup((event_t)&sta_ops);
	join_dropped(dropped, "the radio is turned off");
	return 0;
}

int
hakios_sta_ask_scan(const struct hakios_sta_scan *what)
{
	lck_mtx_lock(&sta_lock);
	if (sta_ops == NULL || !sta_on) {
		lck_mtx_unlock(&sta_lock);
		return sta_ops == NULL ? ENXIO : ENETDOWN;
	}
	asked_scan_what = *what;
	asked_scan = true;
	lck_mtx_unlock(&sta_lock);
	thread_wakeup((event_t)&sta_ops);
	return 0;
}

static int
queue_join(const struct hakios_sta_join *what, bool save)
{
	lck_mtx_lock(&sta_lock);
	if (sta_ops == NULL || !sta_on) {
		lck_mtx_unlock(&sta_lock);
		return sta_ops == NULL ? ENXIO : ENETDOWN;
	}
	rejoin_at = 0;
	rejoin_tries = 0;
	rejoining = false;
	save_join = save;
	restore_join = true;
	asked_join_what = *what;
	asked_join = true;
	asked_leave = asked_pmk = false;
	bzero(asked_pmk_what, sizeof(asked_pmk_what));
	lck_mtx_unlock(&sta_lock);
	hakios_wifi_tell("sta: join queued (sec=%d, ssid_len=%u)\n", (int)what->security, what->ssid_length);
	thread_wakeup((event_t)&sta_ops);
	return 0;
}

int
hakios_sta_ask_join_standing(const struct hakios_sta_join *what)
{
	return queue_join(what, true);
}

int
hakios_sta_ask_join(const struct hakios_sta_join *what)
{
	return queue_join(what, false);
}

int
hakios_sta_ask_leave(void)
{
	lck_mtx_lock(&sta_lock);
	if (sta_ops == NULL) {
		lck_mtx_unlock(&sta_lock);
		return ENXIO;
	}
	bool dropped = asked_join && !rejoining;

	asked_leave = true;
	asked_join = asked_pmk = false;
	rejoin_at = 0;
	rejoin_tries = 0;
	rejoining = false;
	bzero(&asked_join_what, sizeof(asked_join_what));
	bzero(asked_pmk_what, sizeof(asked_pmk_what));
	lck_mtx_unlock(&sta_lock);
	hakios_wifi_tell("sta: leave queued\n");
	thread_wakeup((event_t)&sta_ops);
	join_dropped(dropped, "a leave was asked for");
	return 0;
}

int
hakios_sta_ask_pmk(const uint8_t pmk[32])
{
	lck_mtx_lock(&sta_lock);
	if (sta_ops == NULL || !sta_on || sta_ops->pmk == NULL) {
		lck_mtx_unlock(&sta_lock);
		return sta_ops == NULL ? ENXIO : !sta_on ? ENETDOWN : EOPNOTSUPP;
	}
	memcpy(asked_pmk_what, pmk, sizeof(asked_pmk_what));
	asked_pmk = true;
	lck_mtx_unlock(&sta_lock);
	hakios_wifi_tell("sta: 802.1X PMK queued\n");
	thread_wakeup((event_t)&sta_ops);
	return 0;
}

bool
hakios_sta_heard(unsigned index, struct hakios_sta_bss *bss)
{
	bool there;

	lck_mtx_lock(&sta_lock);
	if ((there = index < heard_count)) {
		*bss = heard[index];
	}
	lck_mtx_unlock(&sta_lock);
	return there;
}

void
hakios_sta_state(struct hakios_sta_state *state)
{
	const struct hakios_sta_ops *ops;

	bzero(state, sizeof(*state));
	lck_mtx_lock(&sta_lock);
	if ((ops = sta_ops) != NULL) {
		sta_reads++;
	}
	lck_mtx_unlock(&sta_lock);
	if (ops != NULL) {
		ops->state(state);
		lck_mtx_lock(&sta_lock);
		sta_reads--;
		lck_mtx_unlock(&sta_lock);
		thread_wakeup((event_t)&sta_calls);
	}
}

unsigned
hakios_sta_channels(struct hakios_sta_channel *out, unsigned most)
{
	unsigned count;

	lck_mtx_lock(&sta_lock);
	count = channel_count < most ? channel_count : most;
	memcpy(out, channels, count * sizeof(*out));
	lck_mtx_unlock(&sta_lock);
	return count;
}

bool
hakios_sta_address(uint8_t *address)
{
	const struct hakios_sta_ops *ops = __atomic_load_n(&sta_ops, __ATOMIC_ACQUIRE);

	if (ops != NULL) {
		memcpy(address, ops->address, 6);
	}
	return ops != NULL;
}
