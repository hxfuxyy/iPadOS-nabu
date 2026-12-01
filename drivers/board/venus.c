#include <kern/locks.h>
#include <kern/kalloc.h>
#include <pexpert/pexpert.h>
#include <sys/board/fwpart.h>
#include <sys/systm.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"
#include "cache.h"
#include "cmd_db.h"
#include "kernel.h"
#include "log.h"
#include "mdt.h"
#define HAKIOS_MMIO_EXACT
#include "mmio.h"
#include "rpmh.h"
#include "scm.h"
#include "smmu.h"
#include "venus_dma.h"

#define VIDEO_BASE       0x0aa00000
#define VIDEO_CC         0x0ab00000
#define LLCC_BCAST       0x09600000
#define FW_BASE          0x97600000 /* Stock pil_video_mem, referenced by PAS 9. */
#define FW_SIZE          0x00500000
#define PAS_VENUS        9
#define VENUS_VIDEO_VAR  SCM_CALL(0x0c, 8)
#define CP_NONPIXEL_IOVA 0x01000000
#define CP_NONPIXEL_SIZE 0x24800000
#define MDT_RELOCATABLE  (1u << 27)
#define VENUS_SEGMENTS   32

#define CPU_CS           0xd2000
#define WRAPPER          0xe0000
#define HOST_KICK        0xdf018
#define HOST_KICK_BIT    (1u << 15)
#define WATCHDOG         (1u << 4)
#define SMMU_LENGTH      0x100000
#define VENUS_SID        0x2300
#define VENUS_SID_MASK   0x60
#define VENUS_DMA_BYTES  (VENUS_UC_SIZE + 2 * PAGE_SIZE)
#define VENUS_REF_GATES   3

extern boolean_t pmap_valid_address(uint64_t pa);
extern lck_mtx_t hakios_smmu_lock;
extern void hakios_rpmh_lock(void);
extern void hakios_rpmh_unlock(void);

struct venus_firmware {
	const uint8_t *header;
	uint64_t header_size;
	const uint8_t *file[VENUS_SEGMENTS];
	uint64_t file_size[VENUS_SEGMENTS];
	struct elf_segment segment[VENUS_SEGMENTS];
	uint32_t base, count;
};

struct venus {
	vm_offset_t gcc, cc, regs, rsc, smmu, llcc;
	vm_offset_t queue_mem, queue_alias, tables, cb, gr1, metadata;
	uint32_t context, match;
	uint32_t old_cb[9], old_cbar, old_cba2r, old_smr, old_s2cr;
	uint32_t power_old[10], pll_old[12], llcc_old[2][2];
	uint32_t parent_old;
	unsigned power_count, llcc_changed, llcc_active;
	bool parent_changed, pll_changed, stream_changed, pas_attempted;
	volatile struct venus_hfi *hfi;
};

/* These writes only change the named gates/domains. Restore their control bits
 * after PAS stops the controller, in reverse order.
 */
struct venus_gate {
	uint32_t offset, clear, set, status_mask, ready;
	bool gcc;
};

static const struct venus_gate venus_gates[] = {
	{ 0xb004, 0, 1, 0, 0, true },                  /* GCC video config AHB */
	{ 0xb040, 0, 1, 0, 0, true },                  /* GCC video XO */
	{ 0x984, 0, 1, 0, 0, false },                  /* VideoCC XO */
	{ 0x814, 1, 0, 1u << 31, 1u << 31, false },    /* MVSC */
	{ 0x874, 3, 0, 1u << 31, 1u << 31, false },    /* MVS0, software control */
	{ 0x8f4, 0, 1, 1u << 31, 0, false },           /* Iris AHB */
	{ 0x850, 0, 1, 1u << 31, 0, false },           /* MVSC core */
	{ 0x890, 0, 1, 1u << 31, 0, false },           /* MVS0 core */
	{ 0xb02c, 0, 1, 1u << 31, 0, true },           /* GCC AXI control */
	{ 0xb024, 0, 1, 1u << 31, 0, true },           /* GCC AXI0 */
};

static bool
venus_poll(vm_offset_t reg, uint32_t mask, uint32_t value)
{
	for (unsigned i = 0; i < 1000; i++) {
		if ((rd(reg) & mask) == value) {
			return true;
		}
		sleep_us(10);
	}
	hakios_say("venus: register timeout mask %#x expected %#x got %#x\n", mask, value, rd(reg));
	return false;
}

static void
venus_write(vm_offset_t reg, uint32_t value)
{
	wr(reg, value);
	hakios_barrier();
}

static bool
venus_vote(struct venus *v)
{
	const struct hakios_board *board = hakios_board();
	const struct cmd_db_header *db = (const void *)ml_io_map_unmappable(board->rpmh.cmd_db,
	    board->rpmh.cmd_db_size, VM_WIMG_WCOMB);
	/* The board DDR driver owns SH0, MC0 and ACV. Keep its existing votes. */
	const char *names[] = { "mmcx.lvl", "CN0", "MM2", "MM3" };
	uint32_t addr[4], data[4];
	bool valid = db != NULL;

	for (unsigned i = 0; valid && i < sizeof(names) / sizeof(names[0]); i++) {
		unsigned slave, length;
		const struct cmd_db_entry *e = hakios_cmd_db_find(db, board->rpmh.cmd_db_size, names[i],
		    i ? CMD_DB_BCM : CMD_DB_ARC, &slave);
		if (e == NULL || !e->address) {
			valid = false;
			break;
		}
		addr[i] = e->address;
		const uint8_t *aux = hakios_cmd_db_data(db, board->rpmh.cmd_db_size, slave, e, &length);
		if (i == 0) {
			data[i] = 0;
			for (unsigned level = 1; level < length / 2 && level < 16; level++) {
				unsigned value = aux[2 * level] | aux[2 * level + 1] << 8;
				if (value >= 128) {
					data[i] = level;
					break;
				}
			}
			valid = data[i] != 0;
			continue;
		}
		uint32_t unit;
		uint16_t width;
		if (length < 8) {
			valid = false;
			break;
		}
		memcpy(&unit, aux, sizeof(unit));
		memcpy(&width, (const uint8_t *)aux + 4, sizeof(width));
		if (!unit || !width) {
			valid = false;
			break;
		}
		/* PIL's 304 MB/s peak vote, normalized by the path and BCM bus widths. */
		static const unsigned path_width[] = { 0, 4, 32, 8 };
		uint64_t kbps = i == 1 ? 1000 : 304000;
		uint32_t peak = (uint32_t)MIN(0x3fffULL,
		    (kbps * 1000 * width + (uint64_t)unit * path_width[i] - 1) /
		    ((uint64_t)unit * path_width[i]));
		data[i] = (3u << 29) | peak;
	}
	if (db != NULL) {
		ml_io_unmap((vm_offset_t)db, board->rpmh.cmd_db_size);
	}
	if (!valid) {
		hakios_say("venus: RPMh command database lacks a required regulator or BCM\n");
		return false;
	}
	hakios_rpmh_lock();
	const char *error = hakios_rpmh_send_rsc(v->rsc, board->rpmh.tcs_offset, addr, data, sizeof(names) / sizeof(names[0]));
	hakios_rpmh_unlock();
	if (error != NULL) {
		hakios_say("venus: RPMh %s\n", error);
		return false;
	}
	hakios_say("venus: RPMh MMCX and CN0/MM2/MM3 votes sent\n");
	return true;
}

/* VideoCC Trion PLL0: 19.2 MHz * (20 + 0xd555/65536), then /2.
 * Move the RCG to XO before changing PLL0 and never reprogram a running PLL.
 */
static const uint8_t venus_pll_regs[] = {
	0, 4, 8, 0x0c, 0x10, 0x14, 0x18, 0x1c, 0x20, 0x28, 0x38, 0x40,
};

static bool
venus_set_parent(struct venus *v, uint32_t cfg)
{
	venus_write(v->cc + 0x7f4, cfg);
	venus_write(v->cc + 0x7f0, rd(v->cc + 0x7f0) | 1);
	return venus_poll(v->cc + 0x7f0, 1, 0);
}

static bool
venus_clock_rate(struct venus *v)
{
	vm_offset_t pll = v->cc + 0x42c;
	uint32_t mode = rd(pll);
	static const uint32_t config[] = {
		0, 0x14, 0x44, 0, 0x805, 0xd0, 0x20485699, 0x2267, 0x24, 0x20, 0, 0xd555,
	};

	if ((mode & (1u << 20)) ||
	    ((mode & 1) && (rd(pll + 4) != 0x14 || (rd(pll + 0x40) & 0xffff) != 0xd555))) {
		hakios_say("venus: unsupported inherited Video PLL0 configuration\n");
		return false;
	}
	v->parent_old = rd(v->cc + 0x7f4);
	v->parent_changed = true;
	if (!(mode & 1)) {
		if (!venus_set_parent(v, 1)) {
			return false;
		}
		for (unsigned i = 0; i < sizeof(venus_pll_regs); i++) {
			v->pll_old[i] = rd(pll + venus_pll_regs[i]);
		}
		v->pll_changed = true;
		venus_write(pll, mode & ~5u); /* assert reset, disable output */
		for (unsigned i = 1; i < sizeof(venus_pll_regs); i++) {
			venus_write(pll + venus_pll_regs[i], config[i]);
		}
		venus_write(pll, mode | 4);
		venus_write(pll + 0x38, 1); /* RUN */
		if (!venus_poll(pll, 1u << 31, 1u << 31)) {
			return false;
		}
		venus_write(pll + 0x0c, 7);
		venus_write(pll, rd(pll) | 1);
	}
	return venus_set_parent(v, 0x103); /* PLL0, HID divider 2 */
}

static bool
venus_power(struct venus *v)
{
	if (!venus_vote(v)) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(venus_gates) / sizeof(venus_gates[0]); i++) {
		const struct venus_gate *gate = &venus_gates[i];
		vm_offset_t reg = (gate->gcc ? v->gcc : v->cc) + gate->offset;
		uint32_t old = rd(reg);
		v->power_old[v->power_count++] = old;
		venus_write(reg, (old & ~gate->clear) | gate->set);
		if (!venus_poll(reg, gate->status_mask, gate->ready) ||
		    (i + 1 == VENUS_REF_GATES && !venus_clock_rate(v))) {
			hakios_say("venus: power/clock failed at offset %#x\n", gate->offset);
			return false;
		}
	}
	hakios_say("venus: MVSC and MVS0 on, VideoCC at 200 MHz\n");
	return true;
}

static void
venus_firmware_free(struct venus_firmware *fw)
{
	if (fw->header != NULL) {
		kfree_data(fw->header, fw->header_size);
	}
	for (unsigned i = 0; i < fw->count; i++) {
		if (fw->file[i] != NULL) {
			kfree_data(fw->file[i], fw->file_size[i]);
		}
	}
	memset(fw, 0, sizeof(*fw));
}

static bool
venus_firmware_read(const char *slot, struct venus_firmware *fw)
{
	fw->header = hakios_fwpart_read(slot, "venus.mdt", PAGE_SIZE, &fw->header_size);
	fw->count = mdt_segment_count(fw->header, fw->header_size, VENUS_SEGMENTS, PAGE_SIZE);
	if (!fw->count || fw->header[5] != 1 || fw->header[18] != 40 || fw->header[19] != 0 ||
	    memcmp(fw->header + 28, "\x34\0\0\0", 4) != 0 ||
	    fw->header[42] != MDT_SEGMENT || fw->header[43] != 0) {
		return false;
	}
	bool reloc = false;
	unsigned hashes = 0;
	fw->base = UINT32_MAX;
	for (unsigned i = 0; i < fw->count; i++) {
		struct elf_segment *s = &fw->segment[i];
		mdt_segment(fw->header, i, s);
		if (MDT_HASH(s->flags)) {
			if (!s->file_size || !mdt_header_whole(fw->count, s->file_size, fw->header_size)) {
				return false;
			}
			hashes++;
		}
		if (mdt_loaded(s)) {
			fw->base = MIN(fw->base, s->paddr);
			reloc |= (s->flags & MDT_RELOCATABLE) != 0;
		}
	}
	if (hashes != 1 || fw->base == UINT32_MAX || (!reloc && fw->base != FW_BASE)) {
		return false;
	}
	for (unsigned i = 0; i < fw->count; i++) {
		struct elf_segment *s = &fw->segment[i];
		if (!mdt_loaded(s)) {
			continue;
		}
		if (!mdt_within(s, fw->base, FW_SIZE)) {
			return false;
		}
		for (unsigned j = 0; j < i; j++) {
			const struct elf_segment *p = &fw->segment[j];
			if (mdt_loaded(p) && s->paddr < (uint64_t)p->paddr + p->memory_size &&
			    p->paddr < (uint64_t)s->paddr + s->memory_size) {
				return false;
			}
		}
		if (s->file_size != 0) {
			char name[16];
			snprintf(name, sizeof(name), "venus.b%02u", i);
			fw->file[i] = hakios_fwpart_read(slot, name, s->file_size, &fw->file_size[i]);
			if (fw->file[i] == NULL || fw->file_size[i] != s->file_size) {
				return false;
			}
		}
	}
	return true;
}

static bool
venus_scm(const char *operation, uint64_t command, uint64_t args, uint64_t a, uint64_t b, uint64_t c)
{
	uint64_t reply = 0;
	int status = hakios_scm_call(SCM_64 | SCM_SIP | command, args, a, b, c, &reply);
	if (status != 0 || reply != 0) {
		hakios_say("venus: PAS %s status %d response %#llx\n", operation, status, (unsigned long long)reply);
		return false;
	}
	return true;
}

/* qcom_scm_mem_protect_video_var uses IOVA apertures. The CP range ends at
 * venus_ns, where the nonsecure HFI queues start. PAS owns the firmware region.
 */
static bool
venus_protect_aperture(void)
{
	uint64_t args[8] = { SCM_64 | SCM_SIP | VENUS_VIDEO_VAR, 4, 0, VENUS_IOVA, CP_NONPIXEL_IOVA, CP_NONPIXEL_SIZE };
	for (unsigned i = 0; i < 100; i++) {
		hakios_scm_instruction(args);
		if (args[0] != SCM_INTERRUPTED) {
			if (args[0] == 0 && args[1] == 0) {
				hakios_say("venus: VIDEO_VAR configured CP apertures, nonsecure IOVA starts at %#x\n", VENUS_IOVA);
				return true;
			}
			hakios_say("venus: VIDEO_VAR status %#llx response %#llx\n",
			    (unsigned long long)args[0], (unsigned long long)args[1]);
			return false;
		}
	}
	hakios_say("venus: VIDEO_VAR interrupted repeatedly\n");
	return false;
}

static bool
venus_boot(struct venus *v, const struct venus_firmware *fw)
{
	vm_offset_t md = 0;
	if (kmem_alloc(kernel_map, &md, PAGE_SIZE, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
	    VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		hakios_say("venus: PAS metadata allocation failed\n");
		return false;
	}
	v->metadata = md;
	uint64_t metadata_pa = kvtophys(md);
	if (!metadata_pa) {
		hakios_say("venus: no physical address for PAS metadata\n");
		return false;
	}
	memcpy((void *)md, fw->header, fw->header_size);
	hakios_cache_flush(md, md + PAGE_SIZE);
	/* Even an interrupted INIT_IMAGE can still have PAS state to shut down. */
	v->pas_attempted = true;
	bool ok = venus_scm("INIT_IMAGE", SCM_PAS_INIT_IMAGE, SCM_VALUE_AND_BUFFER, PAS_VENUS, metadata_pa, 0) &&
	    venus_scm("MEM_SETUP", SCM_PAS_MEM_SETUP, SCM_THREE_VALUES, PAS_VENUS, FW_BASE, FW_SIZE);
	if (ok) {
		vm_offset_t image = ml_io_map_unmappable(FW_BASE, FW_SIZE, VM_WIMG_WCOMB);
		ok = image != 0;
		if (!ok) {
			hakios_say("venus: could not map PAS firmware carveout at %#x\n", FW_BASE);
		}
		if (ok) {
			for (unsigned i = 0; i < fw->count; i++) {
				const struct elf_segment *s = &fw->segment[i];
				if (mdt_loaded(s)) {
					/* The write-combining alias faults on unaligned wide stores. */
					volatile uint8_t *dest = (volatile uint8_t *)image + (s->paddr - fw->base);
					for (uint32_t j = 0; j < s->memory_size; j++) {
						dest[j] = j < s->file_size ? fw->file[i][j] : 0;
					}
				}
			}
			hakios_barrier();
			ml_io_unmap(image, FW_SIZE);
			ok = venus_scm("AUTH_AND_RESET", SCM_PAS_AUTH_AND_RESET, SCM_ONE_VALUE, PAS_VENUS, 0, 0);
		}
	}
	if (ok) {
		hakios_say("venus: PAS 9 authenticated and started firmware at %#x (%#x bytes)\n", FW_BASE, FW_SIZE);
		return venus_protect_aperture();
	}
	return false;
}

static const uint16_t venus_cb_regs[] = {
	SMMU_CB_SCTLR, SMMU_CB_TCR2, SMMU_CB_TCR, SMMU_CB_TTBR0, SMMU_CB_TTBR0 + 4,
	SMMU_CB_TTBR1, SMMU_CB_TTBR1 + 4, SMMU_CB_MAIR0, SMMU_CB_MAIR1,
};

static bool
venus_tlb_sync(struct venus *v)
{
	venus_write(v->cb + SMMU_CB_TLBIASID, v->context);
	venus_write(v->cb + SMMU_CB_TLBSYNC, 1);
	return venus_poll(v->cb + SMMU_CB_TLBSTATUS, 1, 0);
}

/* Install a private translation for the nonsecure Venus SID/mask from stock DT. */
static bool
venus_stream(struct venus *v, uint64_t root)
{
	uint32_t scr = rd(v->smmu + SMMU_SCR0);
	uint32_t id0 = rd(v->smmu + SMMU_IDR0), id1 = rd(v->smmu + SMMU_IDR1);
	unsigned page = id1 >> 31 ? 65536 : 4096, pages = 2u << ((id1 >> 28) & 7);
	unsigned matches = id0 & 255, contexts = id1 & 255, stage2 = (id1 >> 16) & 255;
	unsigned match = matches, context = contexts;
	bool used[256] = { false };

	if ((scr & 9) || !(id0 & (1u << 27)) || 2u * page * pages != SMMU_LENGTH || contexts > pages) {
		hakios_say("venus: unsupported apps SMMU SCR0 %#x IDR0 %#x IDR1 %#x\n", scr, id0, id1);
		return false;
	}
	for (unsigned i = 0; i < matches; i++) {
		uint32_t smr = rd(v->smmu + SMMU_SMR(i));
		if (smr >> 31) {
			used[rd(v->smmu + SMMU_S2CR(i)) & 255] = true;
			uint32_t mask = (smr >> 16) & 0x7fff;
			if (((smr ^ VENUS_SID) & 0x7fff & ~(mask | VENUS_SID_MASK)) == 0) {
				hakios_say("venus: apps SMMU match %u (%#x) overlaps nonsecure video SID %#x/%#x\n",
				    i, smr, VENUS_SID, VENUS_SID_MASK);
				return false;
			}
		} else if (match == matches) {
			match = i;
		}
	}
	for (unsigned i = stage2; i < contexts; i++) {
		if (!used[i] && !(rd(v->smmu + (pages + i) * page + SMMU_CB_SCTLR) & 1)) {
			context = i;
			break;
		}
	}
	if (match == matches || context == contexts) {
		hakios_say("venus: no free apps SMMU match/context (%u/%u, %u/%u)\n",
		    match, matches, context, contexts);
		return false;
	}
	v->match = match;
	v->context = context;
	v->cb = v->smmu + (pages + context) * page;
	v->gr1 = v->smmu + page;
	v->old_cbar = rd(v->gr1 + SMMU_CBAR(context));
	v->old_cba2r = rd(v->gr1 + SMMU_CBA2R(context));
	v->old_smr = rd(v->smmu + SMMU_SMR(match));
	v->old_s2cr = rd(v->smmu + SMMU_S2CR(match));
	for (unsigned i = 0; i < sizeof(venus_cb_regs) / sizeof(venus_cb_regs[0]); i++) {
		v->old_cb[i] = rd(v->cb + venus_cb_regs[i]);
	}
	v->stream_changed = true;
	root |= (uint64_t)context << 48;
	const uint32_t cb_config[] = { 0, SMMU_TCR2, SMMU_TCR_39_BITS, (uint32_t)root,
	    (uint32_t)(root >> 32), 0, 0, SMMU_MAIR0, 0 };
	venus_write(v->cb + SMMU_CB_SCTLR, 0);
	venus_write(v->gr1 + SMMU_CBA2R(context), SMMU_CBA2R_64_BIT);
	venus_write(v->gr1 + SMMU_CBAR(context), SMMU_CBAR_STAGE_1);
	for (unsigned i = 1; i < sizeof(venus_cb_regs) / sizeof(venus_cb_regs[0]); i++) {
		venus_write(v->cb + venus_cb_regs[i], cb_config[i]);
	}
	venus_write(v->cb + SMMU_CB_FSR, SMMU_FSR_ALL);
	if (!venus_tlb_sync(v)) {
		return false;
	}
	uint32_t smr = (1u << 31) | (VENUS_SID_MASK << 16) | VENUS_SID;
	venus_write(v->cb + SMMU_CB_SCTLR, 0x1127);
	venus_write(v->smmu + SMMU_S2CR(match), context);
	venus_write(v->smmu + SMMU_SMR(match), smr);
	uint32_t actual_smr = rd(v->smmu + SMMU_SMR(match));
	uint32_t actual_s2cr = rd(v->smmu + SMMU_S2CR(match));
	uint32_t cbar = rd(v->gr1 + SMMU_CBAR(context));
	uint32_t cba2r = rd(v->gr1 + SMMU_CBA2R(context));
	uint32_t sctlr = rd(v->cb + SMMU_CB_SCTLR);
	uint64_t ttbr = (uint64_t)rd(v->cb + SMMU_CB_TTBR0 + 4) << 32 | rd(v->cb + SMMU_CB_TTBR0);
	if (actual_smr != smr || (actual_s2cr & 0x300ff) != context ||
	    (cbar & 0x30000) != (SMMU_CBAR_STAGE_1 & 0x30000) || !(cba2r & SMMU_CBA2R_64_BIT) ||
	    !(sctlr & 1) || ttbr != root) {
		hakios_say("venus: apps SMMU rejected match %u context %u: SMR %#x S2CR %#x CBAR %#x CBA2R %#x SCTLR %#x TTBR0 %#llx\n",
		    match, context, actual_smr, actual_s2cr, cbar, cba2r, sctlr, (unsigned long long)ttbr);
		return false;
	}
	hakios_say("venus: apps SMMU SID %#x/%#x uses match %u context %u\n",
	    VENUS_SID, VENUS_SID_MASK, match, context);
	return true;
}

static bool
venus_dma(struct venus *v)
{
	const unsigned flags = KMA_KOBJECT | KMA_ZERO | KMA_DATA;
	kern_return_t status = kmem_alloc_contig(kernel_map, &v->queue_mem, VENUS_DMA_BYTES,
	    PAGE_MASK, UINT32_MAX >> PAGE_SHIFT, 0, flags, VM_KERN_MEMORY_IOKIT);
	if (status != KERN_SUCCESS) {
		hakios_say("venus: below-4-GiB HFI allocation with guards failed (%d)\n", status);
		return false;
	}
	vm_offset_t pool = v->queue_mem + PAGE_SIZE;
	uint64_t phys = kvtophys(pool);
	if (phys < PAGE_SIZE || (phys & PAGE_MASK) ||
	    phys > (1ull << 32) - VENUS_UC_SIZE - PAGE_SIZE) {
		hakios_say("venus: invalid guarded HFI physical range at %#llx\n", (unsigned long long)phys);
		return false;
	}
	status = kmem_alloc(kernel_map, &v->tables, round_page(VENUS_SMMU_TABLE_BYTES), flags, VM_KERN_MEMORY_IOKIT);
	if (status != KERN_SUCCESS) {
		hakios_say("venus: HFI SMMU table allocation failed (%d)\n", status);
		return false;
	}
	uint64_t table_pa[2 + VENUS_SMMU_LEAVES];
	for (unsigned i = 0; i < 2 + VENUS_SMMU_LEAVES; i++) {
		table_pa[i] = kvtophys(v->tables + i * VENUS_SMMU_PAGE);
		if (!table_pa[i] || (table_pa[i] & (VENUS_SMMU_PAGE - 1)) || table_pa[i] >= (1ull << 36)) {
			hakios_say("venus: invalid SMMU table %u physical address %#llx\n",
			    i, (unsigned long long)table_pa[i]);
			return false;
		}
	}
	venus_dma_tables((void *)v->tables, table_pa, phys);
	hakios_cache_clean(v->tables, v->tables + VENUS_SMMU_TABLE_BYTES);
	hakios_cache_flush(pool, pool + VENUS_UC_SIZE);
	/* The stock driver allocates HFI queues through the nonsecure context.
	 * PAS and VIDEO_VAR manage the protected firmware and CP regions.
	 */
	v->queue_alias = ml_io_map_unmappable(phys, VENUS_UC_SIZE, VM_WIMG_WCOMB);
	if (!v->queue_alias) {
		hakios_say("venus: could not map HFI pool at %#llx\n", (unsigned long long)phys);
		return false;
	}
	v->hfi = (volatile struct venus_hfi *)v->queue_alias;
	venus_hfi_init(v->hfi);
	*(volatile uint32_t *)(v->queue_alias + VENUS_SFR_OFFSET) = VENUS_SMMU_PAGE;
	hakios_barrier();
	hakios_say("venus: guarded HFI pool PA %#llx IOVA %#x size %#x\n",
	    (unsigned long long)phys, VENUS_IOVA, VENUS_UC_SIZE);
	lck_mtx_lock(&hakios_smmu_lock);
	bool ok = venus_stream(v, table_pa[0]);
	lck_mtx_unlock(&hakios_smmu_lock);
	return ok;
}

static bool
venus_llcc_switch(vm_offset_t llcc, unsigned slice, bool on)
{
	vm_offset_t ctrl = llcc + slice * 0x1000;
	uint32_t opcode = on ? 2 : 4;
	venus_write(ctrl, opcode | 1);
	venus_write(ctrl, opcode);
	return venus_poll(ctrl + 4, 3, on ? 1 : 2);
}

static bool
venus_llcc(struct venus *v)
{
	for (unsigned slice = 2; slice <= 3; slice++) {
		vm_offset_t attr = v->llcc + 0x21000 + 8 * slice;
		uint32_t status = rd(v->llcc + slice * 0x1000 + 4);
		/* 512 KiB / 4 banks / 64-byte lines, fixed size, priority 2. */
		uint32_t attr1 = 2048u << 16 | 2u << 4 | 1u << 3;
		if (status & 1) {
			if (rd(attr + 4) != attr1) {
				return false;
			}
			continue;
		}
		v->llcc_old[slice - 2][0] = rd(attr);
		v->llcc_old[slice - 2][1] = rd(attr + 4);
		v->llcc_changed |= 1u << slice;
		venus_write(attr + 4, attr1);
		venus_write(attr, 0xfff << 16);
		v->llcc_active |= 1u << slice;
		if (!venus_llcc_switch(v->llcc, slice, true)) {
			return false;
		}
	}
	return true;
}

static bool
venus_send(struct venus *v, const uint32_t *packet)
{
	if (!venus_hfi_write(v->hfi, packet, packet[0] / 4)) {
		hakios_say("venus: HFI command %#x could not be queued\n", packet[1]);
		return false;
	}
	venus_write(v->regs + HOST_KICK, HOST_KICK_BIT);
	return true;
}

static bool
venus_hfi_fault(struct venus *v, uint32_t irq)
{
	uint32_t fsr = rd(v->cb + SMMU_CB_FSR);
	if (!(irq & WATCHDOG) && !(fsr & SMMU_FSR_ALL)) {
		return false;
	}
	hakios_say("venus: HFI halted, wrapper IRQ %#x, SMMU FSR %#x FAR %#x:%#x FSYNR0 %#x\n",
	    irq, fsr, rd(v->cb + SMMU_CB_FAR + 4), rd(v->cb + SMMU_CB_FAR), rd(v->cb + SMMU_CB_FSYNR0));
	return true;
}

static int
venus_receive(struct venus *v, uint32_t type, uint32_t session, uint32_t *packet)
{
	for (unsigned i = 0; i < 2000; i++) {
		uint32_t irq = rd(v->regs + WRAPPER + 0x0c);
		if (venus_hfi_fault(v, irq)) {
			return -1;
		}
		if (irq & 4) {
			venus_write(v->regs + CPU_CS + 0x1c, 1);
			venus_write(v->regs + WRAPPER + 0x14, 4);
		}
		int n = venus_hfi_read(v->hfi, VENUS_MSG, packet, VENUS_PACKET_WORDS);
		if (n < 0) {
			hakios_say("venus: malformed HFI message ring\n");
			return -1;
		}
		if (n > 0) {
			if (v->hfi->queue[VENUS_MSG].tx_request) {
				venus_write(v->regs + HOST_KICK, HOST_KICK_BIT);
			}
			if (packet[1] == type && (!session || (n >= 3 && packet[2] == session))) {
				return n;
			}
			if (n >= 6 && packet[1] == VENUS_EVENT_NOTIFY && (packet[3] == 1 || packet[3] == 2)) {
				hakios_say("venus: HFI error event %#x session %#x data %#x %#x\n",
				    packet[3], packet[2], packet[4], packet[5]);
				return -1;
			}
		}
		sleep_us(1000);
	}
	hakios_say("venus: HFI timeout awaiting %#x, command read/write %u/%u, message read/write %u/%u\n", type,
	    v->hfi->queue[VENUS_CMD].read, v->hfi->queue[VENUS_CMD].write,
	    v->hfi->queue[VENUS_MSG].read, v->hfi->queue[VENUS_MSG].write);
	return -1;
}

static void
venus_capabilities(const uint32_t *data, unsigned words, unsigned properties)
{
	/* HFI Gen1 properties have implicit lengths. Stop at an unknown one. */
	for (unsigned at = 0; at < words && properties; properties--) {
		uint32_t property = data[at++];
		unsigned left = words - at;
		const uint32_t *p = data + at;
		switch (property) {
		case 0x1004: { /* uncompressed format supported */
			if (left < 2) {
				return;
			}
			at += 2;
			for (unsigned i = 0; i < p[1]; i++) {
				if (words - at < 2 || data[at + 1] > (words - at - 2) / 4) {
					return;
				}
				if (i < 32) {
					hakios_say("venus: buffer type %#x format %#x planes %u\n",
					    p[0], data[at], data[at + 1]);
				}
				at += 2 + 4 * data[at + 1];
			}
			break;
		}
		case 0x1008: /* properties supported */
			if (!left || p[0] > left - 1) {
				return;
			}
			at += 1 + p[0];
			break;
		case 0x100a: /* NAL stream formats */
		case 0x1010: /* max sessions */
			if (!left) {
				return;
			}
			hakios_say("venus: %s %#x\n", property == 0x100a ? "NAL stream formats" : "max sessions", p[0]);
			at++;
			break;
		case 0x100e: /* codec mask/domain heading */
			if (left < 2) {
				return;
			}
			hakios_say("venus: following capabilities apply to codecs %#x domains %#x\n", p[0], p[1]);
			at += 2;
			break;
		case 0x1009: /* codec supported */
			if (left < 2) {
				return;
			}
			hakios_say("venus: firmware codec masks decode %#x encode %#x\n", p[0], p[1]);
			at += 2;
			break;
		case 0x1007: /* capability supported */
		case 0x1006: { /* profile/level supported */
			unsigned stride = property == 0x1007 ? 4 : 2;
			if (!left || p[0] > (left - 1) / stride) {
				return;
			}
			for (unsigned i = 0; i < MIN(p[0], 64u); i++) {
				const uint32_t *entry = p + 1 + i * stride;
				if (stride == 4) {
					hakios_say("venus: capability %#x min %u max %u step %u\n",
					    entry[0], entry[1], entry[2], entry[3]);
				} else {
					hakios_say("venus: profile %#x level %#x\n", entry[0], entry[1]);
				}
			}
			at += 1 + p[0] * stride;
			break;
		}
		default:
			hakios_say("venus: unparsed capability property %#x (%u words remain)\n", property, left);
			return;
		}
	}
}

static bool
venus_probe_hfi(struct venus *v, uint32_t *p, bool linear_nv12)
{
	const uint32_t init[] = { 12, VENUS_SYS_INIT, VENUS_ARCH_OX };
	const uint32_t version[] = { 16, VENUS_GET_PROPERTY, 1, VENUS_IMAGE_VERSION };
	const uint32_t cache[] = { 36, VENUS_SET_RESOURCE, 1, 2, 2, 512, 2, 512, 3 };
	const uint32_t power[] = { 20, VENUS_SET_PROPERTY, 1, VENUS_CODEC_POWER_CONTROL, 0 };
	const uint32_t open[] = { 20, VENUS_SESSION_INIT, 1, VENUS_DECODER, VENUS_H264 };
	const struct venus_h264_nv12 config = venus_h264_nv12_config(1, 1920, 1080);
	const uint32_t requirements[] = { 20, VENUS_SESSION_GET_PROPERTY, 1, 1, VENUS_BUFFER_REQUIREMENTS };
	const uint32_t close[] = { 12, VENUS_SESSION_END, 1 };
	vm_offset_t cpu = v->regs + CPU_CS;
	venus_write(cpu + 0x64, VENUS_IOVA);
	venus_write(cpu + 0x68, VENUS_UC_SIZE);
	venus_write(cpu + 0x54, VENUS_IOVA);
	venus_write(cpu + 0x50, 1);
	venus_write(cpu + 0x5c, VENUS_IOVA + VENUS_SFR_OFFSET);
	/* Iris1 points the unused CVP aperture at the same HFI region. */
	venus_write(cpu + 0x34, VENUS_IOVA);
	venus_write(cpu + 0x38, VENUS_IOVA);
	venus_write(cpu + 0x3c, VENUS_UC_SIZE);
	venus_write(v->regs + WRAPPER + 0x2010, 0);
	venus_write(v->regs + WRAPPER + 0x2000, 0);
	venus_write(cpu + 0x48, 1);
	for (unsigned i = 0; i < 5000; i++) {
		if (venus_hfi_fault(v, rd(v->regs + WRAPPER + 0x0c))) {
			return false;
		}
		uint32_t status = rd(cpu + 0x4c);
		if (status & 0xfe) {
			hakios_say("venus: HFI rejected queue region, CTRL_STATUS %#x\n", status);
			return false;
		}
		if (status & 1) {
			break;
		}
		if (i == 4999) {
			hakios_say("venus: HFI control init timeout, CTRL_STATUS %#x\n", status);
			return false;
		}
		sleep_us(100);
	}
	hakios_say("venus: HFI queues ready at IOVA %#x, sending SYS_INIT\n", VENUS_IOVA);
	int n = venus_send(v, init) ? venus_receive(v, VENUS_SYS_INIT_DONE, 0, p) : -1;
	if (n < 4 || p[2]) {
		hakios_say("venus: SYS_INIT_DONE invalid or failed (%d words, error %#x)\n", n, n >= 4 ? p[2] : 0);
		return false;
	}
	hakios_say("venus: SYS_INIT_DONE (%u properties)\n", p[3]);
	venus_capabilities(p + 4, n - 4, p[3]);

	n = venus_send(v, version) ? venus_receive(v, VENUS_PROPERTY_INFO, 0, p) : -1;
	if (n <= 4 || p[2] != 1 || p[3] != VENUS_IMAGE_VERSION) {
		hakios_say("venus: no valid HFI firmware version response\n");
		return false;
	}
	char name[129];
	const uint8_t *bytes = (const uint8_t *)(p + 4);
	unsigned length = MIN((unsigned)(n - 4) * 4, sizeof(name) - 1);
	unsigned i = 0;
	for (; i < length && bytes[i] != 0; i++) {
		name[i] = bytes[i] >= 32 && bytes[i] < 127 ? (char)bytes[i] : '?';
	}
	name[i] = 0;
	if (!i) {
		hakios_say("venus: HFI firmware version is empty\n");
		return false;
	}
	hakios_say("venus: firmware version %s\n", name);

	if (!venus_llcc(v)) {
		hakios_say("venus: could not acquire VIDSC0/VIDSC1 for H.264 session\n");
		return false;
	}
	if (!venus_send(v, cache) || !venus_send(v, power)) {
		return false;
	}
	n = venus_send(v, open) ? venus_receive(v, VENUS_SESSION_INIT_DONE, 1, p) : -1;
	if (n < 5 || p[3]) {
		hakios_say("venus: H.264 SESSION_INIT_DONE invalid or failed (%d words, error %#x)\n",
		    n, n >= 5 ? p[3] : 0);
		return false;
	}
	hakios_say("venus: H.264 decode SESSION_INIT_DONE (%u properties)\n", p[4]);
	venus_capabilities(p + 5, n - 5, p[4]);

	bool configured = venus_send(v, config.input_size);
	if (configured && linear_nv12) {
		hakios_say("venus: requesting H.264 Annex B, NV12 UBWC references on OUTPUT and linear NV12 on OUTPUT2 (1920x1080)\n");
		configured = venus_send(v, config.output_size) && venus_send(v, config.dpb_format) &&
		    venus_send(v, config.output_format) && venus_send(v, config.output_planes) &&
		    venus_send(v, config.primary) && venus_send(v, config.secondary) &&
		    venus_send(v, config.input_format);
	}
	n = configured && venus_send(v, requirements) ?
	    venus_receive(v, VENUS_SESSION_PROPERTY_INFO, 1, p) : -1;
	bool reported = n > 0 && venus_hfi_is_bufreq(p, (unsigned)n, 1);
	bool buffers = reported && (!linear_nv12 || venus_hfi_has_decode_buffers(p, (unsigned)n, 1));
	if (reported) {
		for (unsigned at = VENUS_BUFREQ_HEADER_WORDS; at < (unsigned)n; at += VENUS_BUFREQ_WORDS) {
			hakios_say("venus: H.264 1920x1080 buffer %#x size %u region %u hold %u min %u actual %u contiguous %u align %u\n",
			    p[at], p[at + 1], p[at + 2], p[at + 3], p[at + 4], p[at + 5], p[at + 6], p[at + 7]);
		}
		if (!buffers) {
			hakios_say("venus: missing or invalid H.264 INPUT, OUTPUT or OUTPUT2 buffer requirements\n");
		}
	} else {
		hakios_say("venus: H.264 buffer requirements unavailable (%d words)\n", n);
	}
	n = venus_send(v, close) ? venus_receive(v, VENUS_SESSION_END_DONE, 1, p) : -1;
	bool closed = n >= 4 && p[3] == 0;
	if (!closed) {
		hakios_say("venus: H.264 SESSION_END_DONE invalid or failed (%d words, error %#x)\n",
		    n, n >= 4 ? p[3] : 0);
	}
	return buffers && closed;
}

static bool
venus_unstream(struct venus *v)
{
	if (!v->stream_changed) {
		return true;
	}
	lck_mtx_lock(&hakios_smmu_lock);
	venus_write(v->smmu + SMMU_SMR(v->match), v->old_smr);
	venus_write(v->smmu + SMMU_S2CR(v->match), v->old_s2cr);
	uint32_t smr = rd(v->smmu + SMMU_SMR(v->match));
	uint32_t s2cr = rd(v->smmu + SMMU_S2CR(v->match));
	if (hakios_smmu_retry_fault_restore(rd(v->smmu + SMMU_SCR0), v->old_smr, smr,
	    v->old_s2cr, s2cr, v->context)) {
		venus_write(v->smmu + SMMU_S2CR(v->match), SMMU_QCOM_FAULT_RETRY);
		s2cr = rd(v->smmu + SMMU_S2CR(v->match));
	}
	venus_write(v->cb + SMMU_CB_SCTLR, 0);
	bool synced = venus_tlb_sync(v);
	uint32_t sctlr = rd(v->cb + SMMU_CB_SCTLR);
	bool ok = synced && smr == v->old_smr && s2cr == v->old_s2cr && !(sctlr & 1);
	if (ok) {
		for (unsigned i = 1; i < sizeof(venus_cb_regs) / sizeof(venus_cb_regs[0]); i++) {
			venus_write(v->cb + venus_cb_regs[i], v->old_cb[i]);
		}
		venus_write(v->gr1 + SMMU_CBAR(v->context), v->old_cbar);
		venus_write(v->gr1 + SMMU_CBA2R(v->context), v->old_cba2r);
		venus_write(v->cb + SMMU_CB_SCTLR, v->old_cb[0]);
		hakios_say("venus: SMMU match and context restored\n");
	} else {
		hakios_say("venus: SMMU restore match %u context %u: SMR %#x expected %#x, S2CR %#x expected %#x, SCTLR %#x, TLB sync %s\n",
		    v->match, v->context, smr, v->old_smr, s2cr, v->old_s2cr, sctlr, synced ? "done" : "timed out");
	}
	lck_mtx_unlock(&hakios_smmu_lock);
	return ok;
}

static void
venus_restore_gates(struct venus *v, unsigned keep)
{
	while (v->power_count > keep) {
		unsigned i = --v->power_count;
		const struct venus_gate *gate = &venus_gates[i];
		vm_offset_t reg = (gate->gcc ? v->gcc : v->cc) + gate->offset;
		uint32_t mask = gate->set | gate->clear;
		venus_write(reg, (rd(reg) & ~mask) | (v->power_old[i] & mask));
	}
}

static void
venus_stop(struct venus *v)
{
	if (v->pas_attempted && !venus_scm("SHUTDOWN", SCM_PAS_SHUTDOWN, SCM_ONE_VALUE, PAS_VENUS, 0, 0)) {
		hakios_say("venus: preserving power and DMA allocations because PAS did not stop\n");
		return;
	}
	if (v->pas_attempted) {
		hakios_say("venus: PAS 9 stopped\n");
	}
	if (v->metadata) {
		kmem_free(kernel_map, v->metadata, PAGE_SIZE);
	}
	if (!venus_unstream(v)) {
		hakios_say("venus: retaining DMA allocations after SMMU teardown failed\n");
		return;
	}
	for (unsigned slice = 2; slice <= 3; slice++) {
		if ((v->llcc_active & (1u << slice)) && !venus_llcc_switch(v->llcc, slice, false)) {
			continue;
		}
		if (v->llcc_changed & (1u << slice)) {
			vm_offset_t attr = v->llcc + 0x21000 + 8 * slice;
			venus_write(attr, v->llcc_old[slice - 2][0]);
			venus_write(attr + 4, v->llcc_old[slice - 2][1]);
		}
	}
	venus_restore_gates(v, VENUS_REF_GATES);
	if (v->parent_changed && venus_set_parent(v, v->parent_old) && v->pll_changed) {
		vm_offset_t pll = v->cc + 0x42c;
		venus_write(pll, rd(pll) & ~5u);
		for (unsigned i = 1; i < sizeof(venus_pll_regs); i++) {
			venus_write(pll + venus_pll_regs[i], v->pll_old[i]);
		}
		venus_write(pll, v->pll_old[0]);
	}
	venus_restore_gates(v, 0);

	if (v->queue_alias) {
		ml_io_unmap(v->queue_alias, VENUS_UC_SIZE);
	}
	if (v->queue_mem) {
		kmem_free(kernel_map, v->queue_mem, VENUS_DMA_BYTES);
	}
	if (v->tables) {
		kmem_free(kernel_map, v->tables, round_page(VENUS_SMMU_TABLE_BYTES));
	}
	const vm_offset_t maps[] = { v->gcc, v->cc, v->regs, v->rsc, v->smmu, v->llcc };
	const vm_size_t sizes[] = { 0x10000, 0x10000, 0x200000, 0x4000, SMMU_LENGTH, 0x24000 };
	for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
		if (maps[i]) {
			ml_io_unmap(maps[i], sizes[i]);
		}
	}
}

void
hakios_venus_init(void)
{
	int enabled = 0;
	if (!PE_parse_boot_argn("venus", &enabled, sizeof(enabled)) || (enabled != 1 && enabled != 2) ||
	    strcmp(hakios_board()->name, "nabu") != 0) {
		return;
	}
	/* The vendor DT carveout must be outside both XNU RAM and the loader's low DMA arena. */
	uint64_t low_dma = 0;
	unsigned low_dma_mb = 128;
	PE_parse_boot_argn("lowdma", &low_dma, sizeof(low_dma));
	PE_parse_boot_argn("lowdma_mb", &low_dma_mb, sizeof(low_dma_mb));
	if (low_dma && low_dma_mb && low_dma < FW_BASE + FW_SIZE &&
	    low_dma + ((uint64_t)low_dma_mb << 20) > FW_BASE) {
		hakios_say("venus: stock video carveout overlaps the loader DMA arena\n");
		return;
	}
	for (uint64_t pa = FW_BASE; pa < FW_BASE + FW_SIZE; pa += PAGE_SIZE) {
		if (pmap_valid_address(pa)) {
			hakios_say("venus: stock video carveout overlaps XNU RAM\n");
			return;
		}
	}
	struct venus_firmware fw = { 0 };
	const char *slot = NULL;
	while ((slot = hakios_fwpart_find("venus.mdt", NULL, slot)) != NULL) {
		if (venus_firmware_read(slot, &fw)) {
			break;
		}
		hakios_say("venus: incomplete or invalid split image on %s\n", slot);
		venus_firmware_free(&fw);
	}
	if (slot == NULL) {
		hakios_say("venus: no usable split image at %s/venus.mdt\n", HAKIOS_FWPART_IMAGE);
		return;
	}
	hakios_say("venus: selected %s/venus.mdt on %s (%u ELF segments)\n", HAKIOS_FWPART_IMAGE, slot, fw.count);
	const struct hakios_board *board = hakios_board();
	struct venus v = {
		.gcc = ml_io_map_unmappable(board->clocks.gcc, 0x10000, VM_WIMG_IO),
		.cc = ml_io_map_unmappable(VIDEO_CC, 0x10000, VM_WIMG_IO),
		.regs = ml_io_map_unmappable(VIDEO_BASE, 0x200000, VM_WIMG_IO),
		.rsc = ml_io_map_unmappable(board->rpmh.rsc, 0x4000, VM_WIMG_IO),
		.smmu = ml_io_map_unmappable(board->smmu.apps, SMMU_LENGTH, VM_WIMG_IO),
		.llcc = ml_io_map_unmappable(LLCC_BCAST, 0x24000, VM_WIMG_IO),
	};
	uint32_t *packet = kalloc_data(VENUS_PACKET_WORDS * 4, Z_WAITOK);
	if (!v.gcc || !v.cc || !v.regs || !v.rsc || !v.smmu || !v.llcc || !packet) {
		hakios_say("venus: failed to map registers or allocate HFI scratch space\n");
	} else if (venus_power(&v)) {
		if (!venus_dma(&v)) {
			hakios_say("venus: failed to prepare HFI DMA\n");
		} else if (venus_boot(&v, &fw)) {
			bool ok = venus_probe_hfi(&v, packet, enabled == 2);
			hakios_say("venus: H.264 probe %s\n", ok ? "completed and session closed" : "failed");
		}
	}
	venus_stop(&v);
	if (packet) {
		kfree_data(packet, VENUS_PACKET_WORDS * 4);
	}
	venus_firmware_free(&fw);
}
