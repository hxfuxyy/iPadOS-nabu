/* Auto mode resolves the live gsid export on ext4 /metadata. A raw LP scan
 * can also find exports from deleted installations and cannot authorize writes.
 * Only the read-only ext4 structures needed for these paths are supported. */
enum {
	EXT4_NEEDS_RECOVERY = 0x4,
	EXT4_64BIT = 0x80,
	EXT4_EXTENTS = 0x80000,
	EXT4_UNSUPPORTED_INODE = 0x10000800,
};

struct dsu_ext4 {
	efi_block_io *io;
	uint64_t media_bytes;
	uint32_t blocks, inodes, block_size, inodes_per_group, inode_size, desc_size;
};

static uint8_t dsu_ext4_io[4096] __attribute__((aligned(4096)));
static uint8_t dsu_ext4_block[4096];

static uint16_t
dsu_ext4_u16(const uint8_t *p)
{
	return p[0] | (uint16_t)p[1] << 8;
}

static int
dsu_ext4_read(const struct dsu_ext4 *fs, uint64_t offset, void *dest, unsigned bytes)
{
	uint8_t *out = dest;
	unsigned sector = fs->io->media->block_size;

	if (offset > fs->media_bytes || bytes > fs->media_bytes - offset)
		return 0;
	while (bytes) {
		unsigned within = offset % sector;
		unsigned n = sector - within;
		if (n > bytes)
			n = bytes;
		if (EFI_ERROR(fs->io->read_blocks(fs->io, fs->io->media->media_id,
		    offset / sector, sector, dsu_ext4_io)))
			return 0;
		memcpy(out, dsu_ext4_io + within, n);
		out += n;
		offset += n;
		bytes -= n;
	}
	return 1;
}

static int
dsu_ext4_open(struct dsu_ext4 *fs, efi_block_io *io)
{
	uint8_t sb[1024];
	unsigned sector = io->media->block_size;
	if (sector < 512 || sector > 4096 || (sector & (sector - 1)) ||
	    io->media->last_block >= ~0ULL / sector)
		return 0;
	fs->io = io;
	fs->media_bytes = (io->media->last_block + 1) * sector;
	if (!dsu_ext4_read(fs, 1024, sb, sizeof(sb)) || dsu_ext4_u16(sb + 56) != 0xef53)
		return 0;

	uint32_t incompatible = dsu_u32(sb + 96);
	uint32_t log_block_size = dsu_u32(sb + 24);

	const uint32_t supported = 0x2 | 0x40 | EXT4_64BIT | 0x200 | 0x2000 | 0x4000 | 0x10000;
	uint16_t state = dsu_ext4_u16(sb + 58);
	if ((incompatible & (EXT4_NEEDS_RECOVERY | ~supported)) || state != 1 ||
	    log_block_size > 2 || dsu_u32(sb + 28) != log_block_size ||
	    dsu_u32(sb + 20) != (log_block_size == 0))
		return 0;

	fs->block_size = 1024u << log_block_size;
	fs->blocks = dsu_u32(sb + 4);
	fs->inodes = dsu_u32(sb);
	fs->inodes_per_group = dsu_u32(sb + 40);
	fs->inode_size = dsu_ext4_u16(sb + 88);
	fs->desc_size = incompatible & EXT4_64BIT ? dsu_ext4_u16(sb + 254) : 32;
	return fs->blocks > 2 && (uint64_t)fs->blocks * fs->block_size <= fs->media_bytes &&
	    (!(incompatible & EXT4_64BIT) ||
	    (!dsu_u32(sb + 336) && fs->desc_size == 64)) &&
	    fs->inodes >= 2 && fs->inodes_per_group && fs->inodes_per_group <= fs->block_size * 8 &&
	    fs->inode_size >= 128 && fs->inode_size <= fs->block_size &&
	    !(fs->inode_size & (fs->inode_size - 1));
}

static int
dsu_ext4_inode(const struct dsu_ext4 *fs, uint32_t ino, uint16_t type, uint8_t *inode)
{
	uint8_t group[64], bitmap;
	if (!ino || ino > fs->inodes)
		return 0;
	uint32_t index = (ino - 1) % fs->inodes_per_group;
	uint64_t gdt = fs->block_size == 1024 ? 2048 : fs->block_size;
	uint64_t at = gdt + (uint64_t)((ino - 1) / fs->inodes_per_group) * fs->desc_size;

	if (at + fs->desc_size > (uint64_t)fs->blocks * fs->block_size ||
	    !dsu_ext4_read(fs, at, group, fs->desc_size) ||
	    (dsu_ext4_u16(group + 18) & 1) ||
	    (fs->desc_size == 64 && (dsu_u32(group + 36) || dsu_u32(group + 40))))
		return 0;
	uint32_t bitmap_block = dsu_u32(group + 4), table = dsu_u32(group + 8);
	uint64_t inode_at = (uint64_t)table * fs->block_size + (uint64_t)index * fs->inode_size;

	if (!bitmap_block || bitmap_block >= fs->blocks || !table ||
	    inode_at + fs->inode_size > (uint64_t)fs->blocks * fs->block_size ||
	    !dsu_ext4_read(fs, (uint64_t)bitmap_block * fs->block_size + index / 8, &bitmap, 1) ||
	    !(bitmap & (1u << (index % 8))) ||
	    !dsu_ext4_read(fs, inode_at, inode, 128))
		return 0;
	uint32_t flags = dsu_u32(inode + 32);
	return (dsu_ext4_u16(inode) & 0170000) == type && dsu_ext4_u16(inode + 26) &&
	    !dsu_u32(inode + 20) && !dsu_u32(inode + 108) &&
	    (flags & EXT4_EXTENTS) && !(flags & EXT4_UNSUPPORTED_INODE);
}

static uint32_t
dsu_ext4_map(const struct dsu_ext4 *fs, const uint8_t *inode, uint32_t logical)
{
	const uint8_t *tree = inode + 40;
	unsigned bytes = 60, depth = dsu_ext4_u16(tree + 6);
	if (depth > 5)
		return 0;

	for (;;) {
		unsigned count = dsu_ext4_u16(tree + 2);
		unsigned max = dsu_ext4_u16(tree + 4);
		if (dsu_ext4_u16(tree) != 0xf30a || !count || count > max ||
		    max > (bytes - 12) / 12 || dsu_ext4_u16(tree + 6) != depth)
			return 0;
		const uint8_t *chosen = NULL;
		for (unsigned i = 0; i < count; i++) {
			const uint8_t *entry = tree + 12 + 12 * i;
			uint32_t start = dsu_u32(entry);
			if (i && start <= dsu_u32(entry - 12))
				return 0;
			if (start <= logical)
				chosen = entry;
		}
		if (!chosen)
			return 0;
		if (!depth) {
			unsigned length = dsu_ext4_u16(chosen + 4);
			uint32_t start = dsu_u32(chosen + 8);
			uint32_t delta = logical - dsu_u32(chosen);
			if (!length || length > 0x8000 || delta >= length ||
			    dsu_ext4_u16(chosen + 6) || !start ||
			    start >= fs->blocks || length > fs->blocks - start)
				return 0;
			return start + delta;
		}
		uint32_t child = dsu_u32(chosen + 4);
		if (!child || child >= fs->blocks || dsu_ext4_u16(chosen + 8) ||
		    !dsu_ext4_read(fs, (uint64_t)child * fs->block_size, dsu_ext4_block, fs->block_size))
			return 0;
		tree = dsu_ext4_block;
		bytes = fs->block_size;
		depth--;
	}
}

static uint32_t
dsu_ext4_lookup(const struct dsu_ext4 *fs, uint32_t dir, const char *name)
{
	uint8_t inode[128];
	if (!dsu_ext4_inode(fs, dir, 0040000, inode))
		return 0;
	uint32_t size = dsu_u32(inode + 4);
	unsigned bs = fs->block_size, length = 0;
	while (name[length])
		length++;
	if (!size || size % bs || size / bs > 256)
		return 0;
	uint32_t found = 0;
	for (uint32_t block = 0; block < size / bs; block++) {
		uint32_t physical = dsu_ext4_map(fs, inode, block);
		if (!physical || !dsu_ext4_read(fs, (uint64_t)physical * bs, dsu_ext4_block, bs))
			return 0;
		for (unsigned pos = 0; pos < bs;) {
			if (bs - pos < 8)
				return 0;
			const uint8_t *entry = dsu_ext4_block + pos;
			uint32_t ino = dsu_u32(entry);
			unsigned record = dsu_ext4_u16(entry + 4), len = entry[6];
			if (record < 8 || record % 4 || record > bs - pos || len > record - 8)
				return 0;
			if (ino && len == length && !memcmp(entry + 8, name, length)) {
				if (found)
					return 0;
				found = ino;
			}
			pos += record;
		}
	}
	return found;
}

static unsigned
dsu_ext4_file(const struct dsu_ext4 *fs, uint32_t dir, const char *name, void *dest, unsigned limit)
{
	uint32_t ino = dsu_ext4_lookup(fs, dir, name);
	uint8_t inode[128], *out = dest;
	if (!dsu_ext4_inode(fs, ino, 0100000, inode))
		return 0;
	uint32_t size = dsu_u32(inode + 4);
	if (size > limit)
		return 0;
	unsigned bs = fs->block_size;
	for (unsigned at = 0; at < size; at += bs) {
		uint32_t block = dsu_ext4_map(fs, inode, at / bs);
		unsigned bytes = size - at < bs ? size - at : bs;
		if (!block || !dsu_ext4_read(fs, (uint64_t)block * bs, out + at, bytes))
			return 0;
	}
	return size;
}

static int
dsu_find_active(efi_block_io **userdata_out)
{
	efi_block_io *meta = partition_named("metadata"), *data = partition_named("userdata");
	struct dsu_ext4 fs;
	char slot[64], status[16], complete[2];

	memset(&dsu_maps, 0, sizeof(dsu_maps));
	if (!meta || !data || meta == data || data->media->block_size != 4096 ||
	    data->media->last_block >= ~0ULL / 4096 || !dsu_ext4_open(&fs, meta))
		return 0;
	uint32_t gsi_dir = dsu_ext4_lookup(&fs, 2, "gsi");
	uint32_t dsu_dir = dsu_ext4_lookup(&fs, gsi_dir, "dsu");
	unsigned n = dsu_ext4_file(&fs, dsu_dir, "active", slot, sizeof(slot) - 1);
	if (!n)
		return 0;
	for (unsigned i = 0; i < n; i++) {
		char c = slot[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9') || c == '_' || c == '-'))
			return 0;
	}
	slot[n] = 0;

	n = dsu_ext4_file(&fs, dsu_dir, "install_status", status, sizeof(status));
	if (!((n == 8 && !memcmp(status, "disabled", 8)) ||
	    (n == 2 && !memcmp(status, "ok", 2)))) {
		if (!n)
			return 0;
		for (unsigned i = 0; i < n; i++)
			if (status[i] < '0' || status[i] > '9')
				return 0;
	}

	uint32_t slot_dir = dsu_ext4_lookup(&fs, dsu_dir, slot);
	if (dsu_ext4_file(&fs, slot_dir, "complete", complete, sizeof(complete)) != sizeof(complete) ||
	    memcmp(complete, "OK", sizeof(complete)))
		return 0;
	n = dsu_ext4_file(&fs, slot_dir, "lp_metadata", ufs_buffer, DSU_MAX_METADATA + 4096);
	if (!dsu_parse_into(ufs_buffer, n, (data->media->last_block + 1) * 8, &dsu_maps)) {
		memset(&dsu_maps, 0, sizeof(dsu_maps));
		return 0;
	}
	print("dsu: validated /metadata/gsi/dsu/%s/lp_metadata\n", slot);
	dsu_print_maps();
	*userdata_out = data;
	return 1;
}

#define APFS_NX_MAGIC 0x4253584Eu

static int
dsu_find_standalone(efi_block_io **system_out, efi_block_io **data_out)
{
	efi_block_io *super = partition_named("super");

	if (!super || super->media->block_size != 4096 ||
	    super->media->last_block >= ~0ULL / 4096 ||
	    EFI_ERROR(super->read_blocks(super, super->media->media_id, 0, 4096, dsu_ext4_io)) ||
	    dsu_u32(dsu_ext4_io + 32) != APFS_NX_MAGIC)
		return 0;

	memset(&dsu_maps, 0, sizeof(dsu_maps));
	uint64_t super_blocks = super->media->last_block + 1;
	uint64_t super_bytes = super_blocks * 4096;
	dsu_maps.system.bytes = super_bytes;
	dsu_maps.system.n = 1;
	dsu_maps.system.extent[0].sector = 0;
	dsu_maps.system.extent[0].count = super_blocks * 8;
	*system_out = super;

	efi_block_io *data = partition_named("userdata");
	uint64_t data_bytes = 0;
	*data_out = NULL;
	if (data && data != super && data->media->block_size == 4096 &&
	    data->media->last_block < ~0ULL / 4096) {
		uint64_t data_blocks = data->media->last_block + 1;
		data_bytes = data_blocks * 4096;
		dsu_maps.data.bytes = data_bytes;
		dsu_maps.data.n = 1;
		dsu_maps.data.extent[0].sector = 0;
		dsu_maps.data.extent[0].count = data_blocks * 8;
		*data_out = data;
	}
	print("standalone: APFS NXSB found on super (%d bytes); userdata (%d bytes)\n",
	    super_bytes, data_bytes);
	return 1;
}
