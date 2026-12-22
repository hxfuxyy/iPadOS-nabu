/* Qualcomm's UEFI names UFS LUN0 by this vendor GUID (860845C1-BE09-4355-8BC1-30D64FF8E63A), without a LUN number. */
static const uint8_t qcom_lun0_guid[16] = { 0xc1, 0x45, 0x08, 0x86, 0x09, 0xbe, 0x55, 0x43,
	0x8b, 0xc1, 0x30, 0xd6, 0x4f, 0xf8, 0xe6, 0x3a };
static uint16_t block_lun0_unit = 0xffff;

static int
block_path_is_lun0(const uint8_t *path, uint64_t bytes)
{
	return bytes >= 20 && path[0] == 1 && path[1] == 4 && path[2] == 20 && path[3] == 0 &&
	    memcmp(path + 4, qcom_lun0_guid, sizeof(qcom_lun0_guid)) == 0;
}

static int
block_on_lun0(const struct loader_block_part *p)
{
	return p->unit != 0xffff && (p->lun == 0 || (p->lun == 0xff && p->unit == block_lun0_unit));
}

static int
block_gpt_range_valid(unsigned i, const uint64_t *gpt_ends)
{
	const struct loader_block_part *p = &block_shared.part[i];
	const efi_block_media *media = block_bios[i]->media;
	uint64_t end = gpt_ends[i];

	if (!media->logical || p->block_size != 4096 || p->start_lba < 3 || end < p->start_lba ||
	    media->last_block != end - p->start_lba || p->blocks > ~0ULL / 4096) {
		return 0;
	}
	int parent_ok = 0;
	for (unsigned j = 0; j < block_shared.parts; j++) {
		const struct loader_block_part *other = &block_shared.part[j];

		if (other->unit != p->unit || j == i)
			continue;
		if (other->flags == BLOCK_PART_UNIT) {
			parent_ok = block_on_lun0(other) && other->block_size == 4096 &&
			    other->blocks && end < other->blocks - 1;
		} else if (p->start_lba <= gpt_ends[j] && other->start_lba <= end) {
			return 0;
		}
	}
	return parent_ok;
}

static int
block_find_hakios(const uint64_t *gpt_ends, efi_block_io **system_out, efi_block_io **data_out)
{
	int sys = -1, data = -1;

	for (unsigned i = 0; i < block_shared.parts; i++) {
		const struct loader_block_part *p = &block_shared.part[i];
		if (p->flags || !block_on_lun0(p))
			continue;
		int *index = str_eq(p->name, "hakios_system") ? &sys :
		    str_eq(p->name, "hakios_data") ? &data : NULL;
		if (!index)
			continue;
		if (*index >= 0) {
			print("storage: hakios partitions skipped: duplicate %s on LUN0\n", p->name);
			return 0;
		}
		*index = (int)i;
	}
	if (sys < 0 && data < 0)
		return 0;
	if (sys < 0 || data < 0) {
		print("storage: hakios partitions skipped: missing %s on LUN0\n", sys < 0 ? "hakios_system" : "hakios_data");
		return 0;
	}
	if (block_shared.parts > BLOCK_MAX_PARTS - 2 ||
	    block_bios[sys] == block_bios[data] ||
	    block_shared.part[sys].unit != block_shared.part[data].unit ||
	    !block_gpt_range_valid(sys, gpt_ends) || !block_gpt_range_valid(data, gpt_ends) ||
	    block_shared.part[data].blocks < DSU_HFS_MIN_BYTES / 4096 ||
	    block_shared.part[data].blocks > DSU_HFS_MAX_BYTES / 4096) {
		print("storage: hakios partitions skipped: invalid GPT geometry or data size\n");
		return 0;
	}

	efi_block_io *system = block_bios[sys];
	if (EFI_ERROR(system->read_blocks(system, system->media->media_id, 0, 4096, dsu_ext4_io)) ||
	    dsu_u32(dsu_ext4_io + 32) != APFS_NX_MAGIC) {
		print("storage: hakios partitions skipped: no APFS NXSB on hakios_system\n");
		return 0;
	}
	const uint32_t bs = dsu_u32(dsu_ext4_io + 36);
	const uint64_t blocks = dsu_u64(dsu_ext4_io + 40);
	if (bs < 4096 || bs > 65536 || (bs & (bs - 1)) || !blocks ||
	    blocks > block_shared.part[sys].blocks / (bs / 4096)) {
		print("storage: hakios partitions skipped: APFS container size invalid for hakios_system\n");
		return 0;
	}

	memset(&dsu_maps, 0, sizeof(dsu_maps));
	dsu_map_partition(&dsu_maps.system, blocks * (bs / 4096));
	dsu_map_partition(&dsu_maps.data, block_shared.part[data].blocks);
	*system_out = system;
	*data_out = block_bios[data];
	return 1;
}

static void
block_publish_storage(const uint64_t *gpt_ends)
{
	efi_block_io *sys = NULL, *data = NULL;
	const char *backend = "DSU";
	int found, offer_data = block_data_requested;

	block_dsu_part = block_data_part = -1;
	block_data_writable = 0;
	if (block_shared.parts >= BLOCK_MAX_PARTS)
		return;
	if (block_find_hakios(gpt_ends, &sys, &data)) {
		block_shared.storage_backend = BLOCK_STORAGE_HAKIOS;
		backend = "hakios partitions";
	} else if (dsu_find_standalone(&sys, &data)) {
		block_shared.storage_backend = BLOCK_STORAGE_STANDALONE;
		backend = "standalone super";
	}
	if (block_shared.storage_backend) {
		block_write_part = -1;
		found = 1;
		offer_data = data != NULL;
	} else if (block_data_auto) {
		found = offer_data = dsu_find_active(&data);
		if (!found) {
			print("dsudata: live gsid installation could not be validated; writes disabled\n");
			found = dsu_find(&data);
		}
		sys = data;
	} else {
		found = offer_data ? dsu_find(&data) : dsu_find_legacy(&data);
		sys = data;
	}
	if (!found || !sys || sys->media->block_size != 4096) {
		print("storage: DSU system image unavailable\n");
		return;
	}

	struct loader_block_part *bp = &block_shared.part[block_shared.parts];
	memset(bp, 0, sizeof(*bp));
	memcpy(bp->name, "dsu", 4);
	bp->block_size = 4096;
	bp->blocks = dsu_bytes / 4096;
	bp->unit = 0xffff;
	bp->lun = 0xff;
	bp->flags = BLOCK_PART_DSU;
	block_dsu_part = (int)block_shared.parts;
	block_bios[block_shared.parts++] = sys;
	print("storage: %s system as partition %d, %d blocks of 4096 in %d extents\n",
	    backend, (uint64_t)block_dsu_part, bp->blocks, (uint64_t)dsu_extents);
	if (!offer_data || !data || data->media->block_size != 4096 ||
	    !dsu_maps.data.n || block_shared.parts >= BLOCK_MAX_PARTS)
		return;

	bp = &block_shared.part[block_shared.parts];
	memset(bp, 0, sizeof(*bp));
	memcpy(bp->name, "dsudata", 8);
	bp->block_size = 4096;
	bp->blocks = dsu_maps.data.bytes / 4096;
	bp->unit = 0xffff;
	bp->lun = 0xff;
	bp->flags = BLOCK_PART_DSUDATA;
	block_data_part = (int)block_shared.parts;
	block_bios[block_shared.parts++] = data;
	block_shared.data_part_plus_one = (uint32_t)block_data_part + 1;

	int physical = block_shared.storage_backend != 0;
	block_data_writable = block_write_requested && !data->media->read_only &&
	    (physical || block_data_auto || dsu_identity_matches(block_data_identity));
	if (block_data_writable && (physical || block_data_auto) && block_hfs_requested && !dsu_hfs_prepare(data)) {
		print("dsudata: HFS+ preparation failed; writes disabled\n");
		block_data_writable = 0;
	}
	block_shared.data_writable = block_data_writable;
	print("dsudata: %d bytes, writable=%d (mode %s)\n",
	    dsu_maps.data.bytes, (uint64_t)block_shared.data_writable,
	    physical ? backend : block_data_auto ? "auto" : "explicit identity");
}
