/* Qualcomm firmware from the read-only Android modem partition. */
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/unicode.h>
#include <sys/utfconv.h>

#include <kern/kalloc.h>
#include <pexpert/pexpert.h>

#include <sys/board/fwpart.h>
#include <sys/board/input.h>

static bool
fat_name_equal(const uint16_t *disk, size_t units, const char *name, size_t len)
{
	uint8_t utf8[255 * 3];
	size_t bytes;
	bool equal;

	return utf8_encodestr(disk, units * sizeof(*disk), utf8, &bytes, sizeof(utf8), 0, UTF_NO_NULL_TERM) == 0 &&
	       utf8_normalizeOptCaseFoldAndCompare((const char *)utf8, bytes, name, len, false, &equal) == 0 && equal;
}

#include "fwpart_fat.h"

static int
fwpart_read(void *context, uint64_t offset, void *dst, size_t size)
{
	return hakios_ufs_read_partition_exact(context, offset, dst, size, NULL);
}

static int
fwpart_image(struct fat_volume *volume, const char *partition, struct fat_entry *image)
{
	uint64_t bytes;
	int error = hakios_ufs_read_partition_exact(partition, 0, NULL, 0, &bytes);

	if (error) {
		return error;
	}
	volume->read = fwpart_read;
	volume->context = __DECONST(void *, partition);
	error = fat_mount(volume, bytes);
	if (error) {
		return error;
	}
	return fat_find(volume, volume->root_cluster, "image", 5, true, image);
}

const char *
hakios_fwpart_find(const char *name, const char *also, const char *after)
{
	static const char *const partitions[] = { "modem_a", "modem_b" };
	char suffix[16] = { 0 };
	unsigned first = 0, end = 2;
	const char *found = NULL;

	if (PE_parse_boot_arg_str("androidboot.slot_suffix", suffix, sizeof(suffix))) {
		if (strcmp(suffix, "_a") == 0) {
			end = 1;
		} else if (strcmp(suffix, "_b") == 0) {
			first = 1;
		}
	}
	if (after != NULL) {
		first = after == partitions[0] ? 1 : 2;
	}
	if (first >= end) {
		return NULL;
	}
	struct fat_volume *volume = kalloc_data(sizeof(*volume), Z_WAITOK);
	if (volume == NULL) {
		return NULL;
	}
	for (unsigned i = first; i < end; i++) {
		const char *part = partitions[i];
		struct fat_entry image, file;

		if (fwpart_image(volume, part, &image) == 0 &&
		    fat_lookup(volume, image.cluster, name, &file) == 0 && file.size &&
		    (also == NULL || (fat_lookup(volume, image.cluster, also, &file) == 0 && file.size))) {
			printf("fwpart: /dev/ufs_%s found, FAT%u, %u bytes per cluster\n",
			    part, volume->type, volume->cluster_size);
			found = part;
			break;
		}
	}
	kfree_data(volume, sizeof(*volume));
	return found;
}

const uint8_t *
hakios_fwpart_read(const char *partition, const char *name, uint64_t limit, uint64_t *size)
{
	if (partition == NULL) {
		return NULL;
	}
	struct fat_volume *volume = kalloc_data(sizeof(*volume), Z_WAITOK);
	if (volume == NULL) {
		return NULL;
	}
	struct fat_entry image, file;
	uint8_t *data = NULL;

	if (fwpart_image(volume, partition, &image) == 0 &&
	    fat_lookup(volume, image.cluster, name, &file) == 0 &&
	    file.size && file.size <= limit && file.size <= (uint64_t)volume->clusters * volume->cluster_size) {
		data = kalloc_data(file.size, Z_WAITOK);
		if (data != NULL) {
			int error = fat_read_file(volume, &file, data);
			if (error) {
				printf("fwpart: /dev/ufs_%s: %s/%s: read error %d\n", partition, HAKIOS_FWPART_IMAGE, name, error);
				kfree_data(data, file.size);
			} else {
				*size = file.size;
				printf("fwpart: /dev/ufs_%s: opened %s/%s (%u bytes)\n",
				    partition, HAKIOS_FWPART_IMAGE, name, file.size);
			}
		}
	}
	kfree_data(volume, sizeof(*volume));
	return data;
}
