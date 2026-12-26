#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/kalloc.h>
#include <pexpert/pexpert.h>
#include <miscfs/devfs/devfs.h>
#include <sys/board/fwpart.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"
#include "cache.h"
#include "cmd_db.h"
#include "display_power.h"
#include "kernel.h"
#include "log.h"
#include "mdt.h"
#define HAKIOS_MMIO_EXACT
#include "mmio.h"
#include "rpmh.h"
#include "scm.h"
#include "smmu.h"
#include "venus_decode.h"

#define VIDEO_BASE       0x0aa00000
#define VIDEO_CC         0x0ab00000
#define LLCC_BCAST       0x09600000
#define FW_BASE          0x97600000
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
#define VIDEO_CC_MVS0_GDSC 0x874
#define VENUS_FIRST_CLOCK  0x8f4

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
	vm_offset_t queue_mem, queue_alias, tables, cb, gr1, metadata, payload;
	vm_size_t table_bytes, payload_bytes;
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
	{ 0xb004, 2, 1, 1u << 31, 0, true },
	{ 0xb040, 0, 1, 1u << 31, 0, true },
	{ 0x984, 0, 1, 1u << 31, 0, false },
	{ 0x814, 1, 0, 1u << 31, 1u << 31, false },
	{ VIDEO_CC_MVS0_GDSC, 3, 0, 1u << 31, 1u << 31, false },
	{ 0x8f4, 0, 1, 1u << 31, 0, false },
	{ 0x850, 0, 1, 1u << 31, 0, false },
	{ 0x890, 0, 1, 1u << 31, 0, false },
	{ 0xb02c, 0, 1, 1u << 31, 0, true },
	{ 0xb024, 0, 1, 1u << 31, 0, true },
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
		venus_write(pll, mode & ~5u);
		for (unsigned i = 1; i < sizeof(venus_pll_regs); i++) {
			venus_write(pll + venus_pll_regs[i], config[i]);
		}
		venus_write(pll, mode | 4);
		venus_write(pll + 0x38, 1);
		if (!venus_poll(pll, 1u << 31, 1u << 31)) {
			return false;
		}
		venus_write(pll + 0x0c, 7);
		venus_write(pll, rd(pll) | 1);
	}
	return venus_set_parent(v, 0x103);
}

/* the bridges between Venus and memory start from a reset, with the domains on and their clocks still off */
static void
venus_reset_bridges(struct venus *v)
{
	const vm_offset_t reset[] = { v->gcc + 0xb02c, v->cc + 0x850, v->gcc + 0xb024 };

	for (unsigned i = 0; i < sizeof(reset) / sizeof(reset[0]); i++) {
		venus_write(reset[i], rd(reset[i]) | 4);
	}
	delay_for_interval(200, NSEC_PER_USEC);
	for (unsigned i = 0; i < sizeof(reset) / sizeof(reset[0]); i++) {
		venus_write(reset[i], rd(reset[i]) & ~4u);
	}
	delay_for_interval(200, NSEC_PER_USEC);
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
		if (gate->offset == VENUS_FIRST_CLOCK) {
			venus_reset_bridges(v);
		}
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
	uint64_t session = 0;
	for (unsigned i = 0; i < 100; i++) {
		uint64_t args[8] = {
			i == 0 ? (SCM_64 | SCM_SIP | VENUS_VIDEO_VAR) : SCM_INTERRUPTED,
			4, 0, VENUS_IOVA, CP_NONPIXEL_IOVA, CP_NONPIXEL_SIZE, session, 0
		};
		hakios_scm_instruction(args);
		session = args[6];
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

/* contiguous memory below 4 GiB cannot be had again once iPadOS has filled it: what was given back is kept */
static vm_offset_t venus_kept_metadata, venus_kept_queue;

static kern_return_t
venus_low_alloc(vm_offset_t *kept, vm_offset_t *out, vm_size_t bytes)
{
	if (*kept != 0) {
		*out = *kept;
		*kept = 0;
		bzero((void *)*out, bytes);
		return KERN_SUCCESS;
	}
	return kmem_alloc_contig(kernel_map, out, bytes, PAGE_MASK, UINT32_MAX >> PAGE_SHIFT, 0,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT);
}

static void
venus_low_free(vm_offset_t *kept, vm_offset_t *from, vm_size_t bytes)
{
	if (*from == 0) {
		return;
	}
	if (*kept == 0) {
		*kept = *from;
	} else {
		kmem_free(kernel_map, *from, bytes);
	}
	*from = 0;
}

static bool
venus_boot(struct venus *v, const struct venus_firmware *fw)
{
	vm_offset_t md = 0;
	if (venus_low_alloc(&venus_kept_metadata, &md, PAGE_SIZE) != KERN_SUCCESS) {
		hakios_say("venus: PAS metadata allocation failed\n");
		return false;
	}
	v->metadata = md;
	uint64_t metadata_pa = kvtophys(md);
	if (!metadata_pa || metadata_pa > (1ull << 32) - PAGE_SIZE) {
		hakios_say("venus: no valid below-4-GiB physical address for PAS metadata\n");
		return false;
	}
	memcpy((void *)md, fw->header, fw->header_size);
	hakios_cache_flush(md, md + PAGE_SIZE);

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
					volatile uint8_t *dest = (volatile uint8_t *)image + (s->paddr - fw->base);
					for (uint32_t j = 0; j < s->memory_size; j++) {
						dest[j] = j < s->file_size ? fw->file[i][j] : 0;
					}
				}
			}
			hakios_barrier();
			ml_io_unmap(image, FW_SIZE);
			v->pas_attempted = true;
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
venus_dma(struct venus *v, bool decode)
{
	const unsigned flags = KMA_KOBJECT | KMA_ZERO | KMA_DATA;
	kern_return_t status = venus_low_alloc(&venus_kept_queue, &v->queue_mem, VENUS_DMA_BYTES);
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
	v->table_bytes = round_page(decode ? VENUS_DECODE_TABLE_BYTES : VENUS_SMMU_TABLE_BYTES);
	status = kmem_alloc(kernel_map, &v->tables, v->table_bytes, flags, VM_KERN_MEMORY_IOKIT);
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
venus_map_buffer_at(vm_offset_t payload, vm_size_t payload_bytes, uint32_t iova_base,
    uint64_t *leaf, uint32_t iova, uint32_t size)
{
	if (iova < iova_base) {
		return false;
	}
	unsigned start = iova - iova_base;
	if (start > payload_bytes || size > payload_bytes - start ||
	    (start & (VENUS_SMMU_PAGE - 1))) {
		return false;
	}
	uint64_t end = (uint64_t)start + size;
	uint64_t max_entries = (uint64_t)VENUS_PAYLOAD_POOL / VENUS_SMMU_PAGE;
	for (uint64_t offset = start; offset < end; offset += VENUS_SMMU_PAGE) {
		uint64_t idx = offset / VENUS_SMMU_PAGE;
		if (idx >= max_entries || offset >= payload_bytes) {
			return false;
		}
		uint64_t pa = kvtophys(payload + (vm_offset_t)offset);
		if (!pa || (pa & (VENUS_SMMU_PAGE - 1)) || pa >= (1ull << 36)) {
			hakios_say("venus: bad payload PA %#llx at IOVA %#llx\n",
			    (unsigned long long)pa, (unsigned long long)(iova_base + offset));
			return false;
		}
		leaf[idx] = pa | VENUS_DMA_PAGE_ATTRS;
	}
	return true;
}

static void
venus_unmap_payload_at(struct venus *v, unsigned slot_index, uint32_t iova_base,
    vm_offset_t *payload_io, vm_size_t *bytes_io)
{
	if (!*payload_io || !v->tables || slot_index >= VENUS_MAX_SESSIONS) {
		return;
	}
	unsigned leaves = (unsigned)((*bytes_io + VENUS_SMMU_BLOCK - 1) / VENUS_SMMU_BLOCK);
	unsigned first = (iova_base >> 21) & (VENUS_SMMU_ENTRIES - 1);
	if (leaves > (VENUS_MAX_SESSIONS - slot_index) * VENUS_PAYLOAD_LEAVES) {
		leaves = (VENUS_MAX_SESSIONS - slot_index) * VENUS_PAYLOAD_LEAVES;
	}
	if (first + leaves > VENUS_SMMU_ENTRIES) {
		leaves = VENUS_SMMU_ENTRIES - first;
	}
	if (v->table_bytes >= VENUS_DECODE_TABLE_BYTES && leaves > 0) {
		vm_offset_t leaf_va = v->tables + VENUS_SMMU_TABLE_BYTES +
		    (vm_offset_t)slot_index * VENUS_PAYLOAD_LEAVES * VENUS_SMMU_PAGE;
		uint64_t *middle = (void *)(v->tables + VENUS_SMMU_PAGE);
		for (unsigned i = 0; i < leaves; i++) {
			middle[first + i] = 0;
		}
		memset((void *)leaf_va, 0, leaves * VENUS_SMMU_PAGE);
		hakios_cache_clean((uintptr_t)&middle[first], (uintptr_t)&middle[first + leaves]);
		hakios_cache_clean(leaf_va, leaf_va + leaves * VENUS_SMMU_PAGE);
		lck_mtx_lock(&hakios_smmu_lock);
		(void)venus_tlb_sync(v);
		lck_mtx_unlock(&hakios_smmu_lock);
	}
	kmem_free(kernel_map, *payload_io, *bytes_io);
	*payload_io = 0;
	*bytes_io = 0;
}

static bool
venus_map_payload_at(struct venus *v, unsigned slot_index, uint32_t iova_base,
    vm_offset_t *payload_out, vm_size_t *bytes_out, const struct venus_decode_plan *plan)
{
	if (!v->tables || *payload_out || slot_index >= VENUS_MAX_SESSIONS ||
	    v->table_bytes < VENUS_DECODE_TABLE_BYTES ||
	    !plan->bytes || plan->bytes > VENUS_PAYLOAD_POOL || (plan->bytes & PAGE_MASK)) {
		hakios_say("venus: invalid payload DMA plan (%u bytes, table_bytes %zu)\n",
		    plan->bytes, (size_t)v->table_bytes);
		return false;
	}
	unsigned leaves = (plan->bytes + VENUS_SMMU_BLOCK - 1) / VENUS_SMMU_BLOCK;
	unsigned first = (iova_base >> 21) & (VENUS_SMMU_ENTRIES - 1);
	if (leaves == 0 || leaves > (VENUS_MAX_SESSIONS - slot_index) * VENUS_PAYLOAD_LEAVES || first + leaves > VENUS_SMMU_ENTRIES) {
		hakios_say("venus: payload DMA leaves out of range (%u)\n", leaves);
		return false;
	}
	const unsigned flags = KMA_KOBJECT | KMA_ZERO | KMA_DATA;
	kern_return_t status = kmem_alloc(kernel_map, payload_out, plan->bytes, flags, VM_KERN_MEMORY_IOKIT);
	if (status != KERN_SUCCESS) {
		hakios_say("venus: payload DMA allocation of %u bytes failed (%d)\n", plan->bytes, status);
		return false;
	}
	*bytes_out = plan->bytes;
	vm_offset_t leaf_va = v->tables + VENUS_SMMU_TABLE_BYTES +
	    (vm_offset_t)slot_index * VENUS_PAYLOAD_LEAVES * VENUS_SMMU_PAGE;
	uint64_t *leaf = (void *)leaf_va;
	for (unsigned i = 0; i < plan->count; i++) {
		const struct venus_decode_buffer *b = &plan->buffer[i];
		if (!venus_map_buffer_at(*payload_out, *bytes_out, iova_base, leaf, b->iova, b->size) ||
		    (b->extra_size && !venus_map_buffer_at(*payload_out, *bytes_out, iova_base, leaf, b->extra_iova, b->extra_size))) {
			venus_unmap_payload_at(v, slot_index, iova_base, payload_out, bytes_out);
			return false;
		}
	}
	uint64_t *middle = (void *)(v->tables + VENUS_SMMU_PAGE);
	for (unsigned i = 0; i < leaves; i++) {
		uint64_t pa = kvtophys(leaf_va + i * VENUS_SMMU_PAGE);
		if (!pa || (pa & (VENUS_SMMU_PAGE - 1)) || pa >= (1ull << 36)) {
			hakios_say("venus: bad payload page table PA %#llx\n", (unsigned long long)pa);
			venus_unmap_payload_at(v, slot_index, iova_base, payload_out, bytes_out);
			return false;
		}
		middle[first + i] = pa | 3;
	}
	hakios_cache_clean(leaf_va, leaf_va + leaves * VENUS_SMMU_PAGE);
	hakios_cache_clean((uintptr_t)&middle[first], (uintptr_t)&middle[first + leaves]);
	lck_mtx_lock(&hakios_smmu_lock);
	bool ok = venus_tlb_sync(v);
	lck_mtx_unlock(&hakios_smmu_lock);
	if (!ok) {
		hakios_say("venus: payload DMA TLB sync timed out\n");
		venus_unmap_payload_at(v, slot_index, iova_base, payload_out, bytes_out);
	}
	return ok;
}

static void
venus_unmap_payload(struct venus *v)
{
	venus_unmap_payload_at(v, 0, VENUS_PAYLOAD_IOVA, &v->payload, &v->payload_bytes);
}

static bool
venus_map_payload(struct venus *v, const struct venus_decode_plan *plan)
{
	return venus_map_payload_at(v, 0, VENUS_PAYLOAD_IOVA, &v->payload, &v->payload_bytes, plan);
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

/* what the firmware wrote about its own failure: a byte count and a text that may have no end */
static void
venus_say_failure(struct venus *v)
{
	const volatile char *text = (const volatile char *)(v->queue_alias + VENUS_SFR_OFFSET + 4);
	char reason[256];
	unsigned n = 0;

	while (n < sizeof(reason) - 1 && text[n] != 0) {
		reason[n] = text[n] >= ' ' && text[n] <= '~' ? text[n] : ' ';
		n++;
	}
	reason[n] = 0;
	hakios_say("venus: the firmware stopped: %s\n", n ? reason : "no reason given");
}

static bool venus_streaming_ready;
static void venus_dispatch_message(const uint32_t *pkt, unsigned words);
static void venus_mark_all_faulted(void);

static int
venus_read_message(struct venus *v, uint32_t *packet)
{
	uint32_t irq = rd(v->regs + WRAPPER + 0x0c);
	if (venus_hfi_fault(v, irq)) {
		return -1;
	}
	if (irq & 4) {
		venus_write(v->regs + CPU_CS + 0x1c, 1);
		venus_write(v->regs + WRAPPER + 0x14, 4);
	}
	int debug = venus_hfi_read(v->hfi, VENUS_DBG, packet, VENUS_PACKET_WORDS);
	int n = venus_hfi_read(v->hfi, VENUS_MSG, packet, VENUS_PACKET_WORDS);
	if (n < 0) {
		hakios_say("venus: malformed HFI message ring\n");
		return -1;
	}
	if ((n > 0 && v->hfi->queue[VENUS_MSG].tx_request) ||
	    (debug > 0 && v->hfi->queue[VENUS_DBG].tx_request)) {
		venus_write(v->regs + HOST_KICK, HOST_KICK_BIT);
	}
	if (n > 0 && packet[1] == VENUS_EVENT_NOTIFY) {
		if (n < 6) {
			hakios_say("venus: truncated HFI event (%d words)\n", n);
			return -1;
		}
		if (packet[3] == 1) {
			hakios_say("venus: HFI error event %#x session %#x data %#x %#x\n",
			    packet[3], packet[2], packet[4], packet[5]);
			venus_say_failure(v);
			return -1;
		}
		if (packet[3] == 2) {
			hakios_say("venus: HFI error event %#x session %#x data %#x %#x\n",
			    packet[3], packet[2], packet[4], packet[5]);
			if (!venus_streaming_ready) {
				return -1;
			}
		}
	}
	return n;
}

static int
venus_receive(struct venus *v, uint32_t type, uint32_t session, uint32_t *packet)
{
	for (unsigned i = 0; i < 2000; i++) {
		int n = venus_read_message(v, packet);
		if (n < 0) {
			if (venus_streaming_ready) {
				venus_mark_all_faulted();
			}
			return n;
		}
		if (n > 0) {
			if (venus_streaming_ready && packet[1] == VENUS_EVENT_NOTIFY &&
			    n >= 6 && packet[3] == 2) {
				venus_dispatch_message(packet, (unsigned)n);
				if (!session || packet[2] == session) {
					return -1;
				}
				continue;
			}
			if (packet[1] == type && (!session || (n >= 3 && packet[2] == session))) {
				return n;
			}
			if (venus_streaming_ready) {
				venus_dispatch_message(packet, (unsigned)n);
			}
			continue;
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
	for (unsigned at = 0; at < words && properties; properties--) {
		uint32_t property = data[at++];
		unsigned left = words - at;
		const uint32_t *p = data + at;
		switch (property) {
		case 0x1004: {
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
		case 0x1008:
			if (!left || p[0] > left - 1) {
				return;
			}
			at += 1 + p[0];
			break;
		case 0x100a:
		case 0x1010:
			if (!left) {
				return;
			}
			hakios_say("venus: %s %#x\n", property == 0x100a ? "NAL stream formats" : "max sessions", p[0]);
			at++;
			break;
		case 0x100e:
			if (left < 2) {
				return;
			}
			hakios_say("venus: following capabilities apply to codecs %#x domains %#x\n", p[0], p[1]);
			at += 2;
			break;
		case 0x1009:
			if (left < 2) {
				return;
			}
			hakios_say("venus: firmware codec masks decode %#x encode %#x\n", p[0], p[1]);
			at += 2;
			break;
		case 0x1007:
		case 0x1006: {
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
venus_probe_hfi(struct venus *v, uint32_t *p)
{
	const uint32_t init[] = { 12, VENUS_SYS_INIT, VENUS_ARCH_OX };
	const uint32_t version[] = { 16, VENUS_GET_PROPERTY, 1, VENUS_IMAGE_VERSION };
	const uint32_t cache[] = { 36, VENUS_SET_RESOURCE, 1, 2, 2, 512, 2, 512, 3 };
	const uint32_t power[] = { 20, VENUS_SET_PROPERTY, 1, VENUS_CODEC_POWER_CONTROL, 0 };
	vm_offset_t cpu = v->regs + CPU_CS;
	venus_write(cpu + 0x64, VENUS_IOVA);
	venus_write(cpu + 0x68, VENUS_UC_SIZE);
	venus_write(cpu + 0x54, VENUS_IOVA);
	venus_write(cpu + 0x50, 1);
	venus_write(cpu + 0x5c, VENUS_IOVA + VENUS_SFR_OFFSET);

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
	return venus_send(v, cache) && venus_send(v, power);
}

static bool
venus_session_command(struct venus *v, uint32_t session, uint32_t *p, uint32_t command, uint32_t reply)
{
	const uint32_t request[] = { 12, command, session };
	int n = venus_send(v, request) ? venus_receive(v, reply, session, p) : -1;
	if (n < 4 || p[3]) {
		hakios_say("venus: HFI session %u command %#x reply %#x failed (%d words, error %#x)\n",
		    session, command, reply, n, n >= 4 ? p[3] : 0);
		return false;
	}
	hakios_say("venus: HFI session %u command %#x acknowledged by %#x\n", session, command, reply);
	return true;
}

static bool
venus_decode_configure(struct venus *v, uint32_t session, const struct venus_decode_plan *plan)
{
	unsigned first = 0;
	for (unsigned type = VENUS_BUFFER_INPUT; type <= VENUS_BUFFER_OUTPUT2; type++) {
		uint32_t count = plan->counts[type];
		const struct venus_hfi_buf_count counts = venus_buffer_count_actual(session, type, count);
		if (!venus_send(v, counts.words)) {
			return false;
		}
		if (type != VENUS_BUFFER_INPUT) {
			const struct venus_hfi_buf_size size = venus_buffer_size_actual(session, type,
			    plan->buffer[first].size);
			if (!venus_send(v, size.words)) {
				return false;
			}
		}
		first += count;
	}

	for (unsigned i = first; i < plan->count; i++) {
		const struct venus_hfi_set_buffer set = venus_set_buffer(session, &plan->buffer[i]);
		if (!venus_send(v, set.words)) {
			return false;
		}
	}
	return true;
}

static bool
venus_decode_wait(struct venus *v, uint32_t session, uint32_t *p, const struct venus_decode_plan *plan,
    uint8_t *frame)
{
	const uint32_t resume[] = { 12, VENUS_SESSION_CONTINUE, session };
	const uint32_t requirements[] = { 20, VENUS_SESSION_GET_PROPERTY, session, 1, VENUS_BUFFER_REQUIREMENTS };
	bool input_done = false, sequence_changed = false, checking_requirements = false;
	const struct venus_decode_buffer *output = NULL;
	for (unsigned i = 0; i < 2000 && (!input_done || !output || checking_requirements); i++) {
		int n = venus_read_message(v, p);
		if (n < 0) {
			return false;
		}
		if (n == 0) {
			sleep_us(1000);
			continue;
		}
		if (n < 3 || p[2] != session) {
			continue;
		}
		switch (p[1]) {
		case VENUS_EVENT_NOTIFY:
			hakios_say("venus: HFI decode event %#x data %#x %#x\n", p[3], p[4], p[5]);
			if (p[3] == VENUS_EVENT_SEQUENCE_CHANGED) {
				if (sequence_changed || (p[4] != VENUS_SEQUENCE_SUFFICIENT && p[4] != VENUS_SEQUENCE_INSUFFICIENT) ||
				    (n >= 10 && p[5] && p[6] == VENUS_FRAME_SIZE &&
				    (p[8] != HAKIOS_VENUS_PROBE_WIDTH || p[9] != HAKIOS_VENUS_PROBE_HEIGHT))) {
					hakios_say("venus: H.264 sequence requires buffer reconfiguration\n");
					return false;
				}
				sequence_changed = true;
				checking_requirements = p[4] == VENUS_SEQUENCE_INSUFFICIENT;
				if (!venus_send(v, checking_requirements ? requirements : resume)) {
					return false;
				}
			}
			break;
		case VENUS_SESSION_PROPERTY_INFO:
			if (checking_requirements) {
				struct venus_decode_plan required;
				if (!venus_plan_decode(&required, p, (unsigned)n, session, PAGE_SIZE,
				    sizeof(venus_probe_idr)) || !venus_decode_plan_fits(plan, &required)) {
					hakios_say("venus: H.264 sequence exceeds the mapped buffer requirements\n");
					return false;
				}
				checking_requirements = false;
				if (!venus_send(v, resume)) {
					return false;
				}
			}
			break;
		case VENUS_EMPTY_BUFFER_DONE:
			if (!venus_empty_done(p, (unsigned)n, &plan->buffer[0])) {
				hakios_say("venus: invalid EMPTY_BUFFER_DONE (%d words, error %#x)\n",
				    n, n >= 4 ? p[3] : 0);
				return false;
			}
			input_done = true;
			hakios_say("venus: H.264 EMPTY_BUFFER_DONE (status %#x)\n", p[3]);
			break;
		case VENUS_FILL_BUFFER_DONE: {
			int done = venus_fill_done(p, (unsigned)n, plan);
			if (n >= VENUS_FBD_WORDS) {
				hakios_say("venus: H.264 FILL_BUFFER_DONE stream %u error %#x flags %#x filled %u offset %u %ux%u tag %u IOVA %#x\n",
				    p[VENUS_FBD_STREAM], p[VENUS_FBD_ERROR], p[VENUS_FBD_FLAGS], p[VENUS_FBD_FILLED],
				    p[VENUS_FBD_OFFSET], p[VENUS_FBD_WIDTH], p[VENUS_FBD_HEIGHT],
				    p[VENUS_FBD_TAG], p[VENUS_FBD_ADDRESS]);
			}
			if (done < 0) {
				hakios_say("venus: invalid FILL_BUFFER_DONE (%d words)\n", n);
				return false;
			}
			if (done > 0) {
				output = &plan->buffer[p[VENUS_FBD_TAG]];
			}
			break;
		}
		default:
			break;
		}
	}
	if (!input_done || !output || checking_requirements) {
		hakios_say("venus: H.264 frame timed out: EMPTY_BUFFER_DONE %u, NV12 FILL_BUFFER_DONE %u, requirements pending %u\n",
		    input_done, output != NULL, checking_requirements);
		return false;
	}
	vm_offset_t pixels = v->payload + (output->iova - VENUS_PAYLOAD_IOVA);
	hakios_cache_invalidate(pixels, pixels + HAKIOS_VENUS_PROBE_BYTES);
	if (!venus_probe_pixels((const uint8_t *)pixels)) {
		const uint8_t *sample = (const uint8_t *)pixels;
		hakios_say("venus: NV12 pixel check failed (Y %u/%u, U/V %u/%u)\n",
		    sample[0], sample[HAKIOS_VENUS_PROBE_WIDTH / 2], sample[HAKIOS_VENUS_PROBE_Y_BYTES],
		    sample[HAKIOS_VENUS_PROBE_Y_BYTES + 1]);
		return false;
	}
	memcpy(frame, (const void *)pixels, HAKIOS_VENUS_PROBE_BYTES);
	hakios_say("venus: decoded and verified %ux%u NV12 (%u bytes)\n",
	    HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT, HAKIOS_VENUS_PROBE_BYTES);
	return true;
}

static bool
venus_decode_probe(struct venus *v, uint32_t session, uint32_t *p, unsigned words, uint8_t *frame)
{
	struct venus_decode_plan plan;
	if (!venus_plan_decode(&plan, p, words, session, PAGE_SIZE, sizeof(venus_probe_idr))) {
		hakios_say("venus: H.264 buffer requirements exceed probe limits or are invalid\n");
		return false;
	}
	if (!venus_map_payload(v, &plan)) {
		return false;
	}
	const struct venus_decode_buffer *input = &plan.buffer[0];
	memcpy((void *)(v->payload + (input->iova - VENUS_PAYLOAD_IOVA)), venus_probe_idr, sizeof(venus_probe_idr));
	hakios_cache_flush(v->payload, v->payload + v->payload_bytes);
	hakios_say("venus: H.264 payload DMA %u bytes, %u buffers (INPUT %u OUTPUT %u OUTPUT2 %u)\n",
	    plan.bytes, plan.count, plan.counts[VENUS_BUFFER_INPUT], plan.counts[VENUS_BUFFER_OUTPUT],
	    plan.counts[VENUS_BUFFER_OUTPUT2]);

	if (!venus_decode_configure(v, session, &plan) ||
	    !venus_session_command(v, session, p, VENUS_SESSION_LOAD_RESOURCES, VENUS_LOAD_RESOURCES_DONE) ||
	    !venus_session_command(v, session, p, VENUS_SESSION_START, VENUS_START_DONE)) {
		return false;
	}
	unsigned first_output = plan.counts[VENUS_BUFFER_INPUT];
	unsigned end_output = first_output + plan.counts[VENUS_BUFFER_OUTPUT] + plan.counts[VENUS_BUFFER_OUTPUT2];
	for (unsigned i = first_output; i < end_output; i++) {
		const struct venus_hfi_ftb fill = venus_fill_buffer(session, &plan.buffer[i], i);
		if (!venus_send(v, fill.words)) {
			return false;
		}
	}
	const struct venus_hfi_etb empty = venus_empty_buffer(session, input, sizeof(venus_probe_idr));
	hakios_say("venus: submitting H.264 IDR (%zu bytes) with EOS\n", sizeof(venus_probe_idr));
	bool decoded = venus_send(v, empty.words) && venus_decode_wait(v, session, p, &plan, frame);
	bool stopped = venus_session_command(v, session, p, VENUS_SESSION_STOP, VENUS_STOP_DONE) &&
	    venus_session_command(v, session, p, VENUS_SESSION_RELEASE_RESOURCES, VENUS_RELEASE_RESOURCES_DONE);
	return decoded && stopped;
}

static bool
venus_probe_session(struct venus *v, uint32_t *p, uint32_t session, uint32_t width, uint32_t height,
    bool linear_nv12, uint8_t *frame)
{
	const uint32_t open[] = { 20, VENUS_SESSION_INIT, session, VENUS_DECODER, VENUS_H264 };
	const struct venus_h264_nv12 config = venus_h264_nv12_config(session, width, height);
	const uint32_t requirements[] = { 20, VENUS_SESSION_GET_PROPERTY, session, 1, VENUS_BUFFER_REQUIREMENTS };
	const uint32_t work_mode[] = { 24, VENUS_SESSION_SET_PROPERTY, session, 1, VENUS_WORK_MODE, 1 };
	int n = venus_send(v, open) ? venus_receive(v, VENUS_SESSION_INIT_DONE, session, p) : -1;
	if (n < 5 || p[3]) {
		hakios_say("venus: H.264 SESSION_INIT_DONE invalid or failed (%d words, error %#x)\n",
		    n, n >= 5 ? p[3] : 0);
		return false;
	}
	hakios_say("venus: H.264 decode SESSION_INIT_DONE (%u properties)\n", p[4]);
	venus_capabilities(p + 5, n - 5, p[4]);

	bool configured = (!frame || venus_send(v, work_mode)) && venus_send(v, config.input_size);
	if (configured && linear_nv12) {
		hakios_say("venus: requesting H.264 Annex B, NV12 UBWC references on OUTPUT and linear NV12 on OUTPUT2 (%ux%u)\n", width, height);
		configured = venus_send(v, config.output_size) && venus_send(v, config.dpb_format) &&
		    venus_send(v, config.output_format) && venus_send(v, config.output_planes) &&
		    venus_send(v, config.primary) && venus_send(v, config.secondary) &&
		    venus_send(v, config.input_format);
	}
	n = configured && venus_send(v, requirements) ?
	    venus_receive(v, VENUS_SESSION_PROPERTY_INFO, session, p) : -1;
	bool reported = n > 0 && venus_hfi_is_bufreq(p, (unsigned)n, session);
	bool buffers = reported && (!linear_nv12 || venus_hfi_has_decode_buffers(p, (unsigned)n, session));
	if (reported) {
		for (unsigned at = VENUS_BUFREQ_HEADER_WORDS; at < (unsigned)n; at += VENUS_BUFREQ_WORDS) {
			hakios_say("venus: H.264 %ux%u buffer %#x size %u region %u hold %u min %u actual %u contiguous %u align %u\n",
			    width, height, p[at], p[at + 1], p[at + 2], p[at + 3], p[at + 4], p[at + 5], p[at + 6], p[at + 7]);
		}
		if (!buffers) {
			hakios_say("venus: missing or invalid H.264 INPUT, OUTPUT or OUTPUT2 buffer requirements\n");
		}
	} else {
		hakios_say("venus: H.264 buffer requirements unavailable (%d words)\n", n);
	}
	if (frame && (!buffers || !venus_decode_probe(v, session, p, (unsigned)n, frame))) {
		return false;
	}
	bool closed = venus_session_command(v, session, p, VENUS_SESSION_END, VENUS_SESSION_END_DONE);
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
		v->stream_changed = false;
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
		if ((gate->clear & 1) && (v->power_old[i] & 1) && gate->status_mask) {
			(void)venus_poll(reg, gate->status_mask, 0);
		}
	}
}

static bool
venus_stop(struct venus *v)
{
	if (v->pas_attempted && !venus_scm("SHUTDOWN", SCM_PAS_SHUTDOWN, SCM_ONE_VALUE, PAS_VENUS, 0, 0)) {
		hakios_say("venus: preserving power and DMA allocations because PAS did not stop\n");
		return false;
	}
	if (v->pas_attempted) {
		v->pas_attempted = false;
		hakios_say("venus: PAS 9 stopped\n");
		if (v->power_count) {
			venus_write(v->cc + VIDEO_CC_MVS0_GDSC, rd(v->cc + VIDEO_CC_MVS0_GDSC) | 1);
			(void)venus_poll(v->cc + VIDEO_CC_MVS0_GDSC, 1u << 31, 0);
		}
	}
	venus_low_free(&venus_kept_metadata, &v->metadata, PAGE_SIZE);
	if (!venus_unstream(v)) {
		hakios_say("venus: retaining DMA allocations after SMMU teardown failed\n");
		return false;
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
	venus_low_free(&venus_kept_queue, &v->queue_mem, VENUS_DMA_BYTES);
	if (v->tables) {
		kmem_free(kernel_map, v->tables, v->table_bytes);
	}
	if (v->payload) {
		kmem_free(kernel_map, v->payload, v->payload_bytes);
	}
	const vm_offset_t maps[] = { v->gcc, v->cc, v->regs, v->rsc, v->smmu, v->llcc };
	const vm_size_t sizes[] = { 0x10000, 0x10000, 0x200000, 0x4000, SMMU_LENGTH, 0x24000 };
	for (unsigned i = 0; i < sizeof(maps) / sizeof(maps[0]); i++) {
		if (maps[i]) {
			ml_io_unmap(maps[i], sizes[i]);
		}
	}
	return true;
}

#define VENUS_READY_FRAMES 32
#define VENUS_MAX_REPLAY_INPUTS 16
#define VENUS_MAX_SAVED_IDR_BYTES (2u * 1024u * 1024u)

struct venus_input_record {
	uint32_t bytes;
	uint32_t flags;
	uint64_t pts;
	uint64_t seq;
	bool valid;
	bool decoded;
};

struct venus_saved_input {
	void *data;
	uint32_t bytes;
	uint32_t flags;
	uint64_t pts;
	uint64_t seq;
};

struct venus_stream_session {
	uint32_t empty_done, fill_done, fill_bad, frames_ready;
	bool active;
	bool session_open;
	bool resources_loaded;
	bool started;
	bool draining;
	bool eos_seen;
	bool faulted;
	uint32_t session_id;
	uint32_t codec;
	uint32_t width;
	uint32_t height;
	uint32_t input_tag;
	uint32_t next_input;
	uint64_t input_seq;
	void *saved_idr;
	uint32_t saved_idr_bytes;
	uint32_t saved_idr_flags;
	uint64_t saved_idr_pts;
	uint64_t saved_idr_seq;
	bool saved_idr_decoded;
	unsigned seq_changes;
	bool seq_change_pending;
	bool reconfiguring;
	bool flushing;
	uint32_t seq_change_mode;
	struct venus_seq_change seq_change;
	struct venus_decode_plan plan;
	bool input_busy[VENUS_MAX_DECODE_BUFFERS];
	struct venus_input_record input_rec[VENUS_MAX_DECODE_BUFFERS];
	bool output_queued[VENUS_MAX_DECODE_BUFFERS];
	bool output_held[VENUS_MAX_DECODE_BUFFERS];
	struct venus_frame_info ready[VENUS_READY_FRAMES];
	unsigned ready_head;
	unsigned ready_tail;
	unsigned ready_count;
};

struct venus_enc_session {
	bool active;
	bool session_open;
	bool resources_loaded;
	bool started;
	bool draining;
	bool eos_seen;
	bool faulted;
	bool flushing;
	uint32_t session_id;
	uint32_t width;
	uint32_t height;
	uint32_t input_tag;
	uint32_t next_input;
	struct venus_decode_plan plan;
	bool input_busy[VENUS_MAX_DECODE_BUFFERS];
	bool output_queued[VENUS_MAX_DECODE_BUFFERS];
	bool output_held[VENUS_MAX_DECODE_BUFFERS];
	struct venus_enc_frame_info ready[VENUS_READY_FRAMES];
	unsigned ready_head;
	unsigned ready_tail;
	unsigned ready_count;
};

enum venus_slot_kind {
	VENUS_SLOT_NONE = 0,
	VENUS_SLOT_DECODE = 1,
	VENUS_SLOT_ENCODE = 2,
};

struct venus_slot {
	unsigned slot_index;
	uint32_t payload_iova;
	vm_offset_t payload;
	vm_size_t payload_bytes;
	int owner_pid;
	uint64_t last_activity_ns;
	enum venus_slot_kind kind;
	struct venus_stream_session dec;
	struct venus_enc_session enc;
};

static LCK_GRP_DECLARE(venus_lck_grp, "hakios-venus");
static LCK_MTX_DECLARE(venus_lock, &venus_lck_grp);
static uint8_t *venus_probe_frame;
static struct venus venus_hw;
static uint32_t *venus_hw_packet;
static uint32_t venus_last_session_id = 2;
static bool venus_needs_recovery;
static bool venus_idle_enabled;
static unsigned venus_recovery_failures;
static const char *venus_fw_slot;
static struct venus_slot venus_slots[VENUS_MAX_SESSIONS];

static int venus_stream_flush(struct venus_slot *slot);

static uint64_t
venus_now_ns(void)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns;
}

static struct venus_slot *
venus_slot_for_dev(dev_t dev)
{
	unsigned idx = (unsigned)minor(dev);
	if (idx >= VENUS_MAX_SESSIONS) {
		return NULL;
	}
	struct venus_slot *slot = &venus_slots[idx];
	slot->slot_index = idx;
	slot->payload_iova = venus_slot_iova(idx);
	return slot;
}

static struct venus_slot *
venus_find_slot_by_session(uint32_t session_id)
{
	if (!session_id) {
		return NULL;
	}
	for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
		struct venus_slot *slot = &venus_slots[i];
		if (slot->kind == VENUS_SLOT_DECODE && slot->dec.session_id == session_id) {
			return slot;
		}
		if (slot->kind == VENUS_SLOT_ENCODE && slot->enc.session_id == session_id) {
			return slot;
		}
	}
	return NULL;
}

static void
venus_mark_all_faulted(void)
{
	for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
		if (venus_slots[i].kind == VENUS_SLOT_DECODE) {
			venus_slots[i].dec.faulted = true;
		} else if (venus_slots[i].kind == VENUS_SLOT_ENCODE) {
			venus_slots[i].enc.faulted = true;
		}
	}
	venus_streaming_ready = false;
	venus_needs_recovery = true;
}

static bool
venus_any_slot_active(void)
{
	for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
		if (venus_slots[i].kind != VENUS_SLOT_NONE ||
		    venus_slots[i].dec.active || venus_slots[i].enc.active) {
			return true;
		}
	}
	return false;
}

void hakios_venus_park_dark(void);

void
hakios_venus_park_dark(void)
{
	if (!hakios_display_dark() || !lck_mtx_try_lock(&venus_lock)) {
		return;
	}
	if (venus_idle_enabled && venus_streaming_ready && !venus_any_slot_active() && hakios_display_dark()) {
		venus_streaming_ready = false;
		venus_needs_recovery = true;
		if (venus_stop(&venus_hw)) {
			memset(&venus_hw, 0, sizeof(venus_hw));
			hakios_say("venus: idle hardware stopped while dark\n");
		}
	}
	lck_mtx_unlock(&venus_lock);
}

static bool
venus_recover(void)
{
	if (venus_streaming_ready) {
		return true;
	}
	if (!venus_needs_recovery || !venus_hw_packet || !venus_fw_slot || venus_any_slot_active()) {
		return false;
	}
	hakios_say("venus: attempting firmware recovery\n");
	if (venus_hw.regs || venus_hw.pas_attempted || venus_hw.stream_changed ||
	    venus_hw.queue_mem || venus_hw.tables) {
		if (!venus_stop(&venus_hw)) {
			venus_needs_recovery = false;
			hakios_say("venus: firmware recovery aborted because shutdown failed\n");
			return false;
		}
		memset(&venus_hw, 0, sizeof(venus_hw));
	}
	for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
		if (venus_slots[i].payload) {
			kmem_free(kernel_map, venus_slots[i].payload, venus_slots[i].payload_bytes);
			venus_slots[i].payload = 0;
			venus_slots[i].payload_bytes = 0;
		}
	}
	struct venus_firmware fw = { 0 };
	if (!venus_firmware_read(venus_fw_slot, &fw)) {
		hakios_say("venus: firmware recovery could not read %s/venus.mdt on %s\n",
		    HAKIOS_FWPART_IMAGE, venus_fw_slot);
		venus_firmware_free(&fw);
		if (++venus_recovery_failures >= 3) {
			venus_needs_recovery = false;
		}
		return false;
	}
	const struct hakios_board *board = hakios_board();
	struct venus v = {
		.gcc = ml_io_map_unmappable(board->clocks.gcc, 0x10000, VM_WIMG_IO),
		.cc = ml_io_map_unmappable(VIDEO_CC, 0x10000, VM_WIMG_IO),
		.regs = ml_io_map_unmappable(VIDEO_BASE, 0x200000, VM_WIMG_IO),
		.rsc = ml_io_map_unmappable(board->rpmh.rsc, 0x4000, VM_WIMG_IO),
		.smmu = ml_io_map_unmappable(board->smmu.apps, SMMU_LENGTH, VM_WIMG_IO),
		.llcc = ml_io_map_unmappable(LLCC_BCAST, 0x24000, VM_WIMG_IO),
	};
	bool ok = false;
	if (!v.gcc || !v.cc || !v.regs || !v.rsc || !v.smmu || !v.llcc) {
		hakios_say("venus: firmware recovery failed to map registers\n");
	} else if (venus_power(&v) && venus_dma(&v, true) && venus_boot(&v, &fw) &&
	    venus_probe_hfi(&v, venus_hw_packet)) {
		ok = true;
	}
	venus_firmware_free(&fw);
	if (!ok) {
		(void)venus_stop(&v);
		if (++venus_recovery_failures >= 3) {
			venus_needs_recovery = false;
		}
		hakios_say("venus: firmware recovery failed\n");
		return false;
	}
	venus_hw = v;
	venus_last_session_id = 2;
	venus_recovery_failures = 0;
	for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
		venus_slots[i].slot_index = i;
		venus_slots[i].payload_iova = venus_slot_iova(i);
		venus_slots[i].owner_pid = 0;
		venus_slots[i].last_activity_ns = 0;
	}
	venus_streaming_ready = true;
	venus_needs_recovery = false;
	hakios_say("venus: firmware recovered\n");
	return true;
}

static void
venus_unmap_slot_payload(struct venus_slot *slot)
{
	venus_unmap_payload_at(&venus_hw, slot->slot_index, slot->payload_iova,
	    &slot->payload, &slot->payload_bytes);
}

static bool
venus_map_slot_payload(struct venus_slot *slot, const struct venus_decode_plan *plan)
{
	uint64_t others = 0;
	for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
		if (i != slot->slot_index) {
			others += venus_slots[i].payload_bytes;
		}
	}
	if (!venus_payload_fits(slot->slot_index, plan->bytes, others)) {
		hakios_say("venus: no room for %u bytes in session %u beside %llu\n", plan->bytes, slot->slot_index, others);
		return false;
	}
	return venus_map_payload_at(&venus_hw, slot->slot_index, slot->payload_iova,
	    &slot->payload, &slot->payload_bytes, plan);
}

static bool
venus_queue_output_buffers(struct venus_stream_session *s)
{
	unsigned first = s->plan.counts[VENUS_BUFFER_INPUT];
	unsigned end = first + s->plan.counts[VENUS_BUFFER_OUTPUT] + s->plan.counts[VENUS_BUFFER_OUTPUT2];
	if (end > s->plan.count || end > VENUS_MAX_DECODE_BUFFERS) {
		return false;
	}
	for (unsigned i = first; i < end; i++) {
		if (s->output_queued[i] || s->output_held[i]) {
			continue;
		}
		const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, &s->plan.buffer[i], i);
		if (!venus_send(&venus_hw, fill.words)) {
			return false;
		}
		s->output_queued[i] = true;
	}
	return true;
}

static void
venus_clear_saved_idr(struct venus_stream_session *s)
{
	if (s->saved_idr) {
		kfree_data(s->saved_idr, s->saved_idr_bytes);
		s->saved_idr = NULL;
	}
	s->saved_idr_bytes = 0;
	s->saved_idr_flags = 0;
	s->saved_idr_pts = 0;
	s->saved_idr_seq = 0;
	s->saved_idr_decoded = false;
}

static void
venus_free_saved_inputs(struct venus_saved_input *saved, unsigned count)
{
	for (unsigned i = 0; i < count; i++) {
		if (saved[i].data) {
			kfree_data(saved[i].data, saved[i].bytes);
			saved[i].data = NULL;
		}
	}
}

static void
venus_stream_handle_ebd(struct venus_stream_session *s, const uint32_t *pkt, unsigned words)
{
	if (s->empty_done++ == 0) {
		hakios_say("venus: stream first EMPTY_BUFFER_DONE (status %#x)\n", words >= 4 ? pkt[3] : 0);
	}
	if (words < 9) {
		return;
	}
	unsigned inputs = s->plan.counts[VENUS_BUFFER_INPUT];
	if (inputs > s->plan.count) {
		inputs = s->plan.count;
	}
	if (inputs > VENUS_MAX_DECODE_BUFFERS) {
		inputs = VENUS_MAX_DECODE_BUFFERS;
	}
	for (unsigned i = 0; i < inputs; i++) {
		if (s->plan.buffer[i].iova == pkt[7]) {
			s->input_busy[i] = false;
			break;
		}
	}
}

static void
venus_stream_mark_decoded(struct venus_stream_session *s, uint64_t pts)
{
	unsigned inputs = s->plan.counts[VENUS_BUFFER_INPUT];
	if (inputs > s->plan.count) {
		inputs = s->plan.count;
	}
	if (inputs > VENUS_MAX_DECODE_BUFFERS) {
		inputs = VENUS_MAX_DECODE_BUFFERS;
	}
	for (unsigned i = 0; i < inputs; i++) {
		if (s->input_rec[i].valid && s->input_rec[i].pts == pts) {
			s->input_rec[i].decoded = true;
		}
	}
	if (s->saved_idr && !s->saved_idr_decoded && s->saved_idr_pts == pts) {
		venus_clear_saved_idr(s);
	}
}

static void
venus_stream_handle_fbd(struct venus_stream_session *s, const uint32_t *pkt, unsigned words, bool requeue)
{
	struct venus_frame_info info;
	int r = venus_fill_done_ex(pkt, words, &s->plan, s->width, s->height, &info);
	if (s->fill_done++ == 0) {
		hakios_say("venus: stream first FILL_BUFFER_DONE (result %d, output2 %d, flags %#x, %ux%u, after %llu inputs)\n", r,
		    r < 0 ? -1 : (int)info.is_output2, r < 0 ? 0 : info.flags, s->width, s->height,
		    (unsigned long long)s->input_seq);
	}
	if (r < 0) {
		if (s->fill_bad++ < 4) {
			hakios_say("venus: stream FILL_BUFFER_DONE not usable (%d, %u words)\n", r, words);
		}
		if (words >= VENUS_FBD_WORDS && pkt[VENUS_FBD_TAG] < s->plan.count) {
			uint32_t tag = pkt[VENUS_FBD_TAG];
			const struct venus_decode_buffer *b = &s->plan.buffer[tag];
			if (b->type == VENUS_BUFFER_OUTPUT || b->type == VENUS_BUFFER_OUTPUT2) {
				s->output_queued[tag] = false;
				if (requeue) {
					const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, b, tag);
					if (venus_send(&venus_hw, fill.words)) {
						s->output_queued[tag] = true;
					}
				}
			}
		}
		return;
	}
	s->output_queued[info.tag] = false;
	if (info.is_output2) {
		if (info.flags & VENUS_FLAG_EOS) {
			s->eos_seen = true;
		}
		if (r > 0 && s->ready_count < VENUS_READY_FRAMES) {
			venus_stream_mark_decoded(s, info.pts);
			if (s->frames_ready++ == 0) {
				hakios_say("venus: stream first decoded frame ready (pts %lld)\n", (long long)info.pts);
			}
			s->output_held[info.tag] = true;
			s->ready[s->ready_tail] = info;
			s->ready_tail = (s->ready_tail + 1) % VENUS_READY_FRAMES;
			s->ready_count++;
			return;
		}
		if (r == 0 && (info.flags & (VENUS_FLAG_DECODE_ONLY | VENUS_FLAG_DROP_FRAME)) &&
		    info.pts != 0 && s->ready_count < VENUS_READY_FRAMES) {
			venus_stream_mark_decoded(s, info.pts);
			info.filled = 0;
			info.flags |= VENUS_FLAG_DROP_FRAME;
			s->ready[s->ready_tail] = info;
			s->ready_tail = (s->ready_tail + 1) % VENUS_READY_FRAMES;
			s->ready_count++;
		}
	}
	if (requeue) {
		const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, &s->plan.buffer[info.tag], info.tag);
		if (venus_send(&venus_hw, fill.words)) {
			s->output_queued[info.tag] = true;
		}
	}
}

static void
venus_enc_handle_ebd(struct venus_enc_session *s, const uint32_t *pkt, unsigned words)
{
	if (words < 9) {
		return;
	}
	unsigned inputs = s->plan.counts[VENUS_BUFFER_INPUT];
	if (inputs > s->plan.count) {
		inputs = s->plan.count;
	}
	if (inputs > VENUS_MAX_DECODE_BUFFERS) {
		inputs = VENUS_MAX_DECODE_BUFFERS;
	}
	for (unsigned i = 0; i < inputs; i++) {
		if (s->plan.buffer[i].iova == pkt[7]) {
			s->input_busy[i] = false;
			break;
		}
	}
}

static void
venus_enc_handle_fbd(struct venus_enc_session *s, const uint32_t *pkt, unsigned words, bool requeue)
{
	struct venus_enc_frame_info info;
	int r = venus_enc_fill_done(pkt, words, &s->plan, &info);
	if (r < 0) {
		if (words >= VENUS_ENC_FBD_WORDS && pkt[VENUS_ENC_FBD_TAG] < s->plan.count) {
			uint32_t tag = pkt[VENUS_ENC_FBD_TAG];
			const struct venus_decode_buffer *b = &s->plan.buffer[tag];
			if (b->type == VENUS_BUFFER_OUTPUT) {
				s->output_queued[tag] = false;
				if (requeue) {
					const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, b, tag);
					if (venus_send(&venus_hw, fill.words)) {
						s->output_queued[tag] = true;
					}
				}
			}
		}
		return;
	}
	s->output_queued[info.tag] = false;
	if (info.flags & VENUS_FLAG_EOS) {
		s->eos_seen = true;
	}
	if (r > 0 && s->ready_count < VENUS_READY_FRAMES) {
		s->output_held[info.tag] = true;
		s->ready[s->ready_tail] = info;
		s->ready_tail = (s->ready_tail + 1) % VENUS_READY_FRAMES;
		s->ready_count++;
		return;
	}
	if (r == 0 && (info.flags & VENUS_FLAG_DROP_FRAME) &&
	    info.pts != 0 && s->ready_count < VENUS_READY_FRAMES) {
		info.filled = 0;
		s->ready[s->ready_tail] = info;
		s->ready_tail = (s->ready_tail + 1) % VENUS_READY_FRAMES;
		s->ready_count++;
	}
	if (requeue) {
		const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, &s->plan.buffer[info.tag], info.tag);
		if (venus_send(&venus_hw, fill.words)) {
			s->output_queued[info.tag] = true;
		}
	}
}

static void
venus_dispatch_message(const uint32_t *pkt, unsigned words)
{
	if (words < 3) {
		return;
	}
	struct venus_slot *slot = venus_find_slot_by_session(pkt[2]);
	if (!slot) {
		return;
	}
	if (pkt[1] == VENUS_EVENT_NOTIFY && words >= 6 && pkt[3] == 2) {
		if (slot->kind == VENUS_SLOT_DECODE) {
			slot->dec.faulted = true;
		} else if (slot->kind == VENUS_SLOT_ENCODE) {
			slot->enc.faulted = true;
		}
		return;
	}
	if (slot->kind == VENUS_SLOT_DECODE) {
		struct venus_stream_session *s = &slot->dec;
		switch (pkt[1]) {
		case VENUS_EMPTY_BUFFER_DONE:
			venus_stream_handle_ebd(s, pkt, words);
			break;
		case VENUS_FILL_BUFFER_DONE:
			venus_stream_handle_fbd(s, pkt, words,
			    venus_fbd_should_requeue(s->seq_change_pending, s->reconfiguring, s->flushing));
			break;
		case VENUS_EVENT_NOTIFY:
			if (words >= 5 && pkt[3] == VENUS_EVENT_SEQUENCE_CHANGED) {
				struct venus_seq_change seq;
				venus_parse_seq_changed(pkt, words, &seq);
				s->seq_change_pending = true;
				s->seq_change_mode = pkt[4];
				s->seq_change = seq;
			}
			break;
		default:
			break;
		}
	} else if (slot->kind == VENUS_SLOT_ENCODE) {
		struct venus_enc_session *s = &slot->enc;
		switch (pkt[1]) {
		case VENUS_EMPTY_BUFFER_DONE:
			venus_enc_handle_ebd(s, pkt, words);
			break;
		case VENUS_FILL_BUFFER_DONE:
			venus_enc_handle_fbd(s, pkt, words, !s->flushing);
			break;
		default:
			break;
		}
	}
}

static int
venus_pump_messages(void)
{
	for (unsigned iter = 0; iter < 256; iter++) {
		int n = venus_read_message(&venus_hw, venus_hw_packet);
		if (n < 0) {
			venus_mark_all_faulted();
			return -1;
		}
		if (n == 0) {
			return 0;
		}
		venus_dispatch_message(venus_hw_packet, (unsigned)n);
	}
	return 0;
}

static bool
venus_stream_reconfigure(struct venus_slot *slot, uint32_t mode)
{
	struct venus_stream_session *s = &slot->dec;
	const uint32_t resume[] = { 12, VENUS_SESSION_CONTINUE, s->session_id };
	s->reconfiguring = true;
	if (mode == VENUS_SEQUENCE_SUFFICIENT) {
		s->reconfiguring = false;
		(void)venus_queue_output_buffers(s);
		return venus_send(&venus_hw, resume);
	}
	if (mode != VENUS_SEQUENCE_INSUFFICIENT || !venus_dims_valid(s->width, s->height)) {
		s->reconfiguring = false;
		return false;
	}
	const struct venus_h264_nv12 config = venus_nv12_config(s->session_id, s->codec, s->width, s->height, 128, 32);
	const uint32_t requirements[] = { 20, VENUS_SESSION_GET_PROPERTY, s->session_id, 1, VENUS_BUFFER_REQUIREMENTS };
	bool sent = venus_send(&venus_hw, config.output_size) && venus_send(&venus_hw, config.output_planes) &&
	    venus_send(&venus_hw, requirements);
	int n = sent ? venus_receive(&venus_hw, VENUS_SESSION_PROPERTY_INFO, s->session_id, venus_hw_packet) : -1;
	if (n <= 0) {
		s->reconfiguring = false;
		return false;
	}
	struct venus_decode_plan *required = kalloc_data(sizeof(*required), Z_WAITOK);
	if (!required) {
		s->reconfiguring = false;
		return false;
	}
	if (!venus_plan_decode_ex(required, venus_hw_packet, (unsigned)n, s->session_id, PAGE_SIZE, 0, s->width, s->height)) {
		kfree_data(required, sizeof(*required));
		s->reconfiguring = false;
		return false;
	}
	venus_plan_rebase(required, slot->payload_iova);
	if (venus_decode_plan_fits(&s->plan, required)) {
		kfree_data(required, sizeof(*required));
		s->reconfiguring = false;
		(void)venus_queue_output_buffers(s);
		return venus_send(&venus_hw, resume);
	}
	struct venus_saved_input saved[VENUS_MAX_REPLAY_INPUTS];
	unsigned saved_count = 0;
	unsigned old_inputs = s->plan.counts[VENUS_BUFFER_INPUT];
	if (old_inputs > s->plan.count) {
		old_inputs = s->plan.count;
	}
	if (old_inputs > VENUS_MAX_DECODE_BUFFERS) {
		old_inputs = VENUS_MAX_DECODE_BUFFERS;
	}
	uint64_t min_seq = 0;
	if (s->saved_idr && !s->saved_idr_decoded && s->saved_idr_bytes > 0) {
		void *copy = kalloc_data(s->saved_idr_bytes, Z_WAITOK);
		if (!copy) {
			kfree_data(required, sizeof(*required));
			s->reconfiguring = false;
			return false;
		}
		memcpy(copy, s->saved_idr, s->saved_idr_bytes);
		saved[saved_count++] = (struct venus_saved_input){
			.data = copy,
			.bytes = s->saved_idr_bytes,
			.flags = s->saved_idr_flags & ~VENUS_FLAG_EOS,
			.pts = s->saved_idr_pts,
			.seq = s->saved_idr_seq,
		};
		min_seq = s->saved_idr_seq + 1;
	} else {
		for (unsigned i = 0; i < old_inputs; i++) {
			if (s->input_rec[i].valid && !s->input_rec[i].decoded &&
			    (s->input_rec[i].flags & VENUS_FLAG_SYNCFRAME) &&
			    !(s->input_rec[i].flags & VENUS_FLAG_EOS) &&
			    (!min_seq || s->input_rec[i].seq < min_seq)) {
				min_seq = s->input_rec[i].seq;
			}
		}
	}
	if (min_seq) {
		for (unsigned i = 0; i < old_inputs && saved_count < VENUS_MAX_REPLAY_INPUTS; i++) {
			const struct venus_input_record *rec = &s->input_rec[i];
			if (!rec->valid || rec->decoded || !rec->bytes || (rec->flags & VENUS_FLAG_EOS) ||
			    rec->seq < min_seq) {
				continue;
			}
			const struct venus_decode_buffer *b = &s->plan.buffer[i];
			if (b->iova < slot->payload_iova) {
				continue;
			}
			uint64_t off = b->iova - slot->payload_iova;
			if (off > slot->payload_bytes || rec->bytes > slot->payload_bytes - off) {
				continue;
			}
			void *copy = kalloc_data(rec->bytes, Z_WAITOK);
			if (!copy) {
				venus_free_saved_inputs(saved, saved_count);
				kfree_data(required, sizeof(*required));
				s->reconfiguring = false;
				return false;
			}
			memcpy(copy, (const void *)(slot->payload + (vm_offset_t)off), rec->bytes);
			saved[saved_count++] = (struct venus_saved_input){
				.data = copy,
				.bytes = rec->bytes,
				.flags = rec->flags,
				.pts = rec->pts,
				.seq = rec->seq,
			};
		}
	}
	for (unsigned i = 1; i < saved_count; i++) {
		struct venus_saved_input key = saved[i];
		unsigned j = i;
		while (j > 0 && saved[j - 1].seq > key.seq) {
			saved[j] = saved[j - 1];
			j--;
		}
		saved[j] = key;
	}
	const struct venus_hfi_flush flush = venus_session_flush(s->session_id, VENUS_FLUSH_ALL);
	s->flushing = true;
	bool flush_ok = venus_send(&venus_hw, flush.words) &&
	    venus_receive(&venus_hw, VENUS_FLUSH_DONE, s->session_id, venus_hw_packet) >= 4 && !venus_hw_packet[3];
	s->flushing = false;
	if (!flush_ok) {
		venus_free_saved_inputs(saved, saved_count);
		kfree_data(required, sizeof(*required));
		s->reconfiguring = false;
		return false;
	}
	unsigned first_internal = s->plan.counts[VENUS_BUFFER_INPUT] + s->plan.counts[VENUS_BUFFER_OUTPUT] +
	    s->plan.counts[VENUS_BUFFER_OUTPUT2];
	for (unsigned i = first_internal; i < s->plan.count; i++) {
		const struct venus_hfi_release_buffer rel = venus_release_buffer(s->session_id, &s->plan.buffer[i]);
		if (!venus_send(&venus_hw, rel.words) ||
		    venus_receive(&venus_hw, VENUS_RELEASE_BUFFERS_DONE, s->session_id, venus_hw_packet) < 4 ||
		    venus_hw_packet[3]) {
			venus_free_saved_inputs(saved, saved_count);
			kfree_data(required, sizeof(*required));
			s->reconfiguring = false;
			return false;
		}
	}
	venus_unmap_slot_payload(slot);
	if (!venus_map_slot_payload(slot, required)) {
		venus_free_saved_inputs(saved, saved_count);
		kfree_data(required, sizeof(*required));
		s->reconfiguring = false;
		return false;
	}
	hakios_cache_flush(slot->payload, slot->payload + slot->payload_bytes);
	s->plan = *required;
	kfree_data(required, sizeof(*required));
	memset(s->input_busy, 0, sizeof(s->input_busy));
	memset(s->input_rec, 0, sizeof(s->input_rec));
	venus_clear_saved_idr(s);
	s->next_input = 0;
	memset(s->output_queued, 0, sizeof(s->output_queued));
	memset(s->output_held, 0, sizeof(s->output_held));
	s->ready_head = s->ready_tail = s->ready_count = 0;
	s->reconfiguring = false;
	if (!venus_decode_configure(&venus_hw, s->session_id, &s->plan) ||
	    !venus_queue_output_buffers(s) ||
	    !venus_send(&venus_hw, resume)) {
		venus_free_saved_inputs(saved, saved_count);
		return false;
	}
	unsigned new_inputs = s->plan.counts[VENUS_BUFFER_INPUT];
	if (new_inputs > s->plan.count) {
		new_inputs = s->plan.count;
	}
	if (new_inputs > VENUS_MAX_DECODE_BUFFERS) {
		new_inputs = VENUS_MAX_DECODE_BUFFERS;
	}
	unsigned max_replay = new_inputs > 1 ? new_inputs - 1 : new_inputs;
	unsigned replayed_count = 0;
	for (unsigned i = 0; i < saved_count && i < max_replay; i++) {
		const struct venus_decode_buffer *b = &s->plan.buffer[i];
		if (saved[i].bytes > b->size || b->iova < slot->payload_iova) {
			break;
		}
		uint64_t off = b->iova - slot->payload_iova;
		if (off > slot->payload_bytes || saved[i].bytes > slot->payload_bytes - off) {
			break;
		}
		vm_offset_t dst = slot->payload + (vm_offset_t)off;
		memcpy((void *)dst, saved[i].data, saved[i].bytes);
		hakios_cache_flush(dst, dst + saved[i].bytes);
		const struct venus_hfi_etb empty = venus_empty_buffer_ex(s->session_id, b,
		    saved[i].bytes, saved[i].pts, saved[i].flags, ++s->input_tag);
		if (!venus_send(&venus_hw, empty.words)) {
			venus_free_saved_inputs(saved, saved_count);
			return false;
		}
		s->input_busy[i] = true;
		s->input_rec[i] = (struct venus_input_record){
			.bytes = saved[i].bytes,
			.flags = saved[i].flags,
			.pts = saved[i].pts,
			.seq = ++s->input_seq,
			.valid = true,
			.decoded = false,
		};
		replayed_count++;
	}
	if (new_inputs > 0) {
		s->next_input = replayed_count % new_inputs;
	}
	hakios_say("venus: stream reconfig %ux%u -> %u bytes (%u buffers, replayed %u)\n",
	    s->width, s->height, s->plan.bytes, s->plan.count, replayed_count);
	venus_free_saved_inputs(saved, saved_count);
	return true;
}

static bool
venus_stream_apply_seq_change(struct venus_slot *slot)
{
	struct venus_stream_session *s = &slot->dec;
	if (!s->seq_change_pending) {
		return true;
	}
	struct venus_seq_change seq = s->seq_change;
	uint32_t mode = s->seq_change_mode;
	s->seq_change_pending = false;
	enum venus_seq_step step = venus_seq_change_step(mode, &seq);
	bool say = s->seq_changes++ < 4;
	if (say) {
		hakios_say("venus: stream slot %u sequence changed (mode %#x, size %d %ux%u, depth %d %u, step %d)\n",
		    slot->slot_index, mode, seq.has_size, seq.width, seq.height, seq.has_bit_depth, seq.bit_depth,
		    (int)step);
	}
	if (step == VENUS_SEQ_REJECT) {
		return false;
	}
	if (seq.has_size) {
		s->width = seq.width;
		s->height = seq.height;
	}
	if (!venus_stream_reconfigure(slot, mode)) {
		return false;
	}
	if (say) {
		hakios_say("venus: stream slot %u resumed after sequence change (%u inputs, %u outputs filled)\n",
		    slot->slot_index, s->empty_done, s->fill_done);
	}
	return true;
}

static int
venus_stream_pump(struct venus_slot *slot)
{
	struct venus_stream_session *s = &slot->dec;
	if (venus_pump_messages() < 0 || s->faulted) {
		return -1;
	}
	if (s->seq_change_pending && !venus_stream_apply_seq_change(slot)) {
		s->faulted = true;
		return -1;
	}
	if (venus_fbd_should_requeue(s->seq_change_pending, s->reconfiguring, s->flushing)) {
		(void)venus_queue_output_buffers(s);
	}
	return 0;
}

static void
venus_stream_teardown(struct venus_slot *slot)
{
	struct venus_stream_session *s = &slot->dec;
	hakios_say("venus: stream teardown: %u inputs done, %u outputs filled (%u unusable), %u frames ready%s\n",
	    s->empty_done, s->fill_done, s->fill_bad, s->frames_ready, s->faulted ? ", faulted" : "");
	bool clean = venus_streaming_ready && !s->faulted;
	s->flushing = true;
	if (clean && s->started) {
		clean = venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
		    VENUS_SESSION_STOP, VENUS_STOP_DONE);
		s->started = false;
	}
	if (clean && s->resources_loaded) {
		clean = venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
		    VENUS_SESSION_RELEASE_RESOURCES, VENUS_RELEASE_RESOURCES_DONE);
		s->resources_loaded = false;
	}
	if (clean && s->session_open) {
		clean = venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
		    VENUS_SESSION_END, VENUS_SESSION_END_DONE);
		s->session_open = false;
	}
	if (clean) {
		venus_unmap_slot_payload(slot);
	} else {
		venus_streaming_ready = false;
		venus_needs_recovery = true;
		hakios_say("venus: stream faulted, scheduling firmware recovery\n");
	}
	venus_clear_saved_idr(s);
	memset(s, 0, sizeof(*s));
	slot->kind = VENUS_SLOT_NONE;
	slot->owner_pid = 0;
	slot->last_activity_ns = 0;
}

static bool
venus_try_preempt_idle_slot(struct venus_slot *slot, int caller_pid)
{
	if (slot->kind != VENUS_SLOT_DECODE || !slot->dec.active) {
		return false;
	}
	if (slot->owner_pid == 0 || slot->owner_pid == caller_pid) {
		return false;
	}
	if (!venus_fbd_should_requeue(slot->dec.seq_change_pending, slot->dec.reconfiguring, slot->dec.flushing)) {
		return false;
	}
	uint64_t now = venus_now_ns();
	uint64_t idle_ns = now > slot->last_activity_ns ? now - slot->last_activity_ns : 0;
	if (idle_ns < VENUS_KERNEL_IDLE_EVICT_NS) {
		return false;
	}
	hakios_say("venus: preempting idle decode slot %u (pid %d -> %d, idle %llu ms)\n",
	    slot->slot_index, slot->owner_pid, caller_pid, (unsigned long long)(idle_ns / 1000000ULL));
	venus_stream_teardown(slot);
	return slot->kind == VENUS_SLOT_NONE;
}

static int
venus_stream_create(struct venus_slot *slot, struct venus_session_params *params, int caller_pid)
{
	struct venus_stream_session *s = &slot->dec;
	if ((!venus_streaming_ready && !venus_needs_recovery) || !venus_hw_packet) {
		return ENODEV;
	}
	uint32_t hfi_codec = 0;
	if (params->codec == VENUS_CODEC_H264) {
		hfi_codec = VENUS_H264;
	} else if (params->codec == VENUS_CODEC_HEVC) {
		hfi_codec = VENUS_HEVC;
	} else {
		return EINVAL;
	}
	if (!params->width || !params->height) {
		return EINVAL;
	}
	if (!venus_dims_valid(params->width, params->height)) {
		return ENOTSUP;
	}
	if (slot->kind != VENUS_SLOT_NONE || s->active) {
		if (!venus_try_preempt_idle_slot(slot, caller_pid)) {
			return EBUSY;
		}
	}
	if (!venus_streaming_ready && !venus_recover()) {
		return ENODEV;
	}
	if (!venus_hw.hfi) {
		return ENODEV;
	}

	bool stale_fault = venus_hfi_fault(&venus_hw, rd(venus_hw.regs + WRAPPER + 0x0c));
	if (!stale_fault && venus_pump_messages() < 0) {
		stale_fault = true;
	}
	if (stale_fault) {
		venus_mark_all_faulted();
		if (venus_any_slot_active() || !venus_recover()) {
			return EIO;
		}
	}

	hakios_say("venus: stream create slot %u codec %u %ux%u\n", slot->slot_index,
	    params->codec, params->width, params->height);
	memset(s, 0, sizeof(*s));
	slot->kind = VENUS_SLOT_DECODE;
	slot->owner_pid = caller_pid;
	slot->last_activity_ns = venus_now_ns();
	venus_last_session_id = venus_next_session_id(venus_last_session_id);
	s->session_id = venus_last_session_id;
	s->codec = hfi_codec;
	s->width = params->width;
	s->height = params->height;
	const uint32_t open[] = { 20, VENUS_SESSION_INIT, s->session_id, VENUS_DECODER, hfi_codec };
	int n = venus_send(&venus_hw, open) ?
	    venus_receive(&venus_hw, VENUS_SESSION_INIT_DONE, s->session_id, venus_hw_packet) : -1;
	if (n < 5 || venus_hw_packet[3]) {
		hakios_say("venus: stream session init failed (%d)\n", n);
		s->faulted = true;
		venus_stream_teardown(slot);
		return EIO;
	}
	s->session_open = true;

	const struct venus_h264_nv12 config = venus_nv12_config(s->session_id, hfi_codec, s->width, s->height, 128, 32);
	const uint32_t work_mode[] = { 24, VENUS_SESSION_SET_PROPERTY, s->session_id, 1, VENUS_WORK_MODE, 1 };
	const struct venus_hfi_output_order order = venus_output_order(s->session_id, VENUS_OUTPUT_ORDER_DECODE);
	const uint32_t requirements[] = { 20, VENUS_SESSION_GET_PROPERTY, s->session_id, 1, VENUS_BUFFER_REQUIREMENTS };
	bool ok = venus_send(&venus_hw, work_mode) && venus_send(&venus_hw, order.words) &&
	    venus_send(&venus_hw, config.input_size) &&
	    venus_send(&venus_hw, config.output_size) && venus_send(&venus_hw, config.dpb_format) &&
	    venus_send(&venus_hw, config.output_format) && venus_send(&venus_hw, config.output_planes) &&
	    venus_send(&venus_hw, config.primary) && venus_send(&venus_hw, config.secondary) &&
	    venus_send(&venus_hw, config.input_format) && venus_send(&venus_hw, requirements);
	n = ok ? venus_receive(&venus_hw, VENUS_SESSION_PROPERTY_INFO, s->session_id, venus_hw_packet) : -1;
	if (n <= 0) {
		hakios_say("venus: stream buffer requirements failed (%d words)\n", n);
		s->faulted = true;
		venus_stream_teardown(slot);
		return EIO;
	}
	if (!venus_plan_decode_ex(&s->plan, venus_hw_packet, (unsigned)n, s->session_id,
	    PAGE_SIZE, 0, s->width, s->height)) {
		hakios_say("venus: stream buffer plan failed (%d words)\n", n);
		venus_stream_teardown(slot);
		return EIO;
	}
	venus_plan_rebase(&s->plan, slot->payload_iova);
	hakios_say("venus: stream mapping payload %u bytes (%u buffers)\n", s->plan.bytes, s->plan.count);
	if (!venus_map_slot_payload(slot, &s->plan)) {
		hakios_say("venus: stream payload map failed\n");
		venus_stream_teardown(slot);
		return ENOMEM;
	}
	hakios_cache_flush(slot->payload, slot->payload + slot->payload_bytes);
	if (!venus_decode_configure(&venus_hw, s->session_id, &s->plan) ||
	    !venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
	    VENUS_SESSION_LOAD_RESOURCES, VENUS_LOAD_RESOURCES_DONE)) {
		hakios_say("venus: stream load resources failed\n");
		s->faulted = true;
		venus_stream_teardown(slot);
		return EIO;
	}
	s->resources_loaded = true;
	if (!venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
	    VENUS_SESSION_START, VENUS_START_DONE)) {
		hakios_say("venus: stream start failed\n");
		s->faulted = true;
		venus_stream_teardown(slot);
		return EIO;
	}
	s->started = true;
	if (!venus_queue_output_buffers(s)) {
		hakios_say("venus: stream output queue failed\n");
		s->faulted = true;
		venus_stream_teardown(slot);
		return EIO;
	}
	params->min_input_bytes = s->plan.buffer[0].size;
	params->min_output_bytes = venus_nv12_frame_bytes(s->width, s->height);
	s->active = true;
	slot->last_activity_ns = venus_now_ns();
	hakios_say("venus: stream ready (slot %u, %ux%u, %u bytes, decode order)\n",
	    slot->slot_index, s->width, s->height, s->plan.bytes);
	return 0;
}

static int
venus_stream_find_input(struct venus_slot *slot)
{
	struct venus_stream_session *s = &slot->dec;
	for (unsigned wait = 0; wait < 10; wait++) {
		if (venus_stream_pump(slot) < 0) {
			return -1;
		}
		unsigned inputs = s->plan.counts[VENUS_BUFFER_INPUT];
		if (inputs > s->plan.count) {
			inputs = s->plan.count;
		}
		if (inputs > VENUS_MAX_DECODE_BUFFERS) {
			inputs = VENUS_MAX_DECODE_BUFFERS;
		}
		for (unsigned off = 0; off < inputs; off++) {
			unsigned i = (s->next_input + off) % inputs;
			if (!s->input_busy[i]) {
				s->next_input = (i + 1) % inputs;
				return (int)i;
			}
		}
		if (wait + 1 < 10) {
			sleep_us(1000);
		}
	}
	return -2;
}

static int
venus_stream_decode(struct venus_slot *slot, const struct venus_decode_req *req)
{
	struct venus_stream_session *s = &slot->dec;
	if (!s->active || !s->started) {
		return EINVAL;
	}
	if (s->faulted || !slot->payload) {
		return EIO;
	}
	if (!(req->flags & VENUS_FRAME_FLAG_EOS) && (s->draining || s->eos_seen)) {
		int ferr = venus_stream_flush(slot);
		if (ferr) {
			return ferr;
		}
	}
	if (venus_stream_pump(slot) < 0) {
		return EIO;
	}
	int idx = venus_stream_find_input(slot);
	if (idx == -1) {
		return EIO;
	}
	if (idx < 0) {
		return EAGAIN;
	}
	if ((unsigned)idx >= s->plan.count) {
		return EIO;
	}
	const struct venus_decode_buffer *b = &s->plan.buffer[idx];
	if (req->input_bytes > b->size) {
		return EMSGSIZE;
	}
	if (b->iova < slot->payload_iova) {
		return EIO;
	}
	uint64_t off = b->iova - slot->payload_iova;
	if (off > slot->payload_bytes || req->input_bytes > slot->payload_bytes - off) {
		return EIO;
	}
	vm_offset_t dst = slot->payload + (vm_offset_t)off;
	if (req->input_bytes > 0) {
		if (!req->input_addr) {
			return EINVAL;
		}
		int err = copyin((user_addr_t)req->input_addr, (void *)dst, req->input_bytes);
		if (err) {
			return err;
		}
		hakios_cache_flush(dst, dst + req->input_bytes);
	}
	uint32_t flags = VENUS_FLAG_END_OF_FRAME;
	if (req->flags & VENUS_FRAME_FLAG_EOS) {
		flags |= VENUS_FLAG_EOS;
		s->draining = true;
	}
	if (req->flags & VENUS_FRAME_FLAG_CONFIG) {
		flags |= VENUS_FLAG_CODECCONFIG;
	}
	if (req->flags & VENUS_FRAME_FLAG_KEYFRAME) {
		flags |= VENUS_FLAG_SYNCFRAME;
	}
	const struct venus_hfi_etb empty = venus_empty_buffer_ex(s->session_id, b, req->input_bytes,
	    (uint64_t)req->pts, flags, ++s->input_tag);
	if (!venus_send(&venus_hw, empty.words)) {
		s->faulted = true;
		return EIO;
	}
	s->input_busy[idx] = true;
	slot->last_activity_ns = venus_now_ns();
	uint64_t seq = ++s->input_seq;
	s->input_rec[idx] = (struct venus_input_record){
		.bytes = req->input_bytes,
		.flags = flags,
		.pts = (uint64_t)req->pts,
		.seq = seq,
		.valid = req->input_bytes > 0,
		.decoded = false,
	};
	if ((flags & VENUS_FLAG_SYNCFRAME) && !(flags & VENUS_FLAG_EOS) &&
	    req->input_bytes > 0 && req->input_bytes <= VENUS_MAX_SAVED_IDR_BYTES) {
		void *copy = kalloc_data(req->input_bytes, Z_WAITOK);
		if (copy) {
			memcpy(copy, (const void *)dst, req->input_bytes);
			venus_clear_saved_idr(s);
			s->saved_idr = copy;
			s->saved_idr_bytes = req->input_bytes;
			s->saved_idr_flags = flags;
			s->saved_idr_pts = (uint64_t)req->pts;
			s->saved_idr_seq = seq;
			s->saved_idr_decoded = false;
		}
	}
	if (venus_stream_pump(slot) < 0) {
		return EIO;
	}
	return 0;
}

static int
venus_stream_dequeue(struct venus_slot *slot, struct venus_dequeue_req *req)
{
	struct venus_stream_session *s = &slot->dec;
	if (!s->active || !s->started) {
		return EINVAL;
	}
	if (s->faulted || !slot->payload) {
		return EIO;
	}
	unsigned timeout_ms = req->timeout_ms > 5000 ? 5000 : req->timeout_ms;
	uint32_t session_id = s->session_id;
	for (unsigned elapsed = 0; elapsed <= timeout_ms; elapsed++) {
		if (venus_stream_pump(slot) < 0) {
			return EIO;
		}
		if (s->ready_count > 0 || s->eos_seen) {
			break;
		}
		if (elapsed < timeout_ms) {
			lck_mtx_unlock(&venus_lock);
			sleep_us(1000);
			lck_mtx_lock(&venus_lock);
			if (slot->kind != VENUS_SLOT_DECODE || !s->active || !s->started || s->session_id != session_id) {
				return ESTALE;
			}
			if (s->faulted || !slot->payload) {
				return EIO;
			}
		}
	}
	if (s->ready_count == 0) {
		if (s->eos_seen) {
			req->output_bytes = 0;
			req->flags = VENUS_FRAME_FLAG_EOS;
			return 0;
		}
		return EAGAIN;
	}
	const struct venus_frame_info *info = &s->ready[s->ready_head];
	if (!info->filled && (info->flags & (VENUS_FLAG_DECODE_ONLY | VENUS_FLAG_DROP_FRAME))) {
		req->output_bytes = 0;
		req->pts = (int64_t)info->pts;
		req->flags = VENUS_FRAME_FLAG_DROP;
		if (info->flags & VENUS_FLAG_EOS) {
			req->flags |= VENUS_FRAME_FLAG_EOS;
		}
		s->ready_head = (s->ready_head + 1) % VENUS_READY_FRAMES;
		s->ready_count--;
		return 0;
	}
	if (info->tag >= s->plan.count) {
		s->faulted = true;
		return EIO;
	}
	const struct venus_decode_buffer *b = &s->plan.buffer[info->tag];
	uint32_t buf_w = s->width > info->width ? s->width : info->width;
	uint32_t buf_h = s->height > info->height ? s->height : info->height;
	uint32_t stride = venus_nv12_stride(buf_w);
	uint32_t scanlines = venus_nv12_scanlines(buf_h);
	uint32_t bytes = venus_nv12_frame_bytes(buf_w, buf_h);
	if (bytes > info->filled) {
		bytes = info->filled;
	}
	if (bytes > req->output_capacity) {
		req->output_bytes = bytes;
		req->width = info->width;
		req->height = info->height;
		req->stride = stride;
		req->scanlines = scanlines;
		req->flags = VENUS_FRAME_FLAG_RESIZE;
		return 0;
	}
	if (!req->output_addr) {
		return EINVAL;
	}
	if (b->iova < slot->payload_iova) {
		s->faulted = true;
		return EIO;
	}
	uint64_t off = (uint64_t)(b->iova - slot->payload_iova) + info->offset;
	if (off > slot->payload_bytes || bytes > slot->payload_bytes - off) {
		s->faulted = true;
		return EIO;
	}
	vm_offset_t src = slot->payload + (vm_offset_t)off;
	hakios_cache_invalidate(src, src + bytes);
	int err = copyout((const void *)src, (user_addr_t)req->output_addr, bytes);
	if (err) {
		return err;
	}
	req->output_bytes = bytes;
	req->pts = (int64_t)info->pts;
	req->width = info->width;
	req->height = info->height;
	req->stride = stride;
	req->scanlines = scanlines;
	req->crop_x = info->crop_x;
	req->crop_y = info->crop_y;
	req->crop_w = info->width;
	req->crop_h = info->height;
	req->flags = 0;
	if (info->flags & VENUS_FLAG_EOS) {
		req->flags |= VENUS_FRAME_FLAG_EOS;
	}
	if (info->flags & VENUS_FLAG_CORRUPT) {
		req->flags |= VENUS_FRAME_FLAG_CORRUPT;
	}
	if (info->flags & VENUS_FLAG_DROP_FRAME) {
		req->flags |= VENUS_FRAME_FLAG_DROP;
	}

	uint32_t tag = info->tag;
	s->ready_head = (s->ready_head + 1) % VENUS_READY_FRAMES;
	s->ready_count--;
	s->output_held[tag] = false;
	const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, b, tag);
	if (venus_send(&venus_hw, fill.words)) {
		s->output_queued[tag] = true;
	}
	slot->last_activity_ns = venus_now_ns();
	return 0;
}

static int
venus_stream_flush(struct venus_slot *slot)
{
	struct venus_stream_session *s = &slot->dec;
	if (!s->active || !s->started) {
		return EINVAL;
	}
	if (s->faulted || !slot->payload) {
		return EIO;
	}
	const struct venus_hfi_flush flush = venus_session_flush(s->session_id, VENUS_FLUSH_ALL);
	s->flushing = true;
	bool flush_ok = venus_send(&venus_hw, flush.words) &&
	    venus_receive(&venus_hw, VENUS_FLUSH_DONE, s->session_id, venus_hw_packet) >= 4 && !venus_hw_packet[3];
	s->flushing = false;
	if (!flush_ok) {
		s->faulted = true;
		return EIO;
	}
	s->reconfiguring = false;
	memset(s->input_busy, 0, sizeof(s->input_busy));
	memset(s->input_rec, 0, sizeof(s->input_rec));
	venus_clear_saved_idr(s);
	s->next_input = 0;
	memset(s->output_queued, 0, sizeof(s->output_queued));
	memset(s->output_held, 0, sizeof(s->output_held));
	s->ready_head = s->ready_tail = s->ready_count = 0;
	s->draining = false;
	s->eos_seen = false;
	if (s->seq_change_pending) {
		hakios_say("venus: stream slot %u flush finishing a pending sequence change\n", slot->slot_index);
		if (!venus_stream_apply_seq_change(slot)) {
			s->faulted = true;
			return EIO;
		}
	} else if (!venus_queue_output_buffers(s)) {
		s->faulted = true;
		return EIO;
	}
	slot->last_activity_ns = venus_now_ns();
	return 0;
}

static int
venus_stream_drain(struct venus_slot *slot)
{
	struct venus_decode_req eos = { .flags = VENUS_FRAME_FLAG_EOS };
	return venus_stream_decode(slot, &eos);
}

static bool
venus_enc_configure(struct venus *v, uint32_t session, const struct venus_decode_plan *plan)
{
	unsigned first = 0;
	for (unsigned type = VENUS_BUFFER_INPUT; type <= VENUS_BUFFER_OUTPUT; type++) {
		uint32_t count = plan->counts[type];
		const struct venus_hfi_buf_count counts = venus_buffer_count_actual(session, type, count);
		const struct venus_hfi_buf_size size = venus_buffer_size_actual(session, type,
		    plan->buffer[first].size);
		if (!venus_send(v, counts.words) || (type == VENUS_BUFFER_OUTPUT && !venus_send(v, size.words))) {
			return false;
		}
		first += count;
	}
	for (unsigned i = first; i < plan->count; i++) {
		const struct venus_hfi_set_buffer set = venus_set_buffer(session, &plan->buffer[i]);
		if (!venus_send(v, set.words)) {
			return false;
		}
	}
	return true;
}

static bool
venus_enc_queue_outputs(struct venus_enc_session *s)
{
	unsigned first = s->plan.counts[VENUS_BUFFER_INPUT];
	unsigned end = first + s->plan.counts[VENUS_BUFFER_OUTPUT];
	if (end > s->plan.count || end > VENUS_MAX_DECODE_BUFFERS) {
		return false;
	}
	for (unsigned i = first; i < end; i++) {
		if (s->output_queued[i] || s->output_held[i]) {
			continue;
		}
		const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, &s->plan.buffer[i], i);
		if (!venus_send(&venus_hw, fill.words)) {
			return false;
		}
		s->output_queued[i] = true;
	}
	return true;
}

static int
venus_enc_pump(struct venus_slot *slot)
{
	struct venus_enc_session *s = &slot->enc;
	if (venus_pump_messages() < 0 || s->faulted) {
		return -1;
	}
	if (!s->flushing) {
		(void)venus_enc_queue_outputs(s);
	}
	return 0;
}

static void
venus_enc_teardown(struct venus_slot *slot)
{
	struct venus_enc_session *s = &slot->enc;
	bool clean = venus_streaming_ready && !s->faulted;
	s->flushing = true;
	if (clean && s->started) {
		clean = venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
		    VENUS_SESSION_STOP, VENUS_STOP_DONE);
		s->started = false;
	}
	if (clean && s->resources_loaded) {
		clean = venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
		    VENUS_SESSION_RELEASE_RESOURCES, VENUS_RELEASE_RESOURCES_DONE);
		s->resources_loaded = false;
	}
	if (clean && s->session_open) {
		clean = venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
		    VENUS_SESSION_END, VENUS_SESSION_END_DONE);
		s->session_open = false;
	}
	if (clean) {
		venus_unmap_slot_payload(slot);
	} else {
		venus_streaming_ready = false;
		venus_needs_recovery = true;
		hakios_say("venus: encoder faulted, scheduling firmware recovery\n");
	}
	memset(s, 0, sizeof(*s));
	slot->kind = VENUS_SLOT_NONE;
	slot->owner_pid = 0;
	slot->last_activity_ns = 0;
}

static int
venus_enc_flush(struct venus_slot *slot)
{
	struct venus_enc_session *s = &slot->enc;
	if (!s->active || !s->started) {
		return EINVAL;
	}
	if (s->faulted || !slot->payload) {
		return EIO;
	}
	const struct venus_hfi_flush flush = venus_session_flush(s->session_id, VENUS_FLUSH_ALL);
	s->flushing = true;
	bool flush_ok = venus_send(&venus_hw, flush.words) &&
	    venus_receive(&venus_hw, VENUS_FLUSH_DONE, s->session_id, venus_hw_packet) >= 4 && !venus_hw_packet[3];
	s->flushing = false;
	if (!flush_ok) {
		s->faulted = true;
		return EIO;
	}
	memset(s->input_busy, 0, sizeof(s->input_busy));
	s->next_input = 0;
	memset(s->output_queued, 0, sizeof(s->output_queued));
	memset(s->output_held, 0, sizeof(s->output_held));
	s->ready_head = s->ready_tail = s->ready_count = 0;
	s->draining = false;
	s->eos_seen = false;
	if (!venus_enc_queue_outputs(s)) {
		s->faulted = true;
		return EIO;
	}
	slot->last_activity_ns = venus_now_ns();
	return 0;
}

static int
venus_enc_create(struct venus_slot *slot, struct venus_enc_params *params, int caller_pid)
{
	struct venus_enc_session *s = &slot->enc;
	if ((!venus_streaming_ready && !venus_needs_recovery) || !venus_hw_packet) {
		return ENODEV;
	}
	if (params->codec != VENUS_CODEC_H264 || !params->width || !params->height) {
		return EINVAL;
	}
	if (!venus_dims_valid(params->width, params->height)) {
		return ENOTSUP;
	}
	if (slot->kind != VENUS_SLOT_NONE || s->active) {
		if (!venus_try_preempt_idle_slot(slot, caller_pid)) {
			return EBUSY;
		}
	}
	if (!venus_streaming_ready && !venus_recover()) {
		return ENODEV;
	}
	if (!venus_hw.hfi) {
		return ENODEV;
	}
	bool stale_fault = venus_hfi_fault(&venus_hw, rd(venus_hw.regs + WRAPPER + 0x0c));
	if (!stale_fault && venus_pump_messages() < 0) {
		stale_fault = true;
	}
	if (stale_fault) {
		venus_mark_all_faulted();
		if (venus_any_slot_active() || !venus_recover()) {
			return EIO;
		}
	}

	uint32_t fps = params->fps ? params->fps : 30u;
	if (fps > 120u) {
		fps = 120u;
	}
	uint64_t pixels = (uint64_t)params->width * (uint64_t)params->height;
	uint32_t default_bitrate = pixels >= 1920ull * 1080ull ? 12000000u :
	    (pixels >= 1280ull * 720ull ? 8000000u : 4000000u);
	uint32_t bitrate = params->bitrate ? params->bitrate : default_bitrate;
	if (bitrate < 64000u) {
		bitrate = 64000u;
	} else if (bitrate > 100000000u) {
		bitrate = 100000000u;
	}
	uint32_t hfi_profile = VENUS_H264_PROFILE_HIGH;
	if (params->profile == VENUS_ENC_PROFILE_BASELINE) {
		hfi_profile = VENUS_H264_PROFILE_BASELINE;
	} else if (params->profile == VENUS_ENC_PROFILE_MAIN) {
		hfi_profile = VENUS_H264_PROFILE_MAIN;
	}
	/* a variable bitrate looks ahead with the CVP block, which cannot reach the memory here: the firmware stops */
	const uint32_t hfi_rc = VENUS_RC_CBR_CFR;
	uint32_t keyint = params->keyframe_interval ? params->keyframe_interval : fps;

	hakios_say("venus: enc create slot %u H.264 %ux%u @%ufps %ubps\n",
	    slot->slot_index, params->width, params->height, fps, bitrate);
	memset(s, 0, sizeof(*s));
	slot->kind = VENUS_SLOT_ENCODE;
	slot->owner_pid = caller_pid;
	slot->last_activity_ns = venus_now_ns();
	venus_last_session_id = venus_next_session_id(venus_last_session_id);
	s->session_id = venus_last_session_id;
	s->width = params->width;
	s->height = params->height;

	const uint32_t open[] = { 20, VENUS_SESSION_INIT, s->session_id, VENUS_ENCODER, VENUS_H264 };
	int n = venus_send(&venus_hw, open) ?
	    venus_receive(&venus_hw, VENUS_SESSION_INIT_DONE, s->session_id, venus_hw_packet) : -1;
	if (n < 5 || venus_hw_packet[3]) {
		hakios_say("venus: enc session init failed (%d)\n", n);
		s->faulted = true;
		venus_enc_teardown(slot);
		return EIO;
	}
	s->session_open = true;

	const struct venus_h264_enc_config cfg = venus_h264_enc_config(s->session_id,
	    s->width, s->height, fps, bitrate, hfi_profile, keyint, hfi_rc);
	const uint32_t work_mode[] = { 24, VENUS_SESSION_SET_PROPERTY, s->session_id, 1, VENUS_WORK_MODE, 2 };
	const uint32_t work_route[] = { 24, VENUS_SESSION_SET_PROPERTY, s->session_id, 1, VENUS_WORK_ROUTE, 2 };
	const uint32_t cores[] = { 24, VENUS_SESSION_SET_PROPERTY, s->session_id, 1, VENUS_VIDEOCORES_USAGE, 1 };
	const uint32_t requirements[] = { 20, VENUS_SESSION_GET_PROPERTY, s->session_id, 1, VENUS_BUFFER_REQUIREMENTS };
	bool ok = venus_send(&venus_hw, work_mode) && venus_send(&venus_hw, work_route) && venus_send(&venus_hw, cores) &&
	    venus_send(&venus_hw, cfg.input_size) &&
	    venus_send(&venus_hw, cfg.output_size) && venus_send(&venus_hw, cfg.input_format) &&
	    venus_send(&venus_hw, cfg.input_planes) && venus_send(&venus_hw, cfg.framerate) &&
	    venus_send(&venus_hw, cfg.profile_level) && venus_send(&venus_hw, cfg.rate_control) &&
	    venus_send(&venus_hw, cfg.bitrate) && venus_send(&venus_hw, cfg.intra_period) &&
	    venus_send(&venus_hw, cfg.idr_period) && venus_send(&venus_hw, cfg.seq_hdr) &&
	    venus_send(&venus_hw, cfg.entropy) && venus_send(&venus_hw, requirements);
	n = ok ? venus_receive(&venus_hw, VENUS_SESSION_PROPERTY_INFO, s->session_id, venus_hw_packet) : -1;
	if (n <= 0) {
		hakios_say("venus: enc buffer requirements failed (%d words)\n", n);
		s->faulted = true;
		venus_enc_teardown(slot);
		return EIO;
	}
	if (!venus_plan_encode(&s->plan, venus_hw_packet, (unsigned)n, s->session_id,
	    PAGE_SIZE, s->width, s->height)) {
		hakios_say("venus: enc buffer plan failed (%d words)\n", n);
		for (int at = VENUS_BUFREQ_HEADER_WORDS; at + VENUS_BUFREQ_WORDS <= n; at += VENUS_BUFREQ_WORDS) {
			hakios_say("venus: enc buffer %#x size %u hold %u min %u actual %u align %u\n", venus_hw_packet[at],
			    venus_hw_packet[at + 1], venus_hw_packet[at + 3], venus_hw_packet[at + 4], venus_hw_packet[at + 5],
			    venus_hw_packet[at + 7]);
		}
		venus_enc_teardown(slot);
		return EIO;
	}
	venus_plan_rebase(&s->plan, slot->payload_iova);
	if (!venus_map_slot_payload(slot, &s->plan)) {
		hakios_say("venus: enc payload map failed\n");
		venus_enc_teardown(slot);
		return ENOMEM;
	}
	hakios_cache_flush(slot->payload, slot->payload + slot->payload_bytes);
	if (!venus_enc_configure(&venus_hw, s->session_id, &s->plan) ||
	    !venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
	    VENUS_SESSION_LOAD_RESOURCES, VENUS_LOAD_RESOURCES_DONE)) {
		hakios_say("venus: enc load resources failed\n");
		s->faulted = true;
		venus_enc_teardown(slot);
		return EIO;
	}
	s->resources_loaded = true;
	if (!venus_session_command(&venus_hw, s->session_id, venus_hw_packet,
	    VENUS_SESSION_START, VENUS_START_DONE)) {
		hakios_say("venus: enc start failed\n");
		s->faulted = true;
		venus_enc_teardown(slot);
		return EIO;
	}
	s->started = true;
	if (!venus_enc_queue_outputs(s)) {
		hakios_say("venus: enc output queue failed\n");
		s->faulted = true;
		venus_enc_teardown(slot);
		return EIO;
	}
	unsigned first_out = s->plan.counts[VENUS_BUFFER_INPUT];
	params->min_input_bytes = s->plan.buffer[0].size;
	params->min_output_bytes = s->plan.buffer[first_out].size;
	params->input_stride = venus_nv12_stride(s->width);
	params->input_scanlines = venus_nv12_scanlines(s->height);
	s->active = true;
	slot->last_activity_ns = venus_now_ns();
	hakios_say("venus: enc ready (slot %u, %ux%u, %u bytes)\n",
	    slot->slot_index, s->width, s->height, s->plan.bytes);
	return 0;
}

static int
venus_enc_find_input(struct venus_slot *slot)
{
	struct venus_enc_session *s = &slot->enc;
	for (unsigned wait = 0; wait < 10; wait++) {
		if (venus_enc_pump(slot) < 0) {
			return -1;
		}
		unsigned inputs = s->plan.counts[VENUS_BUFFER_INPUT];
		if (inputs > s->plan.count) {
			inputs = s->plan.count;
		}
		if (inputs > VENUS_MAX_DECODE_BUFFERS) {
			inputs = VENUS_MAX_DECODE_BUFFERS;
		}
		for (unsigned off = 0; off < inputs; off++) {
			unsigned i = (s->next_input + off) % inputs;
			if (!s->input_busy[i]) {
				s->next_input = (i + 1) % inputs;
				return (int)i;
			}
		}
		if (wait + 1 < 10) {
			sleep_us(1000);
		}
	}
	return -2;
}

static int
venus_enc_encode(struct venus_slot *slot, const struct venus_enc_req *req)
{
	struct venus_enc_session *s = &slot->enc;
	if (!s->active || !s->started) {
		return EINVAL;
	}
	if (s->faulted || !slot->payload) {
		return EIO;
	}
	if (!(req->flags & VENUS_FRAME_FLAG_EOS) && (s->draining || s->eos_seen)) {
		int ferr = venus_enc_flush(slot);
		if (ferr) {
			return ferr;
		}
	}
	if (venus_enc_pump(slot) < 0) {
		return EIO;
	}
	int idx = venus_enc_find_input(slot);
	if (idx == -1) {
		return EIO;
	}
	if (idx < 0) {
		return EAGAIN;
	}
	if ((unsigned)idx >= s->plan.count) {
		return EIO;
	}
	const struct venus_decode_buffer *b = &s->plan.buffer[idx];
	if (req->input_bytes > b->size) {
		return EMSGSIZE;
	}
	if (b->iova < slot->payload_iova) {
		return EIO;
	}
	uint64_t off = b->iova - slot->payload_iova;
	if (off > slot->payload_bytes || req->input_bytes > slot->payload_bytes - off) {
		return EIO;
	}
	vm_offset_t dst = slot->payload + (vm_offset_t)off;
	if (req->input_bytes > 0) {
		if (!req->input_addr) {
			return EINVAL;
		}
		int err = copyin((user_addr_t)req->input_addr, (void *)dst, req->input_bytes);
		if (err) {
			return err;
		}
		hakios_cache_flush(dst, dst + req->input_bytes);
	}
	if ((req->flags & VENUS_FRAME_FLAG_KEYFRAME) && !(req->flags & VENUS_FRAME_FLAG_EOS)) {
		const struct venus_hfi_request_sync sync = venus_enc_request_sync(s->session_id);
		if (!venus_send(&venus_hw, sync.words)) {
			s->faulted = true;
			return EIO;
		}
	}
	uint32_t flags = 0;
	if (req->flags & VENUS_FRAME_FLAG_EOS) {
		flags |= VENUS_FLAG_EOS;
		if (!req->input_bytes && !req->pts) {
			flags |= VENUS_FLAG_TIMESTAMP_INVALID;
		}
		s->draining = true;
	}
	const struct venus_hfi_enc_etb empty = venus_enc_empty_buffer(s->session_id, b,
	    req->input_bytes, (uint64_t)req->pts, flags, ++s->input_tag);
	if (!venus_send(&venus_hw, empty.words)) {
		s->faulted = true;
		return EIO;
	}
	s->input_busy[idx] = true;
	slot->last_activity_ns = venus_now_ns();
	if (venus_enc_pump(slot) < 0) {
		return EIO;
	}
	return 0;
}

static int
venus_enc_dequeue(struct venus_slot *slot, struct venus_enc_dequeue_req *req)
{
	struct venus_enc_session *s = &slot->enc;
	if (!s->active || !s->started) {
		return EINVAL;
	}
	if (s->faulted || !slot->payload) {
		return EIO;
	}
	unsigned timeout_ms = req->timeout_ms > 5000 ? 5000 : req->timeout_ms;
	for (unsigned elapsed = 0; elapsed <= timeout_ms; elapsed++) {
		if (venus_enc_pump(slot) < 0) {
			return EIO;
		}
		if (s->ready_count > 0 || s->eos_seen) {
			break;
		}
		if (elapsed < timeout_ms) {
			sleep_us(1000);
		}
	}
	if (s->ready_count == 0) {
		if (s->eos_seen) {
			req->output_bytes = 0;
			req->flags = VENUS_FRAME_FLAG_EOS;
			return 0;
		}
		return EAGAIN;
	}
	const struct venus_enc_frame_info *info = &s->ready[s->ready_head];
	if (!info->filled && (info->flags & VENUS_FLAG_DROP_FRAME)) {
		req->output_bytes = 0;
		req->pts = (int64_t)info->pts;
		req->flags = VENUS_FRAME_FLAG_DROP;
		if (info->flags & VENUS_FLAG_EOS) {
			req->flags |= VENUS_FRAME_FLAG_EOS;
		}
		s->ready_head = (s->ready_head + 1) % VENUS_READY_FRAMES;
		s->ready_count--;
		return 0;
	}
	if (info->tag >= s->plan.count) {
		s->faulted = true;
		return EIO;
	}
	const struct venus_decode_buffer *b = &s->plan.buffer[info->tag];
	if (info->filled > req->output_capacity) {
		req->output_bytes = info->filled;
		req->flags = VENUS_FRAME_FLAG_RESIZE;
		return 0;
	}
	if (!req->output_addr) {
		return EINVAL;
	}
	if (b->iova < slot->payload_iova) {
		s->faulted = true;
		return EIO;
	}
	uint64_t off = (uint64_t)(b->iova - slot->payload_iova) + info->offset;
	if (off > slot->payload_bytes || info->filled > slot->payload_bytes - off) {
		s->faulted = true;
		return EIO;
	}
	vm_offset_t src = slot->payload + (vm_offset_t)off;
	hakios_cache_invalidate(src, src + info->filled);
	int err = copyout((const void *)src, (user_addr_t)req->output_addr, info->filled);
	if (err) {
		return err;
	}
	req->output_bytes = info->filled;
	req->pts = (int64_t)info->pts;
	req->flags = 0;
	if (info->flags & VENUS_FLAG_EOS) {
		req->flags |= VENUS_FRAME_FLAG_EOS;
	}
	if (info->flags & VENUS_FLAG_CODECCONFIG) {
		req->flags |= VENUS_FRAME_FLAG_CONFIG;
	}
	if ((info->flags & VENUS_FLAG_SYNCFRAME) ||
	    info->picture_type == VENUS_PICTURE_IDR || info->picture_type == VENUS_PICTURE_I) {
		req->flags |= VENUS_FRAME_FLAG_KEYFRAME;
	}
	if (info->flags & VENUS_FLAG_CORRUPT) {
		req->flags |= VENUS_FRAME_FLAG_CORRUPT;
	}
	if (info->flags & VENUS_FLAG_DROP_FRAME) {
		req->flags |= VENUS_FRAME_FLAG_DROP;
	}

	uint32_t tag = info->tag;
	s->ready_head = (s->ready_head + 1) % VENUS_READY_FRAMES;
	s->ready_count--;
	s->output_held[tag] = false;
	const struct venus_hfi_ftb fill = venus_fill_buffer(s->session_id, b, tag);
	if (venus_send(&venus_hw, fill.words)) {
		s->output_queued[tag] = true;
	}
	slot->last_activity_ns = venus_now_ns();
	return 0;
}

static int
venus_device_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *proc)
{
	return 0;
}

static int
venus_device_close(dev_t dev, __unused int flags, __unused int type, struct proc *proc)
{
	int caller_pid = proc ? proc_pid(proc) : 0;
	lck_mtx_lock(&venus_lock);
	struct venus_slot *slot = venus_slot_for_dev(dev);
	if (slot && (!slot->owner_pid || slot->owner_pid == caller_pid)) {
		if (slot->kind == VENUS_SLOT_DECODE) {
			venus_stream_teardown(slot);
		} else if (slot->kind == VENUS_SLOT_ENCODE) {
			venus_enc_teardown(slot);
		}
	}
	lck_mtx_unlock(&venus_lock);
	return 0;
}

static int
venus_device_read(__unused dev_t dev, struct uio *uio, __unused int flags)
{
	if (!venus_probe_frame) {
		return 0;
	}
	off_t offset = uio_offset(uio);
	if (offset < 0) {
		return EINVAL;
	}
	if (offset >= HAKIOS_VENUS_PROBE_BYTES) {
		return 0;
	}
	int count = (int)MIN(uio_resid(uio), HAKIOS_VENUS_PROBE_BYTES - offset);
	return uiomove((caddr_t)venus_probe_frame + offset, count, uio);
}

static int
venus_device_ioctl(dev_t dev, u_long cmd, caddr_t arg, __unused int flags, struct proc *proc)
{
	int err = ENOTTY;
	int caller_pid = proc ? proc_pid(proc) : 0;
	lck_mtx_lock(&venus_lock);
	struct venus_slot *slot = venus_slot_for_dev(dev);
	if (!slot) {
		lck_mtx_unlock(&venus_lock);
		return ENXIO;
	}
	if (cmd != VENUS_IOC_CREATE_SESSION && cmd != VENUS_IOC_ENC_CREATE &&
	    slot->kind != VENUS_SLOT_NONE && slot->owner_pid && slot->owner_pid != caller_pid) {
		lck_mtx_unlock(&venus_lock);
		return ESTALE;
	}
	switch (cmd) {
	case VENUS_IOC_CREATE_SESSION:
		err = arg ? venus_stream_create(slot, (struct venus_session_params *)arg, caller_pid) : EINVAL;
		break;
	case VENUS_IOC_DECODE:
		err = (arg && slot->kind == VENUS_SLOT_DECODE) ?
		    venus_stream_decode(slot, (const struct venus_decode_req *)arg) : EINVAL;
		break;
	case VENUS_IOC_DEQUEUE:
		err = (arg && slot->kind == VENUS_SLOT_DECODE) ?
		    venus_stream_dequeue(slot, (struct venus_dequeue_req *)arg) : EINVAL;
		break;
	case VENUS_IOC_FLUSH:
		err = slot->kind == VENUS_SLOT_DECODE ? venus_stream_flush(slot) : EINVAL;
		break;
	case VENUS_IOC_DRAIN:
		err = slot->kind == VENUS_SLOT_DECODE ? venus_stream_drain(slot) : EINVAL;
		break;
	case VENUS_IOC_DESTROY_SESSION:
		if (slot->kind == VENUS_SLOT_DECODE) {
			venus_stream_teardown(slot);
		}
		err = 0;
		break;
	case VENUS_IOC_ENC_CREATE:
		err = arg ? venus_enc_create(slot, (struct venus_enc_params *)arg, caller_pid) : EINVAL;
		break;
	case VENUS_IOC_ENC_ENCODE:
		err = (arg && slot->kind == VENUS_SLOT_ENCODE) ?
		    venus_enc_encode(slot, (const struct venus_enc_req *)arg) : EINVAL;
		break;
	case VENUS_IOC_ENC_DEQUEUE:
		err = (arg && slot->kind == VENUS_SLOT_ENCODE) ?
		    venus_enc_dequeue(slot, (struct venus_enc_dequeue_req *)arg) : EINVAL;
		break;
	case VENUS_IOC_ENC_FLUSH:
		err = slot->kind == VENUS_SLOT_ENCODE ? venus_enc_flush(slot) : EINVAL;
		break;
	case VENUS_IOC_ENC_DESTROY:
		if (slot->kind == VENUS_SLOT_ENCODE) {
			venus_enc_teardown(slot);
		}
		err = 0;
		break;
	default:
		break;
	}
	lck_mtx_unlock(&venus_lock);
	return err;
}

static const struct cdevsw venus_cdevsw = {
	.d_open = venus_device_open, .d_close = venus_device_close, .d_read = venus_device_read,
	.d_write = eno_rdwrt, .d_ioctl = venus_device_ioctl, .d_stop = eno_stop, .d_reset = eno_reset,
	.d_select = eno_select, .d_mmap = eno_mmap, .d_strategy = eno_strat
};

static bool
venus_publish_frame(uint8_t *frame)
{
	int major = cdevsw_add(-1, &venus_cdevsw);
	if (major >= 0) {
		venus_probe_frame = frame;
		void *nodes[VENUS_MAX_SESSIONS] = { 0 };
		bool ok = true;
		for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
			nodes[i] = i == 0 ?
			    devfs_make_node(makedev(major, i), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-venus") :
			    devfs_make_node(makedev(major, i), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-venus%u", i);
			if (!nodes[i]) {
				ok = false;
				break;
			}
		}
		if (ok) {
			hakios_say("venus: device ready at %s (%u session slots)\n", HAKIOS_VENUS_DEVICE, VENUS_MAX_SESSIONS);
			return true;
		}
		for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
			if (nodes[i]) {
				devfs_remove(nodes[i]);
			}
		}
		venus_probe_frame = NULL;
		cdevsw_remove(major, &venus_cdevsw);
	}
	hakios_say("venus: could not publish %s\n", HAKIOS_VENUS_DEVICE);
	return false;
}

void
hakios_venus_init(void)
{
	int enabled = 0;
	if (!PE_parse_boot_argn("venus", &enabled, sizeof(enabled)) || (enabled != 1 && enabled != 2) ||
	    strcmp(hakios_board()->name, "nabu") != 0) {
		return;
	}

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
	uint8_t *frame = enabled == 2 ? kalloc_data(HAKIOS_VENUS_PROBE_BYTES, Z_WAITOK) : NULL;
	bool probe_ok = false;
	bool decoded = false;
	if (!v.gcc || !v.cc || !v.regs || !v.rsc || !v.smmu || !v.llcc || !packet) {
		hakios_say("venus: failed to map registers or allocate HFI scratch space\n");
	} else if (venus_power(&v)) {
		if (!venus_dma(&v, true)) {
			hakios_say("venus: failed to prepare HFI DMA\n");
		} else if (venus_boot(&v, &fw)) {
			probe_ok = venus_probe_hfi(&v, packet) &&
			    venus_probe_session(&v, packet, 1, 1920, 1080, enabled == 2, NULL);
			hakios_say("venus: H.264 probe %s\n", probe_ok ? "completed and session closed" : "failed");
			if (probe_ok && frame) {
				decoded = venus_probe_session(&v, packet, 2, HAKIOS_VENUS_PROBE_WIDTH,
				    HAKIOS_VENUS_PROBE_HEIGHT, true, frame);
			}
		}
	}
	bool published = false;
	if (decoded || (enabled == 1 && probe_ok)) {
		venus_unmap_payload(&v);
		venus_hw = v;
		venus_hw_packet = packet;
		packet = NULL;
		venus_fw_slot = slot;
		venus_recovery_failures = 0;
		venus_needs_recovery = false;
		for (unsigned i = 0; i < VENUS_MAX_SESSIONS; i++) {
			venus_slots[i].slot_index = i;
			venus_slots[i].payload_iova = venus_slot_iova(i);
			venus_slots[i].owner_pid = 0;
			venus_slots[i].last_activity_ns = 0;
		}
		venus_streaming_ready = true;
		published = venus_publish_frame(decoded ? frame : NULL);
		if (!published) {
			venus_streaming_ready = false;
			(void)venus_stop(&venus_hw);
			memset(&venus_hw, 0, sizeof(venus_hw));
			kfree_data(venus_hw_packet, VENUS_PACKET_WORDS * 4);
			venus_hw_packet = NULL;
		}
	} else {
		(void)venus_stop(&v);
	}
	if (frame && (!decoded || !published)) {
		kfree_data(frame, HAKIOS_VENUS_PROBE_BYTES);
	}
	if (packet) {
		kfree_data(packet, VENUS_PACKET_WORDS * 4);
	}
	venus_firmware_free(&fw);
	lck_mtx_lock(&venus_lock);
	venus_idle_enabled = published;
	lck_mtx_unlock(&venus_lock);
}
