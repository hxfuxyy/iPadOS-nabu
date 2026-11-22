#ifndef HAKIOS_SNS_REG_PATH_H
#define HAKIOS_SNS_REG_PATH_H

#include "sns_reg.h"

static inline bool
sns_reg_path(const char *path, char mapped[SNS_REG_PATH_MAX])
{
	static const char persist[] = "/persist/sensors";
	static const char mnt[] = "/mnt/vendor";
	static const char system[] = "/system";
	static const char vendor[] = "/vendor/etc/sensors";
	static const char soc[] = "/sys/devices/soc0";
	const char *prefix = "", *part = path;
	size_t base;

	/* The sensors PD also probes the mount containing its persist subtree. */
	if (!strcmp(path, "/mnt/vendor") || !strcmp(path, "/mnt/vendor/")) {
		memcpy(mapped, mnt, sizeof(mnt));
		return true;
	}

	if (!strncmp(path, mnt, sizeof(mnt) - 1)) {
		part += sizeof(mnt) - 1;
	}
	if (!strncmp(part, persist, sizeof(persist) - 1) &&
	    (!part[sizeof(persist) - 1] || part[sizeof(persist) - 1] == '/')) {
		prefix = mnt;
		base = sizeof(persist) - 1;
	} else {
		if (!strncmp(path, system, sizeof(system) - 1)) {
			part = path + sizeof(system) - 1;
		}
		base = sizeof(vendor) - 1;
		if (strncmp(part, vendor, base) || (part[base] && part[base] != '/')) {
			/* Stock sns_reg_config names a handful of SoC identity files. */
			static const char *const props[] = {
				"hw_platform", "platform_subtype", "platform_subtype_id",
				"platform_version", "soc_id", "revision",
			};
			if (strncmp(path, soc, sizeof(soc) - 1) || path[sizeof(soc) - 1] != '/') {
				return false;
			}
			for (unsigned i = 0; i < sizeof(props) / sizeof(props[0]); i++) {
				if (!strcmp(path + sizeof(soc), props[i])) {
					memcpy(mapped, path, strlen(path) + 1);
					return true;
				}
			}
			return false;
		}
	}

	size_t add = strlen(prefix);
	memcpy(mapped, prefix, add);
	memcpy(mapped + add, part, base);
	size_t floor = add + base, used = floor;
	part += base;
	/* The firmware may use registry/../sns_reg_version. Resolve lexically
	 * with the exported subtree as the floor and disallow symlinks in VFS.
	 */
	while (*part) {
		while (*part == '/') {
			part++;
		}
		const char *start = part;
		while (*part && *part != '/') {
			unsigned char c = *part++;
			if (c < ' ' || c >= 127) {
				return false;
			}
		}
		size_t n = part - start;
		if (!n || (n == 1 && *start == '.')) {
			continue;
		}
		if (n == 2 && start[0] == '.' && start[1] == '.') {
			if (used == floor) {
				return false;
			}
			while (mapped[--used] != '/') {
			}
		} else {
			if (n + 1 >= SNS_REG_PATH_MAX - used) {
				return false;
			}
			mapped[used++] = '/';
			memcpy(mapped + used, start, n);
			used += n;
		}
	}
	mapped[used] = 0;
	return true;
}

#endif
