#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "usb_automount_logic.h"

#define USB_POLL_USEC       500000u
#define USB_PROBE_BYTES     4096u
#define HFSFSMNT_EXTENDED   4

struct hakios_hfs_mount_args {
	const char *fspec;
	uint32_t hfs_uid;
	uint32_t hfs_gid;
	uint16_t hfs_mask;
	uint32_t hfs_encoding;
	int hfs_timezone[2];
	int flags;
	int journal[3];
};
_Static_assert(sizeof(struct hakios_hfs_mount_args) == 48, "HFS arm64 mount ABI");

struct hakios_msdos_mount_args {
	const char *fspec;
	uid_t uid;
	gid_t gid;
	mode_t mask;
	uint32_t flags;
	uint32_t magic;
	int seconds_west;
	char label[11];
};

struct active_mount {
	unsigned int disk_idx;
	char dev[64];
	char dir[1024];
	char root[1024];
	char fs[16];
	dev_t device;
	fsid_t fsid;
	bool have_fsid;
	bool mounted;
};

static volatile sig_atomic_t stop_requested;
static struct active_mount active_mounts[USB_MOUNT_MAX_DISKS * USB_PART_MAX];
static unsigned int active_mount_count;
static bool link_created;

static void
on_signal(int sig)
{
	(void)sig;
	stop_requested = 1;
}

static void
log_msg(const char *fmt, ...)
{
	char line[256];
	va_list args;
	va_start(args, fmt);
	int n = vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	if (n <= 0) {
		return;
	}
	size_t len = (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	(void)write(fd >= 0 ? fd : STDERR_FILENO, line, len);
	if (fd >= 0) {
		close(fd);
	}
}

static bool
is_var_ramfs(void)
{
	struct statfs sfs;
	if (statfs("/private/var", &sfs) != 0) {
		return true;
	}
	return strcmp(sfs.f_fstypename, "ramfs") == 0;
}

static bool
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

static bool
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

static bool
ensure_dir(const char *path, mode_t mode, uid_t uid, gid_t gid)
{
	struct stat st;
	if (lstat(path, &st) == 0) {
		return S_ISDIR(st.st_mode);
	}
	if (mkdir(path, mode) != 0) {
		return false;
	}
	if (lchown(path, uid, gid) != 0) return false;
	return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static size_t
read_root_dir_label(int fd, const uint8_t *head, size_t len, char *out, size_t out_size)
{
	struct usb_mount_root_dir span;
	if (!usb_mount_root_dir_span(head, len, &span)) {
		return 0u;
	}
	uint8_t *dir = malloc(span.read_len);
	if (dir == NULL) {
		return 0u;
	}
	size_t n = 0u;
	if (pread(fd, dir, span.read_len, (off_t)span.offset) == (ssize_t)span.read_len) {
		n = usb_mount_extract_dir_label(dir, span.scan_len, span.exfat, out, out_size);
	}
	free(dir);
	return n;
}

static enum usb_fs_kind
probe_dev_fs(const char *raw_dev, dev_t expected, char *label_out, size_t label_size)
{
	if (label_out != NULL && label_size > 0u) {
		label_out[0] = '\0';
	}
	int fd = open(raw_dev, O_RDONLY);
	if (fd < 0) {
		return USB_FS_UNKNOWN;
	}
	struct stat st;
	if (fstat(fd, &st) != 0 || !S_ISCHR(st.st_mode) || minor(st.st_rdev) != minor(expected)) {
		close(fd);
		return USB_FS_UNKNOWN;
	}
	uint8_t buf[USB_PROBE_BYTES];
	ssize_t got = read(fd, buf, sizeof(buf));
	if (got <= 0) {
		close(fd);
		return USB_FS_UNKNOWN;
	}
	enum usb_fs_kind kind = usb_part_detect_fs(buf, (size_t)got);
	if (label_out != NULL && label_size > 0u &&
	    (kind == USB_FS_MSDOS || kind == USB_FS_EXFAT) &&
	    read_root_dir_label(fd, buf, (size_t)got, label_out, label_size) == 0u) {
		(void)usb_mount_extract_bpb_label(buf, (size_t)got, label_out, label_size);
	}
	close(fd);
	return kind;
}


static void
notify_folder_changed(const char *folder)
{
	(void)utimes(folder, NULL);
}

static bool
same_device(const char *path, dev_t expected)
{
	struct stat st;
	return stat(path, &st) == 0 && S_ISBLK(st.st_mode) && st.st_rdev == expected;
}

static int
try_mount_one(enum usb_fs_kind kind, const char *devpath, const char *dir, dev_t expected, bool *mounted_ro)
{
	int base_flags = MNT_NOSUID | MNT_NODEV;
	*mounted_ro = false;
	if (!same_device(devpath, expected)) return ENXIO;

	switch (kind) {
	case USB_FS_HFS: {
		struct hakios_hfs_mount_args args = {
			.fspec = devpath,
			.hfs_uid = USB_MOUNT_MOBILE_UID,
			.hfs_gid = USB_MOUNT_MOBILE_GID,
			.hfs_mask = 0755,
			.hfs_encoding = (uint32_t)-1,
			.hfs_timezone = { 0, 0 },
			.flags = HFSFSMNT_EXTENDED,
			.journal = { 0, 0, 0 },
		};
		if (mount("hfs", dir, base_flags, &args) == 0) {
			return 0;
		}
		int rw_error = errno;
		if (!same_device(devpath, expected)) return rw_error;
		if (mount("hfs", dir, base_flags | MNT_RDONLY, &args) == 0) {
			*mounted_ro = true;
			return 0;
		}
		return errno;
	}
	case USB_FS_APFS:
		if (mount("apfs", dir, base_flags | MNT_RDONLY, (void *)devpath) == 0) {
			*mounted_ro = true;
			return 0;
		}
		return errno;
	case USB_FS_MSDOS: {
		struct hakios_msdos_mount_args args = {
			.fspec = devpath,
			.uid = USB_MOUNT_MOBILE_UID,
			.gid = USB_MOUNT_MOBILE_GID,
			.mask = 0755,
			.flags = 0u,
			.magic = 0u,
			.seconds_west = 0,
			.label = { 0 },
		};
		if (mount("msdos", dir, base_flags, &args) == 0) {
			return 0;
		}
		int rw_error = errno;
		if (!same_device(devpath, expected)) return rw_error;
		if (mount("msdos", dir, base_flags | MNT_RDONLY, &args) == 0) {
			*mounted_ro = true;
			return 0;
		}
		return errno;
	}
	case USB_FS_EXFAT: {
		struct hakios_msdos_mount_args args = {
			.fspec = devpath,
			.uid = USB_MOUNT_MOBILE_UID,
			.gid = USB_MOUNT_MOBILE_GID,
			.mask = 0755,
			.flags = 0u,
			.magic = 0u,
			.seconds_west = 0,
			.label = { 0 },
		};
		if (mount("exfat", dir, base_flags, &args) == 0) {
			return 0;
		}
		int rw_error = errno;
		if (!same_device(devpath, expected)) return rw_error;
		if (mount("exfat", dir, base_flags | MNT_RDONLY, &args) == 0) {
			*mounted_ro = true;
			return 0;
		}
		return errno;
	}
	default:
		return EINVAL;
	}
}

static bool
unmount_disk(unsigned int disk_idx, bool detached)
{
	bool complete = true;
	for (unsigned int i = 0; i < active_mount_count; i++) {
		if (!active_mounts[i].mounted) {
			continue;
		}
		if (active_mounts[i].disk_idx != disk_idx) continue;
		struct active_mount *m = &active_mounts[i];
		struct statfs sfs;
		if (statfs(m->dir, &sfs) != 0) {
			complete = false;
			continue;
		}
		if (strcmp(sfs.f_mntonname, m->dir) || strcmp(sfs.f_mntfromname, m->dev) ||
		    (m->have_fsid && memcmp(&m->fsid, &sfs.f_fsid, sizeof(m->fsid)))) {
			m->mounted = false;
			continue;
		}
		struct stat st = {0};
		bool found = stat(m->dev, &st) == 0;
		bool missing = !found && (errno == ENOENT || errno == ENXIO);
		bool force = usb_mount_force_detach(detached, m->have_fsid, missing, found, m->device, st.st_rdev);
		int rc = unmount(m->dir, force ? MNT_FORCE : 0);
		if (rc == 0) {
			log_msg("usbmount: unmounted %s (%s)\n", active_mounts[i].dir, active_mounts[i].dev);
		} else {
			log_msg("usbmount: unmount %s failed: %s\n", active_mounts[i].dir, strerror(errno));
			complete = false;
			continue;
		}
		(void)rmdir(m->dir);
		notify_folder_changed(active_mounts[i].root);
		active_mounts[i].mounted = false;
	}
	unsigned int kept = 0;
	for (unsigned int i = 0; i < active_mount_count; i++)
		if (active_mounts[i].mounted) active_mounts[kept++] = active_mounts[i];
	if (kept != active_mount_count && link_created) {
		(void)unlink(USB_MOUNT_LINK_PATH);
		link_created = kept && symlink(active_mounts[0].dir, USB_MOUNT_LINK_PATH) == 0;
	}
	active_mount_count = kept;
	return complete;
}

static void
unmount_all(void)
{
	for (unsigned int d = 0; d < USB_MOUNT_MAX_DISKS; d++) {
		unmount_disk(d, false);
	}
}

static bool
mount_candidate(unsigned int disk_idx, unsigned int slice_num, const char *local_root, dev_t whole)
{
	char dev[64], raw[64], dir[1024];
	if (active_mount_count >= USB_MOUNT_MAX_DISKS * USB_PART_MAX) {
		return false;
	}
	if (!usb_mount_format_disk_dev(disk_idx, slice_num, false, dev, sizeof(dev)) ||
	    !usb_mount_format_disk_dev(disk_idx, slice_num, true, raw, sizeof(raw))) {
		return false;
	}
	struct stat st;
	if (stat(dev, &st) != 0 || !S_ISBLK(st.st_mode) ||
	    major(whole) != major(st.st_rdev) ||
	    !usb_mount_same_slice((uint32_t)minor(whole), slice_num, (uint32_t)minor(st.st_rdev))) {
		return false;
	}
	for (unsigned i = 0; i < active_mount_count; i++) {
		if (active_mounts[i].device == st.st_rdev && !strcmp(active_mounts[i].dev, dev)) return true;
	}
	char label[48];
	enum usb_fs_kind detected = probe_dev_fs(raw, st.st_rdev, label, sizeof(label));
	if (detected == USB_FS_UNKNOWN || !same_device(dev, st.st_rdev)) return false;
	enum usb_fs_kind order[4];
	size_t n_order = usb_mount_plan_fs_order(detected, order);
	for (unsigned int suffix = 0; ; suffix++) {
		if (suffix > USB_MOUNT_MAX_DISKS * USB_PART_MAX ||
		    !usb_mount_format_labeled_dir(local_root, label, suffix, dir, sizeof(dir))) return false;
		if (mkdir(dir, 0755) == 0) break;
		if (errno != EEXIST) return false;
	}

	uint64_t started = clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
	int last_err = 0;
	for (size_t i = 0; i < n_order; i++) {
		bool ro = false;
		last_err = try_mount_one(order[i], dev, dir, st.st_rdev, &ro);
		if (last_err == 0) {
			struct active_mount *m = &active_mounts[active_mount_count++];
			m->disk_idx = disk_idx;
			m->device = st.st_rdev;
			struct statfs mounted;
			m->have_fsid = statfs(dir, &mounted) == 0 && !strcmp(mounted.f_mntonname, dir) &&
			    !strcmp(mounted.f_mntfromname, dev);
			if (m->have_fsid) m->fsid = mounted.f_fsid;
			snprintf(m->dev, sizeof(m->dev), "%s", dev);
			snprintf(m->dir, sizeof(m->dir), "%s", dir);
			snprintf(m->root, sizeof(m->root), "%s", local_root);
			snprintf(m->fs, sizeof(m->fs), "%s", usb_fs_kind_name(order[i]));
			m->mounted = true;
			if (!same_device(dev, st.st_rdev)) {
				(void)unmount_disk(disk_idx, true);
				return false;
			}
			if (!link_created && ensure_dir(USB_MOUNT_LINK_DIR, 0755, 0, 0)) {
				if (symlink(dir, USB_MOUNT_LINK_PATH) == 0) {
					link_created = true;
				}
			}
			notify_folder_changed(local_root);
			log_msg("usbmount: mounted %s (%s%s) in %llu ms on %s\n",
			    dev, m->fs, ro ? ", ro" : ", rw",
			    (unsigned long long)((clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) - started) / 1000000u), dir);
			return true;
		}
	}

	(void)rmdir(dir);
	notify_folder_changed(local_root);
	if (detected != USB_FS_UNKNOWN) {
		log_msg("usbmount: %s (%s) mount failed: %s (device %s)\n",
		    dev, usb_fs_kind_name(detected), strerror(last_err),
		    same_device(dev, st.st_rdev) ? "present" : "removed/replaced");
	}
	return false;
}

static bool
handle_attach(unsigned int disk_idx, dev_t whole)
{
	char appgroup_fp[1024];
	char local_root[1024];
	bool ramfs = is_var_ramfs();
	bool have_fp = !ramfs && find_appgroup_fp_storage(appgroup_fp, sizeof(appgroup_fp));

	if (!usb_mount_choose_root(ramfs, have_fp ? appgroup_fp : NULL,
	    local_root, sizeof(local_root))) {
		return false;
	}
	if (!ensure_dir(local_root, 0755, USB_MOUNT_MOBILE_UID, USB_MOUNT_MOBILE_GID)) {
		log_msg("usbmount: root %s unavailable: %s\n", local_root, strerror(errno));
		return false;
	}

	bool any_slice = false;
	bool complete = true;
	for (unsigned int s = 1u; s <= USB_PART_MAX; s++) {
		char dev[64];
		struct stat st;
		if (!usb_mount_format_disk_dev(disk_idx, s, false, dev, sizeof(dev)) ||
		    stat(dev, &st) != 0) {
			continue;
		}
		any_slice = true;
		if (!mount_candidate(disk_idx, s, local_root, whole)) complete = false;
	}
	if (!any_slice) return mount_candidate(disk_idx, 0u, local_root, whole);
	return complete;
}

int
main(void)
{
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGPIPE, SIG_IGN);

	bool attached[USB_MOUNT_MAX_DISKS] = { false };
	dev_t devices[USB_MOUNT_MAX_DISKS] = {0};
	uint64_t retry[USB_MOUNT_MAX_DISKS] = {0};
	while (!stop_requested) {
		for (unsigned int d = 0; d < USB_MOUNT_MAX_DISKS; d++) {
			char dev[64];
			struct stat st;
			if (!usb_mount_format_disk_dev(d, 0u, false, dev, sizeof(dev))) continue;
			bool present = stat(dev, &st) == 0;
			if (!present && errno != ENOENT && errno != ENXIO) continue;
			if (attached[d] && (!present || devices[d] != st.st_rdev)) {
				if (!unmount_disk(d, true)) continue;
				attached[d] = false;
				retry[d] = 0;
			}
			if (present && !attached[d]) {
				devices[d] = st.st_rdev;
				attached[d] = true;
				retry[d] = 0;
			}
			if (present && clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) >= retry[d]) {
				bool complete = handle_attach(d, devices[d]);
				retry[d] = usb_mount_retry_deadline(complete, clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW));
			}
		}
		usleep(USB_POLL_USEC);
	}
	unmount_all();
	return 0;
}
