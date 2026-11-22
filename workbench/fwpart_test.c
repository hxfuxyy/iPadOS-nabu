/* Exercise the kernel FAT reader against a regular file opened read-only. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unicode/unorm2.h>
#include <unicode/ustring.h>

static bool
fat_name_equal(const uint16_t *disk, size_t units, const char *name, size_t len)
{
	UChar utf16[255 * 2], a[255 * 4], b[255 * 4];
	int32_t converted;
	UErrorCode error = U_ZERO_ERROR;
	const UNormalizer2 *fold = unorm2_getNFKCCasefoldInstance(&error);

	u_strFromUTF8(utf16, sizeof(utf16) / sizeof(*utf16), &converted, name, (int32_t)len, &error);
	if (U_FAILURE(error)) {
		return false;
	}
	int32_t first = unorm2_normalize(fold, disk, (int32_t)units, a, sizeof(a) / sizeof(*a), &error);
	int32_t second = unorm2_normalize(fold, utf16, converted, b, sizeof(b) / sizeof(*b), &error);
	return U_SUCCESS(error) && first == second && memcmp(a, b, first * sizeof(*a)) == 0;
}

#include "../drivers/board/fwpart_fat.h"

struct disk {
	int fd;
	uint64_t size;
};

static int
read_disk(void *context, uint64_t offset, void *dst, size_t size)
{
	const struct disk *disk = context;

	assert(offset <= disk->size && size <= disk->size - offset);
	return pread(disk->fd, dst, size, (off_t)offset) == (ssize_t)size ? 0 : EIO;
}

int
main(int argc, char **argv)
{
	assert(argc >= 3 && argc % 2 == 1);
	struct disk disk = { .fd = open(argv[1], O_RDONLY) };
	struct stat st;
	assert(disk.fd >= 0 && fstat(disk.fd, &st) == 0);
	disk.size = st.st_size;
	struct fat_volume volume = { .read = read_disk, .context = &disk };
	int type = atoi(argv[2]);
	if (!type) {
		assert(fat_mount(&volume, disk.size) == EINVAL);
		close(disk.fd);
		return 0;
	}
	assert(fat_mount(&volume, disk.size) == 0 && volume.type == (unsigned)type);
	struct fat_entry image;
	assert(fat_find(&volume, volume.root_cluster, "iMaGe", 5, true, &image) == 0);
	for (int i = 3; i < argc; i += 2) {
		const char *name = argv[i], *expected = argv[i + 1];
		struct fat_entry file;
		int error = fat_lookup(&volume, image.cluster, name, &file);

		if (strcmp(expected, "!missing") == 0) {
			assert(error == ENOENT);
			continue;
		}
		if (strcmp(expected, "!invalid-path") == 0) {
			assert(error == EINVAL);
			continue;
		}
		assert(error == 0);
		uint8_t *actual = malloc(file.size ? file.size : 1);
		assert(actual != NULL);
		error = fat_read_file(&volume, &file, actual);
		if (strcmp(expected, "!invalid-chain") == 0) {
			assert(error == EINVAL);
		} else {
			assert(error == 0);
			int fd = open(expected, O_RDONLY);
			assert(fd >= 0 && fstat(fd, &st) == 0 && st.st_size == file.size);
			for (size_t at = 0; at < file.size;) {
				uint8_t buf[8192];
				size_t len = file.size - at;
				if (len > sizeof(buf)) {
					len = sizeof(buf);
				}
				assert(read(fd, buf, len) == (ssize_t)len && memcmp(buf, actual + at, len) == 0);
				at += len;
			}
			close(fd);
		}
		free(actual);
	}
	printf("FAT%d, %u-byte clusters: %d checks passed\n", type, volume.cluster_size, (argc - 3) / 2);
	close(disk.fd);
	return 0;
}
