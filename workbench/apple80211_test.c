#include "fakekernel.h"
#define KERNEL 1
#include <sys/board/sta.h>

/* ---- the station layer ------------------------------------------------------------------------------- */

static struct hakios_sta_bss heard[4];
static unsigned heard_n;
static struct hakios_sta_state state = { .phase = HAKIOS_STA_IDLE };
static struct hakios_sta_join asked_join;
static struct hakios_sta_scan asked_scan;
static unsigned joins, standing_joins, scans;

static bool station_present = true;
bool hakios_board_has(uint32_t feature __unused) { return false; }
bool hakios_sta_present(void) { return station_present; }
bool hakios_sta_powered(void) { return true; }
static int power_asked = -1;
int hakios_sta_ask_power(bool on) { power_asked = on; return 0; }
int hakios_sta_ask_leave(void) { return 0; }
void hakios_sta_state(struct hakios_sta_state *out) { *out = state; }

bool
hakios_sta_heard(unsigned index, struct hakios_sta_bss *bss)
{
	if (index >= heard_n) {
		return false;
	}
	*bss = heard[index];
	return true;
}

unsigned
hakios_sta_channels(struct hakios_sta_channel *channels, unsigned most)
{
	static const uint16_t frequencies[] = { 2412, 2437, 5180, 5500 };
	unsigned n = 0;

	for (; n < 4 && n < most; n++) {
		channels[n].frequency = frequencies[n];
		channels[n].flags = frequencies[n] == 5500 ? HAKIOS_STA_CHANNEL_RADAR : frequencies[n] == 5180 ? HAKIOS_STA_CHANNEL_PASSIVE : 0;
	}
	return n;
}

int
hakios_sta_ask_join(const struct hakios_sta_join *what)
{
	asked_join = *what;
	joins++;
	return 0;
}

int
hakios_sta_ask_join_standing(const struct hakios_sta_join *what)
{
	asked_join = *what;
	joins++;
	standing_joins++;
	return 0;
}

static uint8_t asked_pmk[32];
static unsigned pmks;
static int pmk_answer;

int
hakios_sta_ask_pmk(const uint8_t pmk[32])
{
	memcpy(asked_pmk, pmk, sizeof(asked_pmk));
	pmks++;
	return pmk_answer;
}

int
hakios_sta_ask_scan(const struct hakios_sta_scan *what)
{
	asked_scan = *what;
	scans++;
	return 0;
}

/* what the driver prints (the kernel's printf: its console, not the loader's log) */
static char printed[1 << 15];

static __printflike(1, 2) int
driver_printf(const char *format, ...)
{
	size_t length = strlen(printed);
	va_list arguments;

	va_start(arguments, format);
	vsnprintf(printed + length, sizeof(printed) - length, format, arguments);
	va_end(arguments);
	return 0;
}

static bool
printed_has(const char *text)
{
	return strstr(printed, text) != NULL;
}

/* (the fake kernel's get and set are the sysctls' helpers; the driver has its own) */
#include <sys/board/input.h>
#include <sys/board/net.h>
static uint8_t event_payload[0x21c];
static uint32_t event_codes[32];
static unsigned event_code_count;
static uint8_t link_payload[32];
static unsigned link_payload_len;
static uint8_t rssi_payload[0x250];
static unsigned rssi_payload_len, rssi_events;

static int
test_post(struct kev_msg *message)
{
	if (event_code_count < sizeof(event_codes) / sizeof(event_codes[0])) {
		event_codes[event_code_count++] = message->event_code;
	}
	if (message->dv[1].data_length == sizeof(event_payload)) {
		memcpy(event_payload, message->dv[1].data_ptr, sizeof(event_payload));
	}
	if (message->event_code == 39) {
		rssi_events++;
		rssi_payload_len = (unsigned)message->dv[1].data_length;
		if (rssi_payload_len == sizeof(rssi_payload)) {
			memcpy(rssi_payload, message->dv[1].data_ptr, sizeof(rssi_payload));
		}
	}
	if (message->event_code == 4 && message->dv[1].data_length <= sizeof(link_payload)) {
		link_payload_len = (unsigned)message->dv[1].data_length;
		memcpy(link_payload, message->dv[1].data_ptr, link_payload_len);
	}
	return kev_post_msg(message);
}

#define kev_post_msg test_post
#define get apple80211_get
#define set apple80211_set
#define hakios_wifi_tell driver_printf
#define printf driver_printf
#include "board/apple80211.c"
#undef get
#undef set
#undef printf
#undef kev_post_msg

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

/* ---- the caller --------------------------------------------------------------------------------------- */

#define FILL 0x5a

static int
request(bool is_set, int32_t type, void *buffer, uint32_t length, struct apple80211req *out)
{
	struct apple80211req request = { .req_if_name = "en0", .req_type = type, .req_len = length,
		                         .req_data = (user_addr_t)(uintptr_t)buffer };
	int error = hakios_apple80211_ioctl(is_set ? SIOCSA80211 : SIOCGA80211, &request);

	if (out != NULL) {
		*out = request;
	}
	return error;
}

/* the bytes from `from` on are as the caller left them */
static bool
untouched(const void *buffer, size_t from, size_t size)
{
	for (size_t i = from; i < size; i++) {
		if (((const uint8_t *)buffer)[i] != FILL) {
			return false;
		}
	}
	return true;
}

/* a network the radio heard, saying more than there is room for when `wild` */
static struct hakios_sta_bss
network(const char *name, bool wild)
{
	struct hakios_sta_bss bss = { .bssid = { 2, 4, 6, 8, 10, 12 }, .frequency = 5180, .rssi = -55, .beacon_interval = 100 };

	bss.ssid_length = (uint8_t)strlen(name);
	memcpy(bss.ssid, name, bss.ssid_length);
	bss.elements[0] = 1;
	bss.elements[1] = 4;
	bss.elements[2] = 0x8c;
	bss.elements[3] = 0x18;
	bss.elements[4] = 0xb0;
	bss.elements[5] = 0xff;
	bss.elements_length = 6;
	if (wild) {
		bss.ssid_length = 0xff;
		bss.elements_length = 0xffff;
	}
	return bss;
}

/* ---- scenarios ---------------------------------------------------------------------------------------- */

/* a scan's networks one a request, as the layout has them, and EIO once they are all given */
static void
scan_results(void)
{
	struct apple80211_scan_result result;

	heard[heard_n++] = network("home", false);
	heard[heard_n++] = network("cafe", false);
	for (unsigned i = 0; i < 2; i++) {
		memset(&result, FILL, sizeof(result));
		result.elements_length = sizeof(result.elements);
		CHECK(request(false, 11, &result, sizeof(result), NULL) == 0, "network %u given", i);
		CHECK(result.ssid_length == 4 && memcmp(result.ssid, i == 0 ? "home" : "cafe", 4) == 0, "network %u's name", i);
		CHECK(result.channel.channel == 36 && (result.channel.flags & CHANNEL_5GHZ), "on channel 36: %u %#x", result.channel.channel,
		    result.channel.flags);
		CHECK(result.rate_count == 3 && result.rates[0] == 6 && result.rates[1] == 12 && result.rates[2] == 24,
		    "the rates it has, the one that is not left out: %u", result.rate_count);
		CHECK(result.elements_length == 6 && result.elements[0] == 1, "the elements as heard: %u", result.elements_length);
		CHECK(result.rssi == -55 && result.bssid[5] == 12, "how strongly and from where");
	}
	CHECK(request(false, 11, &result, sizeof(result), NULL) == EIO, "that was all");
	hakios_apple80211_event(HAKIOS_STA_SCAN_DONE, 0);
	CHECK(fake_events == 1 && fake_last_event.kev_class == KEV_IEEE80211_CLASS && fake_last_event.kev_subclass == 1 &&
	    fake_last_event.event_code == EVENT_SCAN_DONE && fake_last_event.dv[0].data_length == 16,
	    "a scan's end said as Apple80211's event 10: %u events, code %u", fake_events, fake_last_event.event_code);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0 && memcmp(result.ssid, "home", 4) == 0, "from the first again");
}

/* a record that says more than there is room for: the name and the elements held to the layout's room */
static void
radio_says_too_much(void)
{
	struct apple80211_scan_result result;

	heard[heard_n++] = network("x", true);
	memset(&result, FILL, sizeof(result));
	result.elements_length = sizeof(result.elements);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0, "given");
	CHECK(result.ssid_length == 32, "a name of 32 bytes at most: %u", result.ssid_length);
	CHECK(result.elements_length == sizeof(result.elements), "elements as many as there is room for: %u", result.elements_length);
	CHECK(fake_copied_out == sizeof(result), "the layout's length copied out: %zu", fake_copied_out);

	uint8_t name[64];
	struct apple80211req answered;

	state.phase = HAKIOS_STA_JOINED;
	state.bss = heard[0];
	memset(name, FILL, sizeof(name));
	CHECK(request(false, 1, name, sizeof(name), &answered) == 0, "the name given");
	CHECK(answered.req_len == 32 && untouched(name, 32, sizeof(name)), "32 bytes and no more: %u", answered.req_len);
}

/* the caller says how much room it has for elements; what does not fit is not given at all, rather than cut */
static void
caller_room(void)
{
	struct apple80211_scan_result result;

	heard[heard_n++] = network("home", false);
	heard[heard_n++] = network("home", false);
	memset(&result, FILL, sizeof(result));
	result.elements_length = 5;
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0, "given");
	CHECK(result.elements_length == 0, "six bytes of elements do not fit in five: %u", result.elements_length);
	CHECK(result.rate_count == 3, "the rates read all the same: %u", result.rate_count);
	memset(&result, FILL, sizeof(result));
	result.elements_length = 6;
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0 && result.elements_length == 6, "they fit in six: %u",
	    result.elements_length);
}

/* a buffer shorter than the answer: as much as it has room for, and not a byte past it */
static void
short_buffer(void)
{
	static uint8_t buffer[sizeof(struct apple80211_scan_result)];
	struct apple80211req answered;

	heard[heard_n++] = network("home", false);
	memset(buffer, FILL, sizeof(buffer));
	CHECK(request(false, 11, buffer, 100, NULL) == 0, "given");
	CHECK(fake_copied_out == 100 && untouched(buffer, 100, sizeof(buffer)), "100 bytes: %zu", fake_copied_out);
	memset(buffer, FILL, sizeof(buffer));
	CHECK(request(false, 27, buffer, 8, NULL) == 0, "the channels");
	CHECK(fake_copied_out == 8 && untouched(buffer, 8, sizeof(buffer)) && buffer[4] == 4, "8 bytes, saying 4 channels: %zu",
	    fake_copied_out);
	CHECK(request(false, 43, NULL, 256, &answered) == 0, "no buffer at all: nothing copied, no fault");
	CHECK(request(false, 15, NULL, 0, &answered) == 0 && answered.req_val == 1, "the mode, in the value: %d", answered.req_val);
}

/* a join: the name, and the passphrase as typed; lengths that do not fit refused; nothing of either in the log */
static void
join(void)
{
	struct apple80211_assoc assoc;
	struct apple80211req answered;

	memset(&assoc, 0, sizeof(assoc));
	assoc.ssid_length = 4;
	memcpy(assoc.ssid, "home", 4);
	assoc.key_cipher = CIPHER_PASSPHRASE;
	assoc.key_length = 10;
	memcpy(assoc.key, "secretpass", 10);
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0, "asked");
	CHECK(joins == 1 && asked_join.security == HAKIOS_STA_WPA2_PSK && asked_join.passphrase_length == 10 &&
	    memcmp(asked_join.passphrase, "secretpass", 10) == 0 && asked_join.ssid_length == 4, "WPA2 with the passphrase");
	CHECK(!printed_has("secretpass") && !printed_has("home"), "neither the name nor the key in the log: %s", printed);
	CHECK(printed_has("a name of 4 bytes, any access point"), "lengths only: %s", printed);

	union {
		struct apple80211_assoc27 prefix;
		uint8_t bytes[APPLE80211_ASSOC27_SIZE];
	} ios27 = { .prefix = { .auth_upper = 8, .ssid_length = 4,
	                         .ssid = "home", .bssid = { 2, 1, 2, 3, 4, 5 },
	                         .key_version = 1, .key_length = 32, .key_cipher = CIPHER_PMK } };
	memset(ios27.prefix.key, 0xa5, ios27.prefix.key_length);
	CHECK(request(true, 20, &ios27, sizeof(ios27), NULL) == 0 &&
	    asked_join.security == HAKIOS_STA_WPA2_PSK && asked_join.passphrase_length == 0 &&
	    asked_join.ssid_length == 4 && memcmp(asked_join.ssid, "home", 4) == 0 &&
	    memcmp(asked_join.bssid, ios27.prefix.bssid, sizeof(asked_join.bssid)) == 0 &&
	    memcmp(asked_join.pmk, ios27.prefix.key, sizeof(asked_join.pmk)) == 0, "iPadOS 27 identity and PMK layout");
	ios27.prefix.key_length = 65;
	CHECK(request(true, 20, &ios27, sizeof(ios27), NULL) == EINVAL, "oversized iPadOS 27 key");

	assoc.key_length = 7;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == EINVAL, "a passphrase of 7 bytes");
	assoc.key_length = 64;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == EINVAL, "and of 64");
	assoc.key_length = 8;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.passphrase_length == 8, "but of 8");
	assoc.key_length = 63;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.passphrase_length == 63, "and of 63");
	assoc.key_cipher = CIPHER_PMK;
	assoc.key_length = 31;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == EINVAL, "a key that is not 32 bytes");
	assoc.key_cipher = CIPHER_PASSPHRASE;
	assoc.key_length = 10;
	assoc.ssid_length = 33;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == EINVAL, "a name of 33 bytes");
	assoc.ssid_length = 0;
	event_code_count = 0;
	memset(event_payload, 0, sizeof(event_payload));
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == EINVAL, "no name");
	struct apple80211_assoc_done refused;
	memcpy(&refused, event_payload, sizeof(refused));
	CHECK(event_code_count == 1 && event_codes[0] == EVENT_ASSOC_DONE && refused.result == 2 &&
	    refused.result_available == 1, "a refused join is answered with a failed association: %u events, result %u",
	    event_code_count, refused.result);
	CHECK(request(false, 21, NULL, 0, &answered) == 0 && answered.req_val == 2, "and the join result says so");
	assoc.ssid_length = 4;
	CHECK(request(true, 20, &assoc, offsetof(struct apple80211_assoc, rest) - 1, NULL) == EINVAL, "a request cut short");
	assoc.key_cipher = CIPHER_PMK;
	assoc.key_length = 32;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.passphrase_length == 0 &&
	    asked_join.security == HAKIOS_STA_WPA2_PSK, "the key itself");
	assoc.key_cipher = CIPHER_PMKSA;
	assoc.key_length = 32;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.passphrase_length == 0 &&
	    asked_join.security == HAKIOS_STA_WPA2_PSK, "the cached PMKSA key");
	CHECK(joins == 6 && standing_joins == 6, "nothing refused reached the station (six standing): %u/%u", joins, standing_joins);

	static const struct { int status; int32_t result; } outcomes[] = { { 0, 1 }, { EAUTH, 21 }, { ETIMEDOUT, 9 }, { EIO, 2 } };
	for (unsigned i = 0; i < 4; i++) {
		hakios_apple80211_event(HAKIOS_STA_JOIN_DONE, outcomes[i].status);
		CHECK(request(false, 21, NULL, 0, &answered) == 0 && answered.req_val == outcomes[i].result, "%d: %d, not %d",
		    outcomes[i].status, answered.req_val, outcomes[i].result);
		CHECK(fake_last_event.event_code == EVENT_ASSOC_DONE &&
		    fake_last_event.dv[1].data_length == sizeof(event_payload), "event 9 carries the iPadOS 27 report");
		uint32_t result, result_available;

		memcpy(&result, event_payload + 0x214, sizeof(result));
		memcpy(&result_available, event_payload + 0x218, sizeof(result_available));
		CHECK(result_available == 1 && result == (uint32_t)outcomes[i].result,
		    "event reports the final result %d (got %u, valid %u)", outcomes[i].result, result, result_available);
	}
}

/* a scan asked for: the channels named, or every channel when more are named than there is room for */
static void
scan_request(void)
{
	static struct apple80211_scan_request scan;

	memset(&scan, 0, sizeof(scan));
	scan.scan_type = 2;
	scan.channel_count = 2;
	scan.channels[0] = (struct apple80211_channel) { 1, 1, CHANNEL_2GHZ };
	scan.channels[1] = (struct apple80211_channel) { 1, 36, CHANNEL_5GHZ };
	scan.ssid_length = 4;
	memcpy(scan.ssid, "home", 4);
	CHECK(request(true, 10, &scan, sizeof(scan), NULL) == 0, "asked");
	CHECK(asked_scan.passive && asked_scan.frequency_count == 2 && asked_scan.frequencies[0] == 2412 &&
	    asked_scan.frequencies[1] == 5180, "listening, on 2412 and 5180: %u", asked_scan.frequency_count);
	CHECK(asked_scan.ssid_length == 4, "for the network named");

	scan.ssid_length = 33;
	scan.channel_count = 65;
	CHECK(request(true, 10, &scan, sizeof(scan), NULL) == 0, "asked");
	CHECK(asked_scan.frequency_count == 0 && asked_scan.ssid_length == 0, "every channel, for any name: %u",
	    asked_scan.frequency_count);

	scan.channel_count = 1;
	scan.channels[0] = (struct apple80211_channel) { 1, 0, 0 };
	CHECK(request(true, 10, &scan, sizeof(scan), NULL) == EINVAL, "only a channel the radio has not");
	CHECK(request(true, 10, &scan, sizeof(scan) - 1, NULL) == EINVAL, "a request cut short");
	CHECK(scans == 2, "nothing refused reached the station: %u", scans);
}

/* channels by number alone, with no band said: 1 to 14 are 2.4 GHz (14 is 2484 MHz), the rest 5 GHz up to 196; 6 GHz none */
static void
ipados27_scan_buffers(void)
{
	static struct {
		struct apple80211_scan_request request;
		uint8_t tail[5528 - sizeof(struct apple80211_scan_request)];
	} scan;
	static struct {
		struct apple80211_scan_result result;
		uint8_t tail[2280 - sizeof(struct apple80211_scan_result)];
	} response;

	{
		struct {
			uint32_t version;
			int32_t min, max, threshold;
		} bounds = { 0 };

		CHECK(request(false, 106, &bounds, sizeof(bounds), NULL) == 0, "RSSI bounds returned");
		CHECK(bounds.min == -100 && bounds.max == 0 && bounds.threshold == -80,
		    "a network of -80 dBm or better may be joined: %d", bounds.threshold);
	}
	scan.request.scan_type = 2;
	scan.request.channel_count = 2;
	scan.request.channels[0] = (struct apple80211_channel){ 1, 1, CHANNEL_2GHZ };
	scan.request.channels[1] = (struct apple80211_channel){ 1, 36, CHANNEL_5GHZ };
	CHECK(request(true, 10, &scan, sizeof(scan), NULL) == 0, "iPadOS 27 scan request accepted");
	CHECK(asked_scan.frequency_count == 2 && asked_scan.frequencies[0] == 2412 && asked_scan.frequencies[1] == 5180,
	    "iPadOS 27 request exposes both bands to the station");

	heard[0] = network("round9", false);
	heard_n = 1;
	hakios_apple80211_event(HAKIOS_STA_SCAN_DONE, 0);
	memset(response.tail, FILL, sizeof(response.tail));
	response.result.elements_length = 2048;
	CHECK(request(false, 11, &response, sizeof(response), NULL) == 0, "iPadOS 27 scan result returned");
	CHECK(response.result.ssid_length == 6 && memcmp(response.result.ssid, "round9", 6) == 0 &&
	    response.result.channel.channel == 36 && response.result.rssi == -55 && response.result.elements_length == 6,
	    "SSID, channel, RSSI and IEs in the common result prefix");
	{
		const unsigned at = 0x8d0 - sizeof(struct apple80211_scan_result);
		uint64_t heard_at, now = mach_continuous_time();

		memcpy(&heard_at, response.tail + at, sizeof(heard_at));
		CHECK(heard_at <= now && now - heard_at < NSEC_PER_SEC, "a network just heard is dated now: %llu of %llu",
		    (unsigned long long)heard_at, (unsigned long long)now);
		CHECK(untouched(response.tail, 0, at) && untouched(response.tail, at + sizeof(heard_at), sizeof(response.tail)),
		    "bytes around the time preserved");

		heard[0].age_ms = 3000;
		hakios_apple80211_event(HAKIOS_STA_SCAN_DONE, 0);
		response.result.elements_length = 2048;
		CHECK(request(false, 11, &response, sizeof(response), NULL) == 0, "a network from the cache returned");
		memcpy(&heard_at, response.tail + at, sizeof(heard_at));
		now = mach_continuous_time();
		CHECK(now - heard_at >= 3 * NSEC_PER_SEC && now - heard_at < 4 * NSEC_PER_SEC, "a cached network keeps its age");
	}
	CHECK(request(false, 11, &response, sizeof(response), NULL) == EIO, "iPadOS 27 end of results");
}

static void
channels_by_number(void)
{
	static struct apple80211_scan_request scan;
	static const struct { unsigned channel, flags, frequency; } asked[] = {
		{ 14, 0, 2484 }, { 13, 0, 2472 }, { 196, 0, 5980 }, { 197, 0, 0 }, { 36, 0, 5180 }, { 1, 0x2000, 0 }, { 0, 0, 0 },
		{ 14, CHANNEL_5GHZ, 5070 },
	};
	unsigned n = 0;

	memset(&scan, 0, sizeof(scan));
	scan.channel_count = sizeof(asked) / sizeof(asked[0]);
	for (unsigned i = 0; i < scan.channel_count; i++) {
		scan.channels[i] = (struct apple80211_channel) { 1, asked[i].channel, asked[i].flags };
	}
	CHECK(request(true, 10, &scan, sizeof(scan), NULL) == 0, "asked");
	for (unsigned i = 0; i < scan.channel_count; i++) {
		if (asked[i].frequency != 0) {
			CHECK(n < asked_scan.frequency_count && asked_scan.frequencies[n] == asked[i].frequency, "channel %u (%#x): %u MHz",
			    asked[i].channel, asked[i].flags, n < asked_scan.frequency_count ? asked_scan.frequencies[n] : 0);
			n++;
		}
	}
	CHECK(asked_scan.frequency_count == n, "%u of them the radio's: %u", n, asked_scan.frequency_count);
}

/* rates from both of the elements that carry them (1 and 50), wherever they are among the others */
static void
rates_in_two_elements(void)
{
	static const uint8_t elements[] = { 0, 4, 'h', 'o', 'm', 'e', 1, 2, 0x82, 0x84, 3, 1, 6, 50, 2, 0x8c, 0x98 };
	struct hakios_sta_bss bss = network("home", false);
	struct apple80211_scan_result result;

	memcpy(bss.elements, elements, sizeof(elements));
	bss.elements_length = sizeof(elements);
	heard[heard_n++] = bss;
	memset(&result, FILL, sizeof(result));
	result.elements_length = sizeof(result.elements);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0, "given");
	CHECK(result.rate_count == 4 && result.rates[0] == 1 && result.rates[1] == 2 && result.rates[2] == 6 && result.rates[3] == 12,
	    "1, 2, 6 and 12 Mbit/s: %u rates", result.rate_count);
}

/* an element that says it is longer than what is left of them: not read, nor what lies past the elements */
static void
a_cut_off_element(void)
{
	struct hakios_sta_bss bss = network("home", false);
	struct apple80211_scan_result result;

	bss.elements[0] = 1;
	bss.elements[1] = 8;
	bss.elements[2] = 0x82;
	bss.elements[3] = 0x84;
	memset(bss.elements + 4, 0x96, 8);
	bss.elements_length = 4;
	heard[heard_n++] = bss;
	memset(&result, FILL, sizeof(result));
	result.elements_length = sizeof(result.elements);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0, "given");
	CHECK(result.rate_count == 0, "no rates: %u", result.rate_count);
	CHECK(result.elements_length == 4, "the elements given as heard: %u", result.elements_length);
}

/* the radio's power asked for, on and off; the state in Apple80211's numbers; the access point's address once joined */
static void
power_and_state(void)
{
	struct { uint32_t version, radios, state[4]; } power = { 1, 1, { 1 } };
	static const struct { enum hakios_sta_phase phase; int32_t state; } states[] = {
		{ HAKIOS_STA_OFF, 0 }, { HAKIOS_STA_IDLE, 0 }, { HAKIOS_STA_SCANNING, 1 },
		{ HAKIOS_STA_JOINING, 2 }, { HAKIOS_STA_JOINED, 4 },
	};
	struct apple80211req answered;
	uint8_t address[6];

	CHECK(request(true, 19, &power, sizeof(power), NULL) == 0 && power_asked == 1, "on");
	power.state[0] = 0;
	CHECK(request(true, 19, &power, sizeof(power), NULL) == 0 && power_asked == 0, "off");
	power_asked = -1;
	CHECK(request(true, 19, &power, sizeof(power) - 1, NULL) == EINVAL && power_asked == -1, "a request cut short");
	for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) {
		state.phase = states[i].phase;
		CHECK(request(false, 13, NULL, 0, &answered) == 0 && answered.req_val == states[i].state, "phase %u: %d", i,
		    answered.req_val);
		CHECK(request(false, 50, NULL, 0, &answered) ==
		    (states[i].phase == HAKIOS_STA_JOINED ? 0 : ENXIO), "association status phase %u", i);
		if (states[i].phase == HAKIOS_STA_JOINED) {
			CHECK(answered.req_val == 0, "associated scalar status");
		} else {
			uint8_t idle[sizeof(struct apple80211_scan_result)];
			static const int getters[] = { 1, 2, 4, 8, 9, 16, 17, 32, 57, 66, 103 };
			for (unsigned j = 0; j < sizeof(getters) / sizeof(getters[0]); j++) {
				memset(idle, FILL, sizeof(idle));
				CHECK(request(false, getters[j], idle, sizeof(idle), NULL) == ENXIO &&
				    untouched(idle, 0, sizeof(idle)), "idle getter %d phase %u", getters[j], i);
			}
		}
		uint32_t state_data[2] = { FILL, FILL };

		CHECK(request(false, 13, state_data, sizeof(state_data), &answered) == 0 &&
		    state_data[0] == 1 && state_data[1] == (uint32_t)states[i].state &&
		    answered.req_val == states[i].state, "versioned phase %u: %u/%u", i, state_data[0], state_data[1]);
	}
	memcpy(state.bss.bssid, "\x02\x11\x22\x33\x44\x55", 6);
	CHECK(request(false, 9, address, sizeof(address), NULL) == 0 && memcmp(address, state.bss.bssid, 6) == 0, "the address");
	uint32_t auth[4];

	state.security = HAKIOS_STA_OPEN;
	memset(auth, FILL, sizeof(auth));
	CHECK(request(false, 2, auth, sizeof(auth), NULL) == 0 &&
	    auth[0] == 1 && auth[1] == 1 && auth[2] == 0 && auth[3] == 0, "open network has no upper authentication");
	state.security = HAKIOS_STA_WPA2_PSK;
	CHECK(request(false, 2, auth, sizeof(auth), NULL) == 0 &&
	    auth[0] == 1 && auth[1] == 1 && auth[2] == 8 && auth[3] == 0, "WPA2-PSK preserves the upper authentication type");
	state.phase = HAKIOS_STA_JOINING;
	CHECK(request(false, 9, address, sizeof(address), NULL) == ENXIO, "none before it is joined");
	CHECK(request(false, 2, auth, sizeof(auth), NULL) == ENXIO, "no authentication type before join");
}

/* each channel's DFS and passive marks (CHANNELS_INFO, 207): 5500 MHz is radar's, 5180 passive */
static void
channels_marked(void)
{
	static struct apple80211_channels_info info;

	CHECK(request(false, 207, &info, sizeof(info), NULL) == 0 && info.count == 4, "four: %u", info.count);
	CHECK(info.number[0] == 1 && info.number[2] == 36 && info.number[3] == 100, "numbered: %u %u %u", info.number[0],
	    info.number[2], info.number[3]);
	CHECK(!info.dfs[0] && !info.dfs[1] && !info.dfs[2] && info.dfs[3], "DFS on 5500 alone");
	CHECK(!info.passive[0] && !info.passive[1] && info.passive[2] && !info.passive[3], "passive on 5180 alone");
}

/* what is not built is said to be that, and nothing is asked about a network that is not joined */
static void
refusals(void)
{
	uint8_t buffer[64];

	CHECK(hakios_apple80211_ioctl(0xc0206911, buffer) == EOPNOTSUPP, "another ioctl");
	CHECK(request(false, 999, buffer, sizeof(buffer), NULL) == EOPNOTSUPP, "a get not built");
	CHECK(request(true, 999, buffer, sizeof(buffer), NULL) == EOPNOTSUPP, "a set not built");
	CHECK(request(false, 1, buffer, sizeof(buffer), NULL) == ENXIO, "the name of no network");
	CHECK(request(false, 103, buffer, sizeof(buffer), NULL) == ENXIO, "the network, none");
	char line[96];

	hakios_apple80211_summary();
	snprintf(line, sizeof(line), "get 999 (?) 1 times, answered 0 times; the last refusal: %d (not built)", EOPNOTSUPP);
	CHECK(printed_has(line), "said at the end: %s", printed);
}

/* the 802.1X port opened: Apple80211's RSN_HANDSHAKE_DONE (20); kept closed: no event of its own */
static void
port_events(void)
{
	unsigned before = fake_events;

	hakios_apple80211_event(HAKIOS_STA_PORT, 0);
	CHECK(fake_events == before + 1 && fake_last_event.event_code == EVENT_RSN_HANDSHAKE_DONE &&
	    fake_last_event.kev_class == KEV_IEEE80211_CLASS, "event 20: %u", fake_last_event.event_code);
	CHECK(printed_has("802.1X port authorized"), "said: %s", printed);
	hakios_apple80211_event(HAKIOS_STA_PORT, EAUTH);
	CHECK(fake_events == before + 1, "no event for a port that stays closed: %u", fake_events - before);
	CHECK(printed_has("802.1X port stays closed"), "said: %s", printed);
}

/* an 802.1X network: joined without a key, the MSK eapolclient derives handed on as the PMK, its bytes never in the log */
static void
enterprise(void)
{
	struct apple80211_assoc assoc;
	struct apple80211_key key;
	struct apple80211req answered;
	uint8_t raw[148];
	uint32_t auth[4];

	memset(&assoc, 0, sizeof(assoc));
	assoc.ssid_length = 4;
	memcpy(assoc.ssid, "corp", 4);
	assoc.auth_lower = 1;
	assoc.auth_upper = AUTH_UPPER_WPA2;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.security == HAKIOS_STA_WPA2_8021X,
	    "WPA2-Enterprise: %d", asked_join.security);
	CHECK(printed_has("802.1X join asked (authentication 0x1/0x4)"), "said: %s", printed);
	assoc.auth_upper = AUTH_UPPER_SHA256_8021X;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.security == HAKIOS_STA_WPA2_8021X, "SHA256 802.1X");
	CHECK(standing_joins == 0, "802.1X joins are not standing: %u", standing_joins);
	assoc.auth_upper = 0;
	CHECK(request(true, 20, &assoc, sizeof(assoc), NULL) == 0 && asked_join.security == HAKIOS_STA_OPEN, "open stays open");
	CHECK(standing_joins == 1, "open join is standing: %u", standing_joins);

	union {
		struct apple80211_assoc27 prefix;
		uint8_t bytes[APPLE80211_ASSOC27_SIZE];
	} ios27 = { .prefix = { .auth_lower = 1, .auth_upper = 0x800, .ssid_length = 4, .ssid = "corp" } };
	CHECK(request(true, 20, &ios27, sizeof(ios27), NULL) == 0 && asked_join.security == HAKIOS_STA_WPA2_8021X,
	    "iPadOS 27 WPA3-Enterprise layout");

	memset(raw, 0, sizeof(raw));
	memset(&key, 0, sizeof(key));
	key.version = 1;
	key.cipher = CIPHER_MSK;
	key.length = 64;
	for (unsigned i = 0; i < 64; i++) {
		key.key[i] = (uint8_t)(0xc0 + i);
	}
	memcpy(raw, &key, sizeof(key));
	CHECK(request(true, 3, raw, sizeof(raw), NULL) == 0 && pmks == 1, "the MSK taken: %u", pmks);
	CHECK(asked_pmk[0] == 0xc0 && asked_pmk[31] == 0xdf, "the PMK is the MSK's first 32 bytes");
	CHECK(printed_has("master key from") && printed_has("kind 9, 64 bytes") && !printed_has("c0c1"), "said: %s", printed);

	key.cipher = CIPHER_PMKSA;
	memcpy(key.bssid, "\x02\x04\x06\x08\x0a\x0c", 6);
	memcpy(raw, &key, sizeof(key));
	CHECK(request(true, 3, raw, sizeof(raw), NULL) == 0 && pmks == 2, "for a given access point");
	key.length = 0;
	memcpy(raw, &key, sizeof(key));
	CHECK(request(true, 3, raw, sizeof(raw), NULL) == 0 && pmks == 2, "nothing: forgotten, the station not asked");
	key.length = 31;
	memcpy(raw, &key, sizeof(key));
	CHECK(request(true, 3, raw, sizeof(raw), NULL) == EINVAL && pmks == 2, "31 bytes");
	key.length = 13;
	key.cipher = 2;
	memcpy(raw, &key, sizeof(key));
	CHECK(request(true, 3, raw, sizeof(raw), NULL) == EOPNOTSUPP && pmks == 2, "WEP is not built");
	key.cipher = CIPHER_MSK;
	key.length = 64;
	memcpy(raw, &key, sizeof(key));
	CHECK(request(true, 3, raw, sizeof(key) - 1, NULL) == EINVAL && pmks == 2, "a key cut short");
	pmk_answer = ENETDOWN;
	CHECK(request(true, 3, raw, sizeof(raw), &answered) == ENETDOWN && pmks == 3, "the station's refusal passed on");

	state.phase = HAKIOS_STA_JOINED;
	state.security = HAKIOS_STA_WPA2_8021X;
	state.akm = 1;
	CHECK(request(false, 2, auth, sizeof(auth), NULL) == 0 && auth[2] == AUTH_UPPER_WPA2, "WPA2-Enterprise: %#x", auth[2]);
	state.akm = 5;
	CHECK(request(false, 2, auth, sizeof(auth), NULL) == 0 && auth[2] == AUTH_UPPER_SHA256_8021X, "SHA256: %#x", auth[2]);
}

static void
no_station(void)
{
	struct apple80211req request = { .req_type = 19 };
	station_present = false;
	CHECK(hakios_apple80211_ioctl(SIOCSA80211, &request) == ENXIO && power_asked == -1,
	    "power request bypasses the station when absent");
	CHECK(hakios_apple80211_ioctl(SIOCGA80211, &request) == ENXIO,
	    "power query reports that there is no station");
}

static void
link_status_and_metrics(void)
{
	struct { uint32_t version, radios, unit; int32_t each[4], all, each_ext[4], all_ext; } rssi_noise;
	struct { uint32_t version, radios; uint32_t rate[4]; } rate;
	struct { uint32_t version, phy_mode, active_phy_mode; } phy;
	struct { uint32_t version, unit; int32_t power; } txpower;
	struct { uint32_t version, index; } mcs;
	struct { uint32_t version; uint8_t map[16]; } mcs_set;
	struct { uint32_t version; uint16_t count, unused; struct { uint32_t version, rate, flags; } rates[15]; } rate_set;
	uint8_t caps[13];
	struct apple80211_scan_result current;
	struct apple80211_link_changed link;
	struct apple80211req answered;

	memset(caps, FILL, sizeof(caps));
	CHECK(request(false, 12, caps, sizeof(caps), NULL) == 0 &&
	    caps[0] == ((1u << 2) | (1u << 3) | (1u << 6)) && caps[1] == ((1u << 1) | (1u << 2) | (1u << 6)) &&
	    caps[2] == ((1u << 1) | (1u << 3)) && caps[12] == 0, "card capabilities");
	CHECK(request(false, 5, NULL, 0, &answered) == 0 && answered.req_val == 0, "powersave");
	CHECK(request(false, 6, NULL, 0, &answered) == 0 && answered.req_val == 0, "protmode");
	CHECK(request(false, 7, &txpower, sizeof(txpower), NULL) == 0 &&
	    txpower.version == 1 && txpower.unit == 0 && txpower.power == 20, "txpower");
	CHECK(request(false, 28, NULL, 0, &answered) == 0 && answered.req_val == 0, "locale");
	CHECK(request(false, 96, NULL, 0, &answered) == 0 && answered.req_val == 0, "wow enabled");

	state.phase = HAKIOS_STA_IDLE;
	CHECK(request(false, 13, NULL, 0, &answered) == 0 && answered.req_val == 0, "idle state");
	CHECK(request(false, 14, &phy, sizeof(phy), NULL) == 0 &&
	    phy.phy_mode == PHY_MODE_SUPPORTED && phy.active_phy_mode == 0, "idle phy mode");
	CHECK(request(false, 50, NULL, 0, &answered) == ENXIO, "idle assoc status");
	CHECK(request(false, 16, &rssi_noise, sizeof(rssi_noise), NULL) == ENXIO, "idle rssi");
	CHECK(request(false, 17, &rssi_noise, sizeof(rssi_noise), NULL) == ENXIO, "idle noise");
	CHECK(request(false, 8, &rate, sizeof(rate), NULL) == ENXIO, "idle rate");
	CHECK(request(false, 32, &rate_set, sizeof(rate_set), NULL) == ENXIO, "idle rate set");
	CHECK(request(false, 57, &mcs, sizeof(mcs), NULL) == ENXIO, "idle mcs");
	CHECK(request(false, 66, &mcs_set, sizeof(mcs_set), NULL) == ENXIO, "idle mcs index set");

	state.phase = HAKIOS_STA_JOINED;
	state.security = HAKIOS_STA_WPA2_PSK;
	state.bss = network("home", false);
	state.bss.elements[6] = 191;
	state.bss.elements[7] = 12;
	state.bss.elements_length = 20;

	event_code_count = 0;
	link_payload_len = 0;
	hakios_apple80211_event(HAKIOS_STA_JOIN_DONE, 0);
	hakios_apple80211_event(HAKIOS_STA_LINK, 1);
	CHECK(event_code_count == 6 &&
	    event_codes[0] == EVENT_ASSOC_DONE &&
	    event_codes[1] == EVENT_SSID_CHANGED &&
	    event_codes[2] == EVENT_BSSID_CHANGED &&
	    event_codes[3] == EVENT_RSN_HANDSHAKE_DONE &&
	    event_codes[4] == EVENT_LINK_CHANGED &&
	    event_codes[5] == EVENT_RSSI_CHANGED,
	    "WPA2-PSK join events: count=%u", event_code_count);
	CHECK(rssi_payload_len == 0x250, "RSSI event payload size: %u", rssi_payload_len);
	struct apple80211_rssi_changed signal;
	memcpy(&signal, rssi_payload, sizeof(signal));
	CHECK(rssi_payload[0] == 1 && rssi_payload[0xb] == 1 && rssi_payload[0xe] == 1 && rssi_payload[8] == 0 &&
	    rssi_payload[0x12] == 0 && rssi_payload[0x22c] == 0 && rssi_payload[0x1a0] == 0 && rssi_payload[0x18c] == 0 &&
	    rssi_payload[0x1a4] == 0, "RSSI event validity bytes");
	CHECK(signal.rssi == -55 && signal.snr == 40 && signal.noise == DEFAULT_NOISE_DBM && signal.channel == 36 &&
	    (signal.channel_flags & CHANNEL_5GHZ) != 0, "RSSI event: rssi=%d snr=%d noise=%d channel=%u flags=%#x",
	    signal.rssi, signal.snr, signal.noise, signal.channel, signal.channel_flags);

	rssi_events = 0;
	event_code_count = 0;
	state.bss.rssi = -74;
	hakios_apple80211_event(HAKIOS_STA_SIGNAL, 0);
	CHECK(rssi_events == 1 && event_code_count == 1 && event_codes[0] == EVENT_RSSI_CHANGED,
	    "periodic signal while joined: %u events", event_code_count);
	memcpy(&signal, rssi_payload, sizeof(signal));
	CHECK(signal.rssi == -74 && signal.snr == 21 && signal.channel == 36, "updated signal in event 39");
	state.bss.rssi = -55;
	CHECK(link_payload_len == sizeof(link), "link payload size: %u", link_payload_len);
	memcpy(&link, link_payload, sizeof(link));
	CHECK(link.down == 0 && link.rssi == -55 && link.noise == DEFAULT_NOISE_DBM && link.snr == 40,
	    "link metrics: down=%u rssi=%d noise=%d snr=%u", link.down, link.rssi, link.noise, link.snr);

	CHECK(request(false, 13, NULL, 0, &answered) == 0 && answered.req_val == 4, "joined state RUN");
	CHECK(request(false, 50, NULL, 0, &answered) == 0 &&
	    answered.req_val == 0, "joined assoc status");
	CHECK(request(false, 16, &rssi_noise, sizeof(rssi_noise), NULL) == 0 &&
	    rssi_noise.all == -55 && rssi_noise.unit == 0, "joined rssi");
	CHECK(request(false, 17, &rssi_noise, sizeof(rssi_noise), NULL) == 0 &&
	    rssi_noise.all == DEFAULT_NOISE_DBM && rssi_noise.unit == 0, "joined noise");
	CHECK(request(false, 8, &rate, sizeof(rate), NULL) == 0 &&
	    rate.radios == 1 && rate.rate[0] == 433, "VHT rate: %u", rate.rate[0]);
	CHECK(request(false, 32, &rate_set, sizeof(rate_set), NULL) == 0 &&
	    rate_set.version == 1 && rate_set.count == 3 &&
	    rate_set.rates[0].rate == 6 && rate_set.rates[0].flags == 1 &&
	    rate_set.rates[1].rate == 12 && rate_set.rates[1].flags == 0 &&
	    rate_set.rates[2].rate == 24 && rate_set.rates[2].flags == 1, "rate set: %u", rate_set.count);
	CHECK(request(false, 57, &mcs, sizeof(mcs), NULL) == 0 && mcs.version == 1 && mcs.index == 9, "VHT mcs: %u", mcs.index);
	CHECK(request(false, 66, &mcs_set, sizeof(mcs_set), NULL) == 0 &&
	    mcs_set.version == 1 && mcs_set.map[0] == 0xff && mcs_set.map[1] == 0xff, "mcs index set");
	CHECK(request(false, 14, &phy, sizeof(phy), NULL) == 0 &&
	    phy.phy_mode == PHY_MODE_SUPPORTED && phy.active_phy_mode == PHY_MODE_11AC,
	    "VHT phy mode: %#x", phy.active_phy_mode);

	memset(&current, FILL, sizeof(current));
	current.elements_length = sizeof(current.elements);
	CHECK(request(false, 103, &current, sizeof(current), NULL) == 0 &&
	    current.noise_known == 1 && current.noise == DEFAULT_NOISE_DBM &&
	    current.snr == 40 && current.rssi == -55, "CURRENT_NETWORK noise and snr");

	state.bss.elements[6] = 45;
	state.bss.elements[7] = 26;
	state.bss.elements_length = 34;
	CHECK(request(false, 8, &rate, sizeof(rate), NULL) == 0 && rate.rate[0] == 144, "HT rate: %u", rate.rate[0]);
	CHECK(request(false, 14, &phy, sizeof(phy), NULL) == 0 && phy.active_phy_mode == PHY_MODE_11N, "HT phy mode");
	CHECK(request(false, 57, &mcs, sizeof(mcs), NULL) == 0 && mcs.index == 7, "HT mcs: %u", mcs.index);

	state.bss.elements_length = 6;
	CHECK(request(false, 8, &rate, sizeof(rate), NULL) == 0 && rate.rate[0] == 24, "legacy rate: %u", rate.rate[0]);
	CHECK(request(false, 14, &phy, sizeof(phy), NULL) == 0 && phy.active_phy_mode == PHY_MODE_11A, "5G legacy phy mode");
	CHECK(request(false, 57, &mcs, sizeof(mcs), NULL) == 0 && mcs.index == 0, "legacy mcs: %u", mcs.index);

	state.security = HAKIOS_STA_WPA2_8021X;
	event_code_count = 0;
	hakios_apple80211_event(HAKIOS_STA_LINK, 1);
	CHECK(event_code_count == 4 &&
	    event_codes[0] == EVENT_SSID_CHANGED &&
	    event_codes[1] == EVENT_BSSID_CHANGED &&
	    event_codes[2] == EVENT_LINK_CHANGED &&
	    event_codes[3] == EVENT_RSSI_CHANGED,
	    "802.1X link defers RSN_HANDSHAKE_DONE until port event: %u", event_code_count);

	state.security = HAKIOS_STA_OPEN;
	event_code_count = 0;
	hakios_apple80211_event(HAKIOS_STA_LINK, 1);
	CHECK(event_code_count == 4 && event_codes[2] == EVENT_LINK_CHANGED &&
	    event_codes[3] == EVENT_RSSI_CHANGED, "open link omits RSN_HANDSHAKE_DONE");

	state.phase = HAKIOS_STA_IDLE;
	event_code_count = 0;
	hakios_apple80211_event(HAKIOS_STA_LINK, 0);
	memcpy(&link, link_payload, sizeof(link));
	CHECK(event_code_count == 1 && event_codes[0] == EVENT_LINK_CHANGED && link.down == 1 && link.rssi == 0 && link.noise == 0 && link.snr == 0,
	    "link down clears metrics");
	event_code_count = 0;
	hakios_apple80211_event(HAKIOS_STA_LINK, 1);
	CHECK(event_code_count == 0, "stale link-up event suppressed");
	rssi_events = 0;
	hakios_apple80211_event(HAKIOS_STA_SIGNAL, 0);
	CHECK(rssi_events == 0, "no RSSI event when not joined");
}

/* an open network that offers OWE transition: given as plain open, and its OWE-only hidden twin not given */
static void
owe_transition(void)
{
	static const uint8_t open_elements[] = { 1, 2, 0x82, 0x84, 221, 11, 0x50, 0x6f, 0x9a, 0x1c, 2, 4, 6, 8, 10, 13, 0,
		                                 221, 7, 0x00, 0x50, 0xf2, 2, 1, 1, 0 };
	static const uint8_t owe_elements[] = { 1, 1, 0x8c, 48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0,
		                                0x00, 0x0f, 0xac, 18, 0xc0, 0x00, 221, 5, 0x50, 0x6f, 0x9a, 0x1c, 0 };
	static const uint8_t sae_elements[] = { 48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0,
		                                0x00, 0x0f, 0xac, 8, 0xc0, 0x00 };
	struct apple80211_scan_result result;
	struct hakios_sta_bss bss;

	bss = network("cafe", false);
	memcpy(bss.elements, open_elements, sizeof(open_elements));
	bss.elements_length = sizeof(open_elements);
	heard[heard_n++] = bss;
	bss = network("", false);
	bss.capability = 0x10;
	memcpy(bss.elements, owe_elements, sizeof(owe_elements));
	bss.elements_length = sizeof(owe_elements);
	heard[heard_n++] = bss;
	bss = network("sae", false);
	memcpy(bss.elements, sae_elements, sizeof(sae_elements));
	bss.elements_length = sizeof(sae_elements);
	heard[heard_n++] = bss;

	memset(&result, FILL, sizeof(result));
	result.elements_length = sizeof(result.elements);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0 && memcmp(result.ssid, "cafe", 4) == 0, "the open one");
	CHECK(result.elements_length == sizeof(open_elements) - 13 && result.elements[4] == 221 && result.elements[6] == 0x00 &&
	    result.elements[7] == 0x50 && result.elements[8] == 0xf2, "its OWE transition element left out: %u",
	    result.elements_length);
	CHECK(result.rate_count == 2, "its rates: %u", result.rate_count);
	memset(&result, FILL, sizeof(result));
	result.elements_length = sizeof(result.elements);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == 0 && memcmp(result.ssid, "sae", 3) == 0,
	    "the OWE-only network skipped, the SAE one given");
	CHECK(result.elements_length == sizeof(sae_elements), "SAE elements kept: %u", result.elements_length);
	CHECK(request(false, 11, &result, sizeof(result), NULL) == EIO, "that was all");

	state.phase = HAKIOS_STA_JOINED;
	state.bss = heard[0];
	memset(&result, FILL, sizeof(result));
	result.elements_length = sizeof(result.elements);
	CHECK(request(false, 103, &result, sizeof(result), NULL) == 0 && result.elements_length == sizeof(open_elements) - 13,
	    "the current network without it too: %u", result.elements_length);
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } scenarios[] = {
		{ "scan_results", scan_results }, { "radio_says_too_much", radio_says_too_much }, { "caller_room", caller_room },
		{ "short_buffer", short_buffer }, { "join", join }, { "scan_request", scan_request }, { "channels_by_number", channels_by_number },
		{ "ipados27_scan_buffers", ipados27_scan_buffers }, { "rates_in_two_elements", rates_in_two_elements }, { "a_cut_off_element", a_cut_off_element }, { "refusals", refusals },
		{ "power_and_state", power_and_state }, { "no_station", no_station }, { "channels_marked", channels_marked },
		{ "port_events", port_events }, { "enterprise", enterprise },
		{ "link_status_and_metrics", link_status_and_metrics }, { "owe_transition", owe_transition },
	};

	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			if (freopen("/dev/null", "w", stdout) == NULL) {
				return 2;
			}
			scenarios[i].run();
			fprintf(stderr, "%-24s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
