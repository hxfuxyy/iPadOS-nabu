/* QCA6390 PCIe DMA gate. Included only by qca6390.c.
 * SMMUv2 page tables/context selection follow wifi.c; never reset the global SMMU.
 * RC SID CRC8/hash format: Linux 7.0.14 pcie-qcom.c:1078.
 * No bus mastering until stage 5 has validated firmware and allocated all boot buffers.
 * Configuration/readback is not proof of endpoint DMA or interrupt delivery. */
extern lck_mtx_t hakios_smmu_lock;
extern kern_return_t gic_v3_spi_attach(uint32_t, bool, void (*)(void *, uint32_t), void *);
extern void gic_v3_spi_mask(uint32_t);
extern void gic_v3_spi_unmask(uint32_t);
extern void gic_v3_spi_detach(uint32_t);
extern uint64_t gic_v3_spi_count(uint32_t);

#define QCA_TABLES 132 /* root + L2 + 128 L3: all 256 MiB of the CNSS IOVA pool */
#define QCA_PA_MASK 0x0000fffffffff000ull
#define QCA_PTE (3ull | 1ull << 6 | 2ull << 8 | 1ull << 10 | 1ull << 11)
static const uint32_t qca_cb_offsets[] = {
	SMMU_CB_TCR2, SMMU_CB_TTBR0, SMMU_CB_TTBR0 + 4, SMMU_CB_TTBR1, SMMU_CB_TTBR1 + 4,
	SMMU_CB_TCR, SMMU_CB_MAIR0, SMMU_CB_MAIR1
};
static struct {
	vm_offset_t smmu, cb, gr1, tables;
	unsigned match, context, table_count, irq_count, msi_cap;
	uint32_t old_smr, old_s2cr, old_sctlr, old_cbar, old_cba2r;
	uint32_t old_cb[sizeof(qca_cb_offsets)/sizeof(qca_cb_offsets[0])];
	uint32_t old_sid[256], old_sid_cfg, old_sid_offset, old_msi[6];
	uint64_t next;
	bool context_owned, sid_owned, msi_owned, master, faulted;
} qca_dma;

static uint64_t *
qca_dma_table(unsigned n) { return (uint64_t *)(qca_dma.tables + 4096*n); }

static uint64_t *
qca_dma_next(uint64_t *entry)
{
	if (*entry & 1) {
		for (unsigned i = 0; i < qca_dma.table_count; i++)
			if (kvtophys((vm_offset_t)qca_dma_table(i)) == (*entry & QCA_PA_MASK)) return qca_dma_table(i);
		return NULL;
	}
	if (qca_dma.table_count == QCA_TABLES) return NULL;
	uint64_t *table = qca_dma_table(qca_dma.table_count++);
	*entry = kvtophys((vm_offset_t)table) | 3;
	return table;
}

/* Only before bus mastering: boot memory and MSI page, no live table mutation. */
static bool
qca_dma_enter(uint64_t iova, uint64_t pa, uint64_t size, bool device)
{
	if (qca_dma.master || !size || ((iova | pa | size) & 4095) ||
	    pa > QCA_PA_MASK || size - 1 > (QCA_PA_MASK | 4095) - pa) return false;
	const uint32_t *d = hakios_board()->qca6390.dma;
	if (!device && (iova < d[6] || size > d[7] || iova - d[6] > d[7] - size)) return false;
	for (uint64_t off = 0; off < size; off += 4096) {
		uint64_t a = iova + off, *l2 = qca_dma_next(&qca_dma_table(0)[(a >> 30) & 511]);
		uint64_t *l3 = l2 ? qca_dma_next(&l2[(a >> 21) & 511]) : NULL;
		if (!l3 || l3[(a >> 12) & 511]) return false;
		l3[(a >> 12) & 511] = (pa + off) | QCA_PTE |
		    (device ? (2ull << 2 | 1ull << 53 | 1ull << 54) : 0);
	}
	hakios_cache_flush(qca_dma.tables, qca_dma.tables + QCA_TABLES*4096);
	hakios_barrier();
	return true;
}

/* Boot-lifetime allocations are intentionally retained, including on failed quiesce. */
static void *
qca_dma_alloc(uint64_t size, uint64_t *iova)
{
	const uint32_t *d = hakios_board()->qca6390.dma;
	vm_offset_t va = 0;
	if (!size || size > d[7] || size > UINT32_MAX - 4095) return NULL;
	size = (size + 4095) & ~4095ull;
	if (qca_dma.next > d[7] - size || kmem_alloc_contig(kernel_map, &va,
	    round_page(size), PAGE_MASK, 0, 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) return NULL;
	*iova = d[6] + qca_dma.next;
	if (!qca_dma_enter(*iova, kvtophys(va), size, false)) return NULL;
	qca_dma.next += size;
	/* CPU cached alias is never accessed again. Device and CPU use the uncached alias. */
	hakios_cache_flush(va, va + round_page(size));
	vm_offset_t uncached = ml_io_map_wcomb(kvtophys(va), round_page(size));
	hakios_tl("qca6390: %u DMA allocation iova=%#llx size=%#llx mapped=%u\n", qca_level,
	    (unsigned long long)*iova, (unsigned long long)size, uncached != 0);
	return (void *)uncached;
}

static bool
qca_dma_sync(void)
{
	wr(qca_dma.cb + SMMU_CB_TLBIASID, qca_dma.context);
	wr(qca_dma.cb + SMMU_CB_TLBSYNC, 0);
	return qca_poll(qca_dma.cb + SMMU_CB_TLBSTATUS, 1, 0, 100, 1000);
}

static bool
qca_dma_faults(void)
{
	uint32_t fsr = rd(qca_dma.cb + SMMU_CB_FSR), global = rd(qca_dma.smmu + SMMU_SGFSR);
	uint64_t far = rd(qca_dma.cb + SMMU_CB_FAR) | (uint64_t)rd(qca_dma.cb + SMMU_CB_FAR + 4) << 32;
	hakios_tl("qca6390: %u SMMU fsr=%#x far=%#llx syn=%#x global=%#x sid=%#x\n", qca_level,
	    fsr, (unsigned long long)far, rd(qca_dma.cb + SMMU_CB_FSYNR0), global, rd(qca_dma.smmu + SMMU_SGFSYNR1));
	/* Do not clear somebody else's global fault. */
	if ((fsr & SMMU_FSR_ALL) || global) qca_dma.faulted = true;
	return !qca_dma.faulted;
}

static void
qca_msi_arrived(void *context __unused, uint32_t intid)
{
	/* Only count in the GIC and mask here. No logging or driver in interrupt context. */
	gic_v3_spi_mask(intid);
}

static uint8_t
qca_sid_hash(uint16_t rid)
{
	uint8_t crc = 0;
	for (int shift = 8; shift >= 0; shift -= 8) {
		crc ^= (uint8_t)(rid >> shift);
		for (unsigned bit = 0; bit < 8; bit++) crc = (uint8_t)((crc << 1) ^ ((crc & 0x80) ? 7 : 0));
	}
	return crc;
}

static bool
qca_dma_start(void)
{
	const uint32_t *d = hakios_board()->qca6390.dma;
	const uint32_t expected[] = {0x15000000,0x100000,0x100,0x1d80,0x17a00040,800,0xa0000000,0x10000000};
	if (memcmp(d, expected, sizeof(expected))) {
		hakios_tl("qca6390: 4 BLOCKED: missing/unsupported nabu DMA resources\n");
		return false;
	}
	qca_dma.smmu = ml_io_map(d[0], d[1]);
	if (!qca_dma.smmu) return false;
	lck_mtx_lock(&hakios_smmu_lock);
	bool good = false, used[256] = {false};
	uint32_t scr = rd(qca_dma.smmu + SMMU_SCR0), id0 = rd(qca_dma.smmu + SMMU_IDR0), id1 = rd(qca_dma.smmu + SMMU_IDR1);
	unsigned page = (id1 >> 31) ? 65536 : 4096, pages = 2u << ((id1 >> 28) & 7);
	unsigned matches = id0 & 255, contexts = id1 & 255;
	unsigned match = ~0u, cb = ~0u;
	if ((scr & 9) || !(id0 & (1u << 27)) || 2ull*page*pages != d[1] || !contexts || !matches) goto out;
	for (unsigned n = 0; n < matches; n++) {
		uint32_t smr = rd(qca_dma.smmu + SMMU_SMR(n));
		uint32_t s2cr = rd(qca_dma.smmu + SMMU_S2CR(n));
		if (smr >> 31) {
			used[s2cr & 255] = true;
			/* Refuse even a masked/aliased inherited match of our SID. */
			uint32_t mask = (smr >> 16) & 0x7fff;
			if (((smr ^ (d[3] + 1)) & 0x7fff & ~mask) == 0) goto out;
		} else if (match == ~0u) match = n;
	}
	for (unsigned n = 0; n < contexts; n++) {
		if (!used[n] && !(rd(qca_dma.smmu + (pages+n)*page + SMMU_CB_SCTLR) & 1)) { cb = n; break; }
	}
	if (match == ~0u || cb == ~0u) goto out;
	qca_dma.match = match; qca_dma.context = cb;
	qca_dma.gr1 = qca_dma.smmu + page; qca_dma.cb = qca_dma.smmu + (pages+cb)*page;
	qca_dma.old_smr = rd(qca_dma.smmu + SMMU_SMR(match));
	qca_dma.old_s2cr = rd(qca_dma.smmu + SMMU_S2CR(match));
	qca_dma.old_sctlr = rd(qca_dma.cb + SMMU_CB_SCTLR);
	qca_dma.old_cbar = rd(qca_dma.gr1 + SMMU_CBAR(cb));
	qca_dma.old_cba2r = rd(qca_dma.gr1 + SMMU_CBA2R(cb));
	for (unsigned n = 0; n < sizeof(qca_cb_offsets)/sizeof(qca_cb_offsets[0]); n++) qca_dma.old_cb[n] = rd(qca_dma.cb + qca_cb_offsets[n]);
	if (kmem_alloc(kernel_map, &qca_dma.tables, round_page(QCA_TABLES*4096),
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) goto out;
	qca_dma.table_count = 1;
	/* MSI uses an identity mapping: preserve 32-vector alignment of PCI MSI data. */
	if (!qca_dma_enter(d[4] & ~4095ull, d[4] & ~4095ull, 4096, true)) goto out;
	uint64_t scratch;
	if (!qca_dma_alloc(4096, &scratch)) goto out;
	qca_dma.context_owned = true;
	wr(qca_dma.gr1 + SMMU_CBA2R(cb), SMMU_CBA2R_64_BIT);
	wr(qca_dma.gr1 + SMMU_CBAR(cb), SMMU_CBAR_STAGE_1);
	wr(qca_dma.cb + SMMU_CB_TCR2, SMMU_TCR2);
	wr(qca_dma.cb + SMMU_CB_TCR, SMMU_TCR_39_BITS);
	uint64_t root = kvtophys(qca_dma.tables) | (uint64_t)cb << 48;
	wr(qca_dma.cb + SMMU_CB_TTBR0, (uint32_t)root); wr(qca_dma.cb + SMMU_CB_TTBR0 + 4, (uint32_t)(root >> 32));
	wr(qca_dma.cb + SMMU_CB_TTBR1, 0); wr(qca_dma.cb + SMMU_CB_TTBR1 + 4, 0);
	wr(qca_dma.cb + SMMU_CB_MAIR0, SMMU_MAIR0); wr(qca_dma.cb + SMMU_CB_MAIR1, 0);
	wr(qca_dma.cb + SMMU_CB_FSR, SMMU_FSR_ALL);
	if (!qca_dma_sync()) goto out;
	wr(qca_dma.cb + SMMU_CB_SCTLR, 0x1127); /* wifi.c: stage1, HUPCF, no fault IRQ */
	wr(qca_dma.smmu + SMMU_S2CR(match), cb);
	wr(qca_dma.smmu + SMMU_SMR(match), 0x80000000u | (d[3] + 1));
	if (rd(qca_dma.smmu + SMMU_SMR(match)) != (0x80000000u | (d[3] + 1)) ||
	    (rd(qca_dma.smmu + SMMU_S2CR(match)) & 0x300ff) != cb ||
	    !(rd(qca_dma.cb + SMMU_CB_SCTLR) & 1) ||
	    rd(qca_dma.cb + SMMU_CB_TTBR0) != (uint32_t)root ||
	    rd(qca_dma.cb + SMMU_CB_TTBR0 + 4) != (uint32_t)(root >> 32)) goto out;
	good = true;
out:
	lck_mtx_unlock(&hakios_smmu_lock);
	if (!good) { hakios_tl("qca6390: 4 FAIL SMMU layout/ownership/readback\n"); return false; }
	/* No endpoint DMA yet. Keep all inherited hash entries for rollback. Only one
	 * endpoint is enumerated, so one CRC entry suffices; no collision chain needed. */
	vm_offset_t parf = qca_win[0];
	for (unsigned n = 0; n < 256; n++) qca_dma.old_sid[n] = rd(parf + 0x2000 + n*4);
	qca_dma.old_sid_cfg = rd(parf + 0x2c00); qca_dma.old_sid_offset = rd(parf + 0x234);
	qca_dma.sid_owned = true;
	for (unsigned n = 0; n < 256; n++) wr(parf + 0x2000 + n*4, 0);
	uint8_t hash = qca_sid_hash((uint16_t)d[2]);
	uint32_t entry = d[2] << 16 | 1u << 8;
	/* Linux 1.9.0 encodes SID minus iommu-map base here; the fabric's
	 * prefix is inherited. PARF_SID_OFFSET is not written by those ops. */
	hakios_tl("qca6390: 4 inherited PARF_SID_OFFSET=%#x; iommu-map SID base=%#x\n", qca_dma.old_sid_offset, d[3]);
	wr(parf + 0x2000 + hash*4, entry);
	wr(parf + 0x2c00, qca_dma.old_sid_cfg & ~1u);
	if (rd(parf + 0x2000 + hash*4) != entry || (rd(parf + 0x2c00) & 1)) return false;
	/* MSI capability, 32 vectors; reject a live inherited capability. */
	vm_offset_t cfg = qca_win[5];
	unsigned off = rd(cfg + 0x34) & 255;
	for (unsigned n = 0; n < 48 && off >= 0x40 && off <= 0xe8 && !(off & 3); n++) {
		uint32_t h = rd(cfg + off);
		if ((h & 255) == 5) { qca_dma.msi_cap = off; break; }
		off = (h >> 8) & 255;
	}
	if (!qca_dma.msi_cap) return false;
	uint32_t h = rd(cfg + off);
	if ((h & (1u << 16)) || ((h >> 17) & 7) < 5) return false;
	bool wide = h & (1u << 23);
	unsigned words = wide ? 6 : 5;
	if (off + words*4 > 0x100) return false;
	for (unsigned n = 0; n < words; n++) qca_dma.old_msi[n] = rd(cfg + off + 4*n);
	qca_dma.msi_owned = true;
	for (unsigned v = 0; v < 32; v++) {
		if (gic_v3_spi_attach(d[5] + v, true, qca_msi_arrived, NULL) != KERN_SUCCESS) return false;
		qca_dma.irq_count++;
		gic_v3_spi_mask(d[5] + v);
	}
	wr(cfg + off + 4, d[4]);
	if (wide) wr(cfg + off + 8, 0);
	unsigned data = wide ? 12 : 8;
	wr(cfg + off + data, d[5]); /* reserved upper data half zero */
	if (h & (1u << 24)) wr(cfg + off + data + 4, ~0u); /* per-vector masking */
	wr(cfg + off, (h & ~(7u << 20)) | 5u << 20 | 1u << 16);
	if (rd(cfg + off + 4) != d[4] || (rd(cfg + off + data) & 0xffff) != d[5] ||
	    (rd(cfg + off) & 0x710000) != 0x510000) return false;
	hakios_tl("qca6390: 4 PASS configured RID=%#x SID=%#x hash=%#x CB=%u IOVA=%#x+%#x MSI=%#x data=%u vectors=32; endpoint DMA/IRQ not yet proven\n",
	    d[2], d[3]+1, hash, qca_dma.context, d[6], d[7], d[4], d[5]);
	return qca_dma_faults();
}

static bool
qca_dma_stop(void)
{
	vm_offset_t cfg = qca_win[5];
	const uint32_t *d = hakios_board()->qca6390.dma;
	/* Clear bus mastering and verify before changing any translation. */
	if (qca_ep_saved) {
		wr(cfg + 4, rd(cfg + 4) & 0xffff & ~4u);
		if (rd(cfg + 4) & 4) return false;
	}
	if (qca_dma.master && qca_bar) {
		unsigned cap = qca_pcie_cap(cfg);
		if (!cap || cap > 0xf4 || !qca_poll(cfg + cap + 8, 1u << 21, 0, 1000, 1000)) return false;
		wr(qca_bar + 0x38, rd(qca_bar + 0x38) | 2); /* MHI reset, contexts may still be referenced until ACK */
		if (!qca_poll(qca_bar + 0x38, 2, 0, 1000, 1000)) return false;
	}
	qca_dma.master = false;
	if (qca_dma.msi_owned) {
		unsigned off = qca_dma.msi_cap;
		wr(cfg + off, rd(cfg + off) & ~(1u << 16));
		if (rd(cfg + off) & (1u << 16)) return false;
		while (qca_dma.irq_count) gic_v3_spi_detach(d[5] + --qca_dma.irq_count);
		bool wide = qca_dma.old_msi[0] & (1u << 23), pvm = qca_dma.old_msi[0] & (1u << 24);
		/* Pending bitmap is read-only; do not write it back. */
		unsigned data_word = wide ? 3 : 2;
		for (unsigned n = 1; n <= data_word; n++) wr(cfg + off + 4*n, qca_dma.old_msi[n]);
		if (pvm) wr(cfg + off + 4*(data_word+1), qca_dma.old_msi[data_word+1]);
		wr(cfg + off, qca_dma.old_msi[0]);
	}
	if (qca_dma.context_owned) {
		bool clean = qca_dma_faults();
		lck_mtx_lock(&hakios_smmu_lock);
		wr(qca_dma.smmu + SMMU_SMR(qca_dma.match), qca_dma.old_smr);
		wr(qca_dma.smmu + SMMU_S2CR(qca_dma.match), qca_dma.old_s2cr);
		wr(qca_dma.cb + SMMU_CB_SCTLR, 0);
		bool synced = qca_dma_sync();
		if (synced) {
			for (unsigned n = 0; n < sizeof(qca_cb_offsets)/sizeof(qca_cb_offsets[0]); n++) wr(qca_dma.cb + qca_cb_offsets[n], qca_dma.old_cb[n]);
			wr(qca_dma.gr1 + SMMU_CBAR(qca_dma.context), qca_dma.old_cbar);
			wr(qca_dma.gr1 + SMMU_CBA2R(qca_dma.context), qca_dma.old_cba2r);
			wr(qca_dma.cb + SMMU_CB_SCTLR, qca_dma.old_sctlr);
		}
		lck_mtx_unlock(&hakios_smmu_lock);
		if (!synced || rd(qca_dma.smmu + SMMU_SMR(qca_dma.match)) != qca_dma.old_smr ||
		    rd(qca_dma.smmu + SMMU_S2CR(qca_dma.match)) != qca_dma.old_s2cr ||
		    rd(qca_dma.cb + SMMU_CB_SCTLR) != qca_dma.old_sctlr) return false;
		/* Faults fail the run but don't prevent otherwise safe power-down. */
		if (!clean) hakios_tl("qca6390: FAIL DMA fault observed during teardown\n");
	}
	if (qca_dma.sid_owned) {
		for (unsigned n = 0; n < 256; n++) wr(qca_win[0] + 0x2000 + n*4, qca_dma.old_sid[n]);
		wr(qca_win[0] + 0x2c00, qca_dma.old_sid_cfg);
	}
	return true;
}
