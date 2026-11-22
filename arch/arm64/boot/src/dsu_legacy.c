/* Unchanged system-only LP interpretation for dsudata=0 and OEM commands.
 * Never used to publish a dsudata capability. Strict discovery is dsu_find(). */
/* The extents of system_gsi from one lp_metadata found at `at` in buffer `p` (geometry first); 0 = none. */
static int
dsu_legacy_parse(const uint8_t *p, uint64_t room, uint64_t userdata_sectors)
{
	const uint8_t *h = p + 4096;
	uint32_t header_size, tables_size, po, pn, ps, eo, en, es;
	const uint8_t *t;

	if (room < 4096 + 256 || *(const uint32_t *)h != LP_HEADER_MAGIC) {
		return dsu_bad("legacy truncated/header magic", 4096, room, room >= 4224 ? dsu_u32(h) : 0, 0, 0);
	}
	header_size = *(const uint32_t *)(h + 8);
	tables_size = *(const uint32_t *)(h + 44);
	if (header_size < 128 || header_size > 256 || tables_size > room - 4096 - header_size) {
		return dsu_bad("legacy header/table size", 4096+8, header_size, tables_size, room, 0);
	}
	t = h + header_size;
	po = *(const uint32_t *)(h + 80), pn = *(const uint32_t *)(h + 84), ps = *(const uint32_t *)(h + 88);
	eo = *(const uint32_t *)(h + 92), en = *(const uint32_t *)(h + 96), es = *(const uint32_t *)(h + 100);
	if (ps < 52 || es < 24 || (uint64_t)po + (uint64_t)pn * ps > tables_size || (uint64_t)eo + (uint64_t)en * es > tables_size) {
		return dsu_bad("legacy table bounds/stride", 4096+80, po, pn, ps, tables_size);
	}
	for (uint32_t i = 0; i < pn; i++) {
		const uint8_t *e = t + po + (uint64_t)i * ps;
		static const char want[] = "system_gsi";
		uint32_t first, n;
		uint64_t bytes = 0;
		unsigned k = 0;

		while (k < sizeof(want) && e[k] == (uint8_t)want[k]) {
			k++;
		}
		if (k != sizeof(want)) {
			continue;
		}
		first = *(const uint32_t *)(e + 40);
		n = *(const uint32_t *)(e + 44);
		if (n == 0 || n > DSU_MAX_EXTENTS || (uint64_t)first + n > en) {
			return dsu_bad("legacy system extent range", (uint64_t)(e-p)+40, first, n, en, 0);
		}
		for (uint32_t x = 0; x < n; x++) {
			const uint8_t *ex = t + eo + (uint64_t)(first + x) * es;
			uint64_t count = dsu_u64(ex), sector = dsu_u64(ex + 12);

			/* (not "sector + count > userdata_sectors": a start or a length near 2^64 makes that sum small) */
			if (*(const uint32_t *)(ex + 8) != 0 /* linear */ || count > userdata_sectors || sector > userdata_sectors - count) {
				return dsu_bad("legacy system extent type/bounds", (uint64_t)(ex-p), sector, count, userdata_sectors, dsu_u32(ex+8));
			}
			dsu_extent[x].sector = sector;
			dsu_extent[x].count = count;
			bytes += count * 512;
		}
		dsu_extents = n;
		dsu_bytes = bytes;
		return 1;
	}
	return dsu_bad("legacy no system_gsi", 4096+header_size+po, pn, 0, 0, 0);
}
/* Find system_gsi's extents; 1 if there is exactly one plausible copy of the metadata (older ones a rename left are ignored when they agree). */
static int
dsu_find_legacy(efi_block_io **userdata_out)
{
	efi_block_io *meta = partition_named("metadata"), *data = partition_named("userdata");
	uint64_t bs, meta_bytes, chunk = sizeof(ufs_buffer), found = 0;
	uint64_t first_bytes = 0, first_extents = 0, first_sector = 0;

	if (meta == NULL || data == NULL) {
		print("dsu: no %s partition\n", meta == NULL ? "metadata" : "userdata");
		return 0;
	}
	bs = meta->media->block_size;
	meta_bytes = (meta->media->last_block + 1) * bs;
	for (uint64_t at = 0; at < meta_bytes; at += chunk - 64 * 1024) {
		uint64_t n = meta_bytes - at < chunk ? meta_bytes - at : chunk;

		n -= n % bs;
		if (EFI_ERROR(meta->read_blocks(meta, meta->media->media_id, at / bs, n, ufs_buffer))) {
			print("dsu: metadata read failed at %x\n", at);
			return 0;
		}
		/* only blocks in the first part of the window start a copy: the last 64 KB are read again next time */
		for (uint64_t b = 0; b + 4096 <= n && (b < chunk - 64 * 1024 || at + n == meta_bytes); b += 4096) {
			if (*(const uint32_t *)(ufs_buffer + b) != LP_GEOMETRY_MAGIC)
				continue;
			dsu_describe(ufs_buffer + b, n - b, at + b);
			dsu_diagnosing = 1;
			int valid = dsu_legacy_parse(ufs_buffer + b, n - b, (data->media->last_block + 1) * data->media->block_size / 512);
			dsu_diagnosing = 0;
			if (!valid) continue;
			print("dsu: LP at %x taken by HEAD system-only rules (checksums informational)\n", at+b);
			print("dsu: lp_metadata at %x of metadata: system_gsi %d bytes in %d extents, the first at sector %x\n",
			    at + b, dsu_bytes, (uint64_t)dsu_extents, dsu_extent[0].sector);
			if (found++ == 0) {
				first_bytes = dsu_bytes, first_extents = dsu_extents, first_sector = dsu_extent[0].sector;
			} else if (dsu_bytes != first_bytes || dsu_extents != first_extents || dsu_extent[0].sector != first_sector) {
				print("dsu: two different copies of the metadata: not choosing\n");
				return 0;
			}
		}
	}
	if (found == 0) {
		print("dsu: no lp_metadata with a system_gsi in the metadata partition\n");
		return 0;
	}
	*userdata_out = data;
	return 1;
}
