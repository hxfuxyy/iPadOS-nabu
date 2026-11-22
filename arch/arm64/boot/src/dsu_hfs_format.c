/* Empty HFSX, matching workbench/hfs_image.py. Included after dsu_write.c. */
enum {
	DSU_HFS_BLOCK = 4096,
	DSU_HFS_HEADER = 1024,
	DSU_HFS_ALT = 3072,
	DSU_HFS_MIB_BLOCKS = (1024 * 1024) / DSU_HFS_BLOCK,
	DSU_HFS_STAMP = 3856809600u,
};

static uint8_t dsu_hfs_buffer[1024 * 1024] __attribute__((aligned(4096)));
static const char dsu_hfs_label[] = "HakiOSData";
static const char dsu_hfs_format_intent[] = "HakiOS HFSX format pending";

struct dsu_hfs_layout {
	uint32_t bitmap_blocks;
	uint32_t extents_blocks, catalog_blocks, attributes_blocks;
	uint32_t extents_clump, catalog_clump, attributes_clump;
	uint32_t extents, catalog, attributes, next;
};

static struct dsu_hfs_layout
dsu_hfs_layout(uint32_t total)
{
	const uint32_t mib = DSU_HFS_MIB_BLOCKS;
	struct dsu_hfs_layout layout = {
		.bitmap_blocks = (total + DSU_HFS_BLOCK * 8 - 1) / (DSU_HFS_BLOCK * 8),
		.extents_blocks = 16, .catalog_blocks = 32, .attributes_blocks = 32,
		.extents_clump = 16, .catalog_clump = 32, .attributes_clump = 32,
	};
	/* Use the newfs_hfs 16 GiB table row for the DSU large-volume layout. */
	if (total >= 16u * 1024 * mib) {
		layout.extents_blocks = 8 * mib;
		layout.catalog_blocks = 64 * mib;
		layout.attributes_blocks = 84 * mib;
		layout.extents_clump = 5 * mib;
		layout.catalog_clump = 32 * mib;
		layout.attributes_clump = 64 * mib;
	}
	layout.extents = 1 + layout.bitmap_blocks;
	layout.catalog = layout.extents + layout.extents_blocks;
	layout.attributes = layout.catalog + layout.catalog_blocks;
	layout.next = layout.attributes + layout.attributes_blocks;
	return layout;
}

static void
dsu_hfs_put16(uint8_t *p, uint16_t v)
{
	p[0] = v >> 8;
	p[1] = v;
}

static void
dsu_hfs_put32(uint8_t *p, uint32_t v)
{
	dsu_hfs_put16(p, v >> 16);
	dsu_hfs_put16(p + 2, v);
}

static void
dsu_hfs_fork(uint8_t *p, uint32_t start, uint32_t blocks, uint32_t clump)
{
	uint32_t bytes = blocks * DSU_HFS_BLOCK;

	dsu_hfs_put32(p + 4, bytes);  /* low half of logical size */
	dsu_hfs_put32(p + 8, clump * DSU_HFS_BLOCK);
	dsu_hfs_put32(p + 12, blocks);
	dsu_hfs_put32(p + 16, start);
	dsu_hfs_put32(p + 20, blocks);
}

static void
dsu_hfs_tree_header(uint8_t *node, unsigned size, unsigned max_key, unsigned nodes,
    unsigned clump_bytes, int catalog, int extents)
{
	uint8_t *header = node + 14;

	node[8] = 1;  /* header node, three records */
	dsu_hfs_put16(node + 10, 3);
	if (catalog) {
		dsu_hfs_put16(header, 1);      /* height */
		dsu_hfs_put32(header + 2, 1);  /* root */
		dsu_hfs_put32(header + 6, 2);  /* leaf records */
		dsu_hfs_put32(header + 10, 1); /* first leaf */
		dsu_hfs_put32(header + 14, 1); /* last leaf */
	}
	dsu_hfs_put16(header + 18, size);
	dsu_hfs_put16(header + 20, max_key);
	dsu_hfs_put32(header + 22, nodes);
	dsu_hfs_put32(header + 26, nodes - (catalog ? 2 : 1));
	dsu_hfs_put32(header + 32, clump_bytes);
	header[37] = extents ? 0 : 0xbc; /* binary compare */
	dsu_hfs_put32(header + 38, extents ? 2 : 6); /* big keys, variable index keys except extents */
	node[248] = catalog ? 0xc0 : 0x80;
	dsu_hfs_put16(node + size - 2, 14);
	dsu_hfs_put16(node + size - 4, 120);
	dsu_hfs_put16(node + size - 6, 248);
	dsu_hfs_put16(node + size - 8, size - 8);
}

static unsigned
dsu_hfs_unicode(uint8_t *p)
{
	unsigned chars = sizeof(dsu_hfs_label) - 1;

	dsu_hfs_put16(p, chars);
	for (unsigned i = 0; i < chars; i++)
		dsu_hfs_put16(p + 2 + 2 * i, dsu_hfs_label[i]);
	return 2 + 2 * chars;
}

static void
dsu_hfs_catalog_leaf(uint8_t *node, unsigned size)
{
	unsigned pos = 14;
	uint8_t *record = node + pos;

	node[8] = 0xff; /* leaf */
	node[9] = 1;
	dsu_hfs_put16(node + 10, 2);
	dsu_hfs_put16(node + size - 2, pos);

	/* Root folder key (parent 1, volume label) and folder record (CNID 2). */
	unsigned name_bytes = dsu_hfs_unicode(record + 6);
	dsu_hfs_put16(record, 4 + name_bytes);
	dsu_hfs_put32(record + 2, 1);
	pos += 6 + name_bytes;
	record = node + pos;
	dsu_hfs_put16(record, 1);
	dsu_hfs_put16(record + 2, 0x10);
	dsu_hfs_put32(record + 8, 2);
	for (unsigned i = 0; i < 4; i++)
		dsu_hfs_put32(record + 12 + 4 * i, DSU_HFS_STAMP);
	dsu_hfs_put16(record + 42, 0040755);
	pos += 88;

	/* Root folder thread key (CNID 2, empty name) and parent/label record. */
	dsu_hfs_put16(node + size - 4, pos);
	record = node + pos;
	dsu_hfs_put16(record, 6);
	dsu_hfs_put32(record + 2, 2);
	dsu_hfs_put16(record + 8, 3);
	dsu_hfs_put32(record + 12, 1);
	pos += 16 + dsu_hfs_unicode(record + 16);
	dsu_hfs_put16(node + size - 6, pos);
}

/* Write the initialized nodes, then clear unused nodes from any old format. */
static int
dsu_hfs_write_tree(efi_block_io *data, uint32_t start, uint32_t blocks,
    const uint8_t *nodes, uint32_t initialized)
{
	const struct dsu_map *map = &dsu_maps.data;
	const uint32_t block = DSU_HFS_BLOCK;
	uint8_t *buf = dsu_hfs_buffer;

	if (!dsu_map_write(data, map, (uint64_t)start * block, nodes, initialized * block))
		return 0;
	memset(buf, 0, sizeof(dsu_hfs_buffer));
	for (uint32_t i = initialized; i < blocks;) {
		uint32_t count = blocks - i;
		if (count > sizeof(dsu_hfs_buffer) / block)
			count = sizeof(dsu_hfs_buffer) / block;
		if (!dsu_map_write(data, map, (uint64_t)(start + i) * block, buf, count * block))
			return 0;
		i += count;
	}
	return 1;
}

static int
dsu_hfs_write_metadata(efi_block_io *data, uint32_t total,
    const struct dsu_hfs_layout *layout)
{
	const struct dsu_map *map = &dsu_maps.data;
	const uint32_t block = DSU_HFS_BLOCK;
	uint32_t bitmap_blocks = layout->bitmap_blocks;
	uint32_t next = layout->next;
	uint8_t *buf = dsu_hfs_buffer;

	for (uint32_t i = 0; i < bitmap_blocks;) {
		uint32_t count = bitmap_blocks - i;
		if (count > sizeof(dsu_hfs_buffer) / block)
			count = sizeof(dsu_hfs_buffer) / block;
		uint32_t bytes = count * block;
		uint32_t first_bit = i * block * 8;

		/* Reserve both header blocks, all metadata, and padding beyond the volume. */
		for (uint32_t j = 0; j < bytes; j++) {
			uint32_t bit = first_bit + 8 * j;

			if (bit + 7 < next || bit >= total - 1) {
				buf[j] = 0xff;
			} else if (bit >= next && bit + 7 < total - 1) {
				buf[j] = 0;
			} else {
				buf[j] = 0;
				for (unsigned k = 0; k < 8; k++)
					if (bit + k < next || bit + k >= total - 1)
						buf[j] |= 0x80 >> k;
			}
		}
		if (!dsu_map_write(data, map, (uint64_t)(1 + i) * block, buf, bytes))
			return 0;
		i += count;
	}

	memset(buf, 0, sizeof(dsu_hfs_buffer));
	dsu_hfs_tree_header(buf, block, 10, layout->extents_blocks, layout->extents_clump * block, 0, 1);
	if (!dsu_hfs_write_tree(data, layout->extents, layout->extents_blocks, buf, 1))
		return 0;
	dsu_hfs_tree_header(buf, 2 * block, 516, layout->catalog_blocks / 2, layout->catalog_clump * block, 1, 0);
	dsu_hfs_catalog_leaf(buf + 2 * block, 2 * block);
	if (!dsu_hfs_write_tree(data, layout->catalog, layout->catalog_blocks, buf, 4))
		return 0;
	dsu_hfs_tree_header(buf, 2 * block, 266, layout->attributes_blocks / 2, layout->attributes_clump * block, 0, 0);
	return dsu_hfs_write_tree(data, layout->attributes, layout->attributes_blocks, buf, 2);
}

/* Run only for the userdata Block I/O returned by this run's successful dsu_find().
 * Return success for an existing HFS volume or a fully initialized new one. */
static int
dsu_hfs_prepare(efi_block_io *data)
{
	const struct dsu_map *map = &dsu_maps.data;
	const uint32_t block = DSU_HFS_BLOCK;
	const uint64_t size = map->bytes;
	uint8_t *buf = dsu_hfs_buffer;
	uint8_t vh[512] = {0};

	if (size < 8u * 1024 * 1024 || size > (1ULL << 40) || size % block)
		return 0;
	const uint32_t total = (uint32_t)(size / block);
	const struct dsu_hfs_layout layout = dsu_hfs_layout(total);
	const uint32_t next = layout.next;

	dsu_hfs_put32(vh, 0x48580005);       /* HFSX version 5 */
	dsu_hfs_put32(vh + 4, 0x100);       /* clean, non-journaled */
	dsu_hfs_put32(vh + 8, 0x31302e30);  /* lastMountedVersion: 10.0 */
	dsu_hfs_put32(vh + 16, DSU_HFS_STAMP);
	dsu_hfs_put32(vh + 20, DSU_HFS_STAMP);
	dsu_hfs_put32(vh + 28, DSU_HFS_STAMP);
	dsu_hfs_put32(vh + 40, block);
	dsu_hfs_put32(vh + 44, total);
	dsu_hfs_put32(vh + 48, total - next - 1);
	dsu_hfs_put32(vh + 52, next);
	dsu_hfs_put32(vh + 56, block);
	dsu_hfs_put32(vh + 60, block);
	dsu_hfs_put32(vh + 64, 16);
	dsu_hfs_put32(vh + 76, 1);
	dsu_hfs_fork(vh + 112, 1, layout.bitmap_blocks, layout.bitmap_blocks);
	dsu_hfs_fork(vh + 192, layout.extents, layout.extents_blocks, layout.extents_clump);
	dsu_hfs_fork(vh + 272, layout.catalog, layout.catalog_blocks, layout.catalog_clump);
	dsu_hfs_fork(vh + 352, layout.attributes, layout.attributes_blocks, layout.attributes_clump);

	if (EFI_ERROR(dsu_map_read(data, map, 0, block, buf)))
		return 0;
	/* Preserve recognizable HFS even when its geometry needs repair. */
	const uint8_t *primary = buf + DSU_HFS_HEADER;
	if (dsu_hfs_signature(primary)) {
		uint32_t format = dsu_hfs_be32(primary);
		uint32_t allocation = dsu_hfs_be32(primary + 40);
		uint32_t blocks = dsu_hfs_be32(primary + 44);

		if ((format == 0x48580005 || format == 0x482b0004) &&
		    allocation >= 512 && !(allocation & (allocation - 1)) &&
		    blocks && (uint64_t)allocation * blocks <= size &&
		    dsu_hfs_be32(primary + 48) <= blocks)
			return 1;
		print("dsudata: recognizable HFS primary needs repair; preserved\n");
		return 0;
	}
	memset(buf + block, 0, block);
	memcpy(buf + block, dsu_hfs_format_intent, sizeof(dsu_hfs_format_intent));
	int pending = !memcmp(buf, buf + block, block);
	if (EFI_ERROR(dsu_map_read(data, map, size - block, block, buf)))
		return 0;
	if (dsu_hfs_signature(buf + DSU_HFS_ALT) &&
	    (!pending || memcmp(buf + DSU_HFS_ALT, vh, sizeof(vh)))) {
		print("dsudata: existing HFS alternate header preserved; primary needs repair\n");
		return 0;
	}

	/* Record intent before replacing metadata. A retry can finish even after
	 * the alternate header is written. Commit by replacing the intent with
	 * the primary header only after all metadata has been flushed and verified. */
	if ((!pending && !dsu_map_write(data, map, 0, buf + block, block)) ||
	    !dsu_hfs_write_metadata(data, total, &layout))
		return 0;
	memset(buf, 0, block);
	memcpy(buf + DSU_HFS_ALT, vh, sizeof(vh));
	if (!dsu_map_write(data, map, size - block, buf, block))
		return 0;
	memset(buf, 0, block);
	memcpy(buf + DSU_HFS_HEADER, vh, sizeof(vh));
	if (!dsu_map_write(data, map, 0, buf, block))
		return 0;
	print("dsudata: formatted empty HFS+ (%d bytes)\n", size);
	return 1;
}

static int
dsu_hfs_install(const uint8_t *src, uint64_t bytes)
{
	enum { block = 4096, header = 1024, alt = 3072, identity_size = 64 };
	efi_block_io *data;
	char identity[identity_size + 1];
	const uint8_t *vh = src + header;
	uint64_t prefix, size;
	uint32_t blocks;
	const char compact_magic[] = "HakiOS HFSX compact v1";
	int compact;

	if (bytes < 3 * block + identity_size || (bytes - identity_size) % block)
		return 0;
	compact = !memcmp(src, compact_magic, sizeof(compact_magic));
	prefix = bytes - block - identity_size;
	memcpy(identity, src + prefix + block, identity_size);
	identity[identity_size] = 0;

	/* Accept current HFSX packages and existing HFS+ packages. */
	uint32_t format = dsu_hfs_be32(vh);
	if ((format != 0x48580005 && format != 0x482b0004) || dsu_hfs_be32(vh + 4) != 0x100 ||
	    dsu_hfs_be32(vh + 32) || dsu_hfs_be32(vh + 36) || dsu_hfs_be32(vh + 40) != block ||
	    memcmp(vh, src + prefix + alt, 512))
		return 0;
	blocks = dsu_hfs_be32(vh + 44);
	size = (uint64_t)blocks * block;
	if (size < 8u * 1024 * 1024 || size > (1ULL << 40) || prefix > size - block)
		return 0;
	const struct dsu_hfs_layout layout = dsu_hfs_layout(blocks);
	if (compact) {
		uint8_t forks[5 * 80] = {0};

		/* Compact packages contain the bitmap and each tree's initialized
		 * nodes. Derive all write offsets from the known formatter layout. */
		dsu_hfs_fork(forks, 1, layout.bitmap_blocks, layout.bitmap_blocks);
		dsu_hfs_fork(forks + 80, layout.extents, layout.extents_blocks, layout.extents_clump);
		dsu_hfs_fork(forks + 160, layout.catalog, layout.catalog_blocks, layout.catalog_clump);
		dsu_hfs_fork(forks + 240, layout.attributes, layout.attributes_blocks, layout.attributes_clump);
		if (format != 0x48580005 || layout.next >= blocks ||
		    prefix / block != layout.bitmap_blocks + 8 ||
		    dsu_hfs_be32(vh + 52) != layout.next ||
		    dsu_hfs_be32(vh + 48) != blocks - layout.next - 1 ||
		    memcmp(vh + 112, forks, sizeof(forks)))
			return 0;
	} else if (dsu_hfs_be32(vh + 52) != prefix / block ||
	    dsu_hfs_be32(vh + 48) != blocks - prefix / block - 1) {
		return 0;
	}
	if (!dsu_find(&data) || dsu_maps.data.bytes != size || !dsu_identity_matches(identity))
		return 0;

	const struct dsu_map *map = &dsu_maps.data;
	extern int dsu_hfs_force;
	/* An existing volume is replaced only when asked ("oem dsu hfs force"): a fresh one left dirty by a panic */
	if (EFI_ERROR(dsu_map_read(data, map, 0, block, dsu_check)) || (!dsu_hfs_force && dsu_hfs_signature(dsu_check + header)) ||
	    EFI_ERROR(dsu_map_read(data, map, size - block, block, dsu_check)))
		return 0;
	/* A matching backup is permitted when retrying an interrupted installation. */
	if (!dsu_hfs_force && dsu_hfs_signature(dsu_check + alt) && memcmp(dsu_check + alt, vh, 512))
		return 0;
	if (dsu_hfs_force)
		print("dsudata: replacing the HFS+ volume there (oem dsu hfs force)\n");
	const uint8_t *primary = src;
	if (compact) {
		const uint8_t *nodes = src + (1 + layout.bitmap_blocks) * block;
		if (!dsu_map_write(data, map, block, src + block, layout.bitmap_blocks * block) ||
		    !dsu_hfs_write_tree(data, layout.extents, layout.extents_blocks, nodes, 1) ||
		    !dsu_hfs_write_tree(data, layout.catalog, layout.catalog_blocks, nodes + block, 4) ||
		    !dsu_hfs_write_tree(data, layout.attributes, layout.attributes_blocks, nodes + 5 * block, 2))
			return 0;
		memcpy(dsu_hfs_buffer, src, block);
		memset(dsu_hfs_buffer, 0, sizeof(compact_magic));
		primary = dsu_hfs_buffer;
	} else if (!dsu_map_write(data, map, block, src + block, prefix - block)) {
		return 0;
	}
	if (!dsu_map_write(data, map, size - block, src + prefix, block) ||
	    !dsu_map_write(data, map, 0, primary, block))
		return 0;
	print("dsudata: installed empty HFS+ (%d bytes); metadata read back\n", size);
	return 1;
}
