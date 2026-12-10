/*
 * Non-journaled DSU mount preflight. Work on raw, big-endian metadata before
 * opening any system vnodes. No repair writes until every tree has passed.
 */
#define FSCK_IO_SIZE (64 * 1024u)
#define FSCK_MAX_BITMAP (8 * 1024 * 1024u)
#define FSCK_MAX_NODES (256 * 1024u)
#define FSCK_MAX_DEPTH 16
#define FSCK_MAX_NODE_SIZE 32768
#define FSCK_MAX_EXTENTS 1024
#define FSCK_MAX_OVERFLOW (64 * 1024u)
#define FSCK_MAX_CATALOG_SLOTS (1024 * 1024u)
#define FSCK_CATALOG_PAGE 256u

enum fsck_tree_kind { FSCK_EXTENTS, FSCK_CATALOG, FSCK_ATTRIBUTES };
enum fsck_system_file { FSCK_ALLOC, FSCK_EXT, FSCK_CAT, FSCK_ATTR, FSCK_START, FSCK_FILES };

struct fsck_io {
	void *arg;
	int (*read)(void *, uint64_t, void *, unsigned);
	int (*write)(void *, uint64_t, const void *, unsigned);
	int (*flush)(void *);
	bool (*expired)(void *);
	int (*fold_compare)(const uint8_t *, unsigned, const uint8_t *, unsigned);
	uint32_t *stale_attrs;
	unsigned *stale_attr_count, stale_attr_slots;
};

struct fsck_extent {
	uint32_t start, count, logical;
};

struct fsck_fork {
	uint64_t size;
	uint32_t blocks, mapped, count;
	struct fsck_extent extents[FSCK_MAX_EXTENTS];
};

struct fsck_overflow {
	uint32_t id, first, end;
	uint8_t fork;
	bool used, full;
};

struct fsck_catalog_entry {
	uint64_t name_hash, position;
	uint32_t id, parent, children, valence;
	uint8_t type;
	bool object, thread, walking, connected;
};

struct fsck_cache {
	uint64_t offset;
	unsigned size;
	uint8_t data[FSCK_IO_SIZE];
};

#define FSCK_FORK_FIXES 32
#define FSCK_CLONES 32

struct fsck_clone {
	const struct fsck_fork *tree;
	uint64_t position;
	uint32_t id, start, count;
};

struct fsck_fork_fix {
	uint64_t position, size;
	uint32_t id, total;
};

struct fsck_state {
	const struct fsck_io *io;
	uint32_t block_size, total, damaged, files, folders, max_id;
	bool overlap, unresolved;
	unsigned unresolved_reports, fork_fix_count;
	struct fsck_fork_fix fork_fixes[FSCK_FORK_FIXES];
	unsigned clone_count;
	struct fsck_clone clones[FSCK_CLONES];
	const struct fsck_fork *claim_tree;
	uint64_t claim_position;
	uint32_t claim_id;
	struct fsck_catalog_entry **catalog;
	unsigned catalog_slots;
	struct fsck_fork forks[FSCK_FILES];
	uint8_t *bitmap;
	struct fsck_overflow *overflow;
	unsigned overflow_count, overflow_capacity;
	/* Keep index seeks from displacing the sequential leaf read window. */
	struct fsck_cache *index_cache, *leaf_cache;
};

struct fsck_level {
	uint32_t previous, next;
	bool next_known;
	uint8_t last_key[kMaxKeyLength + 2];
};

struct fsck_tree {
	struct fsck_state *fs;
	struct fsck_fork *fork;
	enum fsck_tree_kind kind;
	unsigned size, count, depth, max_key, walked;
	bool variable_keys, fold;
	uint32_t first_leaf, last_leaf, attr_end, attr_blocks;
	uint64_t leaf_records;
	uint8_t attr_key[kMaxKeyLength + 2];
	uint8_t *map, *visited, *nodes;
	struct fsck_level levels[FSCK_MAX_DEPTH];
};

static uint16_t
fsck_u16(const void *address)
{
	const uint8_t *p = address;
	return ((uint16_t)p[0] << 8) | p[1];
}

static uint32_t
fsck_u32(const void *address)
{
	const uint8_t *p = address;
	return ((uint32_t)fsck_u16(p) << 16) | fsck_u16(p + 2);
}

static uint64_t
fsck_u64(const void *address)
{
	const uint8_t *p = address;
	return ((uint64_t)fsck_u32(p) << 32) | fsck_u32(p + 4);
}

static void
fsck_put16(void *address, uint16_t value)
{
	uint8_t *p = address;
	p[0] = value >> 8;
	p[1] = value;
}

static void
fsck_put32(void *address, uint32_t value)
{
	uint8_t *p = address;
	fsck_put16(p, value >> 16);
	fsck_put16(p + 2, value);
}

static bool
fsck_bit(const uint8_t *map, uint32_t bit)
{
	return (map[bit / 8] & (0x80 >> (bit % 8))) != 0;
}

static void
fsck_set(uint8_t *map, uint32_t bit)
{
	map[bit / 8] |= 0x80 >> (bit % 8);
}

static int
fsck_budget(const struct fsck_io *io)
{
	return io->expired(io->arg) ? ETIMEDOUT : 0;
}

/* Claim whole bytes at a time for large extents. A true cross-link cannot
 * be made safe by setting a bit in the allocation file. */
static bool
fsck_claim_shared(struct fsck_state *fs, uint32_t start, uint32_t count)
{
	bool shared = false;
	while (count) {
		unsigned take = 8 - start % 8;
		if (take > count)
			take = count;
		uint8_t mask = (0xff >> (start % 8)) & (0xff << (8 - start % 8 - take));
		uint8_t *byte = &fs->bitmap[start / 8];
		if (*byte & mask)
			shared = true;
		*byte |= mask;
		start += take;
		count -= take;
	}
	return shared;
}

static void
fsck_claim(struct fsck_state *fs, uint32_t start, uint32_t count)
{
	if (fsck_claim_shared(fs, start, count))
		fs->overlap = true;
}

static void
fsck_claim_extent(struct fsck_state *fs, unsigned slot, uint32_t start, uint32_t count)
{
	if (!fsck_claim_shared(fs, start, count))
		return;
	if (!fs->claim_tree || fs->clone_count == FSCK_CLONES) {
		fs->overlap = true;
		return;
	}
	fs->clones[fs->clone_count++] = (struct fsck_clone){
		.tree = fs->claim_tree,
		.position = fs->claim_position + slot * sizeof(HFSPlusExtentDescriptor),
		.id = fs->claim_id, .start = start, .count = count,
	};
	hfs_say("hfs: fsck-lite blocks %u+%u of id %u are shared with another file; they will be copied\n",
	    start, count, fs->claim_id);
}

static void
fsck_claim_context(struct fsck_state *fs, const struct fsck_fork *tree, uint64_t position, uint32_t id)
{
	fs->claim_tree = tree;
	fs->claim_position = position;
	fs->claim_id = id;
}

static int
fsck_extents(struct fsck_state *fs, const HFSPlusExtentDescriptor *extents,
    struct fsck_fork *system_fork, uint32_t *blocks, bool *full)
{
	bool ended = false;
	*blocks = 0;
	for (unsigned i = 0; i < kHFSPlusExtentDensity; i++) {
		uint32_t start = fsck_u32(&extents[i].startBlock);
		uint32_t count = fsck_u32(&extents[i].blockCount);
		if (count == 0) {
			if (start)
				return EFTYPE;
			ended = true;
			continue;
		}
		if (ended || start >= fs->total || count > fs->total - start ||
		    count > fs->total - *blocks)
			return EFTYPE;
		if (system_fork) {
			if (system_fork->count == FSCK_MAX_EXTENTS)
				return E2BIG;
			if (count > system_fork->blocks - system_fork->mapped)
				return EFTYPE;
			system_fork->extents[system_fork->count++] =
			    (struct fsck_extent){start, count, system_fork->mapped};
			system_fork->mapped += count;
		}
		fsck_claim_extent(fs, i, start, count);
		*blocks += count;
	}
	*full = !ended;
	return 0;
}

static int
fsck_system_index(uint32_t id)
{
	switch (id) {
	case kHFSAllocationFileID: return FSCK_ALLOC;
	case kHFSExtentsFileID: return FSCK_EXT;
	case kHFSCatalogFileID: return FSCK_CAT;
	case kHFSAttributesFileID: return FSCK_ATTR;
	case kHFSStartupFileID: return FSCK_START;
	default: return -1;
	}
}

/* Return the physical address and bytes remaining in this extent. */
static uint64_t
fsck_map(const struct fsck_state *fs, const struct fsck_fork *fork, uint64_t at,
    uint64_t *remaining)
{
	unsigned lo = 0, hi = fork->count;
	while (lo < hi) {
		unsigned mid = lo + (hi - lo) / 2;
		const struct fsck_extent *e = &fork->extents[mid];
		uint64_t start = (uint64_t)e->logical * fs->block_size;
		uint64_t end = start + (uint64_t)e->count * fs->block_size;
		if (at < start)
			hi = mid;
		else if (at >= end)
			lo = mid + 1;
		else {
			*remaining = end - at;
			return (uint64_t)e->start * fs->block_size + at - start;
		}
	}
	*remaining = 0;
	return 0;
}

static int
fsck_read(struct fsck_state *fs, const struct fsck_fork *fork, uint64_t at,
    void *out, unsigned size, bool index)
{
	struct fsck_cache *cache = index ? fs->index_cache : fs->leaf_cache;
	uint8_t *dest = out;
	while (size) {
		uint64_t remaining;
		uint64_t phys = fsck_map(fs, fork, at, &remaining);
		if (!remaining)
			return EFTYPE;
		unsigned take = size < remaining ? size : (unsigned)remaining;
		if (!cache->size || phys < cache->offset ||
		    phys - cache->offset >= cache->size) {
			/* Align read-ahead to allocation blocks, and stay within the extent. */
			unsigned within = phys % fs->block_size;
			uint64_t span = remaining + within;
			cache->offset = phys - within;
			cache->size = span < FSCK_IO_SIZE ? (unsigned)span : FSCK_IO_SIZE;
			int error = fsck_budget(fs->io);
			if (!error)
				error = fs->io->read(fs->io->arg, cache->offset, cache->data,
				    cache->size);
			if (error)
				return error;
		}
		unsigned cached = cache->size - (unsigned)(phys - cache->offset);
		if (take > cached)
			take = cached;
		memcpy(dest, cache->data + (phys - cache->offset), take);
		at += take;
		dest += take;
		size -= take;
	}
	return 0;
}

static unsigned
fsck_offset(const uint8_t *node, unsigned size, unsigned record)
{
	return fsck_u16(node + size - 2 * (record + 1));
}

static bool
fsck_offsets_ok(const uint8_t *node, unsigned size, unsigned records)
{
	if (!records || 2 * (records + 1) > size - sizeof(BTNodeDescriptor))
		return false;
	unsigned limit = size - 2 * (records + 1);
	unsigned previous = fsck_offset(node, size, 0);
	if (previous != sizeof(BTNodeDescriptor))
		return false;
	for (unsigned i = 1; i <= records; i++) {
		unsigned offset = fsck_offset(node, size, i);
		if (offset <= previous || offset > limit || (offset & 1))
			return false;
		previous = offset;
	}
	return true;
}

static unsigned
fsck_key_size(const struct fsck_tree *tree, const uint8_t *key, unsigned size,
    bool index)
{
	if (size < 2)
		return 0;
	unsigned length = fsck_u16(key);
	unsigned minimum = tree->kind == FSCK_EXTENTS ? 10 :
	    tree->kind == FSCK_CATALOG ? 6 : 12;
	if (length < minimum || length > tree->max_key || length + 2 > size || (length & 1))
		return 0;
	if (index && !tree->variable_keys && length != tree->max_key)
		return 0;
	unsigned actual = minimum;
	if (tree->kind == FSCK_EXTENTS) {
		if ((key[2] != 0 && key[2] != 0xff) || key[3] || !fsck_u32(key + 4))
			return 0;
	} else {
		unsigned chars = fsck_u16(key + minimum);
		if (chars > (tree->max_key - minimum) / 2)
			return 0;
		actual += 2 * chars;
		if (tree->kind == FSCK_ATTRIBUTES &&
		    (!chars || !fsck_u32(key + 4) || fsck_u16(key + 2)))
			return 0;
		if (tree->kind == FSCK_CATALOG && !fsck_u32(key + 2))
			return 0;
	}
	return actual <= length && (actual == length || (index && !tree->variable_keys))
	    ? length + 2 : 0;
}

static int
fsck_compare(const struct fsck_tree *tree, const uint8_t *a, const uint8_t *b)
{
	unsigned id_offset = tree->kind == FSCK_CATALOG ? 2 : 4;
	uint32_t id_a = fsck_u32(a + id_offset), id_b = fsck_u32(b + id_offset);
	if (id_a != id_b)
		return id_a < id_b ? -1 : 1;
	if (tree->kind == FSCK_EXTENTS && a[2] != b[2])
		return a[2] - b[2];
	if (tree->kind != FSCK_EXTENTS) {
		unsigned offset = tree->kind == FSCK_CATALOG ? 6 : 12;
		unsigned len_a = fsck_u16(a + offset), len_b = fsck_u16(b + offset);
		if (tree->fold && len_a && len_b)
			return tree->fs->io->fold_compare(a + offset + 2, len_a, b + offset + 2, len_b);
		unsigned length = len_a < len_b ? len_a : len_b;
		int cmp = memcmp(a + offset + 2, b + offset + 2, 2 * length);
		if (cmp)
			return cmp;
		if (len_a != len_b)
			return len_a < len_b ? -1 : 1;
		if (tree->kind == FSCK_CATALOG)
			return 0;
	}
	uint32_t pos_a = fsck_u32(a + 8), pos_b = fsck_u32(b + 8);
	return pos_a == pos_b ? 0 : pos_a < pos_b ? -1 : 1;
}

static struct fsck_overflow *
fsck_find_overflow(struct fsck_state *fs, uint32_t id, uint8_t fork)
{
	unsigned lo = 0, hi = fs->overflow_count;
	while (lo < hi) {
		unsigned mid = lo + (hi - lo) / 2;
		struct fsck_overflow *record = &fs->overflow[mid];
		if (record->id == id && record->fork == fork)
			return record;
		if (record->id < id || (record->id == id && record->fork < fork))
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

static int
fsck_overflow_record(struct fsck_state *fs, const uint8_t *key, const uint8_t *record, uint64_t position)
{
	uint32_t id = fsck_u32(key + 4), start = fsck_u32(key + 8), blocks;
	uint8_t fork = key[2];
	int index = fsck_system_index(id);
	struct fsck_fork *system = index >= 0 ? &fs->forks[index] : NULL;
	bool full;
	if (system && (fork || index == FSCK_EXT || start != system->mapped ||
	    !system->count || system->count % kHFSPlusExtentDensity))
		return EFTYPE;
	if (id == kHFSBadBlockFileID && fork)
		return EFTYPE;
	if (!system && id != kHFSBadBlockFileID && (id < kHFSFirstUserCatalogNodeID || !start))
		return EFTYPE;

	if (!system && id != kHFSBadBlockFileID)
		fsck_claim_context(fs, &fs->forks[FSCK_EXT], position, id);
	int error = fsck_extents(fs, (const void *)record, system, &blocks, &full);
	fsck_claim_context(fs, NULL, 0, 0);
	if (error)
		return error;
	if (!blocks || start >= fs->total || blocks > fs->total - start)
		return EFTYPE;
	if (system || id == kHFSBadBlockFileID)
		return 0;
	struct fsck_overflow *entry = fs->overflow_count ? &fs->overflow[fs->overflow_count - 1] : NULL;
	if (entry && entry->id == id && entry->fork == fork) {
		if (entry->end != start || !entry->full)
			return EFTYPE;
		entry->end += blocks;
		entry->full = full;
	} else {
		if (fs->overflow_count == fs->overflow_capacity)
			return E2BIG;
		fs->overflow[fs->overflow_count++] = (struct fsck_overflow){
			.id = id, .first = start, .end = start + blocks, .fork = fork, .full = full,
		};
	}
	return 0;
}

static int
fsck_inline_fork(struct fsck_state *fs, const HFSPlusForkData *fork, uint32_t *blocks,
    bool *full)
{
	uint32_t total = fsck_u32(&fork->totalBlocks);
	if (total > fs->total || fsck_u64(&fork->logicalSize) > (uint64_t)total * fs->block_size)
		return EFTYPE;
	int error = fsck_extents(fs, fork->extents, NULL, blocks, full);
	if (!error && (*blocks > total || (*blocks < total && !*full)))
		error = EFTYPE;
	return error;
}

static void
fsck_unresolved(struct fsck_state *fs, const char *what, uint32_t id)
{
	fs->unresolved = true;
	if (fs->unresolved_reports++ < 16)
		hfs_say("hfs: fsck-lite unresolved: %s (id %u)\n", what, id);
}

static void
fsck_stale_attr(struct fsck_state *fs, uint32_t id)
{
	const struct fsck_io *io = fs->io;
	if (!io->stale_attrs || !io->stale_attr_count) {
		fsck_unresolved(fs, "attribute without a catalog object", id);
		return;
	}
	unsigned count = *io->stale_attr_count;
	if (count && io->stale_attrs[count - 1] == id)
		return;
	if (count == io->stale_attr_slots) {
		fsck_unresolved(fs, "attribute without a catalog object", id);
		return;
	}
	io->stale_attrs[count] = id;
	*io->stale_attr_count = count + 1;
}

static void
fsck_fix_fork(struct fsck_state *fs, uint32_t id, uint64_t position,
    const HFSPlusForkData *fork, uint32_t mapped, const char *what)
{
	if (fs->fork_fix_count == FSCK_FORK_FIXES) {
		fsck_unresolved(fs, what, id);
		return;
	}
	uint64_t size = fsck_u64(&fork->logicalSize);
	uint64_t limit = (uint64_t)mapped * fs->block_size;
	struct fsck_fork_fix *fix = &fs->fork_fixes[fs->fork_fix_count++];
	fix->position = position;
	fix->id = id;
	fix->total = mapped;
	fix->size = size > limit ? limit : size;
	hfs_say("hfs: fsck-lite fork of id %u: %s; blocks %u -> %u, size %llu -> %llu\n", id, what,
	    fsck_u32(&fork->totalBlocks), mapped, (unsigned long long)size, (unsigned long long)fix->size);
}

static int
fsck_catalog_fork(struct fsck_state *fs, uint32_t id, uint8_t type,
    const HFSPlusForkData *fork, uint64_t position)
{
	uint32_t blocks;
	bool full;
	fsck_claim_context(fs, &fs->forks[FSCK_CAT], position + offsetof(HFSPlusForkData, extents), id);
	int error = fsck_inline_fork(fs, fork, &blocks, &full);
	fsck_claim_context(fs, NULL, 0, 0);
	if (error)
		return error;
	uint32_t total = fsck_u32(&fork->totalBlocks);
	struct fsck_overflow *overflow = fsck_find_overflow(fs, id, type);
	if (overflow) {
		if (overflow->used || overflow->first != blocks)
			fsck_unresolved(fs, "fork overflow extents disagree with the fork", id);
		else if (overflow->end != total)
			fsck_fix_fork(fs, id, position, fork, overflow->end, "overflow extents end elsewhere");
		overflow->used = true;
	} else if (blocks != total) {
		fsck_fix_fork(fs, id, position, fork, blocks, "no overflow extents for the rest");
	}
	return 0;
}

/* Slots are allocated a page at a time. IDs on a reused-CNID volume
 * may be sparse across the entire 32-bit range. */
static struct fsck_catalog_entry *
fsck_catalog_slot(struct fsck_state *fs, uint32_t id, bool create)
{
	unsigned mask = fs->catalog_slots - 1;
	unsigned slot = ((id ^ (id >> 16)) * 0x9e3779b1u) & mask;
	for (unsigned probe = 0; probe < 128; probe++, slot = (slot + 1) & mask) {
		struct fsck_catalog_entry **page = &fs->catalog[slot / FSCK_CATALOG_PAGE];
		if (!*page) {
			if (!create)
				return NULL;
			*page = hfs_malloc_data(FSCK_CATALOG_PAGE * sizeof(**page));
			if (!*page)
				return NULL;
			memset(*page, 0, FSCK_CATALOG_PAGE * sizeof(**page));
		}
		struct fsck_catalog_entry *entry = &(*page)[slot % FSCK_CATALOG_PAGE];
		if (entry->id == id)
			return entry;
		if (entry->id == 0) {
			if (!create)
				return NULL;
			entry->id = id;
			return entry;
		}
	}
	return NULL;
}

static void
fsck_catalog_identity(struct fsck_state *fs, struct fsck_catalog_entry *entry,
    uint32_t parent, unsigned type, const uint8_t *name, unsigned chars)
{
	uint64_t hash = 14695981039346656037ULL;
	for (unsigned i = 0; i < 2 * chars; i++)
		hash = (hash ^ name[i]) * 1099511628211ULL;
	if ((entry->object || entry->thread) &&
	    (entry->parent != parent || entry->type != type || entry->name_hash != hash))
		fsck_unresolved(fs, "catalog record and thread disagree", entry->id);
	entry->parent = parent;
	entry->type = type;
	entry->name_hash = hash;
}

/* The leaf walk is in key order, so an attribute's overflow extents must
 * immediately follow its fork record and agree with its logical block count. */
static int
fsck_attr_record(struct fsck_tree *tree, const uint8_t *key, const uint8_t *record,
    unsigned size, uint64_t position)
{
	if (size < 4)
		return EFTYPE;
	uint32_t start = fsck_u32(key + 8);
	uint32_t type = fsck_u32(record);
	struct fsck_state *fs = tree->fs;
	if (fs->catalog) {
		struct fsck_catalog_entry *entry = fsck_catalog_slot(fs, fsck_u32(key + 4), false);
		if (!entry || !entry->object)
			fsck_stale_attr(fs, fsck_u32(key + 4));
	}
	if (type == kHFSPlusAttrExtents) {
		uint32_t blocks;
		bool full;
		if (!tree->attr_blocks || start != tree->attr_end ||
		    size != sizeof(HFSPlusAttrExtents) ||
		    memcmp(tree->attr_key + 4, key + 4, 4) ||
		    fsck_u16(tree->attr_key) != fsck_u16(key) ||
		    memcmp(tree->attr_key + 12, key + 12, fsck_u16(key) - 10))
			return EFTYPE;
		fsck_claim_context(fs, &fs->forks[FSCK_ATTR], position + 8, fsck_u32(key + 4));
		int error = fsck_extents(fs, (const void *)(record + 8), NULL, &blocks, &full);
		fsck_claim_context(fs, NULL, 0, 0);
		if (error)
			return error;
		if (!blocks || blocks > tree->attr_blocks - tree->attr_end)
			return EFTYPE;
		tree->attr_end += blocks;
		return tree->attr_end == tree->attr_blocks || full ? 0 : EFTYPE;
	}
	if (start || tree->attr_end != tree->attr_blocks)
		return EFTYPE;
	tree->attr_end = tree->attr_blocks = 0;
	if (type == kHFSPlusAttrInlineData) {
		unsigned header = offsetof(HFSPlusAttrData, attrData);
		if (size < header)
			return EFTYPE;
		uint32_t length = fsck_u32(record + 12);
		return length <= size - header && ((length + 1) & ~1u) == size - header
		    ? 0 : EFTYPE;
	}
	if (type != kHFSPlusAttrForkData || size != sizeof(HFSPlusAttrForkData))
		return EFTYPE;
	const HFSPlusForkData *fork = (const void *)(record + 8);
	bool full;
	fsck_claim_context(fs, &fs->forks[FSCK_ATTR], position + 8 + offsetof(HFSPlusForkData, extents),
	    fsck_u32(key + 4));
	int error = fsck_inline_fork(fs, fork, &tree->attr_end, &full);
	fsck_claim_context(fs, NULL, 0, 0);
	if (!error) {
		tree->attr_blocks = fsck_u32(&fork->totalBlocks);
		memcpy(tree->attr_key, key, fsck_u16(key) + 2);
	}
	return error;
}

static int
fsck_catalog_record(struct fsck_state *fs, const uint8_t *key, const uint8_t *record,
    unsigned size, uint64_t position)
{
	if (size < 2)
		return EFTYPE;
	unsigned type = fsck_u16(record), chars = fsck_u16(key + 6);
	uint32_t parent = fsck_u32(key + 2);
	if (parent > fs->max_id)
		fs->max_id = parent;
	if (type == kHFSPlusFileThreadRecord || type == kHFSPlusFolderThreadRecord) {
		if (chars || size < 10 || !fsck_u32(record + 4))
			return EFTYPE;
		unsigned name_chars = fsck_u16(record + 8);
		if (!name_chars || name_chars > kHFSPlusMaxFileNameChars ||
		    size != 10 + 2 * name_chars)
			return EFTYPE;
		struct fsck_catalog_entry *thread = fsck_catalog_slot(fs, parent, true);
		if (!thread)
			return ENOMEM;
		fsck_catalog_identity(fs, thread, fsck_u32(record + 4),
		    type == kHFSPlusFileThreadRecord ? kHFSPlusFileRecord : kHFSPlusFolderRecord,
		    record + 10, name_chars);
		thread->thread = true;
		return 0;
	}
	if (!chars || (type != kHFSPlusFileRecord && type != kHFSPlusFolderRecord))
		return EFTYPE;
	bool file = type == kHFSPlusFileRecord;
	if (size != (file ? sizeof(HFSPlusCatalogFile) : sizeof(HFSPlusCatalogFolder)))
		return EFTYPE;
	uint32_t id = fsck_u32(record + 8);
	if (id > fs->max_id)
		fs->max_id = id;
	if (id == kHFSRootFolderID) {
		if (file || parent != kHFSRootParentID)
			return EFTYPE;
	} else {
		if (id < kHFSFirstUserCatalogNodeID || parent < kHFSRootFolderID || parent == id)
			return EFTYPE;
		struct fsck_catalog_entry *directory = fsck_catalog_slot(fs, parent, true);
		if (!directory)
			return ENOMEM;
		directory->children++;
	}
	struct fsck_catalog_entry *object = fsck_catalog_slot(fs, id, true);
	if (!object)
		return ENOMEM;
	if (object->object)
		return EFTYPE;
	fsck_catalog_identity(fs, object, parent, type, key + 8, chars);
	object->object = true;
	if (!file) {
		fs->folders += id != kHFSRootFolderID;
		object->position = position + offsetof(HFSPlusCatalogFolder, valence);
		object->valence = fsck_u32(record + 4);
		return 0;
	}
	const HFSPlusCatalogFile *entry = (const void *)record;
	unsigned mode = fsck_u16(&entry->bsdInfo.fileMode) & S_IFMT;
	if (mode && mode != S_IFREG && mode != S_IFLNK && mode != S_IFCHR &&
	    mode != S_IFBLK && mode != S_IFIFO && mode != S_IFSOCK)
		return EFTYPE;
	if (mode == S_IFLNK && fsck_u64(&entry->dataFork.logicalSize) > MAXPATHLEN)
		return EFTYPE;
	int error = fsck_catalog_fork(fs, id, 0, &entry->dataFork,
	    position + offsetof(HFSPlusCatalogFile, dataFork));
	if (!error)
		error = fsck_catalog_fork(fs, id, 0xff, &entry->resourceFork,
		    position + offsetof(HFSPlusCatalogFile, resourceFork));
	fs->files++;
	return error;
}

static int
fsck_walk(struct fsck_tree *tree, uint32_t id, unsigned height, const uint8_t *separator)
{
	struct fsck_state *fs = tree->fs;
	if (!id || id >= tree->count || !fsck_bit(tree->map, id) ||
	    fsck_bit(tree->visited, id))
		return EFTYPE;
	fsck_set(tree->visited, id);
	if (++tree->walked % 2048 == 0)
		hfs_say("hfs: fsck-lite %u nodes checked in this tree\n", tree->walked);
	uint8_t *node = tree->nodes + (height - 1) * tree->size;
	int error = fsck_read(fs, tree->fork, (uint64_t)id * tree->size, node,
	    tree->size, height != 1);
	if (error)
		return error;
	unsigned count = fsck_u16(node + 10);
	bool leaf = height == 1;
	uint32_t next = fsck_u32(node), back = fsck_u32(node + 4);
	struct fsck_level *level = &tree->levels[height - 1];
	/* The index walk visits each level in sibling order. An invalid
	 * descriptor cannot supply a trustworthy forward link. */
	bool bad = back != level->previous || (level->next_known && id != level->next);
	if (leaf && !level->previous)
		tree->first_leaf = id;
	level->previous = id;
	level->next_known = false;
	if ((int8_t)node[8] != (leaf ? kBTLeafNode : kBTIndexNode) ||
	    node[9] != height || !fsck_offsets_ok(node, tree->size, count) ||
	    next >= tree->count || back >= tree->count)
		return EFTYPE;
	level->next = next;
	level->next_known = true;
	for (unsigned i = 0; i < count; i++) {
		unsigned start = fsck_offset(node, tree->size, i);
		unsigned end = fsck_offset(node, tree->size, i + 1);
		const uint8_t *key = node + start;
		unsigned key_size = fsck_key_size(tree, key, end - start, !leaf);
		if (!key_size) {
			bad = true;
			continue;
		}
		if ((!i && separator && fsck_compare(tree, key, separator)) ||
		    (fsck_u16(level->last_key) && fsck_compare(tree, level->last_key, key) >= 0)) {
			bad = true;
			continue;
		}
		memcpy(level->last_key, key, key_size);
		const uint8_t *record = key + key_size;
		unsigned size = end - start - key_size;
		if (!leaf) {
			if (size != 4) {
				bad = true;
				continue;
			}
			uint32_t child = fsck_u32(record);
			if (!child || child >= tree->count || !fsck_bit(tree->map, child) ||
			    fsck_bit(tree->visited, child)) {
				bad = true;
				continue;
			}
			error = fsck_walk(tree, child, height - 1, key);
			if (error == EFTYPE) {
				fs->damaged++;
				error = 0;
			}
		} else if (tree->kind == FSCK_EXTENTS) {
			error = size == sizeof(HFSPlusExtentRecord)
			    ? fsck_overflow_record(fs, key, record,
			    (uint64_t)id * tree->size + start + key_size) : EFTYPE;
		} else if (tree->kind == FSCK_CATALOG) {
			error = fsck_catalog_record(fs, key, record, size,
			    (uint64_t)id * tree->size + start + key_size);
		} else {
			error = fsck_attr_record(tree, key, record, size,
			    (uint64_t)id * tree->size + start + key_size);
		}
		if (error == EFTYPE)
			bad = true;
		else if (error)
			return error;
	}
	if (leaf) {
		tree->leaf_records += count;
		tree->last_leaf = id;
	}
	return bad ? EFTYPE : 0;
}

static int
fsck_node_map(struct fsck_tree *tree, uint8_t *node)
{
	size_t bytes = (tree->count + 7) / 8;
	unsigned first = fsck_offset(node, tree->size, 2);
	unsigned end = fsck_offset(node, tree->size, 3);
	uint8_t *map = tree->map;
	uint32_t id = 0;
	for (;;) {
		unsigned take = end - first;
		if (take > bytes)
			take = (unsigned)bytes;
		memcpy(map, node + first, take);
		map += take;
		bytes -= take;
		fsck_set(tree->visited, id);
		id = fsck_u32(node);
		if (!id || !bytes)
			break;
		if (id >= tree->count || fsck_bit(tree->visited, id))
			return EFTYPE;
		int error = fsck_read(tree->fs, tree->fork, (uint64_t)id * tree->size,
		    node, tree->size, true);
		if (error)
			return error;
		if (node[8] != kBTMapNode || node[9] || fsck_u32(node + 4) ||
		    fsck_u16(node + 10) != 1 || !fsck_offsets_ok(node, tree->size, 1))
			return EFTYPE;
		first = fsck_offset(node, tree->size, 0);
		end = fsck_offset(node, tree->size, 1);
	}
	return bytes || id ? EFTYPE : 0;
}

static int
fsck_check_tree(struct fsck_state *fs, enum fsck_tree_kind kind, struct fsck_fork *fork,
    bool case_sensitive_allowed)
{
	static const char *const names[] = {"extents overflow", "catalog", "attributes"};
	if (!fork->size)
		return 0;
	hfs_say("hfs: fsck-lite checking %s B-tree\n", names[kind]);
	struct fsck_tree *tree = hfs_malloc_data(sizeof(*tree));
	if (!tree)
		return ENOMEM;
	memset(tree, 0, sizeof(*tree));
	tree->fs = fs;
	tree->fork = fork;
	tree->kind = kind;
	uint8_t *node = NULL;
	BTHeaderRec header;
	int error = fsck_read(fs, fork, sizeof(BTNodeDescriptor), &header, sizeof(header), true);
	if (error)
		goto out;
	unsigned size = fsck_u16(&header.nodeSize);
	unsigned count = fsck_u32(&header.totalNodes);
	unsigned depth = fsck_u16(&header.treeDepth);
	uint32_t root = fsck_u32(&header.rootNode);
	uint32_t records = fsck_u32(&header.leafRecords);
	uint32_t first = fsck_u32(&header.firstLeafNode), last = fsck_u32(&header.lastLeafNode);
	uint32_t attrs = fsck_u32(&header.attributes);
	tree->max_key = fsck_u16(&header.maxKeyLength);
	tree->fold = kind == FSCK_CATALOG && header.keyCompareType != kHFSBinaryCompare;
	tree->variable_keys = (attrs & kBTVariableIndexKeysMask) != 0 || tree->max_key > 40;
	/* This HFS port cannot open a 512-byte HFS+ B-tree node. */
	if (kind == FSCK_EXTENTS && size == 512) {
		error = EOPNOTSUPP;
		goto out;
	}
	unsigned min_node = kind == FSCK_EXTENTS ? 1024 : 4096;
	unsigned max_key = kind == FSCK_EXTENTS ? kHFSPlusExtentKeyMaximumLength :
	    kind == FSCK_CATALOG ? kHFSPlusCatalogKeyMaximumLength : kHFSPlusAttrKeyMaximumLength;
	if (size < min_node || size > FSCK_MAX_NODE_SIZE || (size & (size - 1)) || !count ||
	    (uint64_t)size * count != fork->size || depth > FSCK_MAX_DEPTH ||
	    root >= count || first >= count || last >= count ||
	    (depth ? (!root || !first || !last || !records) : (root || first || last || records)) ||
	    !(attrs & kBTBigKeysMask) || tree->max_key != max_key ||
	    (header.btreeType && !(kind == FSCK_ATTRIBUTES && header.btreeType == 0xff)) ||
	    (kind == FSCK_CATALOG && !tree->fold && !case_sensitive_allowed)) {
		error = EFTYPE;
		goto out;
	}
	if (count > FSCK_MAX_NODES ||
	    (kind == FSCK_EXTENTS && records > FSCK_MAX_OVERFLOW) ||
	    (kind == FSCK_CATALOG && records > FSCK_MAX_CATALOG_SLOTS / 2)) {
		error = E2BIG;
		goto out;
	}
	tree->size = size;
	tree->count = count;
	tree->depth = depth;
	node = hfs_malloc_data(size);
	if (!node) {
		error = ENOMEM;
		goto out;
	}
	error = fsck_read(fs, fork, 0, node, size, true);
	if (error)
		goto out;
	if (node[8] != kBTHeaderNode || node[9] || fsck_u32(node + 4) ||
	    fsck_u16(node + 10) != 3 || !fsck_offsets_ok(node, size, 3) ||
	    fsck_offset(node, size, 1) != sizeof(BTNodeDescriptor) + sizeof(BTHeaderRec) ||
	    fsck_offset(node, size, 2) != sizeof(BTNodeDescriptor) + sizeof(BTHeaderRec) + 128) {
		error = EFTYPE;
		goto out;
	}

	unsigned map_size = (count + 7) / 8;
	tree->map = hfs_malloc_data(map_size);
	tree->visited = hfs_malloc_data(map_size);
	if (!tree->map || !tree->visited) {
		error = ENOMEM;
		goto out;
	}
	memset(tree->visited, 0, map_size);
	error = fsck_node_map(tree, node);
	if (error)
		goto out;
	if (kind == FSCK_EXTENTS && records) {
		fs->overflow_capacity = records;
		fs->overflow = hfs_malloc_data(records * sizeof(*fs->overflow));
		if (!fs->overflow) {
			error = ENOMEM;
			goto out;
		}
	}
	if (kind == FSCK_CATALOG) {
		/* Healthy catalogs have one thread per object. Leave room for
		 * parent placeholders while checking a damaged catalog. */
		unsigned slots = FSCK_CATALOG_PAGE;
		while (slots < records + records / 4)
			slots *= 2;
		size_t bytes = slots / FSCK_CATALOG_PAGE * sizeof(*fs->catalog);
		fs->catalog = hfs_malloc_data(bytes);
		if (!fs->catalog) {
			error = ENOMEM;
			goto out;
		}
		memset(fs->catalog, 0, bytes);
		fs->catalog_slots = slots;
	}
	uint32_t before = fs->damaged;
	if (depth) {
		tree->nodes = hfs_malloc_data(depth * size);
		if (!tree->nodes) {
			error = ENOMEM;
			goto out;
		}
		error = fsck_walk(tree, root, depth, NULL);
		if (error == EFTYPE) {
			fs->damaged++;
			error = 0;
		}
		if (error)
			goto out;
	}
	/* Every allocated node must be a unique member of the index tree or the
	 * map chain. Read unreachable allocated nodes too, including zero nodes. */
	unsigned used = 0;
	for (unsigned i = 0; i < count; i++) {
		bool allocated = fsck_bit(tree->map, i);
		bool visited = fsck_bit(tree->visited, i);
		used += allocated;
		if (allocated && !visited) {
			error = fsck_read(fs, fork, (uint64_t)i * size, node, size, false);
			if (error)
				goto out;
			fs->damaged++;
		} else if (visited && !allocated) {
			fs->damaged++;
		}
	}
	if (fs->damaged == before) {
		bool bad = count - used != fsck_u32(&header.freeNodes) ||
		    first != tree->first_leaf || last != tree->last_leaf ||
		    records != tree->leaf_records || tree->attr_end != tree->attr_blocks;
		for (unsigned i = 0; i < depth; i++)
			bad |= tree->levels[i].next != 0;
		fs->damaged += bad;
	}
	hfs_say("hfs: fsck-lite %s: %u nodes in use, %u damaged\n", names[kind], used,
	    fs->damaged - before);
out:
	if (error == EFTYPE) {
		hfs_say("hfs: fsck-lite %s header or map node damaged\n", names[kind]);
		fs->damaged++;
		error = 0;
	}
	if (tree->nodes)
		hfs_free_data(tree->nodes, tree->depth * tree->size);
	if (tree->visited)
		hfs_free_data(tree->visited, (tree->count + 7) / 8);
	if (tree->map)
		hfs_free_data(tree->map, (tree->count + 7) / 8);
	hfs_free_data(node, tree->size);
	hfs_free_data(tree, sizeof(*tree));
	return error;
}

static bool
fsck_catalog_connected(struct fsck_state *fs)
{
	struct fsck_catalog_entry *root = fsck_catalog_slot(fs, kHFSRootFolderID, false);
	if (!root || !root->object || !root->thread) {
		fsck_unresolved(fs, "root folder record or thread missing", kHFSRootFolderID);
		return false;
	}
	root->connected = true;
	for (unsigned i = 0; i < fs->catalog_slots / FSCK_CATALOG_PAGE; i++) {
		struct fsck_catalog_entry *page = fs->catalog[i];
		if (!page)
			continue;
		for (unsigned j = 0; j < FSCK_CATALOG_PAGE; j++) {
			struct fsck_catalog_entry *entry = &page[j];
			if (!entry->id || entry->connected)
				continue;
			struct fsck_catalog_entry *current = entry;
			while (!current->connected) {
				if (!current->object || !current->thread || current->walking) {
					fsck_unresolved(fs, !current->object ? "catalog thread without a record" :
					    !current->thread ? "catalog record without a thread" : "catalog parent loop", current->id);
					return false;
				}
				current->walking = true;
				uint32_t child = current->id;
				current = fsck_catalog_slot(fs, current->parent, false);
				if (!current || current->type != kHFSPlusFolderRecord) {
					fsck_unresolved(fs, "catalog entry whose parent folder is missing", child);
					return false;
				}
			}
			current = entry;
			while (!current->connected) {
				current->connected = true;
				current = fsck_catalog_slot(fs, current->parent, false);
			}
		}
	}
	return true;
}

static int
fsck_tree_write(struct fsck_state *fs, const struct fsck_fork *fork, uint64_t position,
    const uint8_t *value, unsigned length)
{
	for (unsigned done = 0; done < length;) {
		uint64_t remaining;
		uint64_t phys = fsck_map(fs, fork, position + done, &remaining);
		if (!remaining)
			return EFTYPE;
		unsigned within = phys % fs->block_size;
		unsigned take = fs->block_size - within;
		if (take > length - done)
			take = length - done;
		uint64_t block = phys - within;
		int error = fsck_budget(fs->io);
		if (!error)
			error = fs->io->read(fs->io->arg, block, fs->leaf_cache->data, fs->block_size);
		if (error)
			return error;
		memcpy(fs->leaf_cache->data + within, value + done, take);
		error = fs->io->write(fs->io->arg, block, fs->leaf_cache->data, fs->block_size);
		if (error)
			return error;
		done += take;
	}
	return 0;
}

static int
fsck_catalog_write(struct fsck_state *fs, uint64_t position, const uint8_t *value, unsigned length)
{
	return fsck_tree_write(fs, &fs->forks[FSCK_CAT], position, value, length);
}

static uint32_t
fsck_free_run(const struct fsck_state *fs, uint32_t count)
{
	uint32_t run = 0;
	for (uint32_t bit = 1; bit < fs->total - 1; bit++) {
		if (!(bit % 8) && fs->bitmap[bit / 8] == 0xff && bit + 8 <= fs->total - 1) {
			run = 0;
			bit += 7;
			continue;
		}
		if (fsck_bit(fs->bitmap, bit)) {
			run = 0;
			continue;
		}
		if (++run == count)
			return bit + 1 - count;
	}
	return 0;
}

static int
fsck_repair_clones(struct fsck_state *fs)
{
	uint8_t *buffer = fs->leaf_cache->data;
	unsigned per_io = FSCK_IO_SIZE / fs->block_size;
	for (unsigned i = 0; i < fs->clone_count; i++) {
		const struct fsck_clone *clone = &fs->clones[i];
		uint32_t to = fsck_free_run(fs, clone->count);
		if (!to) {
			hfs_say("hfs: fsck-lite no free run of %u blocks for the copy of id %u\n", clone->count, clone->id);
			return ENOSPC;
		}
		fsck_claim_shared(fs, to, clone->count);
		for (uint32_t done = 0; done < clone->count;) {
			uint32_t take = clone->count - done < per_io ? clone->count - done : per_io;
			int error = fsck_budget(fs->io);
			if (!error)
				error = fs->io->read(fs->io->arg, (uint64_t)(clone->start + done) * fs->block_size,
				    buffer, take * fs->block_size);
			if (!error)
				error = fs->io->write(fs->io->arg, (uint64_t)(to + done) * fs->block_size,
				    buffer, take * fs->block_size);
			if (error)
				return error;
			done += take;
		}
		int error = fs->io->flush(fs->io->arg);
		if (error)
			return error;
		uint8_t value[4];
		fsck_put32(value, to);
		error = fsck_tree_write(fs, clone->tree, clone->position + offsetof(HFSPlusExtentDescriptor, startBlock),
		    value, sizeof(value));
		if (error)
			return error;
		hfs_say("hfs: fsck-lite id %u: blocks %u+%u copied to %u, the file no longer shares them\n",
		    clone->id, clone->start, clone->count, to);
	}
	fs->leaf_cache->size = 0;
	return fs->clone_count ? fs->io->flush(fs->io->arg) : 0;
}

static int
fsck_repair_forks(struct fsck_state *fs)
{
	for (unsigned i = 0; i < fs->fork_fix_count; i++) {
		const struct fsck_fork_fix *fix = &fs->fork_fixes[i];
		uint8_t value[offsetof(HFSPlusForkData, extents)];
		fsck_put32(value, (uint32_t)(fix->size >> 32));
		fsck_put32(value + 4, (uint32_t)fix->size);
		int error = fsck_catalog_write(fs, fix->position + offsetof(HFSPlusForkData, logicalSize),
		    value, 8);
		if (!error) {
			fsck_put32(value, fix->total);
			error = fsck_catalog_write(fs, fix->position + offsetof(HFSPlusForkData, totalBlocks),
			    value, 4);
		}
		if (error)
			return error;
	}
	if (fs->fork_fix_count)
		hfs_say("hfs: fsck-lite repaired %u forks\n", fs->fork_fix_count);
	return fs->fork_fix_count ? fs->io->flush(fs->io->arg) : 0;
}

static int
fsck_repair_valences(struct fsck_state *fs)
{
	uint32_t repaired = 0;
	for (unsigned i = 0; i < fs->catalog_slots / FSCK_CATALOG_PAGE; i++) {
		struct fsck_catalog_entry *page = fs->catalog[i];
		if (!page)
			continue;
		for (unsigned j = 0; j < FSCK_CATALOG_PAGE; j++) {
			const struct fsck_catalog_entry *entry = &page[j];
			if (entry->type != kHFSPlusFolderRecord || entry->children == entry->valence)
				continue;
			uint8_t value[4];
			fsck_put32(value, entry->children);
			int error = fsck_catalog_write(fs, entry->position, value, sizeof(value));
			if (error)
				return error;
			repaired++;
		}
	}
	if (repaired)
		hfs_say("hfs: fsck-lite repaired %u folder valences\n", repaired);
	return repaired ? fs->io->flush(fs->io->arg) : 0;
}

static int
fsck_bitmap_repair(struct fsck_state *fs, HFSPlusVolumeHeader *vh)
{
	struct fsck_fork *fork = &fs->forks[FSCK_ALLOC];
	unsigned bytes = (fs->total + 7) / 8;
	uint32_t set = 0, clear = 0;
	uint8_t *buffer = fs->leaf_cache->data;
	/* Preserve unused bits and bytes past the end of the volume. */
	for (unsigned offset = 0; offset < bytes;) {
		uint64_t remaining;
		uint64_t phys = fsck_map(fs, fork, offset, &remaining);
		if (!remaining)
			return EFTYPE;
		unsigned span = remaining < FSCK_IO_SIZE ? (unsigned)remaining : FSCK_IO_SIZE;
		int error = fsck_budget(fs->io);
		if (!error)
			error = fs->io->read(fs->io->arg, phys, buffer, span);
		if (error)
			return error;
		unsigned take = bytes - offset < span ? bytes - offset : span;
		bool changed = false;
		for (unsigned i = 0; i < take; i++) {
			uint8_t old = buffer[i], rebuilt = fs->bitmap[offset + i];
			if (offset + i == bytes - 1 && fs->total % 8)
				rebuilt |= old & (0xff >> (fs->total % 8));
			set += __builtin_popcount((uint8_t)(rebuilt & ~old));
			clear += __builtin_popcount((uint8_t)(old & ~rebuilt));
			changed |= old != rebuilt;
			buffer[i] = rebuilt;
		}
		if (changed) {
			error = fs->io->write(fs->io->arg, phys, buffer, span);
			if (error)
				return error;
		}
		offset += take;
	}
	int error = set || clear ? fs->io->flush(fs->io->arg) : 0;
	if (error)
		return error;

	uint64_t used = 0;
	for (unsigned i = 0; i < bytes; i++)
		used += __builtin_popcount(fs->bitmap[i]);
	uint32_t free = fs->total - (uint32_t)used;
	fsck_put32(&vh->freeBlocks, free);
	fsck_put32(&vh->fileCount, fs->files);
	fsck_put32(&vh->folderCount, fs->folders);
	uint32_t previous = fsck_u32(&vh->nextCatalogID);
	uint32_t next = previous < kHFSFirstUserCatalogNodeID ? kHFSFirstUserCatalogNodeID : previous;
	if (fs->max_id == UINT32_MAX)
		fsck_put32(&vh->attributes, fsck_u32(&vh->attributes) | kHFSCatalogNodeIDsReusedMask);
	else if (next <= fs->max_id)
		next = fs->max_id + 1;
	fsck_put32(&vh->nextCatalogID, next);
	hfs_say("hfs: fsck-lite bitmap: %u marked allocated, %u released, %u free; %u files, %u folders; next CNID %u -> %u\n",
	    set, clear, free, fs->files, fs->folders, previous, next);
	return 0;
}

static int
hfs_fsck_lite(const struct fsck_io *io, HFSPlusVolumeHeader *vh, uint64_t disksize,
    uint32_t *damaged)
{
	*damaged = 0;
	if (io->stale_attr_count)
		*io->stale_attr_count = 0;
	uint32_t attrs = fsck_u32(&vh->attributes);
	if ((attrs & kHFSVolumeUnmountedMask) && !(attrs & kHFSVolumeInconsistentMask))
		return 0;
	if (attrs & (kHFSVolumeHardwareLockMask | kHFSVolumeSoftwareLockMask))
		return EROFS;

	uint32_t block = fsck_u32(&vh->blockSize), total = fsck_u32(&vh->totalBlocks);
	if (block < 4096 || block > FSCK_IO_SIZE || (block & (block - 1)) ||
	    total < 3 || (uint64_t)block * total > disksize || fsck_u32(&vh->nextAllocation) >= total)
		return EFTYPE;
	unsigned bytes = ((uint64_t)total + 7) / 8;
	if (bytes > FSCK_MAX_BITMAP)
		return E2BIG;
	hfs_say("hfs: fsck-lite checking dirty volume (%u allocation blocks)\n", total);
	struct fsck_state *fs = hfs_malloc_data(sizeof(*fs));
	if (!fs)
		return ENOMEM;
	memset(fs, 0, sizeof(*fs));
	fs->io = io;
	fs->block_size = block;
	fs->total = total;
	fs->bitmap = hfs_malloc_data(bytes);
	fs->leaf_cache = hfs_malloc_data(sizeof(*fs->leaf_cache));
	fs->index_cache = hfs_malloc_data(sizeof(*fs->index_cache));
	int error = 0;
	if (!fs->bitmap || !fs->leaf_cache || !fs->index_cache) {
		error = ENOMEM;
		goto out;
	}
	memset(fs->bitmap, 0, bytes);
	fs->leaf_cache->size = fs->index_cache->size = 0;
	fsck_claim(fs, 0, 1);
	fsck_claim(fs, total - 1, 1);
	/* A volume can be shorter than the partition that contains it. The
	 * partition alternate header then lies outside the allocation bitmap. */
	const HFSPlusForkData *forks[] = {&vh->allocationFile, &vh->extentsFile,
	    &vh->catalogFile, &vh->attributesFile, &vh->startupFile};
	for (unsigned i = 0; i < FSCK_FILES; i++) {
		struct fsck_fork *fork = &fs->forks[i];
		fork->size = fsck_u64(&forks[i]->logicalSize);
		fork->blocks = fsck_u32(&forks[i]->totalBlocks);
		bool full;
		uint32_t blocks;
		if (fork->blocks > total || fork->size > (uint64_t)fork->blocks * block) {
			error = EFTYPE;
			goto out;
		}
		error = fsck_extents(fs, forks[i]->extents, fork, &blocks, &full);
		if (error)
			goto out;
		if (blocks < fork->blocks && (!full || i == FSCK_EXT)) {
			error = EFTYPE;
			goto out;
		}
	}
	if (fs->overlap || fs->forks[FSCK_ALLOC].size < bytes ||
	    !fs->forks[FSCK_EXT].size || !fs->forks[FSCK_CAT].size ||
	    (!fs->forks[FSCK_ATTR].size && fs->forks[FSCK_ATTR].blocks)) {
		error = EFTYPE;
		goto out;
	}
	error = fsck_check_tree(fs, FSCK_EXTENTS, &fs->forks[FSCK_EXT], false);
	if (error)
		goto out;
	for (unsigned i = 0; i < FSCK_FILES; i++) {
		if (fs->forks[i].mapped != fs->forks[i].blocks) {
			fsck_unresolved(fs, "system file not fully mapped", i);
		}
	}
	/* A damaged overflow tree need not prevent inspecting trees whose
	 * complete physical mapping was already available in the header. */
	bool hfsx = fsck_u16(&vh->signature) == kHFSXSigWord;
	if (fs->forks[FSCK_CAT].mapped == fs->forks[FSCK_CAT].blocks)
		error = fsck_check_tree(fs, FSCK_CATALOG, &fs->forks[FSCK_CAT], hfsx);
	if (!error && fs->forks[FSCK_ATTR].mapped == fs->forks[FSCK_ATTR].blocks)
		error = fsck_check_tree(fs, FSCK_ATTRIBUTES, &fs->forks[FSCK_ATTR], false);
	if (error)
		goto out;
	if (fs->damaged) {
		error = EFTYPE;
		goto out;
	}
	for (unsigned i = 0; i < fs->overflow_count; i++)
		if (!fs->overflow[i].used)
			fsck_unresolved(fs, "overflow extents without a fork", fs->overflow[i].id);
	if (!fs->catalog || !fsck_catalog_connected(fs))
		fs->unresolved = true;
	if (io->stale_attr_count && *io->stale_attr_count) {
		uint32_t next = fsck_u32(&vh->nextCatalogID);
		if (fs->max_id < UINT32_MAX && next <= fs->max_id)
			next = fs->max_id + 1;
		bool reused = (attrs & kHFSCatalogNodeIDsReusedMask) || fs->max_id == UINT32_MAX;
		for (unsigned i = 0; i < *io->stale_attr_count; i++) {
			uint32_t id = io->stale_attrs[i];
			if (reused || id < kHFSFirstUserCatalogNodeID || id >= next)
				fsck_unresolved(fs, "attribute of a catalog ID that may be handed out again", id);
		}
		if (!fs->unresolved)
			hfs_say("hfs: fsck-lite %u files gone with their attributes left; removing them after the mount\n",
			    *io->stale_attr_count);
	}
	if (fs->overlap || fs->unresolved) {
		hfs_say("hfs: fsck-lite %s; refusing writable mount\n",
		    fs->overlap ? "found cross-linked allocation blocks" : "found unresolved catalog or fork references");
		error = EFTYPE;
		goto out;
	}
	if ((attrs & kHFSVolumeInconsistentMask) && fs->damaged) {
		error = EROFS;
		goto out;
	}
	error = fsck_budget(io);
	if (!error)
		error = fsck_repair_clones(fs);
	if (!error)
		error = fsck_repair_forks(fs);
	if (!error)
		error = fsck_repair_valences(fs);
	if (!error)
		error = fsck_bitmap_repair(fs, vh);
	if (!error && (attrs & kHFSVolumeInconsistentMask)) {
		fsck_put32(&vh->attributes, fsck_u32(&vh->attributes) & ~(uint32_t)kHFSVolumeInconsistentMask);
		hfs_say("hfs: fsck-lite found the trees and forks sound; inconsistency mark cleared\n");
	}
out:
	*damaged = fs->damaged;
	if (fs->catalog) {
		unsigned pages = fs->catalog_slots / FSCK_CATALOG_PAGE;
		for (unsigned i = 0; i < pages; i++)
			hfs_free_data(fs->catalog[i], FSCK_CATALOG_PAGE * sizeof(**fs->catalog));
		hfs_free_data(fs->catalog, pages * sizeof(*fs->catalog));
	}
	if (fs->overflow)
		hfs_free_data(fs->overflow, fs->overflow_capacity * sizeof(*fs->overflow));
	hfs_free_data(fs->index_cache, sizeof(*fs->index_cache));
	hfs_free_data(fs->leaf_cache, sizeof(*fs->leaf_cache));
	hfs_free_data(fs->bitmap, bytes);
	hfs_free_data(fs, sizeof(*fs));
	return error;
}
