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
#define USB_MOUNT_RETRY_NS     5000000000ull
#define USB_MOUNT_REFRESH_NS   1000000000ull

static inline uint64_t
usb_mount_retry_deadline(bool complete, uint64_t now)
{
	return complete ? UINT64_MAX : now + USB_MOUNT_RETRY_NS;
}

static inline bool
usb_mount_refresh_due(uint64_t deadline, uint64_t now)
{
	return deadline != 0 && now >= deadline;
}

static inline bool
usb_mount_same_slice(uint32_t whole_minor, unsigned slice, uint32_t slice_minor)
{
	return slice <= USB_PART_MAX && whole_minor + slice == slice_minor;
}

static inline bool
usb_mount_force_detach(bool detached, bool same_mount, bool node_missing,
    bool node_found, uint64_t mounted_device, uint64_t current_device)
{
	return detached && same_mount && (node_missing || (node_found && mounted_device != current_device));
}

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

#define USB_MOUNT_LABEL_SCAN_MAX 16384u

struct usb_mount_root_dir {
	uint64_t offset;
	uint32_t read_len;
	uint32_t scan_len;
	bool exfat;
};

static inline bool
usb_mount_root_dir_span(const uint8_t *head, size_t len, struct usb_mount_root_dir *out)
{
	if (head == NULL || out == NULL || len < 512u || head[510] != 0x55u || head[511] != 0xaau) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	uint64_t unit;
	uint64_t scan;
	if (usb_part_memeq(head + 3u, "EXFAT   ", 8u)) {
		uint8_t bps_shift = head[108];
		uint8_t spc_shift = head[109];
		uint32_t heap = usb_part_le32(head + 88u);
		uint32_t root = usb_part_le32(head + 96u);
		if (bps_shift < 9u || bps_shift > 12u || spc_shift > 25u - bps_shift || root < 2u) {
			return false;
		}
		unit = 1ull << bps_shift;
		out->offset = ((uint64_t)heap << bps_shift) +
		    (((uint64_t)root - 2u) << (bps_shift + spc_shift));
		scan = 1ull << (bps_shift + spc_shift);
		out->exfat = true;
	} else {
		uint16_t bps = usb_part_le16(head + 11u);
		uint8_t spc = head[13];
		uint16_t rsvd = usb_part_le16(head + 14u);
		uint8_t fats = head[16];
		uint16_t root_ents = usb_part_le16(head + 17u);
		uint16_t fat16 = usb_part_le16(head + 22u);
		if (bps < 512u || bps > 4096u || !usb_part_is_pow2_u32(bps) || spc == 0u ||
		    !usb_part_is_pow2_u32(spc) || rsvd == 0u || fats == 0u || fats > 4u) {
			return false;
		}
		unit = bps;
		if (fat16 != 0u && root_ents != 0u) {
			out->offset = ((uint64_t)rsvd + (uint64_t)fats * fat16) * bps;
			scan = (uint64_t)root_ents * 32u;
		} else if (usb_part_memeq(head + 82u, "FAT32", 5u)) {
			uint32_t fat32 = usb_part_le32(head + 36u);
			uint32_t root = usb_part_le32(head + 44u);
			if (fat32 == 0u || root < 2u) {
				return false;
			}
			out->offset = ((uint64_t)rsvd + (uint64_t)fats * fat32) * bps +
			    ((uint64_t)root - 2u) * spc * bps;
			scan = (uint64_t)spc * bps;
		} else {
			return false;
		}
	}
	if (scan > USB_MOUNT_LABEL_SCAN_MAX) {
		scan = USB_MOUNT_LABEL_SCAN_MAX;
	}
	uint64_t rd = (scan + unit - 1u) / unit * unit;
	if (rd > USB_MOUNT_LABEL_SCAN_MAX) {
		rd = USB_MOUNT_LABEL_SCAN_MAX / unit * unit;
	}
	if (rd == 0u || scan == 0u) {
		return false;
	}
	out->read_len = (uint32_t)rd;
	out->scan_len = (uint32_t)(scan < rd ? scan : rd);
	return true;
}

static inline size_t
usb_mount_utf8_put(uint32_t cp, char *out, size_t pos, size_t out_size)
{
	char tmp[3];
	size_t n;
	if (cp < 0x80u) {
		tmp[0] = (char)cp;
		n = 1u;
	} else if (cp < 0x800u) {
		tmp[0] = (char)(0xc0u | (cp >> 6));
		tmp[1] = (char)(0x80u | (cp & 0x3fu));
		n = 2u;
	} else {
		tmp[0] = (char)(0xe0u | (cp >> 12));
		tmp[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		tmp[2] = (char)(0x80u | (cp & 0x3fu));
		n = 3u;
	}
	if (pos + n + 1u > out_size) {
		return pos;
	}
	memcpy(out + pos, tmp, n);
	return pos + n;
}

static inline size_t
usb_mount_extract_dir_label(const uint8_t *dir, size_t len, bool exfat,
    char *out, size_t out_size)
{
	if (out == NULL || out_size == 0u) {
		return 0u;
	}
	out[0] = '\0';
	if (dir == NULL) {
		return 0u;
	}
	char raw[64];
	size_t r = 0u;
	for (size_t off = 0u; off + 32u <= len; off += 32u) {
		const uint8_t *e = dir + off;
		if (e[0] == 0x00u) {
			return 0u;
		}
		if (exfat) {
			if (e[0] != 0x83u) {
				continue;
			}
			uint8_t count = e[1] > 11u ? 11u : e[1];
			for (uint8_t i = 0u; i < count; i++) {
				uint32_t cp = usb_part_le16(e + 2u + 2u * i);
				if (cp >= 0xd800u && cp <= 0xdfffu) {
					continue;
				}
				r = usb_mount_utf8_put(cp, raw, r, sizeof(raw));
			}
			break;
		}
		if (e[0] == 0xe5u || e[11] == 0x0fu || (e[11] & 0x18u) != 0x08u) {
			continue;
		}
		for (size_t i = 0u; i < 11u; i++) {
			uint8_t c = i == 0u && e[0] == 0x05u ? 0xe5u : e[i];
			if (c >= 0x20u && c < 0x7fu) {
				raw[r++] = (char)c;
			}
		}
		break;
	}
	raw[r] = '\0';
	return usb_mount_sanitize_label(raw, out, out_size);
}

static inline bool
usb_mount_dir_free(bool exists, bool is_dir, bool is_empty, bool same_dev_as_parent)
{
	return !exists || (is_dir && is_empty && same_dev_as_parent);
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
