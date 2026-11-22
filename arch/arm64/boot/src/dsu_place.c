/* Maps are rebuilt every discovery. Invalid copies are skipped; publish only after all valid copies agree.
 * LP exports have no generation counter: physical scan order is not recency. */
/* Report the first differing extent, including both sides of a valid conflict. */
static void dsu_map_difference(const char *name, const struct dsu_map *a, const struct dsu_map *b)
{
	print("dsu: conflict %s bytes=%d/%d extents=%d/%d\n", name, a->bytes, b->bytes,
	      (uint64_t)a->n, (uint64_t)b->n);
	for (unsigned i = 0; i < a->n && i < b->n; i++) {
		if (a->extent[i].sector != b->extent[i].sector || a->extent[i].count != b->extent[i].count) {
			print("dsu: conflict %s extent=%d sector=%x/%x count=%d/%d (chosen/candidate)\n",
			      name, (uint64_t)i, a->extent[i].sector, b->extent[i].sector,
			      a->extent[i].count, b->extent[i].count);
			break;
		}
	}
}
static void dsu_print_maps(void)
{
	print("dsu: system_gsi %d bytes; userdata_gsi %d bytes, %d extents; dsudata_id=", dsu_bytes,
	      dsu_maps.data.bytes, (uint64_t)dsu_maps.data.n);
	for (unsigned i = 0; i < 32; i++) {
		static const char hex[] = "0123456789abcdef";
		char pair[3] = {hex[dsu_maps.identity[i] >> 4], hex[dsu_maps.identity[i] & 15], 0};
		print("%s", pair);
	}
	print("\n");
}

static int dsu_find(efi_block_io **userdata_out)
{
	efi_block_io *meta = partition_named("metadata"), *data = partition_named("userdata");
	static struct dsu_maps candidate, chosen;
	uint64_t found = 0, chosen_at = 0, conflicts = 0, bs, bytes, chunk = sizeof(ufs_buffer), overlap = DSU_MAX_METADATA + 4096;
	memset(&dsu_maps, 0, sizeof(dsu_maps));
	if (!meta || !data || !meta->media->block_size || data->media->block_size != 4096 ||
	    meta->media->last_block == ~0ULL || data->media->last_block >= ~0ULL / 4096 || chunk <= overlap)
		return 0;
	bs = meta->media->block_size;
	if (bs > 4096 || 4096 % bs || meta->media->last_block >= ~0ULL / bs)
		return 0;
	bytes = (meta->media->last_block + 1) * bs;
	for (uint64_t at = 0; at < bytes; at += chunk - overlap) {
		uint64_t n = bytes - at < chunk ? bytes - at : chunk;
		n -= n % bs;
		if (EFI_ERROR(meta->read_blocks(meta, meta->media->media_id, at / bs, n, ufs_buffer))) {
			print("dsu: metadata read failed at %x bytes=%d\n", at, n);
			return 0;
		}
		for (uint64_t b = 0; b + 4096 <= n && (b < chunk - overlap || at + n == bytes); b += 4096) {
			if (dsu_u32(ufs_buffer + b) != LP_GEOMETRY_MAGIC)
				continue;
			dsu_describe(ufs_buffer + b, n - b, at + b);
			dsu_diagnosing = 1;
			int valid = dsu_parse_into(ufs_buffer + b, n - b, (data->media->last_block + 1) * 8, &candidate);
			dsu_diagnosing = 0;
			if (!valid)
				continue;
			if (!found++) {
				chosen_at = at + b;
				memcpy(&chosen, &candidate, sizeof(chosen));
				print("dsu: LP at %x taken provisionally: valid map system=%d data=%d\n",
				      at+b, candidate.system.bytes, candidate.data.bytes);
			} else if (memcmp(&chosen.system, &candidate.system, sizeof(chosen.system)) ||
			           memcmp(&chosen.data, &candidate.data, sizeof(chosen.data))) {
				print("dsu: LP at %x valid but conflicts with LP at %x: system=%d data=%d\n",
				      at+b, chosen_at, candidate.system.bytes, candidate.data.bytes);
				dsu_map_difference("system_gsi", &chosen.system, &candidate.system);
				dsu_map_difference("userdata_gsi", &chosen.data, &candidate.data);
				conflicts++;
			} else {
				print("dsu: LP at %x skipped: valid duplicate map of %x; export identity %s\n", at+b, chosen_at,
				      memcmp(chosen.identity, candidate.identity, 32) ? "differs (retaining first identity)" : "agrees");
			}
		}
	}
	if (!found || conflicts) {
		print("dsu: %s: refusing discovery (valid=%d conflicts=%d)\n",
		      conflicts ? "conflicting complete LP maps" : "no valid LP map", found, conflicts);
		return 0;
	}
	print("dsu: LP at %x selected after full scan; valid copies=%d\n", chosen_at, found);
	memcpy(&dsu_maps, &chosen, sizeof(dsu_maps));
	dsu_print_maps();
	*userdata_out = data;
	return 1;
}

/* `n` bytes of the DSU image from byte `offset` (both whole blocks), through its extents */
static efi_status dsu_map_read(efi_block_io *data, const struct dsu_map *map, uint64_t offset, uint64_t n,
			       uint8_t *dest)
{
	uint64_t bs = data->media->block_size, image_at = 0;

	if (!bs || offset > map->bytes || n > map->bytes - offset || offset % bs || n % bs) {
		return 0x8000000000000002ULL; /* EFI_INVALID_PARAMETER */
	}
	for (unsigned x = 0; x < map->n && n > 0; x++) {
		uint64_t len = map->extent[x].count * 512;

		while (n > 0 && offset < image_at + len) {
			uint64_t at = map->extent[x].sector * 512 + (offset - image_at),
				 piece = image_at + len - offset;
			efi_status st;

			if (piece > n) {
				piece = n;
			}
			if (at % bs) {
				return 0x8000000000000002ULL;
			}
			st = data->read_blocks(data, data->media->media_id, at / bs, piece, dest);
			if (EFI_ERROR(st)) {
				return st;
			}
			dest += piece;
			offset += piece;
			n -= piece;
		}
		image_at += len;
	}
	return n == 0 ? 0 : 0x8000000000000002ULL;
}

static efi_status dsu_read(efi_block_io *data, uint64_t off, uint64_t n, uint8_t *dst)
{
	return dsu_map_read(data, &dsu_maps.system, off, n, dst);
}
