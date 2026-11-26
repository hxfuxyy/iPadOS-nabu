#pragma once

#include <stdbool.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

static inline bool
os_poster_requested(void)
{
	char args[1024] = "";
	size_t size = sizeof(args) - 1;

	if (sysctlbyname("kern.bootargs", args, &size, NULL, 0) == 0) {
		args[size < sizeof(args) ? size : sizeof(args) - 1] = '\0';
		bool enabled = false;
		char *rest = args;
		for (char *arg; (arg = strsep(&rest, " ")) != NULL;) {
			if (strcmp(arg, "wallpaper_os=0") == 0) {
				return false;
			}
			enabled |= strcmp(arg, "wallpaper_os=1") == 0;
		}
		if (enabled) {
			return true;
		}
	}
	return access("/Library/Wallpaper/.hakios-os-poster", F_OK) == 0;
}
