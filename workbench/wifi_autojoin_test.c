#include <assert.h>
#include <limits.h>
#include <stdio.h>

#include "../darwin/userland/wifi_autojoin_policy.h"

int
main(void)
{
	assert(wifi_autojoin_link_state(false, false) == WifiLinkUnknown);
	assert(wifi_autojoin_link_state(false, true) == WifiLinkUnknown);
	assert(wifi_autojoin_link_state(true, false) == WifiLinkDown);
	assert(wifi_autojoin_link_state(true, true) == WifiLinkUp);

	assert(wifi_autojoin_false_association(WifiLinkDown, 37, 11));
	assert(!wifi_autojoin_false_association(WifiLinkUp, 37, 11));
	assert(!wifi_autojoin_false_association(WifiLinkUnknown, 37, 11));
	assert(!wifi_autojoin_false_association(WifiLinkDown, 37, 17));
	assert(!wifi_autojoin_false_association(WifiLinkDown, 1, 11));

	assert(wifi_autojoin_empty_identity(NULL, 0));
	assert(wifi_autojoin_empty_identity("", 0));
	assert(wifi_autojoin_empty_identity("00:00:00:00:00:00", 0));
	assert(!wifi_autojoin_empty_identity(NULL, 4));
	assert(!wifi_autojoin_empty_identity("02:11:22:33:44:55", 0));
	assert(!wifi_autojoin_empty_identity("02:11:22:33:44:55", 4));

	assert(wifi_autojoin_retry_delay(0) == 0);
	assert(wifi_autojoin_retry_delay(1) == 2);
	assert(wifi_autojoin_retry_delay(2) == 4);
	assert(wifi_autojoin_retry_delay(3) == 8);
	assert(wifi_autojoin_retry_delay(4) == 20);
	assert(wifi_autojoin_retry_delay(5) == 45);
	assert(wifi_autojoin_retry_delay(6) == 0);
	assert(wifi_autojoin_retry_delay(UINT_MAX) == 0);
	puts("Wi-Fi auto-join policy tests passed");
	return 0;
}
