#ifndef HAKIOS_BOOTARGS_H
#define HAKIOS_BOOTARGS_H

#include <stdbool.h>
#include <string.h>

/* Check a complete name=value token, using the last assignment as XNU does. */
static inline bool
boot_arg_is(const char *arguments, const char *name, const char *value)
{
	const char *separators = " \t\n\r";
	const size_t name_len = strlen(name), value_len = strlen(value);
	bool matches = false;

	for (const char *arg = arguments + strspn(arguments, separators); *arg != '\0';) {
		size_t len = strcspn(arg, separators);

		if (len > name_len && arg[name_len] == '=' && memcmp(arg, name, name_len) == 0) {
			matches = len == name_len + 1 + value_len && memcmp(arg + name_len + 1, value, value_len) == 0;
		}
		arg += len;
		arg += strspn(arg, separators);
	}
	return matches;
}

#endif
