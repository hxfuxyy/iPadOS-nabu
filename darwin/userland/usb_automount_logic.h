#ifndef HAKIOS_USB_AUTOMOUNT_LOGIC_H
#define HAKIOS_USB_AUTOMOUNT_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/board/usb_part.h"

#define USB_MOUNT_DOCS_ROOT    "/private/var/mobile/Documents"
#define USB_MOUNT_APPGROUP_DIR "/private/var/mobile/Containers/Shared/AppGroup"
#define USB_MOUNT_LINK_DIR     "/private/var/mnt"
#define USB_MOUNT_LINK_PATH    "/private/var/mnt/USB"
#define USB_MOUNT_MOBILE_UID   501u
#define USB_MOUNT_MOBILE_GID   501u

static inline bool
usb_mount_choose_root(bool var_is_ramfs, const char *appgroup_fp_storage,
    char *out, size_t out_size)
{
	if (out == NULL || out_size == 0u) {
		return false;
	}
	const char *chosen = USB_MOUNT_DOCS_ROOT;
	if (!var_is_ramfs && appgroup_fp_storage != NULL && appgroup_fp_storage[0] == '/') {
		chosen = appgroup_fp_storage;
	}
	size_t len = strlen(chosen);
	while (len > 1u && chosen[len - 1u] == '/') {
		len--;
	}
	if (len + 1u > out_size) {
		return false;
	}
	memcpy(out, chosen, len);
	out[len] = '\0';
	return true;
}

static inline bool
usb_mount_format_dir(const char *local_root, unsigned int mount_index,
    char *out, size_t out_size)
{
	if (local_root == NULL || local_root[0] != '/' || out == NULL || out_size == 0u) {
		return false;
	}
	size_t rlen = strlen(local_root);
	while (rlen > 1u && local_root[rlen - 1u] == '/') {
		rlen--;
	}
	int n;
	if (mount_index == 0u) {
		n = snprintf(out, out_size, "%.*s/USB", (int)rlen, local_root);
	} else {
		n = snprintf(out, out_size, "%.*s/USB %u", (int)rlen, local_root, mount_index + 1u);
	}
	return n > 0 && (size_t)n < out_size;
}

#define USB_MOUNT_MAX_DISKS    4u

static inline bool
usb_mount_format_disk_dev(unsigned int disk_idx, unsigned int slice_num, bool raw,
    char *out, size_t out_size)
{
	if (out == NULL || out_size == 0u || disk_idx >= USB_MOUNT_MAX_DISKS ||
	    slice_num > USB_PART_MAX) {
		return false;
	}
	const char *pfx = raw ? "/dev/rusb" : "/dev/usb";
	int n = slice_num == 0u ?
	    snprintf(out, out_size, "%s%u", pfx, disk_idx) :
	    snprintf(out, out_size, "%s%us%u", pfx, disk_idx, slice_num);
	return n > 0 && (size_t)n < out_size;
}

static inline bool
usb_mount_format_dev(unsigned int slice_num, bool raw, char *out, size_t out_size)
{
	return usb_mount_format_disk_dev(0u, slice_num, raw, out, out_size);
}

static inline size_t
usb_mount_plan_fs_order(enum usb_fs_kind detected, enum usb_fs_kind out_order[4])
{
	if (out_order == NULL) {
		return 0u;
	}
	if (detected != USB_FS_UNKNOWN) {
		out_order[0] = detected;
		return 1u;
	}
	out_order[0] = USB_FS_HFS;
	out_order[1] = USB_FS_APFS;
	out_order[2] = USB_FS_MSDOS;
	out_order[3] = USB_FS_EXFAT;
	return 4u;
}

#endif
