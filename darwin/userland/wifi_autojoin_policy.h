#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

enum { WifiAutoJoinAlreadyAssociated = 11 };
enum wifi_link_state { WifiLinkUnknown, WifiLinkDown, WifiLinkUp };

static inline enum wifi_link_state
wifi_autojoin_link_state(bool valid, bool active)
{
	return !valid ? WifiLinkUnknown : active ? WifiLinkUp : WifiLinkDown;
}

static inline bool
wifi_autojoin_false_association(enum wifi_link_state link, long long error, unsigned long long reason)
{
	return link == WifiLinkDown && error == 37 && reason == WifiAutoJoinAlreadyAssociated;
}

static inline bool
wifi_autojoin_empty_identity(const char *bssid, size_t ssid_length)
{
	return ssid_length == 0 && (bssid == NULL || bssid[0] == '\0' || strcmp(bssid, "00:00:00:00:00:00") == 0);
}

static inline unsigned
wifi_autojoin_retry_delay(unsigned attempt)
{
	static const unsigned seconds[] = { 2, 4, 8, 20, 45 };
	return attempt > 0 && attempt <= sizeof(seconds) / sizeof(seconds[0]) ? seconds[attempt - 1] : 0;
}
