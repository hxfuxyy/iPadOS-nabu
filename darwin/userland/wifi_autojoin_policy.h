#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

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
