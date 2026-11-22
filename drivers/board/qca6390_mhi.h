/* Finite, polling MHI boot diagnostic, not an MHI bus implementation.
 * Register/context ABI: Linux 7.0.14 drivers/bus/mhi/common.h; boot.c,
 * init.c:mhi_init_mmio, pm.c:mhi_ready_state_transition; ath11k/mhi.c.
 * Boot only: two event rings, disabled channel contexts, one empty command ring.
 * Gate 6 uses these contexts for the finite IPCR/WLFW exchange.
 * All lengths/pointers from PCI BAR or firmware are checked before DMA is enabled.
 */
extern const uint8_t *hakios_image_file(const char *, const char *, uint64_t *, int *);
static const char *const qca_fw_names[] = {"amss.bin", "m3.bin", "board-2.bin", "board.bin", "regdb.bin"};

static const uint8_t *
qca_firmware(const char *name, uint64_t *size)
{
	*size = 0;
	/* Flat directory in the boot ramdisk; the host staging directory is private. */
	return hakios_image_file("fw", name, size, NULL);
}

/* Linux MHI contexts have 4-byte-aligned 64-bit members; sizeof is 44, not 48. */
struct qca_mhi_context {
	uint32_t config, type, event;
	uint64_t base, length, rp, wp;
} __attribute__((packed, aligned(4)));
_Static_assert(sizeof(struct qca_mhi_context) == 44, "MHI context ABI");
struct qca_mhi_tre { uint64_t ptr; uint32_t d0, d1; };
struct qca_bhie_vec { uint64_t address, size; };
_Static_assert(sizeof(struct qca_mhi_tre) == 16 && sizeof(struct qca_bhie_vec) == 16, "MHI descriptor ABI");

/*
 * Map the diagnostic arena before enabling bus mastering. Gate 6 only carves
 * slices from it; the SMMU tables stay immutable while the endpoint is live.
 * The PCI runtime will need its own general-purpose DMA allocator.
 */
#define QCA_MHI_IPCR_ARENA_SIZE (16u * 1024 * 1024)
static struct {
	uint8_t *memory;
	uint64_t base, used;
} qca_mhi_ipcr_arena;

static void *
qca_mhi_ipcr_alloc(uint64_t size, uint64_t *iova)
{
	if (!qca_mhi_ipcr_arena.memory || !size || size > QCA_MHI_IPCR_ARENA_SIZE) {
		return NULL;
	}
	uint64_t rounded = (size + 4095) & ~4095ull;
	uint64_t offset = qca_mhi_ipcr_arena.used;

	if (rounded > QCA_MHI_IPCR_ARENA_SIZE - offset) {
		return NULL;
	}
	*iova = qca_mhi_ipcr_arena.base + offset;
	qca_mhi_ipcr_arena.used += rounded;
	return qca_mhi_ipcr_arena.memory + offset;
}

/* Shared with gate 6 while the endpoint remains in AMSS. */
static struct {
	volatile struct qca_mhi_context *channels, *events, *command;
	volatile struct qca_mhi_tre *commands, *event_rings[2];
	uint64_t m3_iova;
	uint32_t m3_size, channel_db, event_db;
} qca_mhi;

static bool
qca_mhi_range(uint32_t offset, uint32_t length)
{
	return offset && !(offset & 3) && length <= qca_bar_size && offset <= qca_bar_size - length;
}
static void
qca_mhi_write64(uint32_t offset, uint64_t value)
{
	/* Doorbells latch when the lower half is written. */
	wr(qca_bar + offset + 4, (uint32_t)(value >> 32));
	wr(qca_bar + offset, (uint32_t)value);
}
static bool
qca_mhi_wait(vm_offset_t reg, uint32_t mask, uint32_t wanted, unsigned ms)
{
	/* Poll for 1ms at a time, checking transport and SMMU faults as well. */
	for (unsigned n = 0; n < ms; n++) {
		uint32_t v = rd(reg);
		if (v == ~0u || (rd(qca_bar + 0x48) & 4) || (rd(qca_dma.cb + SMMU_CB_FSR) & SMMU_FSR_ALL)) break;
		if ((v & mask) == wanted) return true;
		if (mask == 0xc0000000u && (v & mask) == 0xc0000000u) break;
		sleep_us(1000);
	}
	hakios_tl("qca6390: 5 FAIL MHI poll reg=%#lx mask=%#x expected=%#x status=%#x\n",
	    (unsigned long)qca_pa(reg), mask, wanted, rd(reg));
	(void)qca_dma_faults();
	return false;
}

static bool
qca_mhi_boot(bool reserve_ipcr)
{
	uint64_t bytes = 0, m3_bytes = 0;
	const uint8_t *fw = qca_firmware("amss.bin", &bytes), *m3_file = qca_firmware("m3.bin", &m3_bytes);
	/* Put all file sizes in the log; never contents, network credentials or MAC. */
	for (unsigned n = 0; n < sizeof(qca_fw_names)/sizeof(qca_fw_names[0]); n++) {
		uint64_t size = 0;
		const uint8_t *p = qca_firmware(qca_fw_names[n], &size);
		hakios_tl("qca6390: 5 firmware fw/%s present=%u bytes=%llu\n", qca_fw_names[n], p != NULL, (unsigned long long)size);
	}
	if (!fw || !bytes || bytes > 32u*1024*1024 || !m3_file || !m3_bytes || m3_bytes > 2u*1024*1024) {
		hakios_tl("qca6390: 5 BLOCKED: need fw/amss.bin (1..32MiB) and fw/m3.bin (1..2MiB); no bus master enabled\n");
		return false;
	}
	uint32_t bhi = rd(qca_bar + 0x28), bhie = rd(qca_bar + 0x2c);
	uint32_t chdb = rd(qca_bar + 0x18), erdb = rd(qca_bar + 0x20), reglen = rd(qca_bar);
	if (!qca_mhi_range(bhi, 0xc8) || !qca_mhi_range(bhie, 0x7c) ||
	    !qca_mhi_range(chdb, 128*8) || !qca_mhi_range(erdb, 2*8) ||
	    reglen < 0xa8 || reglen > qca_bar_size) {
		hakios_tl("qca6390: 5 FAIL MHI register bounds len=%#x BHI=%#x BHIE=%#x CHDB=%#x ERDB=%#x\n",
		    reglen, bhi, bhie, chdb, erdb);
		return false;
	}
	uint32_t ee = rd(qca_bar + bhi + 0x28);
	hakios_tl("qca6390: 5 MHI version=%#x EE=%u state=%#x BHI=%#x BHIE=%#x\n",
	    rd(qca_bar + 8), ee, rd(qca_bar + 0x48), bhi, bhie);
	/* Fresh boot only: no takeover of a live SBL, AMSS, RDDM or EDL device. */
	if (ee != 0 || (rd(qca_bar + 0x38) & 2)) {
		hakios_tl("qca6390: 5 BLOCKED: expected PBL EE=0, reset clear; cold reboot required\n");
		return false;
	}
	uint64_t fw_iova, vec_iova, chan_iova, event_iova, cmd_iova, cmd_ring_iova, ring_iova[2], m3_iova;
	uint8_t *image = qca_dma_alloc(bytes, &fw_iova);
	unsigned segments = (unsigned)((bytes + 512*1024 - 1)/(512*1024));
	struct qca_bhie_vec *vec = qca_dma_alloc(segments*sizeof(*vec), &vec_iova);
	struct qca_mhi_context *chan = qca_dma_alloc(128*sizeof(*chan), &chan_iova);
	struct qca_mhi_context *event = qca_dma_alloc(2*sizeof(*event), &event_iova);
	struct qca_mhi_context *cmd = qca_dma_alloc(sizeof(*cmd), &cmd_iova);
	struct qca_mhi_tre *cmd_ring = qca_dma_alloc(128*sizeof(*cmd_ring), &cmd_ring_iova);
	struct qca_mhi_tre *rings[2];
	rings[0] = qca_dma_alloc(32*sizeof(**rings), &ring_iova[0]);
	rings[1] = qca_dma_alloc(256*sizeof(**rings), &ring_iova[1]);
	uint8_t *m3 = qca_dma_alloc(m3_bytes, &m3_iova);
	if (!image || !vec || !chan || !event || !cmd || !cmd_ring || !rings[0] || !rings[1] || !m3) return false;
	memcpy(image, fw, (size_t)bytes); memcpy(m3, m3_file, (size_t)m3_bytes);
	for (unsigned n = 0; n < segments; n++) {
		uint64_t off = (uint64_t)n*512*1024, left = bytes - off;
		vec[n].address = fw_iova + off; vec[n].size = left > 512*1024 ? 512*1024 : left;
	}
	for (unsigned n = 0; n < 2; n++) {
		event[n].config = n ? 1u << 16 : 0; /* data ring intmod 1ms, control 0 */
		event[n].type = 1; event[n].event = n + 1; /* valid, MSI1/MSI2 */
		event[n].base = ring_iova[n]; event[n].length = (n ? 256 : 32)*16;
		event[n].rp = ring_iova[n]; event[n].wp = ring_iova[n] + event[n].length - 16;
	}
	cmd->base = cmd_ring_iova; cmd->length = 128*16; cmd->rp = cmd->wp = cmd_ring_iova;
	if (reserve_ipcr) {
		qca_mhi_ipcr_arena.memory = qca_dma_alloc(QCA_MHI_IPCR_ARENA_SIZE, &qca_mhi_ipcr_arena.base);
	}
	hakios_barrier();
	if (!qca_dma_sync() || !qca_dma_faults()) return false;
	/* The only point in the diagnostics that enables bus mastering. */
	qca_dma.master = true;
	wr(qca_win[5] + 4, (rd(qca_win[5] + 4) & 0xffff) | 4);
	if (!(rd(qca_win[5] + 4) & 4)) return false;
	uint32_t msi = qca_dma.msi_cap, h = rd(qca_win[5] + msi);
	if (h & (1u << 24)) wr(qca_win[5] + msi + ((h & (1u << 23)) ? 16 : 12), ~7u);
	for (unsigned n = 0; n < 3; n++) gic_v3_spi_unmask(hakios_board()->qca6390.dma[5] + n);
	/* BHI MSI0. First at most 512 KiB is the signed bootstrap of amss.bin. */
	wr(qca_bar + bhi + 0x20, 0);
	wr(qca_bar + bhi + 0x2c, 0);
	qca_mhi_write64(bhi + 8, fw_iova);
	wr(qca_bar + bhi + 0x10, bytes > 512*1024 ? 512*1024 : (uint32_t)bytes);
	hakios_barrier();
	wr(qca_bar + bhi + 0x18, 1); /* nonzero session, one boot attempt per power cycle */
	if (!qca_mhi_wait(qca_bar + bhi + 0x2c, 0xc0000000, 0x80000000, 10000)) {
		hakios_tl("qca6390: 5 BHI error=%#x debug=%#x/%#x/%#x\n", rd(qca_bar + bhi + 0x30),
		    rd(qca_bar + bhi + 0x34), rd(qca_bar + bhi + 0x38), rd(qca_bar + bhi + 0x3c));
		return false;
	}
	if (!qca_mhi_wait(qca_bar + bhi + 0x28, ~0u, 1, 10000)) return false;
	hakios_tl("qca6390: 5 BHI PASS EE=SBL; endpoint DMA read completed\n");
	if (!qca_mhi_wait(qca_bar + 0x38, 2, 0, 10000) || !qca_mhi_wait(qca_bar + 0x48, 1, 1, 10000)) return false;
	/* READY: no channels running; events and command contexts suffice for boot. */
	qca_mhi_write64(0x58, chan_iova); qca_mhi_write64(0x60, event_iova); qca_mhi_write64(0x68, cmd_iova);
	const uint32_t *d = hakios_board()->qca6390.dma;
	qca_mhi_write64(0x80, d[6]); qca_mhi_write64(0x88, (uint64_t)d[6]+d[7]-1);
	qca_mhi_write64(0x98, d[6]); qca_mhi_write64(0xa0, (uint64_t)d[6]+d[7]-1);
	wr(qca_bar + 0x10, (rd(qca_bar + 0x10) & 0xffff) | 2u << 16);
	for (unsigned n = 0; n < 2; n++) qca_mhi_write64(erdb + n*8, event[n].wp);
	qca_mhi_write64(chdb + 127*8, 1); /* wake remains asserted during this diagnostic */
	wr(qca_bar + 0x38, (rd(qca_bar + 0x38) & ~0xff00u) | 2u << 8); /* M0 */
	if (!qca_mhi_wait(qca_bar + 0x48, 0xff00, 2u << 8, 10000)) return false;
	/* BHIe vector table describes the entire image, not just the BHI segment. */
	qca_mhi_write64(bhie + 0x2c, vec_iova);
	wr(qca_bar + bhie + 0x34, segments*sizeof(*vec));
	hakios_barrier();
	wr(qca_bar + bhie + 0x3c, (rd(qca_bar + bhie + 0x3c) & 0xc0000000) | 2);
	if (!qca_mhi_wait(qca_bar + bhie + 0x44, 0xc0000000, 0x80000000, 20000) ||
	    !qca_mhi_wait(qca_bar + bhi + 0x28, ~0u, 2, 20000) || !qca_dma_faults()) return false;
	uint64_t irq = 0;
	for (unsigned n = 0; n < 3; n++) {
		uint64_t count = gic_v3_spi_count(d[5] + n);
		irq += count;
		hakios_tl("qca6390: 5 MSI vector=%u count=%llu\n", n, (unsigned long long)count);
	}
	hakios_tl("qca6390: 5 BHIe PASS EE=AMSS M0; M3 staged iova=%#llx bytes=%llu (not yet advertised by QMI)\n",
	    (unsigned long long)m3_iova, (unsigned long long)m3_bytes);
	if (!irq) {
		hakios_tl("qca6390: 5 FAIL firmware booted by polling but no endpoint MSI delivered\n");
		return false;
	}
	qca_mhi.channels = chan;
	qca_mhi.events = event;
	qca_mhi.command = cmd;
	qca_mhi.commands = cmd_ring;
	qca_mhi.event_rings[0] = rings[0];
	qca_mhi.event_rings[1] = rings[1];
	qca_mhi.m3_iova = m3_iova;
	qca_mhi.m3_size = (uint32_t)m3_bytes;
	qca_mhi.channel_db = chdb;
	qca_mhi.event_db = erdb;
	hakios_tl("qca6390: 5 PASS MHI boot; ready for IPCR\n");
	return true;
}
