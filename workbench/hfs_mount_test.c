/* Host test of init's actual mount selector. No filesystem syscalls are issued. */
#define main init_main
#define mount mock_mount
#define mkdir mock_mkdir
#define rmdir mock_rmdir
#define lstat mock_lstat
#define chmod mock_chmod
#define chown mock_chown
#define mini_syscall mock_syscall
#define open mock_open
#define getdirentries mock_getdirentries
#define sysctlbyname mock_sysctl
#include "../init/init.c"
#undef main

int errno;
static const char *cmdline;
static int mount_error, marker, seed_error, marker_error, unmount_error;
static int hfs_mount_flags, stat_calls;
static int hfs_calls, other_mounts, hfs_seeds, mark_calls, unmount_calls, invalid;
static const char tmp_path[] = VAR_MOUNT "/tmp";
static int testing_tmp, tmp_stat_error, tmp_type, tmp_open_error, tmp_permissions_error, chmod_calls, chown_calls, open_calls;
static const char documents_path[] = VAR_MOUNT "/mobile/Documents";
static int testing_documents, documents_mkdir_error, documents_chown_error, mkdir_calls, rmdir_calls;

int
mock_sysctl(const char *name, void *out, size_t *len, const void *in, size_t inlen)
{
	(void)name; (void)in; (void)inlen;
	*len = strlen(cmdline) + 1;
	memcpy(out, cmdline, *len);
	return 0;
}

int
mock_mount(const char *type, const char *path, int flags, void *args)
{
	invalid |= testing_tmp || strcmp(path, VAR_MOUNT) != 0;
	if (strcmp(type, "hfs") == 0) {
		const char *device;
		memcpy(&device, args, sizeof(device));
		invalid |= strcmp(device, "/dev/ufs_dsudata") != 0;
		hfs_calls++;
		hfs_mount_flags = flags;
		errno = 30;
		return mount_error ? -1 : 0;
	}
	other_mounts++;
	return -1;
}

int
mock_open(const char *path, int flags, int mode)
{
	(void)flags; (void)mode;
	invalid |= !testing_tmp || strcmp(path, tmp_path) != 0;
	open_calls++;
	errno = 13;
	return tmp_open_error ? -1 : 1000;
}

ssize_t
mock_getdirentries(int fd, void *buf, size_t count, off_t *position)
{
	(void)buf; (void)count; (void)position;
	invalid |= fd != 1000;
	return 0;
}

int
mock_lstat(const char *path, struct stat *st)
{
	if (testing_tmp) {
		invalid |= strcmp(path, tmp_path) != 0;
		st->st_mode = tmp_type;
		errno = 2;
		return tmp_stat_error ? -1 : 0;
	}
	stat_calls++;
	invalid |= strcmp(path, VAR_SEEDED) != 0;
	if (marker > 0) {
		st->st_mode = marker == 1 ? S_IFDIR : S_IFREG;
		return 0;
	}
	errno = marker < 0 ? 5 : 2;
	return -1;
}

int
mock_chmod(const char *path, int mode)
{
	invalid |= !testing_tmp || strcmp(path, tmp_path) != 0 || mode != 01777;
	chmod_calls++;
	errno = 5;
	return tmp_permissions_error ? -1 : 0;
}

int
mock_chown(const char *path, int uid, int gid)
{
	if (testing_documents) {
		invalid |= strcmp(path, documents_path) != 0 || uid != 501 || gid != 501;
		chown_calls++;
		errno = documents_chown_error;
		return documents_chown_error ? -1 : 0;
	}
	invalid |= !testing_tmp || strcmp(path, tmp_path) != 0 || uid != 0 || gid != 0;
	chown_calls++;
	return 0;
}

int
mock_mkdir(const char *path, int mode)
{
	if (testing_documents) {
		invalid |= strcmp(path, documents_path) != 0 || mode != 0700;
		mkdir_calls++;
		errno = documents_mkdir_error;
		return documents_mkdir_error ? -1 : 0;
	}
	invalid |= strcmp(path, VAR_SEEDED) != 0 || mode != 0700;
	mark_calls++;
	return marker_error ? -1 : 0;
}

int
mock_rmdir(const char *path)
{
	invalid |= !testing_documents || strcmp(path, documents_path) != 0;
	rmdir_calls++;
	return 0;
}

long
mock_syscall(long number, long path, long flags, long c, long d, long e, long f)
{
	(void)c; (void)d; (void)e; (void)f;
	invalid |= number != SYS_unmount || strcmp((const char *)path, testing_tmp ? tmp_path : VAR_MOUNT) != 0 ||
	    flags != (unmount_calls ? MNT_FORCE : 0);
	unmount_calls++;
	return unmount_calls <= unmount_error ? -1 : 0;
}

static int
mock_seed(int persistent)
{
	invalid |= !persistent;
	hfs_seeds++;
	return !seed_error;
}

int
main(void)
{
	static const char full[] = "ufs=2 hfs=1 dsudata=1 ufs_write=1";
	const struct {
		const char *args;
		int mount_error, marker, seed_error, marker_error, unmount_error;
		int hfs, hfs_seed, mark, unmount, success, persistent;
	} cases[] = {
		{"hfs=1 dsudata=1",             0, 0, 0, 0, 0,  0, 0, 0, 0, -1, 0},
		{"hfs=10 dsudata=1 ufs_write=1", 0, 0, 0, 0, 0,  0, 0, 0, 0, -1, 0},
		{"hfs=1 dsudata=0 ufs_write=1",  0, 0, 0, 0, 0,  0, 0, 0, 0, -1, 0},
		{full,                          1, 0, 0, 0, 0,  1, 0, 0, 0, -1, 0},
		{full,                          0, 0, 0, 0, 0,  1, 1, 1, 0, 1, 1},
		{full,                          0, 1, 0, 0, 0,  1, 0, 0, 0, 1, 1},
		{full,                          0, 2, 0, 0, 0,  1, 0, 0, 1, -1, 0},
		{full,                          0,-1, 0, 0, 0,  1, 0, 0, 1, -1, 0},
		{full,                          0, 0, 1, 0, 0,  1, 1, 0, 1, -1, 0},
		{full,                          0, 0, 0, 1, 1,  1, 1, 1, 2, -1, 0},
		{full,                          0, 0, 0, 1, 2,  1, 1, 1, 2, -1, 0},
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		cmdline = cases[i].args;
		mount_error = cases[i].mount_error;
		marker = cases[i].marker;
		seed_error = cases[i].seed_error;
		marker_error = cases[i].marker_error;
		unmount_error = cases[i].unmount_error;
		hfs_calls = other_mounts = hfs_seeds = mark_calls = unmount_calls = var_on_hfs = 0;
		if (mount_var(mock_seed) != cases[i].success || invalid ||
		    hfs_calls != cases[i].hfs || hfs_seeds != cases[i].hfs_seed ||
		    mark_calls != cases[i].mark || unmount_calls != cases[i].unmount || other_mounts ||
		    var_on_hfs != cases[i].persistent || hfs_mount_flags != 0 ||
		    var_hfs_diagnostics) {
			printf("FAIL mount decision case %u\n", i);
			return 1;
		}
	}
	printf("PASS HFS+ mount decision, first seed, reuse, and no data volume without HFS+\n");
	cmdline = "hfs=1 dsudata=1 hfs_repair=1";
	for (int rejected = 0; rejected <= 1; ++rejected) {
		mount_error = rejected;
		hfs_calls = other_mounts = hfs_seeds = mark_calls = unmount_calls = 0;
		stat_calls = var_on_hfs = var_hfs_diagnostics = 0;
		if (mount_var(mock_seed) != (rejected ? -1 : 1) || invalid || hfs_calls != 1 ||
		    hfs_mount_flags != MNT_RDONLY || hfs_seeds || stat_calls ||
		    mark_calls || unmount_calls || var_on_hfs != !rejected ||
		    var_hfs_diagnostics != !rejected || other_mounts) {
			printf("FAIL HFS+ diagnostic mount case %d\n", rejected);
			return 1;
		}
	}
	printf("PASS HFS+ read-only diagnostics without write opt-in, seeding or marker check\n");
	static const struct {
		int stat_error, type, open_error, permissions_error;
		int opens, permissions;
	} tmp_cases[] = {
		{0, S_IFDIR, 0, 0, 1, 1},
		{1, S_IFDIR, 0, 0, 0, 0},
		{0, S_IFLNK, 0, 0, 0, 0},
		{0, S_IFDIR, 1, 0, 1, 1},
		{0, S_IFDIR, 0, 1, 1, 1},
	};
	testing_tmp = 1;
	for (unsigned i = 0; i < sizeof(tmp_cases) / sizeof(tmp_cases[0]); i++) {
		tmp_stat_error = tmp_cases[i].stat_error;
		tmp_type = tmp_cases[i].type;
		tmp_open_error = tmp_cases[i].open_error;
		tmp_permissions_error = tmp_cases[i].permissions_error;
		other_mounts = open_calls = chmod_calls = chown_calls = unmount_calls = 0;
		clear_hfs_tmp();
		if (invalid || other_mounts || unmount_calls || open_calls != tmp_cases[i].opens ||
		    chmod_calls != tmp_cases[i].permissions || chown_calls != tmp_cases[i].permissions) {
			printf("FAIL HFS+ temporary directory case %u\n", i);
			return 1;
		}
	}
	printf("PASS HFS+ temporary directory emptied at start\n");
	testing_tmp = 0;
	testing_documents = 1;
	static const struct {
		int hfs, diagnostics, mkdir_error, chown_error;
		int mkdir_count, chown_count, cleanup_count;
	} documents_cases[] = {
		{0, 0, 0, 0, 0, 0, 0},
		{1, 1, 0, 0, 0, 0, 0},
		{1, 0, 0, 0, 1, 1, 0},
		{1, 0, EEXIST, 0, 1, 0, 0},
		{1, 0, 5, 0, 1, 0, 0},
		{1, 0, 0, 5, 1, 1, 1},
	};
	for (unsigned i = 0; i < sizeof(documents_cases) / sizeof(documents_cases[0]); i++) {
		var_on_hfs = documents_cases[i].hfs;
		var_hfs_diagnostics = documents_cases[i].diagnostics;
		documents_mkdir_error = documents_cases[i].mkdir_error;
		documents_chown_error = documents_cases[i].chown_error;
		mkdir_calls = chown_calls = rmdir_calls = 0;
		prepare_local_documents();
		if (invalid || mkdir_calls != documents_cases[i].mkdir_count ||
		    chown_calls != documents_cases[i].chown_count || rmdir_calls != documents_cases[i].cleanup_count) {
			printf("FAIL HFS+ Documents case %u\n", i);
			return 1;
		}
	}
	printf("PASS HFS+ Documents creation, reuse and cleanup\n");
	return 0;
}
