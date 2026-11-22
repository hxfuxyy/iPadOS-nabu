/* Darwin probe for the HFS+ data mount. Run as root after boot. */
#include <sys/acl.h>
#include <sys/attr.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <uuid/uuid.h>

/* Private Darwin interfaces absent from the public SDK headers. */
#define APFSIOC_MARK_PURGEABLE _IOWR('J', 68, uint64_t)
#ifndef F_GETPROTECTIONCLASS
#define F_GETPROTECTIONCLASS 63
#define F_SETPROTECTIONCLASS 64
#endif
#ifndef F_BARRIERFSYNC
#define F_BARRIERFSYNC 85
#endif
#define PROTECTION_CLASS_C 3
#define PROTECTION_CLASS_D 4

#define CHECK(expr) do { \
	errno = 0; \
	if (!(expr)) { \
		int saved_errno = errno; \
		fprintf(stderr, "Failed at line %d: %s (errno %d: %s)\n", \
		    __LINE__, #expr, saved_errno, strerror(saved_errno)); \
		goto out; \
	} \
} while (0)

static int
check_rename(int dirfd, int filefd, int case_sensitive)
{
	struct stat file, original, empty, current;
	int second = -1, result = 1;
	char large[8192], readback[sizeof(large)];
	const char attr[] = "com.hakios.test.swap";
	const char *other = case_sensitive ? "FILE" : "other";

	memset(large, 0xa5, sizeof(large));
	CHECK(fstat(filefd, &file) == 0);
	if (!case_sensitive)
		CHECK(fstatat(dirfd, "FILE", &current, 0) == 0 && current.st_ino == file.st_ino);
	second = openat(dirfd, other, O_RDWR | O_CREAT | O_EXCL, 0600);
	CHECK(second >= 0);
	CHECK(fstat(second, &empty) == 0 && empty.st_ino != file.st_ino);
	CHECK(renameatx_np(dirfd, "file", dirfd, other, RENAME_EXCL) == -1 && errno == EEXIST);
	CHECK(fsetxattr(filefd, attr, large, sizeof(large), 0, XATTR_CREATE) == 0);
	CHECK(renameatx_np(dirfd, "file", dirfd, other, RENAME_SWAP) == 0);
	CHECK(fstatat(dirfd, other, &current, 0) == 0 && current.st_ino == file.st_ino);
	CHECK(fstatat(dirfd, "file", &current, 0) == 0 && current.st_ino == empty.st_ino);
	CHECK(fgetxattr(filefd, attr, readback, sizeof(readback), 0, 0) == sizeof(readback));
	CHECK(memcmp(large, readback, sizeof(large)) == 0);

	CHECK(mkdirat(dirfd, "one", 0700) == 0);
	CHECK(mkdirat(dirfd, "two", 0700) == 0);
	CHECK(mkdirat(dirfd, "one/nonempty", 0700) == 0);
	CHECK(mkdirat(dirfd, "one/nonempty/child", 0700) == 0);
	CHECK(mkdirat(dirfd, "one/nonempty/child/deep", 0700) == 0);
	CHECK(mkdirat(dirfd, "two/s", 0700) == 0);
	CHECK(fstatat(dirfd, "one/nonempty", &original, 0) == 0);
	CHECK(fstatat(dirfd, "two/s", &empty, 0) == 0);
	CHECK(renameatx_np(dirfd, "one/nonempty", dirfd, "two/s", RENAME_SWAP) == 0);
	CHECK(fstatat(dirfd, "one/nonempty", &current, 0) == 0 && current.st_ino == empty.st_ino);
	CHECK(fstatat(dirfd, "two/s", &current, 0) == 0 && current.st_ino == original.st_ino);
	CHECK(fstatat(dirfd, "two/s/child", &current, 0) == 0);
	CHECK(fstatat(dirfd, "two/s/..", &current, 0) == 0);
	CHECK(fstatat(dirfd, "two", &original, 0) == 0 && original.st_ino == current.st_ino);
	CHECK(renameatx_np(dirfd, "two", dirfd, "two/s/child/deep", RENAME_SWAP) == -1 && errno == EINVAL);
	result = 0;

out:
	unlinkat(dirfd, "one/nonempty/child/deep", AT_REMOVEDIR);
	unlinkat(dirfd, "two/s/child/deep", AT_REMOVEDIR);
	unlinkat(dirfd, "one/nonempty/child", AT_REMOVEDIR);
	unlinkat(dirfd, "two/s/child", AT_REMOVEDIR);
	unlinkat(dirfd, "one/nonempty", AT_REMOVEDIR);
	unlinkat(dirfd, "two/s", AT_REMOVEDIR);
	unlinkat(dirfd, "one", AT_REMOVEDIR);
	unlinkat(dirfd, "two", AT_REMOVEDIR);
	if (second >= 0) {
		close(second);
		unlinkat(dirfd, other, 0);
	}
	return result;
}

int
main(void)
{
	const char mountpoint[] = "/private/var";
	char directory[] = "/private/var/.hfs-compat.XXXXXX";
	struct statfs fs;
	struct attrlist attributes = {
		.bitmapcount = ATTR_BIT_MAP_COUNT,
		.volattr = ATTR_VOL_INFO | ATTR_VOL_CAPABILITIES,
	};
	struct {
		uint32_t length;
		vol_capabilities_attr_t caps;
	} volume;
	struct attrlist directory_attributes = {
		.bitmapcount = ATTR_BIT_MAP_COUNT,
		.commonattr = ATTR_CMN_OBJTYPE | ATTR_CMN_OWNERID | ATTR_CMN_GRPID |
		    ATTR_CMN_ACCESSMASK | ATTR_CMN_DATA_PROTECT_FLAGS,
	};
	struct {
		uint32_t length, type;
		uint32_t settings[4]; /* uid, gid, mode, protection class */
	} directory_info;
	struct attrlist bulk_attrs = {
		.bitmapcount = ATTR_BIT_MAP_COUNT,
		.commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_NAME | ATTR_CMN_OBJTYPE |
		    ATTR_CMN_DATA_PROTECT_FLAGS,
	};
	struct {
		uint32_t length;
		attribute_set_t returned;
		attrreference_t name;
		fsobj_type_t type;
		uint32_t protection_class;
		char strings[64];
	} bulk_info;
	uuid_t qualifier;
	acl_t acl = NULL, readback = NULL;
	acl_entry_t entry;
	acl_permset_t permissions;
	acl_flagset_t flags;
	acl_tag_t tag;
	uint64_t purgeable = 0;
	int dirfd = -1, fd = -1, result = 1;
	int created_dir = 0;

	CHECK(statfs(mountpoint, &fs) == 0);
	CHECK(strcmp(fs.f_fstypename, "hfs") == 0);
	CHECK(!(fs.f_flags & (MNT_RDONLY | MNT_CPROTECT)));
	CHECK(getattrlist(mountpoint, &attributes, &volume, sizeof(volume), 0) == 0);
	CHECK(volume.length == sizeof(volume));
	CHECK(volume.caps.valid[VOL_CAPABILITIES_INTERFACES] & VOL_CAP_INT_EXTENDED_SECURITY);
	CHECK(volume.caps.capabilities[VOL_CAPABILITIES_INTERFACES] & VOL_CAP_INT_EXTENDED_SECURITY);

	CHECK(mkdtemp(directory) != NULL);
	created_dir = 1;
	dirfd = open(directory, O_RDONLY | O_DIRECTORY);
	CHECK(dirfd >= 0);
	CHECK(getattrlist(directory, &directory_attributes, &directory_info,
	    sizeof(directory_info), 0) == 0);
	CHECK(directory_info.length == sizeof(directory_info));
	CHECK(directory_info.settings[3] == PROTECTION_CLASS_D);
	directory_attributes.commonattr &= ~ATTR_CMN_OBJTYPE;
	directory_info.settings[2] &= 07777;
	CHECK(setattrlist(directory, &directory_attributes, directory_info.settings,
	    sizeof(directory_info.settings), 0) == 0);
	CHECK(ffsctl(dirfd, APFSIOC_MARK_PURGEABLE, &purgeable, 0) == 0);

	fd = openat(dirfd, "file", O_RDWR | O_CREAT | O_EXCL, 0600);
	CHECK(fd >= 0);
	CHECK(write(fd, "hfs", 3) == 3);
	CHECK(fcntl(fd, F_SETPROTECTIONCLASS, PROTECTION_CLASS_C) == 0);
	CHECK(fcntl(fd, F_GETPROTECTIONCLASS) == PROTECTION_CLASS_D);
	CHECK(ffsctl(fd, APFSIOC_MARK_PURGEABLE, &purgeable, 0) == 0);
	CHECK(getattrlistbulk(dirfd, &bulk_attrs, &bulk_info, sizeof(bulk_info), 0) == 1);
	CHECK((bulk_info.returned.commonattr & ATTR_CMN_DATA_PROTECT_FLAGS) != 0);
	CHECK(bulk_info.protection_class == PROTECTION_CLASS_D);

	uuid_generate(qualifier);
	acl = acl_init(1);
	CHECK(acl != NULL && acl_create_entry(&acl, &entry) == 0);
	CHECK(acl_set_tag_type(entry, ACL_EXTENDED_ALLOW) == 0);
	CHECK(acl_set_qualifier(entry, qualifier) == 0);
	CHECK(acl_get_permset(entry, &permissions) == 0);
	CHECK(acl_add_perm(permissions, ACL_READ_DATA) == 0);
	CHECK(acl_get_flagset_np(entry, &flags) == 0);
	CHECK(acl_add_flag_np(flags, ACL_ENTRY_FILE_INHERIT) == 0);
	CHECK(acl_add_flag_np(flags, ACL_ENTRY_DIRECTORY_INHERIT) == 0);
	CHECK(acl_set_fd_np(dirfd, acl, ACL_TYPE_EXTENDED) == 0);
	readback = acl_get_fd_np(dirfd, ACL_TYPE_EXTENDED);
	CHECK(readback != NULL && acl_get_entry(readback, ACL_FIRST_ENTRY, &entry) == 0);
	CHECK(acl_get_tag_type(entry, &tag) == 0 && tag == ACL_EXTENDED_ALLOW);
	CHECK(acl_get_permset(entry, &permissions) == 0 && acl_get_perm_np(permissions, ACL_READ_DATA) == 1);
	CHECK(acl_get_flagset_np(entry, &flags) == 0);
	CHECK(acl_get_flag_np(flags, ACL_ENTRY_FILE_INHERIT) == 1);
	CHECK(acl_get_flag_np(flags, ACL_ENTRY_DIRECTORY_INHERIT) == 1);
	CHECK(check_rename(dirfd, fd,
	    volume.caps.capabilities[VOL_CAPABILITIES_FORMAT] & VOL_CAP_FMT_CASE_SENSITIVE) == 0);
	CHECK(fcntl(fd, F_FULLFSYNC) == 0);
	CHECK(fcntl(fd, F_BARRIERFSYNC) == 0);
	puts("HFS ACL, rename, protection class, purgeable hint and sync checks passed");
	result = 0;

out:
	if (readback != NULL)
		acl_free(readback);
	if (acl != NULL)
		acl_free(acl);
	if (fd >= 0) {
		close(fd);
		unlinkat(dirfd, "file", 0);
	}
	if (dirfd >= 0)
		close(dirfd);
	if (created_dir)
		rmdir(directory);
	return result;
}
