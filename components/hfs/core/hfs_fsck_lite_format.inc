/* Empty HFSX layout for opt-in DSU recovery. All newly free tree nodes are
 * zeroed before either volume header advertises the new filesystem. */
#define FSCK_FORMAT_BLOCK 4096u
#define FSCK_FORMAT_STAMP 3856809600u

static void
fsck_format_fork(HFSPlusForkData *fork, uint32_t start, uint32_t blocks, uint32_t clump)
{
	fsck_put32((uint8_t *)&fork->logicalSize + 4, blocks * FSCK_FORMAT_BLOCK);
	fsck_put32(&fork->clumpSize, clump * FSCK_FORMAT_BLOCK);
	fsck_put32(&fork->totalBlocks, blocks);
	fsck_put32(&fork->extents[0].startBlock, start);
	fsck_put32(&fork->extents[0].blockCount, blocks);
}

static void
fsck_format_offset(uint8_t *node, unsigned size, unsigned slot, unsigned offset)
{
	fsck_put16(node + size - 2 * (slot + 1), offset);
}

static void
fsck_format_tree(uint8_t *node, unsigned size, unsigned nodes, unsigned clump,
    enum fsck_tree_kind kind)
{
	bool catalog = kind == FSCK_CATALOG;
	BTHeaderRec *head = (void *)(node + sizeof(BTNodeDescriptor));
	node[8] = kBTHeaderNode;
	fsck_put16(node + 10, 3);
	if (catalog) {
		fsck_put16(&head->treeDepth, 1);
		fsck_put32(&head->rootNode, 1);
		fsck_put32(&head->leafRecords, 2);
		fsck_put32(&head->firstLeafNode, 1);
		fsck_put32(&head->lastLeafNode, 1);
	}
	fsck_put16(&head->nodeSize, size);
	fsck_put16(&head->maxKeyLength, kind == FSCK_EXTENTS ? kHFSPlusExtentKeyMaximumLength :
	    catalog ? kHFSPlusCatalogKeyMaximumLength : kHFSPlusAttrKeyMaximumLength);
	fsck_put32(&head->totalNodes, nodes);
	fsck_put32(&head->freeNodes, nodes - (catalog ? 2 : 1));
	fsck_put32(&head->clumpSize, clump * FSCK_FORMAT_BLOCK);
	head->keyCompareType = kind == FSCK_EXTENTS ? 0 : kHFSBinaryCompare;
	fsck_put32(&head->attributes, kBTBigKeysMask |
	    (kind == FSCK_EXTENTS ? 0 : kBTVariableIndexKeysMask));
	unsigned user = sizeof(BTNodeDescriptor) + sizeof(BTHeaderRec), map = user + 128;
	node[map] = catalog ? 0xc0 : 0x80;
	fsck_format_offset(node, size, 0, sizeof(BTNodeDescriptor));
	fsck_format_offset(node, size, 1, user);
	fsck_format_offset(node, size, 2, map);
	fsck_format_offset(node, size, 3, size - 8);
}

static void
fsck_format_root(uint8_t *node, unsigned size)
{
	static const char label[] = "HakiOSData";
	unsigned chars = sizeof(label) - 1;
	unsigned off = sizeof(BTNodeDescriptor);
	node[8] = (uint8_t)kBTLeafNode;
	node[9] = 1;
	fsck_put16(node + 10, 2);
	fsck_format_offset(node, size, 0, off);
	fsck_put16(node + off, 6 + 2 * chars);
	fsck_put32(node + off + 2, kHFSRootParentID);
	fsck_put16(node + off + 6, chars);
	for (unsigned i = 0; i < chars; i++)
		fsck_put16(node + off + 8 + 2 * i, label[i]);
	off += 8 + 2 * chars;

	HFSPlusCatalogFolder *folder = (void *)(node + off);
	fsck_put16(&folder->recordType, kHFSPlusFolderRecord);
	fsck_put16(&folder->flags, kHFSHasFolderCountMask);
	fsck_put32(&folder->folderID, kHFSRootFolderID);
	fsck_put32(&folder->createDate, FSCK_FORMAT_STAMP);
	fsck_put32(&folder->contentModDate, FSCK_FORMAT_STAMP);
	fsck_put32(&folder->attributeModDate, FSCK_FORMAT_STAMP);
	fsck_put32(&folder->accessDate, FSCK_FORMAT_STAMP);
	fsck_put16(&folder->bsdInfo.fileMode, S_IFDIR | 0755);
	off += sizeof(*folder);

	fsck_format_offset(node, size, 1, off);
	fsck_put16(node + off, 6);
	fsck_put32(node + off + 2, kHFSRootFolderID);
	off += 8;
	HFSPlusCatalogThread *thread = (void *)(node + off);
	fsck_put16(&thread->recordType, kHFSPlusFolderThreadRecord);
	fsck_put32(&thread->parentID, kHFSRootParentID);
	fsck_put16(&thread->nodeName.length, chars);
	for (unsigned i = 0; i < chars; i++)
		fsck_put16(&thread->nodeName.unicode[i], label[i]);
	fsck_format_offset(node, size, 2, off + 10 + 2 * chars);
}

static int
fsck_reformat(const struct fsck_io *io, HFSPlusVolumeHeader *vh, uint64_t disksize)
{
	const unsigned block = FSCK_FORMAT_BLOCK;
	if (disksize < 8u * 1024 * 1024 || disksize % block || disksize > (1ULL << 38))
		return EOPNOTSUPP;
	uint32_t total = (uint32_t)(disksize / block);
	uint32_t bitmap = (total + 8 * block - 1) / (8 * block);
	/* Start small, with the normal nabu growth clumps on large volumes. */
	const unsigned tree_blocks[] = {16, 32, 32};
	unsigned clumps[] = {16, 32, 32};
	if (disksize >= (16ULL << 30)) {
		clumps[FSCK_EXTENTS] = 5 * 256;
		clumps[FSCK_CATALOG] = 32 * 256;
		clumps[FSCK_ATTRIBUTES] = 64 * 256;
	}
	uint32_t extents = 1 + bitmap, catalog = extents + tree_blocks[FSCK_EXTENTS];
	uint32_t attributes = catalog + tree_blocks[FSCK_CATALOG];
	uint32_t next = attributes + tree_blocks[FSCK_ATTRIBUTES];
	HFSPlusVolumeHeader new_header = {0};
	fsck_put16(&new_header.signature, kHFSXSigWord);
	fsck_put16(&new_header.version, kHFSXVersion);
	fsck_put32(&new_header.attributes, kHFSVolumeUnmountedMask | kHFSUnusedNodeFixMask);
	fsck_put32(&new_header.lastMountedVersion, 0x31302e30);
	fsck_put32(&new_header.createDate, FSCK_FORMAT_STAMP);
	fsck_put32(&new_header.modifyDate, FSCK_FORMAT_STAMP);
	fsck_put32(&new_header.checkedDate, FSCK_FORMAT_STAMP);
	fsck_put32(&new_header.blockSize, block);
	fsck_put32(&new_header.totalBlocks, total);
	fsck_put32(&new_header.freeBlocks, total - next - 1);
	fsck_put32(&new_header.nextAllocation, next);
	fsck_put32(&new_header.rsrcClumpSize, block);
	fsck_put32(&new_header.dataClumpSize, block);
	fsck_put32(&new_header.nextCatalogID, kHFSFirstUserCatalogNodeID);
	fsck_put32((uint8_t *)&new_header.encodingsBitmap + 4, 1);
	fsck_format_fork(&new_header.allocationFile, 1, bitmap, bitmap);
	fsck_format_fork(&new_header.extentsFile, extents, tree_blocks[FSCK_EXTENTS], clumps[FSCK_EXTENTS]);
	fsck_format_fork(&new_header.catalogFile, catalog, tree_blocks[FSCK_CATALOG], clumps[FSCK_CATALOG]);
	fsck_format_fork(&new_header.attributesFile, attributes, tree_blocks[FSCK_ATTRIBUTES], clumps[FSCK_ATTRIBUTES]);

	uint8_t *buf = hfs_malloc_data(FSCK_IO_SIZE);
	if (!buf)
		return ENOMEM;
	memset(buf, 0, FSCK_IO_SIZE);
	/* Withdraw the old primary before changing metadata it could reference. */
	int error = fsck_budget(io);
	if (!error)
		error = io->write(io->arg, 0, buf, block);
	if (!error)
		error = io->flush(io->arg);
	for (uint32_t offset = 0; !error && offset < bitmap * block;) {
		unsigned take = bitmap * block - offset;
		if (take > FSCK_IO_SIZE)
			take = FSCK_IO_SIZE;
		for (unsigned i = 0; i < take; i++) {
			uint32_t first = 8 * (offset + i);
			uint8_t byte = 0;
			if (first + 7 < next || first >= total - 1)
				byte = 0xff;
			else if (first < next || first + 7 >= total - 1)
				for (unsigned j = 0; j < 8; j++)
					if (first + j < next || first + j >= total - 1)
						byte |= 0x80 >> j;
			buf[i] = byte;
		}
		error = fsck_budget(io);
		if (!error)
			error = io->write(io->arg, block + offset, buf, take);
		offset += take;
	}
	const uint32_t starts[] = {extents, catalog, attributes};
	for (unsigned kind = FSCK_EXTENTS; !error && kind <= FSCK_ATTRIBUTES; kind++) {
		unsigned node_size = kind == FSCK_EXTENTS ? block : 2 * block;
		unsigned bytes = tree_blocks[kind] * block;
		for (unsigned offset = 0; !error && offset < bytes; offset += FSCK_IO_SIZE) {
			unsigned take = bytes - offset;
			if (take > FSCK_IO_SIZE)
				take = FSCK_IO_SIZE;
			memset(buf, 0, take);
			if (!offset) {
				fsck_format_tree(buf, node_size, bytes / node_size, clumps[kind], kind);
				if (kind == FSCK_CATALOG)
					fsck_format_root(buf + node_size, node_size);
			}
			error = fsck_budget(io);
			if (!error)
				error = io->write(io->arg, (uint64_t)starts[kind] * block + offset, buf, take);
		}
	}
	if (!error) {
		memset(buf, 0, block);
		memcpy(buf + block - 1024, &new_header, sizeof(new_header));
		error = io->write(io->arg, disksize - block, buf, block);
	}
	if (!error)
		error = io->flush(io->arg);
	if (!error) {
		memset(buf, 0, block);
		memcpy(buf + 1024, &new_header, sizeof(new_header));
		error = io->write(io->arg, 0, buf, block);
	}
	if (!error)
		error = io->flush(io->arg);
	if (!error)
		*vh = new_header;
	hfs_free_data(buf, FSCK_IO_SIZE);
	return error;
}

static int
hfs_fsck_lite_prepare(const struct fsck_io *io, HFSPlusVolumeHeader *vh, uint64_t disksize,
    bool wipe)
{
	uint32_t damaged;
	int error = hfs_fsck_lite(io, vh, disksize, &damaged);
	if (!damaged && (!wipe || (error != EFTYPE && error != EINVAL))) {
		if (error)
			hfs_say("hfs: fsck-lite refused writable mount (%d)\n", error);
		return error;
	}
	if (!wipe || error != EFTYPE) {
		hfs_say("hfs: fsck-lite found %u damaged nodes; volume kept read-only (data preserved)\n",
		    damaged);
		return error == EFTYPE ? EROFS : error;
	}
	hfs_say("hfs: fsck-lite found %u damaged nodes; reformatting DSU data (hfs_wipe_damaged=1)\n",
	    damaged);
	error = fsck_reformat(io, vh, disksize);
	if (error)
		hfs_say("hfs: fsck-lite reformat failed (%d)\n", error);
	else
		hfs_say("hfs: fsck-lite reformatted empty HFSX volume\n");
	return error;
}
