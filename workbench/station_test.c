/*
 * The Wi-Fi station layer (drivers/board/sta.c), run as a host program: what Darwin's Wi-Fi side asks
 * -- power, a scan, a join, a leave -- reaches the radio's driver one thing at a time on the layer's own thread, and
 * what comes of it is said back as events. The radio's driver is built outside this tree; here it is a model that
 * notes every call and answers as a scenario says, and that says more than there is room for.
 *
 *   station_test SCENARIO      one scenario a process: the layer keeps its state in statics
 */
#include <unistd.h>

#include "fakekernel.h"
#define KERNEL 1
#include <sys/board/sta.h>

extern char log_text[];

/* ---- the listener: the events, in order ---------------------------------------------------------------- */

static struct { int event, status; } events[64];
static volatile unsigned events_n;
static pthread_mutex_t events_lock = PTHREAD_MUTEX_INITIALIZER;

void
hakios_apple80211_event(enum hakios_sta_event event, int status)
{
	pthread_mutex_lock(&events_lock);
	if (events_n < 64) {
		events[events_n].event = event;
		events[events_n].status = status;
	}
	events_n++;
	pthread_mutex_unlock(&events_lock);
}

static bool
had(int event, int status)
{
	bool found = false;

	pthread_mutex_lock(&events_lock);
	for (unsigned i = 0; i < events_n && i < 64; i++) {
		found |= events[i].event == event && events[i].status == status;
	}
	pthread_mutex_unlock(&events_lock);
	return found;
}

int hakios_wifi_tell(const char *format, ...) { (void)format; return 0; }

/* ---- the radio's driver -------------------------------------------------------------------------------- */

static char calls[512];
static pthread_mutex_t calls_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile enum hakios_sta_phase phase = HAKIOS_STA_IDLE;
static volatile int join_error;
static volatile unsigned networks = 3, radio_channels = 20;
static struct hakios_sta_join joined_with;

static void
call(const char *what)
{
	pthread_mutex_lock(&calls_lock);
	strncat(calls, what, sizeof(calls) - strlen(calls) - 1);
	pthread_mutex_unlock(&calls_lock);
}

static volatile int power_error;
static volatile unsigned scan_takes_ms, state_takes_ms;
static volatile bool scan_returned, state_returned;

static int
radio_power(bool on)
{
	call(on ? "on " : "off ");
	if (power_error == 0) {
		phase = on ? HAKIOS_STA_IDLE : HAKIOS_STA_OFF;
	}
	return power_error;
}

static int
radio_scan(const struct hakios_sta_scan *what)
{
	(void)what;
	call("scan ");
	usleep(scan_takes_ms * 1000);
	scan_returned = true;
	return 0;
}

static int radio_leave(void) { call("leave "); phase = HAKIOS_STA_IDLE; return 0; }

static void
radio_state(struct hakios_sta_state *state)
{
	usleep(state_takes_ms * 1000);
	state->phase = phase;
	if (phase == HAKIOS_STA_JOINED) {
		state->security = joined_with.security;
		state->bss.ssid_length = joined_with.ssid_length;
		memcpy(state->bss.ssid, joined_with.ssid, joined_with.ssid_length);
		memcpy(state->bss.bssid, "\x02\x11\x22\x33\x44\x55", 6);
		state->bss.frequency = 5180;
		state->bss.rssi = -42;
	}
	state_returned = true;
}

static int
radio_join(const struct hakios_sta_join *what)
{
	char line[64];

	snprintf(line, sizeof(line), "join:%.*s ", what->ssid_length, (const char *)what->ssid);
	call(line);
	joined_with = *what;
	if (join_error == 0) {
		phase = HAKIOS_STA_JOINED;
	}
	return join_error;
}

static void
radio_heard(void (*each)(const struct hakios_sta_bss *bss, void *context), void *context)
{
	static struct hakios_sta_bss bss;

	for (unsigned i = 0; i < networks; i++) {
		memset(&bss, 0, sizeof(bss));
		bss.ssid_length = (uint8_t)snprintf((char *)bss.ssid, sizeof(bss.ssid), "net%u", i);
		bss.frequency = 2412;
		each(&bss, context);
	}
}

static unsigned
radio_channels_of(struct hakios_sta_channel *out, unsigned most)
{
	for (unsigned i = 0; i < radio_channels && i < most; i++) {
		out[i].frequency = (uint16_t)(5000 + 5 * i);
	}
	return radio_channels;
}

static volatile int pmk_error;

static int
radio_pmk(const uint8_t pmk[32])
{
	char line[16];

	snprintf(line, sizeof(line), "pmk:%02x%02x ", pmk[0], pmk[31]);
	call(line);
	return pmk_error;
}

static const struct hakios_sta_ops radio = {
	.power = radio_power, .scan = radio_scan, .heard = radio_heard, .join = radio_join, .leave = radio_leave,
	.state = radio_state, .channels = radio_channels_of, .pmk = radio_pmk, .address = { 2, 0, 0, 0, 0, 1 },
};

static const struct hakios_sta_ops radio_without_pmk = {
	.power = radio_power, .scan = radio_scan, .heard = radio_heard, .join = radio_join, .leave = radio_leave,
	.state = radio_state, .channels = radio_channels_of, .address = { 2, 0, 0, 0, 0, 1 },
};

#include "board/sta.c"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)
#define WAIT_FOR(cond, ms) do { for (int waited = 0; !(cond) && waited < (ms); waited += 5) usleep(5000); } while (0)

/* the last event said, or -1 */
static int
last_event(int *status)
{
	int event = -1;

	pthread_mutex_lock(&events_lock);
	if (events_n > 0 && events_n <= 64) {
		event = events[events_n - 1].event;
		*status = events[events_n - 1].status;
	}
	pthread_mutex_unlock(&events_lock);
	return event;
}

static bool
called(const char *what)
{
	bool found;

	pthread_mutex_lock(&calls_lock);
	found = strstr(calls, what) != NULL;
	pthread_mutex_unlock(&calls_lock);
	return found;
}

static struct hakios_sta_join
network(const char *name)
{
	struct hakios_sta_join join = { .security = HAKIOS_STA_WPA2_PSK };

	join.ssid_length = (uint8_t)strlen(name);
	memcpy(join.ssid, name, join.ssid_length);
	memcpy(join.passphrase, "a passphrase", 12);
	join.passphrase_length = 12;
	return join;
}

/* ---- scenarios -------------------------------------------------------------------------------------- */

/* nobody asks of a radio that is not there; once it is, a scan's networks can be read, one by one */
static void
scan(void)
{
	struct hakios_sta_scan what = { 0 };
	struct hakios_sta_bss bss;

	CHECK(!hakios_sta_present() && hakios_sta_ask_scan(&what) != 0, "no radio yet: refused");
	hakios_sta_attach(&radio);
	CHECK(hakios_sta_present() && had(HAKIOS_STA_POWER, 1), "the radio is there, and on");
	CHECK(hakios_sta_heard(2, &bss) && !hakios_sta_heard(3, &bss), "boot scan available on attach");
	networks = 2;
	CHECK(hakios_sta_ask_scan(&what) == 0, "a scan asked for");
	WAIT_FOR(had(HAKIOS_STA_SCAN_DONE, 0), 3000);
	CHECK(had(HAKIOS_STA_SCAN_DONE, 0) && called("scan "), "done: %s", calls);
	CHECK(hakios_sta_heard(1, &bss) && memcmp(bss.ssid, "net1", 4) == 0 && !hakios_sta_heard(2, &bss), "new scan replaces boot scan");
	CHECK(hakios_sta_ask_power(false) == 0, "power off");
	WAIT_FOR(had(HAKIOS_STA_POWER, 0), 3000);
	CHECK(!hakios_sta_heard(0, &bss), "no stale results after power off");
}

/* a radio that hears more than the list has room for: the list keeps what fits */
static void
too_many_heard(void)
{
	struct hakios_sta_scan what = { 0 };
	struct hakios_sta_bss bss;

	networks = 300;
	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_scan(&what) == 0, "asked");
	WAIT_FOR(had(HAKIOS_STA_SCAN_DONE, 0), 3000);
	CHECK(hakios_sta_heard(127, &bss) && !hakios_sta_heard(128, &bss), "128 kept, and no more");
}

/* a radio that says it has more channels than it was given room for: the count is held to the room */
static void
too_many_channels(void)
{
	struct hakios_sta_channel out[200];

	radio_channels = 150;
	hakios_sta_attach(&radio);
	CHECK(hakios_sta_channels(out, 200) == 96, "96 channels, the room there is: %u", hakios_sta_channels(out, 200));
	CHECK(out[95].frequency == 5000 + 5 * 95, "the last of them as the radio gave it");
}

/* a join: done, then the link; a leave: the link gone */
static void
join_and_leave(void)
{
	struct hakios_sta_join home = network("home");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join(&home) == 0, "asked");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(had(HAKIOS_STA_JOIN_DONE, 0) && had(HAKIOS_STA_LINK, 1) && called("join:home "), "joined: %s", calls);
	CHECK(hakios_sta_ask_leave() == 0, "a leave asked for");
	WAIT_FOR(called("leave "), 3000);
	CHECK(called("leave ") && had(HAKIOS_STA_LINK, 0), "left: %s", calls);
}

/* the standing network is joined again whenever the radio comes on */
static void
standing_network(void)
{
	struct hakios_sta_join home = network("home");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "the standing network asked for");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(hakios_sta_ask_power(false) == 0, "off");
	WAIT_FOR(called("off "), 3000);
	CHECK(hakios_sta_ask_power(true) == 0, "on");
	WAIT_FOR(called("off on join:home "), 3000);
	CHECK(strstr(calls, "off on join:home ") != NULL, "off, on, and joined again: %s", calls);
}

/* a join that does not come through (a wrong passphrase) leaves the standing network as it was, and joins it again */
static void
wrong_passphrase(void)
{
	struct hakios_sta_join home = network("home"), other = network("other");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "home, standing");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	join_error = EACCES;
	CHECK(hakios_sta_ask_join_standing(&other) == 0, "another network, whose passphrase is wrong");
	WAIT_FOR(had(HAKIOS_STA_JOIN_DONE, EACCES), 3000);
	join_error = 0;
	WAIT_FOR(called("join:other join:home "), 3000);
	CHECK(strstr(calls, "join:home join:other join:home ") != NULL, "home again after the failed join: %s", calls);
}

/* a network lost by itself is said as such */
static void
lost(void)
{
	hakios_sta_attach(&radio);
	hakios_sta_lost(0);
	CHECK(had(HAKIOS_STA_LINK, ECONNRESET), "lost: a reset connection");
}

/* the radio going away waits for a call under way, and nothing is asked of it after */
static void
radio_goes(void)
{
	struct hakios_sta_scan what = { 0 };

	hakios_sta_attach(&radio);
	hakios_sta_attach(NULL);
	CHECK(!hakios_sta_present() && hakios_sta_ask_scan(&what) != 0, "gone: refused");
	usleep(100 * 1000);
	CHECK(!called("scan "), "and nothing reached it: %s", calls);
}

/* the radio switched off while joined: the link said gone first, then the power; off while not joined: the power alone */
static void
off_while_joined(void)
{
	struct hakios_sta_join home = network("home");
	struct hakios_sta_state state;
	int status = 0;

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join(&home) == 0, "asked");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	hakios_sta_state(&state);
	CHECK(state.phase == HAKIOS_STA_JOINED, "joined, as the radio says: %d", state.phase);
	CHECK(hakios_sta_ask_power(false) == 0 && !hakios_sta_powered(), "off asked for");
	WAIT_FOR(had(HAKIOS_STA_POWER, 0), 3000);
	CHECK(had(HAKIOS_STA_LINK, 0), "the link gone");
	CHECK(last_event(&status) == HAKIOS_STA_POWER && status == 0, "and then the power: %d %d", last_event(&status), status);
	CHECK(hakios_sta_ask_power(true) == 0 && hakios_sta_powered(), "on again");
	WAIT_FOR(called("off on "), 3000);
	events_n = 0;
	CHECK(hakios_sta_ask_power(false) == 0, "and off, not joined");
	WAIT_FOR(had(HAKIOS_STA_POWER, 0), 3000);
	CHECK(!had(HAKIOS_STA_LINK, 0), "no link to say gone");
	for (unsigned i = 0; i < 32; i++) {
		CHECK(hakios_sta_ask_power(false) == 0, "repeat off");
	}
	WAIT_FOR(!hakios_sta_busy(), 3000);
	CHECK(!called("off off "), "duplicate off requests reached the driver");
}

/* joined: the signal is said a moment after the join and again while joined; never once the link is left */
static void
signal_while_joined(void)
{
	struct hakios_sta_join home = network("home");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join(&home) == 0, "asked");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(!had(HAKIOS_STA_SIGNAL, 0), "no signal at once");
	WAIT_FOR(had(HAKIOS_STA_SIGNAL, 0), SIGNAL_FIRST_MS + 2000);
	CHECK(had(HAKIOS_STA_SIGNAL, 0), "signal after the join");
	CHECK(signal_at != 0, "signal again later");
	CHECK(hakios_sta_ask_leave() == 0, "leave");
	WAIT_FOR(had(HAKIOS_STA_LINK, 0), 3000);
	WAIT_FOR(!hakios_sta_busy(), 3000);
	CHECK(signal_at == 0, "no signal once left");
	events_n = 0;
	phase = HAKIOS_STA_IDLE;
	join_error = EIO;
	CHECK(hakios_sta_ask_join(&home) == 0, "asked again");
	WAIT_FOR(had(HAKIOS_STA_JOIN_DONE, EIO), 3000);
	WAIT_FOR(!hakios_sta_busy(), 3000);
	CHECK(signal_at == 0, "no signal after a failed join");
}

/* the radio's driver refuses to switch: the power is said as it stays */
static void
power_refused(void)
{
	int status = 9;

	hakios_sta_attach(&radio);
	power_error = EIO;
	events_n = 0;
	CHECK(hakios_sta_ask_power(false) == 0, "off asked for");
	WAIT_FOR(events_n > 0, 3000);
	CHECK(last_event(&status) == HAKIOS_STA_POWER && status == 1, "still on: %d", status);
}

/* another standing network that does come through: it is the standing one now, and the one before is not joined again */
static void
another_standing_network(void)
{
	struct hakios_sta_join home = network("home"), other = network("other");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "home, standing");
	WAIT_FOR(called("join:home "), 3000);
	CHECK(hakios_sta_ask_join_standing(&other) == 0, "then other");
	WAIT_FOR(called("join:other "), 3000);
	usleep(100 * 1000);
	CHECK(strcmp(calls, "join:home join:other ") == 0, "home is not joined again: %s", calls);
	CHECK(hakios_sta_ask_power(false) == 0 && hakios_sta_ask_power(true) == 0, "off, on");
	WAIT_FOR(called("on join:"), 3000);
	CHECK(strstr(calls, "on join:other ") != NULL, "and other is the one joined: %s", calls);
}

static void *
read_state(void *state)
{
	hakios_sta_state(state);
	return NULL;
}

/* the radio going away while a scan is under way, and while its state is being read: both are waited for */
static void
goes_during_a_call(void)
{
	struct hakios_sta_scan what = { 0 };
	struct hakios_sta_state state;
	pthread_t reader;

	hakios_sta_attach(&radio);
	WAIT_FOR(!hakios_sta_busy(), 3000);
	CHECK(!hakios_sta_busy(), "nothing asked: not busy");
	scan_takes_ms = 300;
	CHECK(hakios_sta_ask_scan(&what) == 0, "a long scan");
	WAIT_FOR(called("scan "), 3000);
	CHECK(hakios_sta_busy(), "busy while it runs");
	hakios_sta_attach(NULL);
	CHECK(scan_returned, "the radio's going waited for the scan");
	CHECK(!hakios_sta_busy() && !hakios_sta_powered(), "gone: neither busy nor on");
	hakios_sta_attach(&radio);
	state_takes_ms = 300;
	pthread_create(&reader, NULL, read_state, &state);
	usleep(100 * 1000);
	hakios_sta_attach(NULL);
	CHECK(state_returned, "... and for its state being read");
	pthread_join(reader, NULL);
}

/* the radio's address, once there is a radio */
static void
address(void)
{
	uint8_t mac[6] = { 0 };

	CHECK(!hakios_sta_address(mac) && !hakios_sta_powered(), "no radio: no address");
	hakios_sta_attach(&radio);
	CHECK(hakios_sta_address(mac) && mac[0] == 2 && mac[5] == 1, "the radio's: %02x..%02x", mac[0], mac[5]);
}

/* the PMK of an 802.1X network: handed to the radio on the layer's thread, the port's fate said; a failure is also the link's */
static void
enterprise_pmk(void)
{
	struct hakios_sta_join corp = network("corp");
	uint8_t pmk[32];

	memset(pmk, 0xa5, sizeof(pmk));
	pmk[31] = 0x5a;
	CHECK(hakios_sta_ask_pmk(pmk) == ENXIO, "no radio yet");
	hakios_sta_attach(&radio_without_pmk);
	CHECK(hakios_sta_ask_pmk(pmk) == EOPNOTSUPP, "a radio that cannot take one");
	hakios_sta_attach(NULL);
	hakios_sta_attach(&radio);
	corp.security = HAKIOS_STA_WPA2_8021X;
	corp.passphrase_length = 0;
	CHECK(hakios_sta_ask_join(&corp) == 0, "an 802.1X network asked for");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(joined_with.security == HAKIOS_STA_WPA2_8021X, "the radio is told it is 802.1X: %d", joined_with.security);
	CHECK(hakios_sta_ask_pmk(pmk) == 0, "the PMK given");
	WAIT_FOR(had(HAKIOS_STA_PORT, 0), 3000);
	CHECK(called("join:corp pmk:a55a ") && had(HAKIOS_STA_PORT, 0) && !had(HAKIOS_STA_LINK, EAUTH), "the port open: %s", calls);
	pmk_error = EAUTH;
	CHECK(hakios_sta_ask_pmk(pmk) == 0, "a PMK the access point does not share");
	WAIT_FOR(had(HAKIOS_STA_LINK, EAUTH), 3000);
	CHECK(had(HAKIOS_STA_PORT, EAUTH) && had(HAKIOS_STA_LINK, EAUTH), "the port stays closed and the link is gone");
	CHECK(hakios_sta_ask_power(false) == 0, "off");
	CHECK(hakios_sta_ask_pmk(pmk) == ENETDOWN, "no PMK for a radio that is off");
}

static void
standing_reattach(void)
{
	struct hakios_sta_join home = network("home");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "home, standing");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	hakios_sta_attach(NULL);
	events_n = 0;
	hakios_sta_attach(&radio);
	WAIT_FOR(called("join:home join:home "), 3000);
	CHECK(strstr(calls, "join:home join:home ") != NULL, "rejoined after radio reattach: %s", calls);
	CHECK(had(HAKIOS_STA_POWER, 1) && had(HAKIOS_STA_JOIN_DONE, 0) && had(HAKIOS_STA_LINK, 1),
	    "events sent on reattach rejoin");
}

static void
standing_lost_scan_rejoin(void)
{
	struct hakios_sta_join net = network("net1");
	struct hakios_sta_scan what = { 0 };

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&net) == 0, "net1, standing");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	events_n = 0;
	hakios_sta_lost(ECONNRESET);
	CHECK(had(HAKIOS_STA_LINK, ECONNRESET), "lost event sent");
	CHECK(hakios_sta_ask_scan(&what) == 0, "scan asked");
	WAIT_FOR(called("join:net1 scan join:net1 "), 3000);
	CHECK(strstr(calls, "join:net1 scan join:net1 ") != NULL, "rejoined after scan heard net1: %s", calls);
	CHECK(had(HAKIOS_STA_SCAN_DONE, 0) && had(HAKIOS_STA_JOIN_DONE, 0) && had(HAKIOS_STA_LINK, 1),
	    "scan and rejoin events sent");
}

static void
failed_first_standing(void)
{
	struct hakios_sta_join home = network("home");

	hakios_sta_attach(&radio);
	join_error = EACCES;
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "first standing join fails");
	WAIT_FOR(had(HAKIOS_STA_JOIN_DONE, EACCES), 3000);
	join_error = 0;
	CHECK(hakios_sta_ask_power(false) == 0, "off");
	WAIT_FOR(called("off "), 3000);
	CHECK(hakios_sta_ask_power(true) == 0, "on");
	WAIT_FOR(called("off on "), 3000);
	usleep(100 * 1000);
	CHECK(strcmp(calls, "join:home off on ") == 0, "failed first join not saved as standing: %s", calls);
}

static void
leave_keeps_standing(void)
{
	struct hakios_sta_join home = network("home");

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "home, standing");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(hakios_sta_ask_leave() == 0, "leave");
	WAIT_FOR(called("leave "), 3000);
	CHECK(hakios_sta_ask_power(false) == 0, "off");
	WAIT_FOR(called("off "), 3000);
	CHECK(hakios_sta_ask_power(true) == 0, "on");
	WAIT_FOR(called("on join:home "), 3000);
	CHECK(strstr(calls, "leave off on join:home ") != NULL, "standing rejoined after leave and power cycle: %s", calls);
}

static void
enterprise_clears_standing(void)
{
	struct hakios_sta_join home = network("home"), corp = network("corp");

	corp.security = HAKIOS_STA_WPA2_8021X;
	corp.passphrase_length = 0;
	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "home, standing");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(hakios_sta_ask_join(&corp) == 0, "802.1X join");
	WAIT_FOR(called("join:corp "), 3000);
	CHECK(hakios_sta_ask_power(false) == 0, "off");
	WAIT_FOR(called("off "), 3000);
	CHECK(hakios_sta_ask_power(true) == 0, "on");
	WAIT_FOR(called("off on "), 3000);
	usleep(100 * 1000);
	CHECK(strcmp(calls, "join:home join:corp off on ") == 0, "standing cleared after 802.1X join: %s", calls);
}

static void
standing_rejoin_state_and_events(void)
{
	struct hakios_sta_join home = network("home");
	struct hakios_sta_state st;

	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join_standing(&home) == 0, "home, standing");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(hakios_sta_ask_power(false) == 0, "off");
	WAIT_FOR(had(HAKIOS_STA_POWER, 0), 3000);
	pthread_mutex_lock(&events_lock);
	events_n = 0;
	pthread_mutex_unlock(&events_lock);
	CHECK(hakios_sta_ask_power(true) == 0, "on");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	pthread_mutex_lock(&events_lock);
	CHECK(events_n == 3 &&
	    events[0].event == HAKIOS_STA_POWER && events[0].status == 1 &&
	    events[1].event == HAKIOS_STA_JOIN_DONE && events[1].status == 0 &&
	    events[2].event == HAKIOS_STA_LINK && events[2].status == 1,
	    "power-on standing rejoin events: n=%u", events_n);
	pthread_mutex_unlock(&events_lock);
	hakios_sta_state(&st);
	CHECK(st.phase == HAKIOS_STA_JOINED && st.security == HAKIOS_STA_WPA2_PSK &&
	    st.bss.ssid_length == 4 && memcmp(st.bss.ssid, "home", 4) == 0 && st.bss.rssi == -42,
	    "standing rejoin state: phase=%d sec=%d rssi=%d", st.phase, st.security, st.bss.rssi);
}

/* a join still waiting when a leave, power off or detach comes is answered, so wifid does not wait for it */
static void
queued_join_dropped(void)
{
	struct hakios_sta_join home = network("home");
	struct hakios_sta_scan what = { 0 };

	hakios_sta_attach(&radio);
	scan_takes_ms = 300;
	CHECK(hakios_sta_ask_scan(&what) == 0, "a long scan");
	WAIT_FOR(called("scan "), 3000);
	CHECK(hakios_sta_ask_join(&home) == 0 && hakios_sta_ask_leave() == 0, "a join, then a leave");
	CHECK(had(HAKIOS_STA_JOIN_DONE, ECANCELED), "the dropped join is over");
	WAIT_FOR(!hakios_sta_busy(), 3000);
	CHECK(!called("join:"), "never reached the radio: %s", calls);

	events_n = 0;
	calls[0] = 0;
	CHECK(hakios_sta_ask_scan(&what) == 0, "another long scan");
	WAIT_FOR(called("scan "), 3000);
	CHECK(hakios_sta_ask_join(&home) == 0 && hakios_sta_ask_power(false) == 0, "a join, then off");
	CHECK(had(HAKIOS_STA_JOIN_DONE, ECANCELED), "dropped by power off");
	WAIT_FOR(had(HAKIOS_STA_POWER, 0), 3000);
	CHECK(hakios_sta_ask_power(true) == 0, "on");
	WAIT_FOR(had(HAKIOS_STA_POWER, 1), 3000);

	events_n = 0;
	calls[0] = 0;
	CHECK(hakios_sta_ask_scan(&what) == 0, "a third long scan");
	WAIT_FOR(called("scan "), 3000);
	CHECK(hakios_sta_ask_join(&home) == 0, "a join");
	hakios_sta_attach(NULL);
	CHECK(had(HAKIOS_STA_JOIN_DONE, ECANCELED), "dropped when the station goes");

	events_n = 0;
	hakios_sta_attach(&radio);
	CHECK(hakios_sta_ask_join(&home) == 0, "a join that runs");
	WAIT_FOR(had(HAKIOS_STA_LINK, 1), 3000);
	CHECK(!had(HAKIOS_STA_JOIN_DONE, ECANCELED) && had(HAKIOS_STA_JOIN_DONE, 0), "not dropped once begun");
	CHECK(hakios_sta_ask_leave() == 0, "leave once joined");
	WAIT_FOR(had(HAKIOS_STA_LINK, 0), 3000);
	CHECK(!had(HAKIOS_STA_JOIN_DONE, ECANCELED), "a leave after the join drops nothing");
	scan_takes_ms = 0;
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } scenarios[] = {
		{ "scan", scan }, { "too_many_heard", too_many_heard }, { "too_many_channels", too_many_channels },
		{ "join_and_leave", join_and_leave }, { "standing_network", standing_network }, { "wrong_passphrase", wrong_passphrase },
		{ "lost", lost }, { "radio_goes", radio_goes }, { "off_while_joined", off_while_joined }, { "power_refused", power_refused },
		{ "another_standing_network", another_standing_network }, { "goes_during_a_call", goes_during_a_call }, { "address", address },
		{ "enterprise_pmk", enterprise_pmk }, { "standing_reattach", standing_reattach },
		{ "standing_lost_scan_rejoin", standing_lost_scan_rejoin }, { "failed_first_standing", failed_first_standing },
		{ "leave_keeps_standing", leave_keeps_standing }, { "enterprise_clears_standing", enterprise_clears_standing },
		{ "standing_rejoin_state_and_events", standing_rejoin_state_and_events },
		{ "signal_while_joined", signal_while_joined }, { "queued_join_dropped", queued_join_dropped },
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
			fprintf(stderr, "%-18s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
