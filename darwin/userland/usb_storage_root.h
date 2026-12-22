#ifndef HAKIOS_USB_STORAGE_ROOT_H
#define HAKIOS_USB_STORAGE_ROOT_H

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "usb_automount_logic.h"

static inline bool
appgroup_is_local_storage(const char *group_dir)
{
	char meta_path[1024];
	int n = snprintf(meta_path, sizeof(meta_path),
	    "%s/.com.apple.mobile_container_manager.metadata.plist", group_dir);
	if (n <= 0 || (size_t)n >= sizeof(meta_path)) {
		return false;
	}
	int fd = open(meta_path, O_RDONLY);
	if (fd < 0) {
		return false;
	}
	uint8_t buf[4096];
	ssize_t got = read(fd, buf, sizeof(buf));
	close(fd);
	if (got <= 0) {
		return false;
	}
	return usb_mount_buf_contains(buf, (size_t)got, USB_MOUNT_LOCAL_FP_ID);
}

static inline bool
find_appgroup_fp_storage(char *out, size_t out_size)
{
	DIR *d = opendir(USB_MOUNT_APPGROUP_DIR);
	if (d == NULL) {
		return false;
	}
	bool found = false;
	struct dirent *ent;
	while ((ent = readdir(d)) != NULL) {
		if (ent->d_name[0] == '.') {
			continue;
		}
		char group_dir[1024];
		int gn = snprintf(group_dir, sizeof(group_dir), "%s/%s",
		    USB_MOUNT_APPGROUP_DIR, ent->d_name);
		if (gn <= 0 || (size_t)gn >= sizeof(group_dir) ||
		    !appgroup_is_local_storage(group_dir)) {
			continue;
		}
		char candidate[1024];
		struct stat st;
		int n = snprintf(candidate, sizeof(candidate), "%s/File Provider Storage",
		    group_dir);
		if (n > 0 && (size_t)n < sizeof(candidate) &&
		    lstat(candidate, &st) == 0 && S_ISDIR(st.st_mode)) {
			if ((size_t)n < out_size) {
				memcpy(out, candidate, (size_t)n + 1u);
				found = true;
			}
			break;
		}
	}
	closedir(d);
	return found;
}

#endif
