#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <mach/mach_time.h>
#include <sys/errno.h>
#include <sys/kern_event.h>
#include <sys/kernel.h>
#include <sys/proc.h>
#include <sys/board/input.h>
#include <sys/board/net.h>
#include <sys/board/sta.h>
#include <sys/sockio.h>
#include <sys/systm.h>
#include "board.h"

#define SIOCSA80211             0x802869c8u
#define SIOCGA80211             0xc02869c9u

struct apple80211req {
	char req_if_name[16];
	int32_t req_type;
	int32_t req_val;
	uint32_t req_len;
	user_addr_t req_data __attribute__((aligned(8)));
};

/* (as far as they have come by: the names help reading the log) */
static const char *
type_name(int32_t type)
{
	static const struct {
		int32_t type;
		const char *name;
	} names[] = {
		{ 1, "SSID" }, { 2, "AUTH_TYPE" }, { 3, "CIPHER_KEY" }, { 4, "CHANNEL" }, { 5, "POWERSAVE" }, { 6, "PROTMODE" },
		{ 7, "TXPOWER" }, { 8, "RATE" }, { 9, "BSSID" }, { 10, "SCAN_REQ" }, { 11, "SCAN_RESULT" }, { 12, "CARD_CAPABILITIES" },
		{ 13, "STATE" }, { 14, "PHY_MODE" }, { 15, "OP_MODE" }, { 16, "RSSI" }, { 17, "NOISE" }, { 18, "INT_MIT" }, { 19, "POWER" },
		{ 20, "ASSOCIATE" }, { 21, "ASSOCIATE_RESULT" }, { 22, "DISASSOCIATE" }, { 23, "STATUS_DEV_NAME" }, { 24, "IBSS_MODE" },
		{ 25, "HOST_AP_MODE" }, { 26, "AP_MODE" }, { 27, "SUPPORTED_CHANNELS" }, { 28, "LOCALE" }, { 29, "DEAUTH" },
		{ 30, "COUNTERMEASURES" }, { 32, "RATE_SET" }, { 42, "STATION_LIST" }, { 43, "DRIVER_VERSION" },
		{ 44, "HARDWARE_VERSION" }, { 46, "RSN_IE" }, { 47, "BACKGROUND_SCAN" }, { 48, "AP_IE_LIST" }, { 49, "STATS" },
		{ 50, "ASSOCIATION_STATUS" }, { 51, "COUNTRY_CODE" }, { 54, "RADIO_INFO" }, { 57, "MCS" }, { 66, "MCS_INDEX_SET" },
		{ 79, "STA_STATS" }, { 80, "ROAM_THRESH" }, { 83, "PMK_CACHE" }, { 85, "IE" }, { 86, "SCAN_REQ_MULTIPLE" }, { 87, "BTCOEX_MODE" },
		{ 90, "SCANCACHE_CLEAR" }, { 94, "VIRTUAL_IF_CREATE" }, { 95, "VIRTUAL_IF_DELETE" }, { 96, "WOW_ENABLED" },
		{ 103, "CURRENT_NETWORK" }, { 106, "RSSI_BOUNDS" }, { 107, "ROAM" }, { 207, "CHANNELS_INFO" },
		{ 254, "HW_SUPPORTED_CHANNELS" },
	};

	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (names[i].type == type) {
			return names[i].name;
		}
	}
	return "?";
}

/* ---- the layouts ------------------------------------------------------------------------------------------ */

#define CHANNEL_20MHZ           0x2u
#define CHANNEL_2GHZ            0x8u
#define CHANNEL_5GHZ            0x10u
#define CHANNEL_ACTIVE          0x80u
#define CHANNEL_DFS             0x100u

struct apple80211_channel {
	uint32_t version, channel, flags;
};

/* SUPPORTED_CHANNELS (27) and HW_SUPPORTED_CHANNELS (254): 4824 bytes */
struct apple80211_channels {
	uint32_t version, count;
	struct apple80211_channel channels[401];
	uint32_t unused;
};

/* CHANNELS_INFO (207): 10016 bytes; of each channel a byte in each of several rows, and a word of flags */
struct apple80211_channels_info {
	uint8_t unknown_0[12];
	uint16_t count;
	uint8_t unknown_1[800];
	uint8_t number[400], indoor[400], dfs[400], passive[400], wide_40[400], wide_80[400];
	uint8_t unknown_2[1602];
	uint32_t flags[400];
	uint8_t unknown_3[3600];
} __attribute__((packed));

/* SCAN_REQ (10): 5456 bytes */
struct apple80211_scan_request {
	uint32_t version, bss_type;
	uint8_t bssid[6], unused_0[2];
	uint32_t ssid_length;
	uint8_t ssid[32];
	uint32_t scan_type;
	uint32_t phy_mode;
	uint16_t dwell_ms, unused_1;
	uint32_t rest_ms;
	uint32_t channel_count;
	struct apple80211_channel channels[400];
	uint64_t flags;
	uint32_t unused_2;
	uint32_t name_count;
	uint8_t names[10][56];
	uint32_t short_ssid, unused_3;
};

/* SCAN_RESULT (11) and CURRENT_NETWORK (103): 1164 bytes */
struct apple80211_scan_result {
	uint32_t version;
	struct apple80211_channel channel;
	uint16_t noise_known;
	int16_t noise, snr, rssi;
	uint16_t beacon_interval, capability;
	uint8_t bssid[6];
	uint8_t rate_count, unused_0;
	uint32_t rates[15];
	uint8_t ssid_length, ssid[32], unused_1[3];
	uint32_t age_ms;
	uint8_t flags, unused_2;
	uint16_t elements_length;
	uint8_t elements[1024];
};

/* ASSOCIATE (20): 592 bytes; of what follows the key (the RSN element wifid built, flags) nothing is used */
struct apple80211_assoc {
	uint32_t version;
	uint16_t mode, auth_lower, auth_upper, unused_0;
	uint32_t ssid_length;
	uint8_t ssid[32];
	uint8_t bssid[6], unused_1[2];
	uint32_t key_version, key_length, key_cipher;
	uint16_t key_flags, key_index;
	uint8_t key[64];
	uint8_t rest[0x250 - 0x88];
};

struct apple80211_assoc27 {
	uint32_t version;
	uint16_t mode, unused_0;
	uint32_t auth_lower, auth_upper, ssid_length;
	uint8_t ssid[32], bssid[6], unused_1[2];
	uint32_t key_version, key_length, key_cipher, key_flags;
	uint8_t key[64];
};

#define APPLE80211_ASSOC27_SIZE 656u
_Static_assert(offsetof(struct apple80211_assoc27, ssid) == 0x14 &&
    offsetof(struct apple80211_assoc27, bssid) == 0x34 &&
    offsetof(struct apple80211_assoc27, key) == 0x4c, "iPadOS 27 association offsets");

#define CIPHER_PMK              6
#define CIPHER_PMKSA            7
#define CIPHER_MSK              9
#define CIPHER_PASSPHRASE       10

#define AUTH_UPPER_WPA          0x1u
#define AUTH_UPPER_WPA2         0x4u
#define AUTH_UPPER_WPA2_PSK     0x8u
#define AUTH_UPPER_SHA256_8021X 0x80u
#define AUTH_UPPER_ENTERPRISE   (AUTH_UPPER_WPA | AUTH_UPPER_WPA2 | AUTH_UPPER_SHA256_8021X | 0x800u | 0x4000u | 0x8000u)

/* CIPHER_KEY (3): 148 bytes from eapolclient; the master session key of EAP, or nothing to forget it */
struct apple80211_key {
	uint32_t version, length, cipher;
	uint16_t flags, index;
	uint8_t key[64];
	uint32_t rsc_length;
	uint8_t rsc[8];
	uint8_t bssid[6];
};

_Static_assert(offsetof(struct apple80211_key, key) == 16 && offsetof(struct apple80211_key, bssid) == 92,
    "the key as eap8021x-365 builds it");

/* IO80211 in 24B119 reads the completed result at 0x214 when the word at 0x218 is set.
 * Per-BSS history is reserved here because the station exposes only the final outcome. */
struct apple80211_assoc_done {
	uint8_t history[0x214];
	uint32_t result, result_available;
};

_Static_assert(sizeof(struct apple80211_assoc_done) == 0x21c &&
    offsetof(struct apple80211_assoc_done, result) == 0x214 &&
    offsetof(struct apple80211_assoc_done, result_available) == 0x218, "iPadOS 27 association completion offsets");

/* the link event's data (at least 32 bytes, or the framework drops the event) */
#define PHY_MODE_11A            0x2u
#define PHY_MODE_11B            0x4u
#define PHY_MODE_11G            0x8u
#define PHY_MODE_11N            0x10u
#define PHY_MODE_11AC           0x20u
#define PHY_MODE_SUPPORTED      (PHY_MODE_11A | PHY_MODE_11B | PHY_MODE_11G | PHY_MODE_11N | PHY_MODE_11AC)
#define DEFAULT_NOISE_DBM       (-95)

struct apple80211_link_changed {
	uint8_t down, unused_0[3];
	int32_t rssi;
	uint16_t snr;
	int16_t noise;
	uint8_t unused_1[4];
	uint8_t involuntary, unused_2[3];
	uint32_t reason, subreason;
	uint8_t unused_3[4];
};

struct apple80211_rssi_changed {
	uint8_t rssi_known, unused_0[3];
	int32_t rssi;
	uint8_t chains_known, chain_rssi[2], snr_known;
	int16_t snr;
	uint8_t noise_known, unused_1;
	int16_t noise;
	uint8_t unused_2[0x244 - 0x12];
	uint32_t channel, channel_flags;
	uint8_t unused_3[4];
};

_Static_assert(sizeof(struct apple80211_rssi_changed) == 0x250 && offsetof(struct apple80211_rssi_changed, rssi) == 4 &&
    offsetof(struct apple80211_rssi_changed, snr) == 0xc && offsetof(struct apple80211_rssi_changed, noise) == 0x10 &&
    offsetof(struct apple80211_rssi_changed, channel) == 0x244, "the RSSI event as IO80211 of iPadOS 27 reads it");
_Static_assert(sizeof(struct apple80211_assoc) == 592 && offsetof(struct apple80211_assoc, key) == 0x48,
    "the association request as Darwin 16.5 has it");
_Static_assert(sizeof(struct apple80211_link_changed) == 32 && offsetof(struct apple80211_link_changed, reason) == 0x14,
    "the link event as Darwin 16.5 reads it");
_Static_assert(sizeof(struct apple80211_channels) == 4824, "the channel list as Darwin 16.5 has it");
_Static_assert(sizeof(struct apple80211_channels_info) == 10016 && offsetof(struct apple80211_channels_info, number) == 0x32e &&
    offsetof(struct apple80211_channels_info, flags) == 0x12d0, "the channels' description as Darwin 16.5 has it");
_Static_assert(sizeof(struct apple80211_scan_request) == 5456 && offsetof(struct apple80211_scan_request, channels) == 0x48 &&
    offsetof(struct apple80211_scan_request, flags) == 0x1308 && offsetof(struct apple80211_scan_request, names) == 0x1318,
    "the scan request as Darwin 16.5 has it");
_Static_assert(sizeof(struct apple80211_scan_result) == 1164 && offsetof(struct apple80211_scan_result, ssid_length) == 0x60 &&
    offsetof(struct apple80211_scan_result, age_ms) == 0x84 && offsetof(struct apple80211_scan_result, elements) == 0x8c,
    "a scan's result as Darwin 16.5 has it");

/* Apple80211's events (APPLE80211_M_...) */
enum { EVENT_POWER_CHANGED = 1, EVENT_SSID_CHANGED = 2, EVENT_BSSID_CHANGED = 3, EVENT_LINK_CHANGED = 4, EVENT_ASSOC_DONE = 9,
       EVENT_SCAN_DONE = 10, EVENT_RSN_HANDSHAKE_DONE = 20, EVENT_RSSI_CHANGED = 39 };
enum { BSSID_CHANGED_SIZE = 24 };

static const char interface_name[16] = "en0";

static LCK_GRP_DECLARE(apple80211_lock_group, "hakios-apple80211");
static LCK_MTX_DECLARE(apple80211_lock, &apple80211_lock_group);
static unsigned result_next;
static uint32_t join_result;
static unsigned current_network_trace;
static unsigned join_state_trace;
static char country_code[3] = "X0";

static bool
country_char(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

/* ---- channels ---------------------------------------------------------------------------------------- */

static unsigned
channel_number(unsigned frequency)
{
	return frequency == 2484 ? 14 : frequency < 4000 ? (frequency - 2407) / 5 : (frequency - 5000) / 5;
}

static unsigned
channel_frequency(const struct apple80211_channel *channel)
{
	bool low = channel->flags & CHANNEL_2GHZ ? true : channel->flags & CHANNEL_5GHZ ? false : channel->channel <= 14;

	if (channel->channel == 0 || channel->channel > 196 || (channel->flags & 0x2000)) {
		return 0;
	}
	return low ? (channel->channel == 14 ? 2484 : 2407 + 5 * channel->channel) : 5000 + 5 * channel->channel;
}

static void
channel_fill(struct apple80211_channel *channel, unsigned frequency, unsigned flags)
{
	channel->version = 1;
	channel->channel = channel_number(frequency);
	channel->flags = CHANNEL_20MHZ | (frequency < 4000 ? CHANNEL_2GHZ : CHANNEL_5GHZ) | (flags & HAKIOS_STA_CHANNEL_PASSIVE ?
	    0 : CHANNEL_ACTIVE) | (flags & HAKIOS_STA_CHANNEL_RADAR ? CHANNEL_DFS : 0);
}

static unsigned
bss_channel_flags(unsigned frequency)
{
	struct hakios_sta_channel channels[96];
	unsigned count = hakios_sta_channels(channels, 96);
	for (unsigned i = 0; i < count; i++) {
		if (channels[i].frequency == frequency && (channels[i].flags & HAKIOS_STA_CHANNEL_RADAR)) {
			return channels[i].flags;
		}
	}
	return 0;
}

/* ---- what the caller is given back ------------------------------------------------------------------- */

/*
 * A network's name and information elements as long as the record says, but never past it: the record comes
 * from the radio's driver, which is built outside this tree, and what is taken from it goes out to Darwin.
 */
static unsigned
bss_ssid_length(const struct hakios_sta_bss *bss)
{
	return bss->ssid_length <= sizeof(bss->ssid) ? bss->ssid_length : sizeof(bss->ssid);
}

static unsigned
bss_elements_length(const struct hakios_sta_bss *bss)
{
	return bss->elements_length <= sizeof(bss->elements) ? bss->elements_length : sizeof(bss->elements);
}

static bool
element_owe_transition(const uint8_t *element)
{
	return element[0] == 221 && element[1] >= 4 && element[2] == 0x50 && element[3] == 0x6f && element[4] == 0x9a &&
	       element[5] == 0x1c;
}

static unsigned
bss_given_elements(const struct hakios_sta_bss *bss, uint8_t *out)
{
	unsigned elements = bss_elements_length(bss), length = 0, at = 0;

	for (; at + 2 <= elements && at + 2 + bss->elements[at + 1] <= elements; at += 2 + bss->elements[at + 1]) {
		if (!element_owe_transition(bss->elements + at)) {
			memcpy(out + length, bss->elements + at, 2 + bss->elements[at + 1]);
			length += 2 + bss->elements[at + 1];
		}
	}
	memcpy(out + length, bss->elements + at, elements - at);
	return length + elements - at;
}

static bool
bss_owe_only(const struct hakios_sta_bss *bss)
{
	unsigned elements = bss_elements_length(bss);

	for (unsigned at = 0; at + 2 <= elements && at + 2 + bss->elements[at + 1] <= elements;
	    at += 2 + bss->elements[at + 1]) {
		const uint8_t *rsn = bss->elements + at;
		unsigned end = 2u + rsn[1], next = 8, akms;

		if (rsn[0] != 48 || next + 2 > end) {
			continue;
		}
		next += 2 + 4u * (rsn[next] | (unsigned)rsn[next + 1] << 8);
		if (next + 2 > end) {
			return false;
		}
		akms = rsn[next] | (unsigned)rsn[next + 1] << 8;
		next += 2;
		if (akms == 0 || next + 4u * akms > end) {
			return false;
		}
		for (unsigned i = 0; i < akms; i++, next += 4) {
			if (rsn[next] != 0x00 || rsn[next + 1] != 0x0f || rsn[next + 2] != 0xac || rsn[next + 3] != 18) {
				return false;
			}
		}
		return true;
	}
	return false;
}

static int16_t
bss_snr(int16_t rssi)
{
	return rssi > DEFAULT_NOISE_DBM ? (int16_t)(rssi - DEFAULT_NOISE_DBM) : 0;
}

static uint32_t
bss_phy_mode(const struct hakios_sta_bss *bss)
{
	unsigned elements = bss_elements_length(bss);
	bool has_ht = false, has_vht = false;

	for (unsigned at = 0; at + 2 <= elements && at + 2 + bss->elements[at + 1] <= elements;
	    at += 2 + bss->elements[at + 1]) {
		if (bss->elements[at] == 191) {
			has_vht = true;
		} else if (bss->elements[at] == 45) {
			has_ht = true;
		}
	}
	if (has_vht) {
		return PHY_MODE_11AC;
	}
	if (has_ht) {
		return PHY_MODE_11N;
	}
	return bss->frequency >= 5000 ? PHY_MODE_11A : PHY_MODE_11G;
}

static uint32_t
bss_mcs_index(const struct hakios_sta_bss *bss)
{
	uint32_t phy = bss_phy_mode(bss);

	return phy == PHY_MODE_11AC ? 9u : phy == PHY_MODE_11N ? 7u : 0u;
}

static uint32_t
bss_rate_mbps(const struct hakios_sta_bss *bss)
{
	unsigned elements = bss_elements_length(bss);
	uint32_t best = 0;
	bool has_ht = false, has_vht = false;

	for (unsigned at = 0; at + 2 <= elements && at + 2 + bss->elements[at + 1] <= elements;
	    at += 2 + bss->elements[at + 1]) {
		if (bss->elements[at] == 191) {
			has_vht = true;
		} else if (bss->elements[at] == 45) {
			has_ht = true;
		} else if (bss->elements[at] == 1 || bss->elements[at] == 50) {
			for (unsigned i = 0; i < bss->elements[at + 1]; i++) {
				uint32_t rate = (bss->elements[at + 2 + i] & 0x7fu) / 2u;

				if (rate <= 54u && rate > best) {
					best = rate;
				}
			}
		}
	}
	if (has_vht) {
		return 433u;
	}
	if (has_ht) {
		return 144u;
	}
	return best != 0 ? best : 54u;
}

/* At most as many bytes as it has room for. */
static int
give(const struct apple80211req *request, const void *data, size_t length)
{
	return request->req_data == USER_ADDR_NULL ? 0 : copyout(data, request->req_data, length < request->req_len ? length :
	       request->req_len);
}

/*
 * iPadOS 27's 2280-byte record goes on past the elements: when the network was last heard, in nanoseconds of the
 * continuous clock. CoreWiFi takes a result's age from it (not from age_ms), and auto-join drops what is over 10 s old.
 */
enum { SCAN_RESULT_HEARD_AT = 0x8d0, JOIN_RSSI_THRESHOLD = -80 };

static int
give_heard_at(const struct apple80211req *request, uint32_t age_ms)
{
	uint64_t now, age = (uint64_t)age_ms * NSEC_PER_MSEC;

	if (request->req_data == USER_ADDR_NULL || request->req_len < SCAN_RESULT_HEARD_AT + sizeof(now)) {
		return 0;
	}
	absolutetime_to_nanoseconds(mach_continuous_time(), &now);
	now = now > age ? now - age : 1;
	return copyout(&now, request->req_data + SCAN_RESULT_HEARD_AT, sizeof(now));
}

/* An access point in the form a scan's result has; the caller has said how much room for elements there is. */
static int
give_network(const struct apple80211req *request, const struct hakios_sta_bss *bss)
{
	struct apple80211_scan_result *result = kalloc_data(sizeof(*result), Z_WAITOK | Z_ZERO);
	unsigned room = sizeof(result->elements), elements = bss_elements_length(bss), given;
	uint8_t *kept = kalloc_data(HAKIOS_STA_ELEMENTS_MOST, Z_WAITOK);
	int error;

	if (result == NULL || kept == NULL) {
		if (result != NULL) {
			kfree_data(result, sizeof(*result));
		}
		if (kept != NULL) {
			kfree_data(kept, HAKIOS_STA_ELEMENTS_MOST);
		}
		return ENOMEM;
	}
	given = bss_given_elements(bss, kept);
	if (request->req_len >= sizeof(*result) && copyin(request->req_data, result, offsetof(struct apple80211_scan_result,
	    elements)) == 0 && result->elements_length < room) {
		room = result->elements_length;
	}
	bzero(result, sizeof(*result));
	result->version = 1;
	channel_fill(&result->channel, bss->frequency, bss_channel_flags(bss->frequency));
	result->noise_known = 1;
	result->noise = DEFAULT_NOISE_DBM;
	result->snr = bss_snr(bss->rssi);
	result->rssi = bss->rssi;
	result->beacon_interval = bss->beacon_interval;
	result->capability = bss->capability;
	memcpy(result->bssid, bss->bssid, sizeof(result->bssid));
	result->ssid_length = (uint8_t)bss_ssid_length(bss);
	memcpy(result->ssid, bss->ssid, result->ssid_length);
	result->age_ms = bss->age_ms;
	result->elements_length = (uint16_t)(given <= room ? given : 0);
	memcpy(result->elements, kept, result->elements_length);
	kfree_data(kept, HAKIOS_STA_ELEMENTS_MOST);

	for (unsigned at = 0; at + 2 <= elements && at + 2 + bss->elements[at + 1] <= elements;
	    at += 2 + bss->elements[at + 1]) {
		for (unsigned i = 0; (bss->elements[at] == 1 || bss->elements[at] == 50) && i < bss->elements[at + 1]; i++) {
			unsigned rate = (bss->elements[at + 2 + i] & 0x7f) / 2;

			if (rate != 0 && rate <= 54 && result->rate_count < 15) {
				result->rates[result->rate_count++] = rate;
			}
		}
	}
	error = give(request, result, sizeof(*result));
	if (error == 0) {
		error = give_heard_at(request, bss->age_ms);
	}
	if (request->req_type == 103) {
		bool trace;

		lck_mtx_lock(&apple80211_lock);
		trace = current_network_trace != 0;
		if (trace) {
			current_network_trace--;
		}
		lck_mtx_unlock(&apple80211_lock);
		if (trace) {
			hakios_wifi_tell("apple80211: CURRENT_NETWORK version %u, buffer %u, reply %zu, elements %u/%u (capacity %u), error %d\n",
			    result->version, request->req_len, sizeof(*result), result->elements_length, elements, room, error);
		}
	}
	kfree_data(result, sizeof(*result));
	return error;
}

/* ---- get ---------------------------------------------------------------------------------------------- */

static int
get(struct apple80211req *request)
{
	struct hakios_sta_state *state;
	int error = 0;

	switch (request->req_type) {
	case 43:
	case 44: {
		static const char name[256] = "hakios: WCN3990 WLAN";

		return give(request, name, sizeof(name));
	}
	case 12: {
		uint8_t bits[13] = { 0 };
		static const uint8_t has[] = { 2, 3, 6, 9, 10, 14, 17, 19 };

		for (unsigned i = 0; i < sizeof(has); i++) {
			bits[has[i] / 8] |= (uint8_t)(1u << (has[i] % 8));
		}
		return give(request, bits, sizeof(bits));
	}
	case 5:
	case 6:
	case 28:
	case 96:
		request->req_val = 0;
		return 0;
	case 7: {
		struct {
			uint32_t version, unit;
			int32_t power;
		} answer = { .version = 1, .unit = 0, .power = 20 };

		return give(request, &answer, sizeof(answer));
	}
	case 19: {
		struct {
			uint32_t version, radios, state[4];
		} answer = { .version = 1, .radios = 1, .state = { hakios_sta_powered() } };

		return give(request, &answer, sizeof(answer));
	}
	case 51: {
		char cc[3];

		lck_mtx_lock(&apple80211_lock);
		memcpy(cc, country_code, sizeof(cc));
		lck_mtx_unlock(&apple80211_lock);
		return give(request, cc, sizeof(cc));
	}
	case 106: {
		struct {
			uint32_t version;
			int32_t min, max, threshold;
		} answer = { .version = 1, .min = -100, .max = 0, .threshold = JOIN_RSSI_THRESHOLD };

		return give(request, &answer, sizeof(answer));
	}
	case 15:
		request->req_val = 1;
		return 0;
	case 27:
	case 254: {
		struct apple80211_channels *answer;
		struct hakios_sta_channel channels[96];
		unsigned count = hakios_sta_channels(channels, 96);

		if (count == 0 || (answer = kalloc_data(sizeof(*answer), Z_WAITOK | Z_ZERO)) == NULL) {
			return count == 0 ? ENXIO : ENOMEM;
		}
		answer->version = 1;
		answer->count = count;
		for (unsigned i = 0; i < count; i++) {
			channel_fill(&answer->channels[i], channels[i].frequency, channels[i].flags);
		}
		error = give(request, answer, sizeof(*answer));
		kfree_data(answer, sizeof(*answer));
		return error;
	}
	case 207: {
		struct apple80211_channels_info *answer;
		struct hakios_sta_channel channels[96];
		unsigned count = hakios_sta_channels(channels, 96);

		if (count == 0 || (answer = kalloc_data(sizeof(*answer), Z_WAITOK | Z_ZERO)) == NULL) {
			return count == 0 ? ENXIO : ENOMEM;
		}
		answer->count = (uint16_t)count;
		for (unsigned i = 0; i < count; i++) {
			struct apple80211_channel channel;

			channel_fill(&channel, channels[i].frequency, channels[i].flags);
			answer->number[i] = (uint8_t)channel.channel;
			answer->dfs[i] = (channels[i].flags & HAKIOS_STA_CHANNEL_RADAR) != 0;
			answer->passive[i] = (channels[i].flags & HAKIOS_STA_CHANNEL_PASSIVE) != 0;
			answer->flags[i] = channel.flags;
		}
		error = give(request, answer, sizeof(*answer));
		kfree_data(answer, sizeof(*answer));
		return error;
	}
	case 21:
		lck_mtx_lock(&apple80211_lock);
		request->req_val = (int32_t)join_result;
		lck_mtx_unlock(&apple80211_lock);
		return 0;
	case 11: {
		struct hakios_sta_bss *bss = kalloc_data(sizeof(*bss), Z_WAITOK);
		unsigned index;
		bool there;

		if (bss == NULL) {
			return ENOMEM;
		}
		do {
			lck_mtx_lock(&apple80211_lock);
			index = result_next++;
			lck_mtx_unlock(&apple80211_lock);
			there = hakios_sta_heard(index, bss);
		} while (there && bss_owe_only(bss));
		error = there ? give_network(request, bss) : EIO;
		kfree_data(bss, sizeof(*bss));
		return error;
	}
	default:
		break;
	}

	if ((state = kalloc_data(sizeof(*state), Z_WAITOK)) == NULL) {
		return ENOMEM;
	}
	hakios_sta_state(state);
	switch (request->req_type) {
	case 13: {
		struct {
			uint32_t version, state;
		} answer = { .version = 1,
			     .state = state->phase == HAKIOS_STA_JOINED ? 4 : state->phase == HAKIOS_STA_JOINING ? 2 :
			     state->phase == HAKIOS_STA_SCANNING ? 1 : 0 };

		request->req_val = (int32_t)answer.state;
		error = give(request, &answer, sizeof(answer));
		static unsigned logged;
		if (request->req_len >= sizeof(answer) && __atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 4) {
			hakios_wifi_tell("apple80211: versioned STATE version=%u phase=%u error=%d\n", answer.version, answer.state, error);
		}
		break;
	}
	case 1:
		if (state->phase != HAKIOS_STA_JOINED) {
			error = ENXIO;
		} else if ((error = give(request, state->bss.ssid, bss_ssid_length(&state->bss))) == 0) {
			request->req_len = bss_ssid_length(&state->bss);
		}
		break;
	case 9:
		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, state->bss.bssid, 6);
		break;
	case 4: {
		struct {
			uint32_t version;
			struct apple80211_channel channel;
		} answer = { .version = 1 };

		if (state->phase != HAKIOS_STA_JOINED) {
			error = ENXIO;
		} else {
			channel_fill(&answer.channel, state->bss.frequency, bss_channel_flags(state->bss.frequency));
			error = give(request, &answer, sizeof(answer));
		}
		break;
	}
	case 16: {
		struct {
			uint32_t version, radios, unit;
			int32_t each[4], all, each_ext[4], all_ext;
		} answer = { .version = 1, .radios = 1, .each = { state->bss.rssi }, .all = state->bss.rssi,
			     .each_ext = { state->bss.rssi }, .all_ext = state->bss.rssi };

		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, &answer, sizeof(answer));
		break;
	}
	case 17: {
		struct {
			uint32_t version, radios, unit;
			int32_t each[4], all, each_ext[4], all_ext;
		} answer = { .version = 1, .radios = 1, .each = { DEFAULT_NOISE_DBM }, .all = DEFAULT_NOISE_DBM,
			     .each_ext = { DEFAULT_NOISE_DBM }, .all_ext = DEFAULT_NOISE_DBM };

		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, &answer, sizeof(answer));
		break;
	}
	case 8: {
		struct {
			uint32_t version, radios;
			uint32_t rate[4];
		} answer = { .version = 1, .radios = 1,
			     .rate = { state->phase == HAKIOS_STA_JOINED ? bss_rate_mbps(&state->bss) : 0 } };

		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, &answer, sizeof(answer));
		break;
	}
	case 32: {
		struct {
			uint32_t version;
			uint16_t count, unused;
			struct {
				uint32_t version, rate, flags;
			} rates[15];
		} answer = { .version = 1 };

		if (state->phase != HAKIOS_STA_JOINED) {
			error = ENXIO;
		} else {
			unsigned elements = bss_elements_length(&state->bss);

			for (unsigned at = 0; at + 2 <= elements && at + 2 + state->bss.elements[at + 1] <= elements;
			    at += 2 + state->bss.elements[at + 1]) {
				for (unsigned i = 0; (state->bss.elements[at] == 1 || state->bss.elements[at] == 50) &&
				    i < state->bss.elements[at + 1]; i++) {
					uint8_t raw = state->bss.elements[at + 2 + i];
					uint32_t rate = (raw & 0x7fu) / 2u;

					if (rate != 0 && rate <= 54u && answer.count < 15) {
						answer.rates[answer.count].version = 1;
						answer.rates[answer.count].rate = rate;
						answer.rates[answer.count].flags = (raw & 0x80u) != 0 ? 1u : 0u;
						answer.count++;
					}
				}
			}
			error = give(request, &answer, sizeof(answer));
		}
		break;
	}
	case 57: {
		struct {
			uint32_t version, index;
		} answer = { .version = 1, .index = state->phase == HAKIOS_STA_JOINED ? bss_mcs_index(&state->bss) : 0 };

		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, &answer, sizeof(answer));
		break;
	}
	case 66: {
		struct {
			uint32_t version;
			uint8_t map[16];
		} answer = { .version = 1, .map = { 0xff, 0xff } };

		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, &answer, sizeof(answer));
		break;
	}
	case 14: {
		struct {
			uint32_t version, phy_mode, active_phy_mode;
		} answer = { .version = 1, .phy_mode = PHY_MODE_SUPPORTED,
			     .active_phy_mode = state->phase == HAKIOS_STA_JOINED ? bss_phy_mode(&state->bss) : 0 };

		error = give(request, &answer, sizeof(answer));
		break;
	}
	case 50: {
		static unsigned logged;

		error = state->phase == HAKIOS_STA_JOINED ? 0 : ENXIO;
		if (error == 0) {
			request->req_val = 0;
		}
		if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 8) {
			hakios_wifi_tell("apple80211: ASSOCIATION_STATUS joined=%u error=%d\n", error == 0, error);
		}
		break;
	}
	case 103:
		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give_network(request, &state->bss);
		break;
	case 2: {
		struct {
			uint32_t version, lower, upper, extended;
		} answer = { .version = 1, .lower = 1,
			     .upper = state->security == HAKIOS_STA_WPA2_PSK ? AUTH_UPPER_WPA2_PSK :
			     state->security == HAKIOS_STA_WPA2_8021X ? (state->akm == 5 ? AUTH_UPPER_SHA256_8021X : AUTH_UPPER_WPA2) : 0 };

		error = state->phase != HAKIOS_STA_JOINED ? ENXIO : give(request, &answer, sizeof(answer));
		break;
	}
	default:
		error = EOPNOTSUPP;
		break;
	}
	kfree_data(state, sizeof(*state));
	return error;
}

/* ---- set ---------------------------------------------------------------------------------------------- */

static int
set_scan(const struct apple80211req *request, char *said, size_t said_size)
{
	struct apple80211_scan_request *asked;
	struct hakios_sta_scan *what;
	unsigned unknown = 0;
	int error = 0;

	if (request->req_len < sizeof(*asked)) {
		return EINVAL;
	}
	if (!hakios_sta_present()) {
		return EBUSY;
	}
	asked = kalloc_data(sizeof(*asked), Z_WAITOK);
	what = kalloc_data(sizeof(*what), Z_WAITOK | Z_ZERO);
	if (asked == NULL || what == NULL || (error = copyin(request->req_data, asked, sizeof(*asked))) != 0) {
		error = asked == NULL || what == NULL ? ENOMEM : error;
		goto out;
	}
	if (asked->ssid_length <= sizeof(what->ssid)) {
		what->ssid_length = (uint8_t)asked->ssid_length;
		memcpy(what->ssid, asked->ssid, asked->ssid_length);
	}
	what->passive = asked->scan_type == 2;
	what->dwell_ms = asked->dwell_ms;

	for (unsigned i = 0; i < asked->channel_count && i < 400 && asked->channel_count <= 64; i++) {
		unsigned frequency = channel_frequency(&asked->channels[i]);

		if (frequency != 0) {
			what->frequencies[what->frequency_count++] = (uint16_t)frequency;
		} else {
			unknown++;
		}
	}
	snprintf(said, said_size, " (a scan: type %u, %u channels of which %u are not the radio's, %u ms on each, a name of %u bytes, "
	    "%u more names, flags %#llx)", asked->scan_type, asked->channel_count, unknown, asked->dwell_ms, asked->ssid_length,
	    asked->name_count, (unsigned long long)asked->flags);
	if (asked->channel_count != 0 && asked->channel_count <= 64 && what->frequency_count == 0) {
		error = EINVAL;
	} else {
		lck_mtx_lock(&apple80211_lock);
		result_next = 0;
		lck_mtx_unlock(&apple80211_lock);
		error = hakios_sta_ask_scan(what);
	}
out:
	if (asked != NULL) {
		kfree_data(asked, sizeof(*asked));
	}
	if (what != NULL) {
		kfree_data(what, sizeof(*what));
	}
	return error;
}

static int
set_join(const struct apple80211req *request, char *said, size_t said_size)
{
	union {
		struct apple80211_assoc legacy;
		struct apple80211_assoc27 recent;
	} *asked;
	struct hakios_sta_join *what;
	int error = 0;

	if (request->req_len < offsetof(struct apple80211_assoc, rest)) {
		return EINVAL;
	}
	asked = kalloc_data(sizeof(*asked), Z_WAITOK | Z_ZERO);
	what = kalloc_data(sizeof(*what), Z_WAITOK | Z_ZERO);
	bool ios27 = request->req_len >= APPLE80211_ASSOC27_SIZE;
	size_t prefix_size = ios27 ? sizeof(asked->recent) : offsetof(struct apple80211_assoc, rest);
	if (asked == NULL || what == NULL || (error = copyin(request->req_data, asked, prefix_size)) != 0) {
		error = asked == NULL || what == NULL ? ENOMEM : error;
		goto out;
	}
	uint32_t ssid_length = ios27 ? asked->recent.ssid_length : asked->legacy.ssid_length;
	uint32_t auth_lower = ios27 ? asked->recent.auth_lower : asked->legacy.auth_lower;
	uint32_t auth_upper = ios27 ? asked->recent.auth_upper : asked->legacy.auth_upper;
	uint32_t key_length = ios27 ? asked->recent.key_length : asked->legacy.key_length;
	uint32_t key_cipher = ios27 ? asked->recent.key_cipher : asked->legacy.key_cipher;
	const uint8_t *ssid = ios27 ? asked->recent.ssid : asked->legacy.ssid;
	const uint8_t *bssid = ios27 ? asked->recent.bssid : asked->legacy.bssid;
	const uint8_t *key = ios27 ? asked->recent.key : asked->legacy.key;

	snprintf(said, said_size, " (a join: a name of %u bytes, %s access point, authentication %#x/%#x, a key of %u bytes of kind %u)",
	    ssid_length, bssid[0] | bssid[1] | bssid[2] | bssid[3] | bssid[4] | bssid[5] ? "a given" : "any",
	    auth_lower, auth_upper, key_length, key_cipher);
	if (ssid_length == 0 || ssid_length > sizeof(what->ssid)) {
		error = EINVAL;
		goto out;
	}
	what->ssid_length = (uint8_t)ssid_length;
	memcpy(what->ssid, ssid, ssid_length);
	memcpy(what->bssid, bssid, sizeof(what->bssid));
	if (key_length == 0 && (auth_upper & AUTH_UPPER_ENTERPRISE) != 0) {
		what->security = HAKIOS_STA_WPA2_8021X;
		hakios_wifi_tell("apple80211: 802.1X join asked (authentication %#x/%#x): EAP is eapolclient's, the PMK comes later\n",
		    auth_lower, auth_upper);
	} else if (key_length == 0) {
		what->security = HAKIOS_STA_OPEN;
	} else if (key_cipher == CIPHER_PASSPHRASE && key_length >= 8 && key_length <= 63) {
		what->security = HAKIOS_STA_WPA2_PSK;
		what->passphrase_length = (uint8_t)key_length;
		memcpy(what->passphrase, key, key_length);
	} else if ((key_cipher == CIPHER_PMK || key_cipher == CIPHER_PMKSA) && key_length == sizeof(what->pmk)) {
		what->security = HAKIOS_STA_WPA2_PSK;
		memcpy(what->pmk, key, sizeof(what->pmk));
	} else {
		error = EINVAL;
		goto out;
	}
	lck_mtx_lock(&apple80211_lock);
	join_result = 0;
	lck_mtx_unlock(&apple80211_lock);
	error = what->security == HAKIOS_STA_WPA2_8021X ? hakios_sta_ask_join(what) : hakios_sta_ask_join_standing(what);
out:
	if (asked != NULL) {
		memset_s(asked, sizeof(*asked), 0, sizeof(*asked));
		kfree_data(asked, sizeof(*asked));
	}
	if (what != NULL) {
		memset_s(what, sizeof(*what), 0, sizeof(*what));
		kfree_data(what, sizeof(*what));
	}
	return error;
}

static int
set_key(const struct apple80211req *request, char *said, size_t said_size)
{
	struct apple80211_key asked;
	uint8_t pmk[32];
	char who[32] = "?";
	int error;

	if (request->req_len < sizeof(asked)) {
		return EINVAL;
	}
	if ((error = copyin(request->req_data, &asked, sizeof(asked))) != 0) {
		return error;
	}
	bool for_bss = asked.bssid[0] | asked.bssid[1] | asked.bssid[2] | asked.bssid[3] | asked.bssid[4] | asked.bssid[5];
	snprintf(said, said_size, " (a key: kind %u, %u bytes, %s access point)", asked.cipher, asked.length,
	    for_bss ? "a given" : "any");
	if (asked.cipher != CIPHER_PMK && asked.cipher != CIPHER_PMKSA && asked.cipher != CIPHER_MSK) {
		error = EOPNOTSUPP;
	} else if (asked.length == 0) {
		error = 0;
	} else if (asked.length != 32 && asked.length != 64) {
		error = EINVAL;
	} else {
		memcpy(pmk, asked.key, sizeof(pmk));
		error = hakios_sta_ask_pmk(pmk);
		memset_s(pmk, sizeof(pmk), 0, sizeof(pmk));
		proc_selfname(who, sizeof(who));
		hakios_wifi_tell("apple80211: 802.1X master key from %s (kind %u, %u bytes): PMK handed to the station (%d)\n",
		    who, asked.cipher, asked.length, error);
	}
	memset_s(&asked, sizeof(asked), 0, sizeof(asked));
	return error;
}

static void join_refused(int error);

static int
set(const struct apple80211req *request, char *said, size_t said_size)
{
	switch (request->req_type) {
	case 20: {
		int error = set_join(request, said, said_size);

		if (error != 0) {
			join_refused(error);
		}
		return error;
	}
	case 3:
		return set_key(request, said, said_size);
	case 22:
		return hakios_sta_ask_leave();
	case 19: {
		struct {
			uint32_t version, radios, state[4];
		} asked;
		int error;

		if (request->req_len < sizeof(asked) || (error = copyin(request->req_data, &asked, sizeof(asked))) != 0) {
			return request->req_len < sizeof(asked) ? EINVAL : error;
		}
		static unsigned logged;
		if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 16) {
			hakios_wifi_tell("apple80211: SET POWER version=%u radios=%u state=%u bytes=%u\n",
			    asked.version, asked.radios, asked.state[0], request->req_len);
		}
		snprintf(said, said_size, " (power: %s)", asked.state[0] ? "on" : "off");
		return hakios_sta_ask_power(asked.state[0] != 0);
	}
	case 10:
		return set_scan(request, said, said_size);
	case 51: {
		struct {
			uint32_t version;
			char cc[4];
		} asked = { 0 };
		char raw[3] = { 0 };
		const char *src;
		int error;

		if (request->req_len >= sizeof(asked)) {
			if ((error = copyin(request->req_data, &asked, sizeof(asked))) != 0) {
				return error;
			}
			src = asked.cc;
		} else if (request->req_len >= 2) {
			if ((error = copyin(request->req_data, raw,
			    request->req_len < sizeof(raw) ? request->req_len : sizeof(raw))) != 0) {
				return error;
			}
			src = raw;
		} else {
			return EINVAL;
		}
		if (!country_char(src[0]) || !country_char(src[1])) {
			return EINVAL;
		}
		lck_mtx_lock(&apple80211_lock);
		country_code[0] = src[0];
		country_code[1] = src[1];
		country_code[2] = '\0';
		lck_mtx_unlock(&apple80211_lock);
		snprintf(said, said_size, " (country: %c%c)", src[0], src[1]);
		return 0;
	}
	default:
		return EOPNOTSUPP;
	}
}

/* ---- events -------------------------------------------------------------------------------------------- */

static int
post(uint32_t code, const void *data, uint32_t length)
{
	struct kev_msg message = { .vendor_code = KEV_VENDOR_APPLE, .kev_class = KEV_IEEE80211_CLASS, .kev_subclass = 1,
		                   .event_code = code };
	char name[16];

	memcpy(name, interface_name, sizeof(name));
	message.dv[0].data_length = sizeof(name);
	message.dv[0].data_ptr = name;
	if (length != 0) {
		message.dv[1].data_length = length;
		message.dv[1].data_ptr = __DECONST(void *, data);
	}
	int error = kev_post_msg(&message);

	if (code == EVENT_ASSOC_DONE || code == EVENT_LINK_CHANGED || code == EVENT_RSN_HANDSHAKE_DONE) {
		hakios_wifi_tell("apple80211: event %u, payload %u bytes, post error %d\n", code, length, error);
	}
	return error;
}

static void
join_refused(int error)
{
	static unsigned said;
	struct apple80211_assoc_done done = { .result = error == ETIMEDOUT ? 9 : 2, .result_available = 1 };

	lck_mtx_lock(&apple80211_lock);
	join_result = done.result;
	lck_mtx_unlock(&apple80211_lock);
	if (__atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < 16) {
		hakios_wifi_tell("apple80211: ASSOCIATE refused (%d), association failure %u posted\n", error, done.result);
	}
	post(EVENT_ASSOC_DONE, &done, sizeof(done));
}

static void
post_rssi(const struct hakios_sta_state *state, bool link_up)
{
	static unsigned link_reports, periodic_reports;
	struct apple80211_rssi_changed *signal = kalloc_data(sizeof(*signal), Z_WAITOK | Z_ZERO);
	struct apple80211_channel channel;

	if (signal == NULL) {
		return;
	}
	channel_fill(&channel, state->bss.frequency, bss_channel_flags(state->bss.frequency));
	signal->rssi_known = 1;
	signal->rssi = state->bss.rssi;
	signal->snr_known = 1;
	signal->snr = bss_snr(state->bss.rssi);
	signal->noise_known = 1;
	signal->noise = DEFAULT_NOISE_DBM;
	signal->channel = channel.channel;
	signal->channel_flags = channel.flags;
	int error = post(EVENT_RSSI_CHANGED, signal, sizeof(*signal));
	if (__atomic_fetch_add(link_up ? &link_reports : &periodic_reports, 1, __ATOMIC_RELAXED) < (link_up ? 12u : 4u)) {
		hakios_wifi_tell("apple80211: event %u (RSSI %d dBm, channel %u), payload %zu bytes, post error %d\n",
		    EVENT_RSSI_CHANGED, signal->rssi, signal->channel, sizeof(*signal), error);
	}
	kfree_data(signal, sizeof(*signal));
}

/* What the station side says has happened (drivers/wifi/hakios_sta.c calls this, on its thread or the station's). */
void
hakios_apple80211_event(enum hakios_sta_event event, int status)
{
	static unsigned said;

	if (said < 2000) {
		said++;
		if (event != HAKIOS_STA_SIGNAL) {
			hakios_wifi_tell("apple80211: the station says: %s, %d\n", event == HAKIOS_STA_POWER ? "power" :
			    event == HAKIOS_STA_SCAN_DONE ? "a scan is over" : event == HAKIOS_STA_JOIN_DONE ? "a join is over" :
			    event == HAKIOS_STA_PORT ? "the 802.1X port" : "the link", status);
		}
	}
	switch (event) {
	case HAKIOS_STA_POWER:
		post(EVENT_POWER_CHANGED, NULL, 0);
		break;
	case HAKIOS_STA_SCAN_DONE:
		lck_mtx_lock(&apple80211_lock);
		result_next = 0;
		lck_mtx_unlock(&apple80211_lock);
		post(EVENT_SCAN_DONE, NULL, 0);
		break;
	case HAKIOS_STA_JOIN_DONE: {
		struct apple80211_assoc_done done = {
			.result = status == 0 ? 1 : status == EAUTH ? 21 : status == ETIMEDOUT ? 9 : 2,
			.result_available = 1,
		};

		lck_mtx_lock(&apple80211_lock);
		join_result = done.result;
		current_network_trace = status == 0 ? 8 : 0;
		join_state_trace = 16;
		lck_mtx_unlock(&apple80211_lock);
		post(EVENT_ASSOC_DONE, &done, sizeof(done));
		break;
	}
	case HAKIOS_STA_LINK: {
		static unsigned logged;
		struct apple80211_link_changed link = { .down = status != 1, .involuntary = status != 1 && status != 0,
			                                .reason = status != 1 && status != 0 ? 4 : 0 };

		if (link.down) {
			if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 12) {
				hakios_wifi_tell("apple80211: LINK_CHANGED down=1 reason=%u\n", link.reason);
			}
			post(EVENT_LINK_CHANGED, &link, sizeof(link));
			break;
		}
		struct hakios_sta_state *state = kalloc_data(sizeof(*state), Z_WAITOK | Z_ZERO);
		if (state == NULL) {
			break;
		}
		hakios_sta_state(state);
		if (state->phase != HAKIOS_STA_JOINED) {
			kfree_data(state, sizeof(*state));
			break;
		}
		link.rssi = state->bss.rssi;
		link.noise = DEFAULT_NOISE_DBM;
		link.snr = (uint16_t)bss_snr(state->bss.rssi);
		post(EVENT_SSID_CHANGED, NULL, 0);
		static const uint8_t bssid_changed[BSSID_CHANGED_SIZE];
		post(EVENT_BSSID_CHANGED, bssid_changed, sizeof(bssid_changed));
		if (state->security == HAKIOS_STA_WPA2_PSK) {
			post(EVENT_RSN_HANDSHAKE_DONE, NULL, 0);
		}
		if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 12) {
			hakios_wifi_tell("apple80211: LINK_CHANGED down=0 ssid_len=%u\n", bss_ssid_length(&state->bss));
		}
		post(EVENT_LINK_CHANGED, &link, sizeof(link));
		post_rssi(state, true);
		kfree_data(state, sizeof(*state));
		break;
	}
	case HAKIOS_STA_SIGNAL: {
		struct hakios_sta_state *state = kalloc_data(sizeof(*state), Z_WAITOK | Z_ZERO);

		if (state != NULL) {
			hakios_sta_state(state);
			if (state->phase == HAKIOS_STA_JOINED) {
				post_rssi(state, false);
			}
			kfree_data(state, sizeof(*state));
		}
		break;
	}
	case HAKIOS_STA_PORT:
		hakios_wifi_tell("apple80211: 802.1X port %s (%d)\n", status == 0 ? "authorized" : "stays closed", status);
		if (status == 0) {
			post(EVENT_RSN_HANDSHAKE_DONE, NULL, 0);
		}
		break;
	}
}

/* ---- the requests as they arrive --------------------------------------------------------------------- */

/*
 * How often each kind of request came and how it fared: said when the run ends, because the
 * lines said along the way can be lost with the middle of a long log.
 */
static struct {
	int32_t type;
	bool set;
	unsigned times, answered;
	int last_error;
} kinds[96];
static unsigned kind_count;

static void
note(const struct apple80211req *request, bool is_set, int error)
{
	unsigned i;

	lck_mtx_lock(&apple80211_lock);
	for (i = 0; i < kind_count && !(kinds[i].type == request->req_type && kinds[i].set == is_set); i++) {
	}
	if (i < sizeof(kinds) / sizeof(kinds[0])) {
		if (i == kind_count) {
			kinds[kind_count++] = (typeof(kinds[0])) { .type = request->req_type, .set = is_set };
		}
		kinds[i].times++;
		kinds[i].answered += error == 0;
		kinds[i].last_error = error != 0 ? error : kinds[i].last_error;
	}
	lck_mtx_unlock(&apple80211_lock);
}

void
hakios_apple80211_summary(void)
{
	static bool said;

	if (said) {
		return;
	}
	said = true;
	for (unsigned i = 0; i < kind_count; i++) {
		printf("apple80211: in this run: %s %d (%s) %u times, answered %u times%s", kinds[i].set ? "set" : "get", kinds[i].type,
		    type_name(kinds[i].type), kinds[i].times, kinds[i].answered, kinds[i].last_error == 0 ? "\n" : "");
		if (kinds[i].last_error != 0) {
			printf("; the last refusal: %d%s\n", kinds[i].last_error, kinds[i].last_error == EOPNOTSUPP ? " (not built)" : "");
		}
	}
}

/* An Apple80211 request for the radio's interface, from the process that is running now. */
errno_t
hakios_apple80211_ioctl(u_long command, void *data)
{
	static unsigned said;
	struct apple80211req *request = data;
	char who[32] = "?", what[200] = "";
	bool is_set = command == SIOCSA80211;
	int error;

	if (command != SIOCSA80211 && command != SIOCGA80211) {
		return EOPNOTSUPP;
	}
	if (!hakios_sta_present()) {
		return ENXIO;
	}
	proc_selfname(who, sizeof(who));
	error = is_set ? set(request, what, sizeof(what)) : get(request);
	note(request, is_set, error);
	bool trace = false;
	if (!is_set && strcmp(who, "wifid") == 0) {
		switch (request->req_type) {
		case 1:
		case 2:
		case 9:
		case 13:
		case 50:
			lck_mtx_lock(&apple80211_lock);
			trace = join_state_trace != 0;
			if (trace) {
				join_state_trace--;
			}
			lck_mtx_unlock(&apple80211_lock);
			break;
		}
	}

	static unsigned idle_current_said, routine_said, mlme_said;
	bool skip_idle_current = !is_set && request->req_type == 103 && error == ENXIO &&
	    __atomic_fetch_add(&idle_current_said, 1, __ATOMIC_RELAXED) >= 4;
	bool routine = is_set && error == EOPNOTSUPP;
	bool mlme = is_set && (request->req_type == 20 || request->req_type == 22 || request->req_type == 19);
	bool tell_it;

	if (routine) {
		tell_it = __atomic_fetch_add(&routine_said, 1, __ATOMIC_RELAXED) < 24;
	} else if (mlme) {
		tell_it = __atomic_fetch_add(&mlme_said, 1, __ATOMIC_RELAXED) < 200;
	} else {
		tell_it = !skip_idle_current && said < 400 && (trace || is_set || request->req_type == 21 ||
		    (error != 0 && error != EOPNOTSUPP) || said < 200);
		if (tell_it) {
			said++;
		}
	}
	if (tell_it) {
		if (error == 0 || error == EOPNOTSUPP) {
			hakios_wifi_tell("apple80211: %s %s %d (%s), value %d, %u bytes%s: %s\n", who,
			    is_set ? "sets" : "gets", request->req_type, type_name(request->req_type),
			    request->req_val, request->req_len, what, error == 0 ? "answered" : "REFUSED");
		} else {
			hakios_wifi_tell("apple80211: %s %s %d (%s), value %d, %u bytes%s: error %d\n", who,
			    is_set ? "sets" : "gets", request->req_type, type_name(request->req_type),
			    request->req_val, request->req_len, what, error);
		}
	}
	return error;
}
