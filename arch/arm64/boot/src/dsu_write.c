/* Part of the loader (included by loader.c, not compiled alone): the system image written through its extents, and
 * nowhere else. */
/*
 * Write `n` bytes (whole blocks) at byte `offset` of system_gsi, and nowhere else: each piece is put
 * where the extents say that part of the image lives, and read back. 1 if all went in and came
 * back the same.
 */
static uint8_t dsu_check[8u << 20] __attribute__((aligned(4096)));

static int dsu_verify(efi_block_io *data, uint64_t lba, uint64_t n, const uint8_t *src)
{
	flush_dcache((uint64_t)(uintptr_t)dsu_check, (uint64_t)(uintptr_t)dsu_check + n);
	if (EFI_ERROR(data->read_blocks(data, data->media->media_id, lba, n, dsu_check)))
		return 0;
	flush_dcache((uint64_t)(uintptr_t)dsu_check, (uint64_t)(uintptr_t)dsu_check + n);
	return !memcmp(dsu_check, src, n);
}

static efi_status
dsu_flush(efi_block_io *bio)
{
	efi_status status = bio->flush_blocks ? bio->flush_blocks(bio) : (EFI_ERROR_BIT | 3);
	return status == (EFI_ERROR_BIT | 3) && !bio->media->write_caching ? 0 : status;
}

static int dsu_map_write(efi_block_io *data, const struct dsu_map *map, uint64_t offset, const uint8_t *src, uint64_t n)
{
	uint64_t bs = data->media->block_size, image_at = 0;

	if ((data->media->write_caching && !data->flush_blocks) || bs < 512 || bs > 4096 || (bs & (bs - 1)) || map->n > DSU_MAX_EXTENTS ||
	    data->media->last_block >= ~0ULL / bs || offset % bs || n % bs || offset > map->bytes ||
	    n > map->bytes - offset) {
		print("dsu: patch at %x of %d bytes: not whole blocks inside the image\n", offset, n);
		return 0;
	}

	uint64_t total = 0;
	for (unsigned x = 0; x < map->n; x++) {
		uint64_t sector = map->extent[x].sector, count = map->extent[x].count;
		if (!count || sector > ~0ULL / 512 || count > ~0ULL / 512 || sector * 512 % bs || count * 512 % bs ||
		    count > (data->media->last_block + 1) * (bs / 512) ||
		    sector > (data->media->last_block + 1) * (bs / 512) - count || total > ~0ULL - count * 512)
			return 0;
		total += count * 512;
	}
	if (total != map->bytes)
		return 0;
	for (unsigned x = 0; x < map->n && n > 0; x++) {
		uint64_t len = map->extent[x].count * 512, start = map->extent[x].sector * 512;

		if (offset >= image_at + len) {
			image_at += len;
			continue;
		}
		while (n > 0 && offset < image_at + len) {
			uint64_t at = start + (offset - image_at);
			uint64_t piece = image_at + len - offset;

			if (piece > n) {
				piece = n;
			}
			if (piece > sizeof(dsu_check)) {
				piece = sizeof(dsu_check);
			}
			clean_dcache((uint64_t)(uintptr_t)src, (uint64_t)(uintptr_t)src + piece);
			if (at % bs ||
			    EFI_ERROR(data->write_blocks(data, data->media->media_id, at / bs, piece, (void *)src)) ||
			    EFI_ERROR(dsu_flush(data)) ||
			    !dsu_verify(data, at / bs, piece, src)) {
				print("dsu: patch: writing %d bytes at sector %x failed or did not read back\n", piece,
				      at / 512);
				return 0;
			}
			src += piece;
			offset += piece;
			n -= piece;
		}
		image_at += len;
	}
	return n == 0;
}

static int dsu_write(efi_block_io *data, uint64_t off, const uint8_t *src, uint64_t n)
{
	return dsu_map_write(data, &dsu_maps.system, off, src, n);
}

/* The capability is a binding to an installer-verified export identity, not an
 * instruction to choose one of several conflicting/stale scan candidates. */
static int dsu_identity_matches(const char *id)
{
	static const char hex[] = "0123456789abcdef";
	for (unsigned i = 0; i < 32; i++)
		if (id[2 * i] != hex[dsu_maps.identity[i] >> 4] || id[2 * i + 1] != hex[dsu_maps.identity[i] & 15])
			return 0;
	return id[64] == 0;
}
static efi_status dsu_data_request(efi_block_io *bio, uint32_t op, uint64_t lba, uint64_t count, uint8_t *buffer,
				   uint64_t capacity, int writable)
{
	const struct dsu_map *m = &dsu_maps.data;
	if (op == 2 && !lba && !count && writable)
		return dsu_flush(bio);
	if (!count || count > capacity / 4096 || lba >= m->bytes / 4096 || count > m->bytes / 4096 - lba) {
		print("dsudata: request outside userdata_gsi REFUSED\n");
		return 0x8000000000000002ULL;
	}
	if (op == 0)
		return dsu_map_read(bio, m, lba * 4096, count * 4096, buffer);
	if (op != 1 || !writable) {
		print("dsudata: write without capability REFUSED\n");
		return 0x800000000000000FULL;
	}
	return dsu_map_write(bio, m, lba * 4096, buffer, count * 4096) ? 0 : 0x8000000000000007ULL;
}

static int
dsu_hfs_signature(const uint8_t *p)
{
	return (p[0] == 'H' && (p[1] == '+' || p[1] == 'X')) || (p[0] == 'B' && p[1] == 'D');
}

static uint32_t
dsu_hfs_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
