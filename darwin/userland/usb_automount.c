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
#include <unistd.h>

#include "usb_automount_logic.h"

#define USB_POLL_USEC       500000u
#define USB_PROBE_BYTES     2048u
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
	char dev[64];
	char dir[1024];
	char fs[16];
	bool mounted;
};

static volatile sig_atomic_t stop_requested;
static struct active_mount active_mounts[USB_PART_MAX];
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
		char candidate[1024];
		struct stat st;
		int n = snprintf(candidate, sizeof(candidate), "%s/%s/File Provider Storage",
		    USB_MOUNT_APPGROUP_DIR, ent->d_name);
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
	if (mkdir(path, mode) != 0 && errno != EEXIST) {
		return false;
	}
	(void)chown(path, uid, gid);
	return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static enum usb_fs_kind
probe_dev_fs(const char *raw_dev)
{
	int fd = open(raw_dev, O_RDONLY);
	if (fd < 0) {
		return USB_FS_UNKNOWN;
	}
	uint8_t buf[USB_PROBE_BYTES];
	ssize_t got = read(fd, buf, sizeof(buf));
	close(fd);
	if (got <= 0) {
		return USB_FS_UNKNOWN;
	}
	return usb_part_detect_fs(buf, (size_t)got);
}

static int
try_mount_one(enum usb_fs_kind kind, const char *devpath, const char *dir, bool *mounted_ro)
{
	int base_flags = MNT_NOSUID | MNT_NODEV;
	*mounted_ro = false;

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

static void
unmount_all(void)
{
	if (link_created) {
		(void)unlink(USB_MOUNT_LINK_PATH);
		link_created = false;
	}
	for (unsigned int i = 0; i < active_mount_count; i++) {
		if (!active_mounts[i].mounted) {
			continue;
		}
		int rc = unmount(active_mounts[i].dir, 0);
		if (rc != 0) {
			rc = unmount(active_mounts[i].dir, MNT_FORCE);
		}
		if (rc == 0) {
			log_msg("usbmount: unmounted %s (%s)\n", active_mounts[i].dir, active_mounts[i].dev);
		} else {
			log_msg("usbmount: unmount %s failed: %s\n", active_mounts[i].dir, strerror(errno));
		}
		(void)rmdir(active_mounts[i].dir);
		active_mounts[i].mounted = false;
	}
	active_mount_count = 0u;
}

static bool
mount_candidate(unsigned int slice_num, const char *local_root)
{
	char dev[64], raw[64], dir[1024];
	if (!usb_mount_format_dev(slice_num, false, dev, sizeof(dev)) ||
	    !usb_mount_format_dev(slice_num, true, raw, sizeof(raw))) {
		return false;
	}
	struct stat st;
	if (stat(dev, &st) != 0) {
		return false;
	}
	if (!usb_mount_format_dir(local_root, active_mount_count, dir, sizeof(dir))) {
		return false;
	}
	enum usb_fs_kind detected = probe_dev_fs(raw);
	enum usb_fs_kind order[4];
	size_t n_order = usb_mount_plan_fs_order(detected, order);

	if (!ensure_dir(dir, 0755, USB_MOUNT_MOBILE_UID, USB_MOUNT_MOBILE_GID)) {
		log_msg("usbmount: mkdir %s failed: %s\n", dir, strerror(errno));
		return false;
	}

	int last_err = 0;
	for (size_t i = 0; i < n_order; i++) {
		bool ro = false;
		last_err = try_mount_one(order[i], dev, dir, &ro);
		if (last_err == EBUSY) {
			(void)unmount(dir, MNT_FORCE);
			last_err = try_mount_one(order[i], dev, dir, &ro);
		}
		if (last_err == 0) {
			struct active_mount *m = &active_mounts[active_mount_count++];
			snprintf(m->dev, sizeof(m->dev), "%s", dev);
			snprintf(m->dir, sizeof(m->dir), "%s", dir);
			snprintf(m->fs, sizeof(m->fs), "%s", usb_fs_kind_name(order[i]));
			m->mounted = true;
			if (!link_created && ensure_dir(USB_MOUNT_LINK_DIR, 0755, 0, 0)) {
				(void)unlink(USB_MOUNT_LINK_PATH);
				if (symlink(dir, USB_MOUNT_LINK_PATH) == 0) {
					link_created = true;
				}
			}
			log_msg("usbmount: mounted %s (%s%s) on %s\n",
			    dev, m->fs, ro ? ", ro" : "", dir);
			return true;
		}
	}

	(void)rmdir(dir);
	if (detected != USB_FS_UNKNOWN) {
		log_msg("usbmount: %s (%s) mount failed: %s\n",
		    dev, usb_fs_kind_name(detected), strerror(last_err));
	}
	return false;
}

static bool
all_mounted_devs_present(void)
{
	struct stat st;
	for (unsigned int i = 0; i < active_mount_count; i++) {
		if (!active_mounts[i].mounted) {
			continue;
		}
		if (stat(active_mounts[i].dev, &st) != 0) {
			return false;
		}
	}
	return true;
}

static bool
resolve_current_root(char *out, size_t out_size)
{
	char appgroup_fp[1024];
	bool ramfs = is_var_ramfs();
	bool have_fp = !ramfs && find_appgroup_fp_storage(appgroup_fp, sizeof(appgroup_fp));
	return usb_mount_choose_root(ramfs, have_fp ? appgroup_fp : NULL, out, out_size);
}

static void
handle_attach(const char *local_root)
{
	if (!ensure_dir(local_root, 0755, USB_MOUNT_MOBILE_UID, USB_MOUNT_MOBILE_GID)) {
		log_msg("usbmount: root %s unavailable: %s\n", local_root, strerror(errno));
		return;
	}

	bool any_slice = false;
	for (unsigned int s = 1u; s <= USB_PART_MAX && active_mount_count < USB_PART_MAX; s++) {
		char dev[64];
		struct stat st;
		if (!usb_mount_format_dev(s, false, dev, sizeof(dev)) || stat(dev, &st) != 0) {
			continue;
		}
		any_slice = true;
		(void)mount_candidate(s, local_root);
	}
	if (!any_slice && active_mount_count == 0u) {
		(void)mount_candidate(0u, local_root);
	}
}

int
main(void)
{
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGPIPE, SIG_IGN);

	struct usb_mount_state state = {0};
	char last_root[1024] = {0};
	while (!stop_requested) {
		struct stat st;
		bool present = stat("/dev/usb_disk0", &st) == 0;
		char cur_root[1024] = {0};
		bool have_root = present && resolve_current_root(cur_root, sizeof(cur_root));
		bool root_changed = have_root && strcmp(cur_root, last_root) != 0;
		state.active_mounts = active_mount_count;

		enum usb_mount_action act = usb_mount_poll_action(&state, present,
		    present ? (uint64_t)st.st_ino : 0u,
		    present ? (uint64_t)st.st_rdev : 0u,
		    all_mounted_devs_present(), root_changed);

		if (act == USB_MOUNT_ACTION_DETACH || act == USB_MOUNT_ACTION_REATTACH) {
			unmount_all();
			state.attached = false;
			state.dev_ino = 0u;
			state.dev_rdev = 0u;
			state.active_mounts = 0u;
			state.retry_ticks = 0u;
			last_root[0] = '\0';
		}
		if ((act == USB_MOUNT_ACTION_ATTACH || act == USB_MOUNT_ACTION_REATTACH) && have_root) {
			state.attached = true;
			state.dev_ino = (uint64_t)st.st_ino;
			state.dev_rdev = (uint64_t)st.st_rdev;
			snprintf(last_root, sizeof(last_root), "%s", cur_root);
			handle_attach(cur_root);
			state.active_mounts = active_mount_count;
		}
		usleep(USB_POLL_USEC);
	}
	unmount_all();
	return 0;
}
