#ifndef HAKIOS_USB_AUTOMOUNT_LOGIC_H
#define HAKIOS_USB_AUTOMOUNT_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/board/usb_part.h"

#define USB_MOUNT_DOCS_ROOT    "/private/var/mobile/Documents"
#define USB_MOUNT_APPGROUP_DIR "/private/var/mobile/Containers/Shared/AppGroup"
#define USB_MOUNT_LOCAL_FP_ID  "group.com.apple.FileProvider.LocalStorage"
#define USB_MOUNT_LINK_DIR     "/private/var/mnt"
#define USB_MOUNT_LINK_PATH    "/private/var/mnt/USB"
#define USB_MOUNT_MOBILE_UID   501u
#define USB_MOUNT_MOBILE_GID   501u

static inline bool
usb_mount_buf_contains(const uint8_t *buf, size_t len, const char *needle)
{
	if (buf == NULL || needle == NULL) {
		return false;
	}
	size_t nlen = strlen(needle);
	if (nlen == 0u || len < nlen) {
		return false;
	}
	for (size_t i = 0u; i + nlen <= len; i++) {
		if (memcmp(buf + i, needle, nlen) == 0) {
			return true;
		}
	}
	return false;
}

static inline size_t
usb_mount_sanitize_label(const char *raw, char *out, size_t out_size)
{
	if (out == NULL || out_size == 0u) {
		return 0u;
	}
	out[0] = '\0';
	if (raw == NULL) {
		return 0u;
	}
	size_t o = 0u;
	for (size_t i = 0u; raw[i] != '\0' && o + 1u < out_size; i++) {
		unsigned char c = (unsigned char)raw[i];
		if (c < 0x20u || c == 0x7fu || c == '/' || c == '\\' || c == ':') {
			continue;
		}
		if (o == 0u && (c == ' ' || c == '.')) {
			continue;
		}
		out[o++] = (char)c;
	}
	while (o > 0u && (out[o - 1u] == ' ' || out[o - 1u] == '.')) {
		o--;
	}
	out[o] = '\0';
	if (o == 7u && memcmp(out, "NO NAME", 7u) == 0) {
		out[0] = '\0';
		return 0u;
	}
	return o;
}

static inline size_t
usb_mount_extract_bpb_label(const uint8_t *head, size_t len, char *out, size_t out_size)
{
	if (out == NULL || out_size == 0u) {
		return 0u;
	}
	out[0] = '\0';
	if (head == NULL || len < 512u || head[510] != 0x55u || head[511] != 0xaau) {
		return 0u;
	}
	char raw[12];
	if (usb_part_memeq(head + 82u, "FAT32", 5u) && head[66] == 0x29u) {
		memcpy(raw, head + 71u, 11u);
		raw[11] = '\0';
		return usb_mount_sanitize_label(raw, out, out_size);
	}
	if ((usb_part_memeq(head + 54u, "FAT16", 5u) ||
	    usb_part_memeq(head + 54u, "FAT12", 5u) ||
	    usb_part_memeq(head + 54u, "FAT  ", 5u)) && head[38] == 0x29u) {
		memcpy(raw, head + 43u, 11u);
		raw[11] = '\0';
		return usb_mount_sanitize_label(raw, out, out_size);
	}
	return 0u;
}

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

static inline bool
usb_mount_format_labeled_dir(const char *local_root, const char *label,
    unsigned int mount_index, char *out, size_t out_size)
{
	if (local_root == NULL || local_root[0] != '/' || out == NULL || out_size == 0u) {
		return false;
	}
	char clean[48];
	size_t clen = usb_mount_sanitize_label(label, clean, sizeof(clean));
	if (clen == 0u) {
		return usb_mount_format_dir(local_root, mount_index, out, out_size);
	}
	size_t rlen = strlen(local_root);
	while (rlen > 1u && local_root[rlen - 1u] == '/') {
		rlen--;
	}
	int n = mount_index == 0u ?
	    snprintf(out, out_size, "%.*s/%s", (int)rlen, local_root, clean) :
	    snprintf(out, out_size, "%.*s/%s %u", (int)rlen, local_root, clean, mount_index + 1u);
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
