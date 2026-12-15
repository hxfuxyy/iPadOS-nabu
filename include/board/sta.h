/*
 * HakiOS: the station boundary.
 *
 * On one side whatever does the scanning and the joining with a radio (e.g. WCN3990 over MPSS).
 * On the other whoever wants a network: the Apple80211 requests of Darwin's Wi-Fi side,
 * answered in bsd/dev/board/apple80211.c. Frames do
 * not pass here, and neither does "the link is up": those go through bsd/sys/board/net.h,
 * which the station side calls itself.
 *
 * Between the two stands drivers/wifi/hakios_sta.c: one thread, on which every call into the station
 * side is made, one at a time, and what the last scan heard, kept for whoever asks.
 *
 * Nothing but C's own types here: the station side is not compiled as XNU's code.
 */
#ifndef _SYS_HAKIOS_STA_H_
#define _SYS_HAKIOS_STA_H_

#include <stdbool.h>
#include <stdint.h>

#define HAKIOS_STA_ELEMENTS_MOST       1024

/* One access point, as a scan heard it. */
struct hakios_sta_bss {
	uint8_t bssid[6];
	uint8_t ssid[32], ssid_length;
	uint16_t frequency;
	int16_t rssi;
	uint16_t beacon_interval;
	uint16_t capability;
	uint32_t age_ms;
	uint16_t elements_length;
	uint8_t elements[HAKIOS_STA_ELEMENTS_MOST];
};

/* What to scan for. All zero: every channel, the radio's own way. */
struct hakios_sta_scan {
	uint8_t ssid[32], ssid_length;
	uint16_t frequencies[64], frequency_count;
	bool passive;
	uint16_t dwell_ms;
};

enum { HAKIOS_STA_OPEN, HAKIOS_STA_WPA2_PSK, HAKIOS_STA_WPA2_8021X };

struct hakios_sta_join {
	uint8_t ssid[32], ssid_length;
	uint8_t bssid[6];
	int security;
	uint8_t pmk[32];
	uint8_t passphrase[64], passphrase_length;
};

enum hakios_sta_phase { HAKIOS_STA_OFF, HAKIOS_STA_IDLE, HAKIOS_STA_SCANNING, HAKIOS_STA_JOINING, HAKIOS_STA_JOINED };

struct hakios_sta_state {
	enum hakios_sta_phase phase;
	struct hakios_sta_bss bss;
	int security;
	uint8_t akm;
	int last_error;
};

#define HAKIOS_STA_CHANNEL_PASSIVE     1u
#define HAKIOS_STA_CHANNEL_RADAR       2u

struct hakios_sta_channel {
	uint16_t frequency;
	uint16_t flags;
};

/*
 * What the station side supplies. All but state() are called on one thread, one at a time, and
 * may take as long as the thing takes: scan() returns when the scan is over, join() when frames
 * can pass or it is known why not. Each gives 0 or an errno.
 */
struct hakios_sta_ops {
	int (*power)(bool on);
	int (*scan)(const struct hakios_sta_scan *what);
	void (*heard)(void (*each)(const struct hakios_sta_bss *bss, void *context), void *context);
	int (*join)(const struct hakios_sta_join *what);
	int (*leave)(void);
	void (*state)(struct hakios_sta_state *state);
	unsigned (*channels)(struct hakios_sta_channel *channels, unsigned most);
	/* 802.1X: the PMK of the network joined, once EAP is over; returns when the port is open or it is known why not */
	int (*pmk)(const uint8_t pmk[32]);
	uint8_t address[6];
};

/* What happens, said to whoever listens (the Apple80211 side). */
enum hakios_sta_event {
	HAKIOS_STA_POWER,
	HAKIOS_STA_SCAN_DONE,
	HAKIOS_STA_JOIN_DONE,
	HAKIOS_STA_LINK,
	HAKIOS_STA_PORT,
	HAKIOS_STA_SIGNAL,
};

#ifdef KERNEL
/* ---- the station side ---- */
void     hakios_sta_attach(const struct hakios_sta_ops *ops);
void     hakios_sta_lost(int error);

/* ---- who wants a network: each asks and returns; the outcome is an event. 0, or an errno ---- */
bool     hakios_sta_present(void);
int      hakios_sta_ask_power(bool on);
int      hakios_sta_ask_scan(const struct hakios_sta_scan *what);
int      hakios_sta_ask_join(const struct hakios_sta_join *what);
/* ... and joined again whenever the radio is turned on, until some other network is asked for */
int      hakios_sta_ask_join_standing(const struct hakios_sta_join *what);
int      hakios_sta_ask_leave(void);
int      hakios_sta_ask_pmk(const uint8_t pmk[32]);
bool     hakios_sta_busy(void);
bool     hakios_sta_powered(void);
/* the `index`th access point the last scan heard: true, or false when there are not that many */
bool     hakios_sta_heard(unsigned index, struct hakios_sta_bss *bss);
void     hakios_sta_state(struct hakios_sta_state *state);
unsigned hakios_sta_channels(struct hakios_sta_channel *channels, unsigned most);
bool     hakios_sta_address(uint8_t *address);

/* ---- the listener: drivers/wifi/hakios_apple80211.c ---- */
void     hakios_apple80211_event(enum hakios_sta_event event, int status);
void     hakios_apple80211_summary(void);
#endif

#endif
