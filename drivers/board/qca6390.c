/*
 * QCA6390 / SM8150 RC0 diagnostic gates. Default off; cumulative, bounded, fail-stop.
 * qca6390_step=N: cumulative levels 1..9, default 0 (off); failures stop later levels.
 * 1: inherited state only (SPMI read requests write only the arbiter's command word).
 * 2: power the RC0 PHY and controller; shut them down before returning.
 * 3: train, CFG0 01:00.0, 17cb:1101, assign BAR0, verify hw2.0; restore at shutdown.
 * 4: RID/SID, SMMU page tables/context, 32-vector direct MSI configuration (no DMA).
 * 5: finite BHI/BHIe MHI boot diagnostic to AMSS, then reset/shutdown; no IPCR.
 * 6: bounded MHI IPCR and QMI WLFW bring-up through firmware init done.
 * 7..9: require the ath11k PCI runtime, scan, and station services.
 * The WCN6750 AHB bus must never run on this radio.
 *
 * Linux references are v7.0.14, matching kernel/lx/build.sh, all offline:
 * drivers/pci/controller/dwc/pcie-qcom.c:963 (2_7_0 init), :1037 (post-init),
 * :1436 (ops_1_9_0); drivers/clk/qcom/gcc-sm8150.c:1784-1999, :3415, :3695.
 * QMP table provenance and Nabu tuning are in qca6390_phy.h.
 *
 * The AP's active CX vote is shared with the rest of the SoC. Keep it inherited.
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <vm/memory_types.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/board/qmi.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include "kernel.h"
#include "board.h"
#include "qca6390_qrtr.h"
#include "time.h"
#include "cmd_db.h"
#include "cache.h"
#include "smmu.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"

extern void hakios_tl(const char *, ...) __printflike(1, 2);
void hakios_qca6390_init(void);

/* The tight IPCR poll checks status without emitting a line every millisecond. */
static uint32_t
qca_poll_read(vm_offset_t address)
{
	return rd(address);
}

/* Trace the common helpers too, including every SPMI arbiter register access. */
static struct { vm_offset_t va, pa; vm_size_t size; } qca_maps[32];
static unsigned qca_maps_count, qca_level;
static bool qca_ran;
static vm_offset_t
qca_map(vm_offset_t pa, vm_size_t size)
{
	vm_offset_t va = ml_io_map(pa, size);
	hakios_tl("qca6390: %u MAP pa=%#lx size=%#lx va=%#lx\n", qca_level,
	    (unsigned long)pa, (unsigned long)size, (unsigned long)va);
	if (va && qca_maps_count < 32) {
		qca_maps[qca_maps_count++] = (__typeof__(qca_maps[0])){va, pa, size};
	}
	return va;
}
static vm_offset_t
qca_pa(vm_offset_t va)
{
	for (unsigned i = 0; i < qca_maps_count; i++) {
		if (va >= qca_maps[i].va && va - qca_maps[i].va < qca_maps[i].size) {
			return qca_maps[i].pa + va - qca_maps[i].va;
		}
	}
	return va;
}
static uint32_t
qca_read(vm_offset_t va)
{
	uint32_t value;
	hakios_tl("qca6390: %u R32 pa=%#lx begin\n", qca_level, (unsigned long)qca_pa(va));
	value = rd(va);
	hakios_tl("qca6390: %u R32 pa=%#lx = %#x\n", qca_level, (unsigned long)qca_pa(va), value);
	return value;
}
static void
qca_write(vm_offset_t va, uint32_t value)
{
	hakios_tl("qca6390: %u W32 pa=%#lx <- %#x\n", qca_level, (unsigned long)qca_pa(va), value);
	wr(va, value);
}
#undef rd
#undef wr
#define rd qca_read
#define wr qca_write
#define ml_io_map qca_map
#include "spmi.h"
#include "qca6390_phy.h"
/* RPMh polling does not need a serial trace of every sequencer access. */
#undef rd
#undef wr
#define rd(a) qca_poll_read(a)
#define wr qca_write
#include "rpmh.h"
#undef rd
#undef wr
#define rd qca_read
#define wr qca_write

/* GCC offsets are hardware definitions, not DT clock-provider selector IDs. */
static const uint32_t qca_gcc_survey[] = {
	0x5200c, 0x6b000, 0x6c01c, 0x6b010, 0x6b014, 0x6b018, 0x6b01c,
	0x6b020, 0x6b024, 0x6b02c, 0x6b030, 0x6f004, 0x6f014, 0x6f018, 0x8c00c, 0x90018
};
static vm_offset_t qca_gcc, qca_gdsc, qca_tlmm, qca_win[6];
#define HAKIOS_TLMM qca_tlmm
#include "tlmm.h"
#undef HAKIOS_TLMM
static vm_offset_t qca_rsc;
static const struct cmd_db_header *qca_db;
static uint32_t qca_rail_address[2];
enum qca_rail_state { QCA_RAIL_UNKNOWN, QCA_RAIL_OFF, QCA_RAIL_READY };
static enum qca_rail_state qca_rail_state[2];
static unsigned qca_rail_votes;
static bool qca_rails_ok, qca_accessible, qca_gdsc_changed;

static bool
qca_poll(vm_offset_t address, uint32_t mask, uint32_t want, unsigned delay, unsigned count)
{
	for (unsigned i = 0; i < count; i++) {
		if ((rd(address) & mask) == want) {
			return true;
		}
		sleep_us(delay);
	}
	hakios_tl("qca6390: %u FAIL timeout pa=%#lx mask=%#x want=%#x\n",
	    qca_level, (unsigned long)qca_pa(address), mask, want);
	return false;
}

/* PMIC5 LDO register layout, as wifi.c's survey, extended to LDO type 4.
 * PM8150 L5: SID1 0x4400; PM8150L L3: SID5 0x4200. These are hardware
 * peripheral IDs, not CNSS supplies (CNSS declares no rail list).
 * Survey checks the type before interpreting the voltage/status words. */
static bool
qca_rails(void)
{
	struct hakios_spmi arb = {0};
	const uint16_t ppid[] = {0x542, 0x144};
	bool good = true;
	if (!hakios_spmi_map(&arb)) {
		hakios_tl("qca6390: 1 PMIC arbiter unavailable; rail state unknown\n");
		return false;
	}
	for (unsigned rail = 0; rail < 2; rail++) {
		int found = -1;
		uint8_t type[2], status, control[8];
		const char *error = "no observer channel";
		qca_rail_state[rail] = QCA_RAIL_UNKNOWN;
		for (unsigned n = 0; n < arb.channels; n++) {
			if (SPMI_ID_OF(hakios_spmi_channel_map(&arb, n)) == ppid[rail]) {
				found = (int)n;
				break;
			}
		}
		if (found >= 0) {
			vm_offset_t obs = hakios_spmi_observer(&arb, (unsigned)found);
			hakios_spmi_lock();
			error = hakios_spmi_read(obs, 4, type, 2);
			if (!error && (type[0] != 4 || (type[1] != 0x42 && type[1] != 0x6b && type[1] != 0x6c)))
				error = "unknown millivolt LDO layout";
			if (!error) error = hakios_spmi_read(obs, 8, &status, 1);
			if (!error) error = hakios_spmi_read(obs, 0x40, control, 8);
			hakios_spmi_unlock();
		}
		if (error) {
			hakios_tl("qca6390: 1 rail %s ppid=%#x UNKNOWN: %s\n",
			    hakios_board()->qca6390.supplies[rail], ppid[rail], error);
			good = false;
			continue;
		}
		unsigned mv = control[0] | control[1] << 8;
		hakios_tl("qca6390: 1 rail %s ppid=%#x type=%x/%x status=%#x control40-47=%02x %02x %02x %02x %02x %02x %02x %02x\n",
		    hakios_board()->qca6390.supplies[rail], ppid[rail], type[0], type[1], status,
		    control[0], control[1], control[2], control[3], control[4], control[5], control[6], control[7]);
		if ((status & 0x80) && (control[6] & 0x80) && mv == hakios_board()->qca6390.supply_mv[rail])
			qca_rail_state[rail] = QCA_RAIL_READY;
		else if (!(status & 0x80) && !(control[6] & 0x80))
			qca_rail_state[rail] = QCA_RAIL_OFF;
		good &= qca_rail_state[rail] == QCA_RAIL_READY;
	}
	return good;
}

/* Step 1: never wake a collapsed domain just to survey it. */
static bool
qca_survey(void)
{
	const struct hakios_board *b = hakios_board();
	qca_gcc = ml_io_map(b->clocks.gcc, 0x91000);
	qca_gdsc = ml_io_map(b->qca6390.gdsc, 8);
	qca_tlmm = ml_io_map(b->pins.tlmm, b->pins.size);
	if (!qca_gcc || !qca_gdsc || !qca_tlmm) return false;
	for (unsigned i = 0; i < sizeof(qca_gcc_survey) / sizeof(qca_gcc_survey[0]); i++) {
		(void)rd(qca_gcc + qca_gcc_survey[i]);
	}
	for (unsigned i = 0; i < 2; i++) {
		unsigned gpio = i ? b->qca6390.clkreq : b->qca6390.wlan_en;
		vm_offset_t pin = qca_tlmm + b->pins.offsets[gpio];
		(void)rd(pin); (void)rd(pin + 4);
	}
	/* Only read-only memory in cmd-db; no remote RPMh addresses are CPU MMIO. */
	const struct cmd_db_header *db = b->rpmh.cmd_db && b->rpmh.cmd_db_size ?
	    (const void *)ml_io_map_wcomb(b->rpmh.cmd_db, b->rpmh.cmd_db_size) : NULL;
	if (db && hakios_cmd_db_valid(db)) {
		qca_db = db;
		const char *names[] = {b->qca6390.supplies[0], b->qca6390.supplies[1], "cx.lvl"};
		for (unsigned i = 0; i < 3; i++) {
			hakios_tl("qca6390: 1 cmd-db %s address=%#x (aggregate/voter state unknown)\n", names[i],
			    hakios_cmd_db_address(db, b->rpmh.cmd_db_size, names[i]));
		}
	}
	if (b->rpmh.rsc && b->rpmh.tcs_offset) {
		vm_offset_t rsc = qca_rsc = ml_io_map(b->rpmh.rsc, 0x10000);
		if (!rsc) return false;
		hakios_rpmh_lock();
		uint32_t version = (rd(rsc) >> 16) & 0xff;
		if (version < 3) {
			vm_offset_t tcs = rsc + b->rpmh.tcs_offset;
			(void)rd(tcs + 0x14); (void)rd(tcs + 0x18); (void)rd(tcs + 0x1c);
			for (unsigned i = 0; i < 16; i++) {
				(void)rd(tcs + 0x30 + 20*i); (void)rd(tcs + 0x34 + 20*i); (void)rd(tcs + 0x38 + 20*i);
			}
		} else hakios_tl("qca6390: 1 RSC version=%u unsupported snapshot layout\n", version);
		hakios_rpmh_unlock();
	}
	qca_rails_ok = qca_rails();
	qca_accessible = (rd(qca_gdsc) & 0x80000000u) && !(rd(qca_gcc + 0x6b000) & 1) &&
	    !(rd(qca_gcc + 0x6b01c) & 0x80000000u) &&
	    !(rd(qca_gcc + 0x6b018) & 0x80000000u) && !(rd(qca_gcc + 0x6b014) & 0x80000000u);
	if (!qca_accessible) {
		hakios_tl("qca6390: 1 PARF/PHY/DBI skipped: domain/CFG clock/reset not ready; no enable writes\n");
		return true;
	}
	for (unsigned i = 0; i < 6; i++) {
		qca_win[i] = ml_io_map(b->qca6390.windows[2*i], b->qca6390.windows[2*i+1]);
		if (!qca_win[i]) return false;
	}
	static const uint32_t parf[] = {0, 0x20, 0x40, 0x174, 0x1b0, 0x350, 0x358, 0x634, 0x1000};
	for (unsigned i = 0; i < sizeof(parf)/sizeof(parf[0]); i++) (void)rd(qca_win[0] + parf[i]);
	(void)rd(qca_win[3]); (void)rd(qca_win[4]); (void)rd(qca_win[4] + 4);
	if (!qca_rails_ok || (rd(qca_gcc + 0x6c01c) & 1) || (rd(qca_gcc + 0x6f004) & 0x80000000u)) {
		hakios_tl("qca6390: 1 PHY skipped: rails/reset/PHY AUX not ready; no enable writes\n");
		return true;
	}
	(void)rd(qca_win[1] + b->qca6390.phy_status);
	(void)rd(qca_win[1] + b->qca6390.phy_power_down);
	(void)rd(qca_win[1] + 0x800); (void)rd(qca_win[1] + 0x844);
	(void)rd(qca_win[2]); (void)rd(qca_win[2] + 0x728);
	return true;
}

/* The power journal contains GCC/TLMM controls. Later journal entries are
 * DBI controls and must be restored while the core and PHY are still live. */
static struct { vm_offset_t addr; uint32_t old, mask; } qca_undo[24];
static unsigned qca_undo_count, qca_power_undo_count;
static vm_offset_t qca_bar;
static uint32_t qca_bar_size, qca_ep_bar, qca_ep_high, qca_ep_command, qca_root_command;
static bool qca_ep_saved, qca_ep_wide, qca_cfg_atu_touched, qca_mem_atu_touched;
static bool qca_dma_stop(void);
static bool qca_owned, qca_phy_started, qca_ltssm_started, qca_wlan_enabled;
static uint32_t qca_rcg_saved[2];
static unsigned qca_rcg_changed;
static const uint32_t qca_rcg_cmd[] = {0x6b02c, 0x6f014};
static const uint32_t qca_refgen_cbcr[] = {0x6f02c, 0x6f030};
static unsigned qca_refgen_gated;

#define QCA_GDSC_ON (1u << 31)
#define QCA_GDSC_COLLAPSE 1u
#define QCA_GDSC_HW_CONTROL 2u
#define QCA_GDSC_UP_COMPLETE (1u << 16)
#define QCA_GDSC_DOWN_COMPLETE (1u << 15)
#define QCA_CLK_OFF (1u << 31)
#define QCA_GPLL0_LOCK (1u << 31)
#define QCA_RCG_CFG_MASK 0x371fu
#define QCA_AUX_XO 1u
#define QCA_REFGEN_100MHZ 0x10bu
#define QCA_PARF_LTSSM 0x1b0
#define QCA_LTSSM_ENABLE (1u << 8)
#define QCA_ELBI_SYS_STTS 0x08
#define QCA_XMLH_LINK_UP (1u << 10)
#define QCA_LINK_DLL_ACTIVE (1u << 29) /* PCIe Link Status in upper halfword */

static bool
qca_vote_rail(unsigned rail, bool on)
{
	const struct hakios_board *b = hakios_board();
	uint32_t base = qca_rail_address[rail];
	uint32_t address[] = {base, base + 8, base + 4};
	uint32_t data[] = {b->qca6390.supply_mv[rail], 7, 1};
	unsigned count = 3;
	const char *error;

	if (!on) {
		address[0] = base + 4;
		data[0] = 0;
		count = 1;
	}
	hakios_rpmh_lock();
	error = hakios_rpmh_send_rsc(qca_rsc, b->rpmh.tcs_offset, address, data, count);
	hakios_rpmh_unlock();
	hakios_tl("qca6390: 2 RPMh %s %s: %s\n", b->qca6390.supplies[rail], on ? "enable" : "release", error ?: "acked");
	return error == NULL;
}

static bool
qca_supply_on(void)
{
	const struct hakios_board *b = hakios_board();
	for (unsigned i = 0; i < 2; i++) {
		if (qca_rail_state[i] == QCA_RAIL_READY)
			continue;
		if (qca_rail_state[i] != QCA_RAIL_OFF || !qca_db || !qca_rsc) {
			hakios_tl("qca6390: 2 BLOCKED: rail %s is neither ready nor confirmed off, or RPMh is unavailable\n",
			    b->qca6390.supplies[i]);
			return false;
		}
		qca_rail_address[i] = hakios_cmd_db_address(qca_db, b->rpmh.cmd_db_size, b->qca6390.supplies[i]);
		if ((qca_rail_address[i] & 0xf00ff) != 0x40000) {
			hakios_tl("qca6390: 2 BLOCKED: invalid VRM resource for %s\n", b->qca6390.supplies[i]);
			return false;
		}
	}
	for (unsigned i = 0; i < 2; i++) {
		if (qca_rail_state[i] == QCA_RAIL_OFF) {
			qca_rail_votes |= 1u << i;
			if (!qca_vote_rail(i, true))
				return false;
		}
	}
	if (!qca_rail_votes)
		return true;
	sleep_us(5000);
	return qca_rails();
}

static bool
qca_set_rcg(unsigned index, uint32_t cfg)
{
	vm_offset_t cmd = qca_gcc + qca_rcg_cmd[index];
	if (!qca_poll(cmd, 1, 0, 100, 50))
		return false;
	wr(cmd + 4, (rd(cmd + 4) & ~QCA_RCG_CFG_MASK) | cfg);
	wr(cmd, rd(cmd) | 1);
	return qca_poll(cmd, 1, 0, 100, 50) && (rd(cmd + 4) & QCA_RCG_CFG_MASK) == cfg;
}

static bool
qca_program_rcg(unsigned index, uint32_t cfg)
{
	qca_rcg_saved[index] = rd(qca_gcc + qca_rcg_cmd[index] + 4) & QCA_RCG_CFG_MASK;
	if (qca_rcg_saved[index] == cfg)
		return true;
	qca_rcg_changed |= 1u << index;
	return qca_set_rcg(index, cfg);
}
static bool
qca_change(vm_offset_t addr, uint32_t mask, uint32_t value)
{
	if (qca_undo_count == sizeof(qca_undo)/sizeof(qca_undo[0])) return false;
	uint32_t old = rd(addr);
	qca_undo[qca_undo_count++] = (__typeof__(qca_undo[0])){addr, old, mask};
	wr(addr, (old & ~mask) | (value & mask));
	return (rd(addr) & mask) == (value & mask);
}
static bool
qca_restore_controls(unsigned count)
{
	bool good = true;
	while (qca_undo_count > count) {
		unsigned i = --qca_undo_count;
		uint32_t value = (rd(qca_undo[i].addr) & ~qca_undo[i].mask) | (qca_undo[i].old & qca_undo[i].mask);
		wr(qca_undo[i].addr, value);
		if ((rd(qca_undo[i].addr) & qca_undo[i].mask) != (value & qca_undo[i].mask)) {
			good = false;
			hakios_tl("qca6390: %u FAIL rollback readback pa=%#lx\n", qca_level, (unsigned long)qca_pa(qca_undo[i].addr));
		}
	}
	return good;
}

static bool
qca_rollback(void)
{
	hakios_tl("qca6390: %u rollback begin: restore live DBI/iATU, stop LTSSM and WLAN_EN\n", qca_level);
	bool good = qca_restore_controls(qca_power_undo_count);
	if (qca_mem_atu_touched) wr(qca_win[4] + 0x204, 0);
	if (qca_cfg_atu_touched) wr(qca_win[4] + 4, 0);
	if (qca_ltssm_started) {
		vm_offset_t ltssm = qca_win[0] + QCA_PARF_LTSSM;
		wr(ltssm, rd(ltssm) & ~QCA_LTSSM_ENABLE);
		if (rd(ltssm) & QCA_LTSSM_ENABLE) {
			hakios_tl("qca6390: FAIL rollback cannot stop LTSSM; clocks kept on\n");
			return false;
		}
	}
	if (qca_wlan_enabled) {
		const struct hakios_board *b = hakios_board();
		vm_offset_t gpio = qca_tlmm + b->pins.offsets[b->qca6390.wlan_en];
		wr(gpio + 4, 0);
		if (rd(gpio + 4) & 2) {
			hakios_tl("qca6390: FAIL rollback cannot lower WLAN_EN; clocks kept on\n");
			return false;
		}
	}
	if (qca_phy_started) {
		wr(qca_win[1] + 0x800, 1);
		wr(qca_win[1] + 0x844, 0);
		wr(qca_win[1] + 0x840, 0);
	}

	/* From here on only touch the external GCC/TLMM/RPMh controls. Both
	 * core reset and PHY stop can make controller windows unreachable. */
	hakios_tl("qca6390: %u rollback: controller MMIO finished; restore resets and clocks\n", qca_level);
	if (qca_owned) {
		wr(qca_gcc + 0x6c01c, rd(qca_gcc + 0x6c01c) | 1);
		wr(qca_gcc + 0x6b000, rd(qca_gcc + 0x6b000) | 1);
	}
	if (!qca_restore_controls(0))
		return false;
	for (unsigned i = 2; i-- > 0;) {
		if ((qca_rcg_changed & (1u << i)) && !qca_set_rcg(i, qca_rcg_saved[i]))
			return false;
	}
	if (qca_gdsc_changed) {
		wr(qca_gdsc, rd(qca_gdsc) | QCA_GDSC_COLLAPSE);
		if (!qca_poll(qca_gdsc + 4, QCA_GDSC_DOWN_COMPLETE, QCA_GDSC_DOWN_COMPLETE, 100, 100))
			return false;
	}
	for (unsigned i = 0; i < 2; i++) {
		if (qca_refgen_gated & (1u << i)) {
			vm_offset_t branch = qca_gcc + qca_refgen_cbcr[i];
			wr(branch, rd(branch) | 1);
			good = (rd(branch) & 1) && good;
		}
	}
	for (unsigned i = 2; i-- > 0;) {
		if (qca_rail_votes & (1u << i))
			good = qca_vote_rail(i, false) && good;
	}
	hakios_tl("qca6390: %u rollback end; RC0 power release %s\n", qca_level, good ? "complete" : "failed");
	return good;
}
static bool
qca_power(bool power_endpoint)
{
	const struct hakios_board *b = hakios_board();
	vm_offset_t gpio = qca_tlmm + b->pins.offsets[b->qca6390.wlan_en];
	if (rd(gpio + 4) & 3) {
		hakios_tl("qca6390: 2 BLOCKED: inherited WLAN_EN high; refusing active endpoint takeover\n");
		return false;
	}
	uint32_t gdsc = rd(qca_gdsc);
	bool cold = !(gdsc & QCA_GDSC_ON);
	uint32_t aux = rd(qca_gcc + 0x6b030) & QCA_RCG_CFG_MASK;
	uint32_t refgen = rd(qca_gcc + 0x6f018) & QCA_RCG_CFG_MASK;
	uint32_t pll = rd(qca_gcc);
	bool pll_locked = (pll & QCA_GPLL0_LOCK) != 0;
	uint32_t refgen_branch[2] = {0, 0};
	if (cold) {
		uint32_t rc1 = rd(qca_gcc + 0x8d004);
		uint32_t rc1_cfg = rd(qca_gcc + 0x8d008);
		refgen_branch[0] = rd(qca_gcc + qca_refgen_cbcr[0]);
		refgen_branch[1] = rd(qca_gcc + qca_refgen_cbcr[1]);
		hakios_tl("qca6390: 2 cold RC0: GPLL0 MODE %#x (LOCK_DET %u), RC1 GDSCR %#x CFG %#x; REFGEN CBCRs %#x/%#x\n",
		    pll, (unsigned)pll_locked, rc1, rc1_cfg, refgen_branch[0], refgen_branch[1]);
		if (!pll_locked || (gdsc & (QCA_GDSC_HW_CONTROL | QCA_GDSC_COLLAPSE)) != QCA_GDSC_COLLAPSE) {
			hakios_tl("qca6390: 2 BLOCKED: GPLL0 unlocked or RC0 not software-collapsed\n");
			return false;
		}
		if (aux != QCA_AUX_XO &&
		    ((rd(qca_gcc + 0x6f004) & (QCA_CLK_OFF | 1)) != QCA_CLK_OFF ||
		    !(rd(qca_gcc + 0x6b020) & QCA_CLK_OFF) || (rd(qca_gcc + 0x5200c) & 8))) {
			hakios_tl("qca6390: 2 BLOCKED: AUX source is in use\n");
			return false;
		}
		if (refgen != QCA_REFGEN_100MHZ &&
		    (rc1 & (QCA_GDSC_ON | QCA_GDSC_HW_CONTROL | QCA_GDSC_COLLAPSE)) != QCA_GDSC_COLLAPSE &&
		    (refgen_branch[1] & (QCA_CLK_OFF | 1)) != QCA_CLK_OFF) {
			hakios_tl("qca6390: 2 BLOCKED: incompatible REFGEN with RC1 potentially active\n");
			return false;
		}
	} else if (aux != QCA_AUX_XO || (refgen != QCA_AUX_XO && (refgen != QCA_REFGEN_100MHZ || !pll_locked))) {
		hakios_tl("qca6390: 2 BLOCKED: active AUX/REFGEN source rates are incompatible\n");
		return false;
	}
	if (!qca_supply_on())
		return false;
	if (cold) {
		if (refgen != QCA_REFGEN_100MHZ) {
			for (unsigned i = 0; i < 2; i++) {
				vm_offset_t branch = qca_gcc + qca_refgen_cbcr[i];
				if (refgen_branch[i] & 1) {
					qca_refgen_gated |= 1u << i;
					wr(branch, rd(branch) & ~1u);
				}
				if (!qca_poll(branch, QCA_CLK_OFF | 1, QCA_CLK_OFF, 100, 100))
					return false;
			}
		}
		qca_gdsc_changed = true;
		wr(qca_gdsc, gdsc & ~QCA_GDSC_COLLAPSE);
		if (!qca_poll(qca_gdsc + 4, QCA_GDSC_UP_COMPLETE, QCA_GDSC_UP_COMPLETE, 100, 100) ||
		    !qca_program_rcg(0, QCA_AUX_XO) || !qca_program_rcg(1, QCA_REFGEN_100MHZ))
			return false;
		hakios_tl("qca6390: 2 RC0 GDSC on; AUX 19.2 MHz, REFGEN 100 MHz; inherited CX\n");
	}
	if (!qca_change(qca_gcc + 0x5200c, 0x2f, 0x2f)) return false;
	static const uint32_t halt[] = {0x6b010, 0x6b014, 0x6b018, 0x6b01c, 0x6b020};
	for (unsigned i = 0; i < sizeof(halt)/sizeof(halt[0]); i++) {
		if (!qca_poll(qca_gcc + halt[i], 0x80000000u, 0, 100, 100)) return false;
	}
	if (!qca_change(qca_gcc + 0x90018, 1, 1) ||
	    !qca_poll(qca_gcc + 0x90018, QCA_CLK_OFF, 0, 100, 100)) return false;
	if (!qca_win[0]) {
		for (unsigned i = 0; i < 6; i++) {
			qca_win[i] = ml_io_map(b->qca6390.windows[2*i], b->qca6390.windows[2*i+1]);
			if (!qca_win[i]) return false;
		}
	}
	if (!cold && !(rd(qca_gcc + 0x6b000) & 1) &&
	    (rd(qca_win[0] + QCA_PARF_LTSSM) & QCA_LTSSM_ENABLE)) {
		hakios_tl("qca6390: 2 BLOCKED: inherited LTSSM enabled\n");
		return false;
	}
	uint32_t ownership = sm8150_gpio_ownership(rd(gpio));
	uint32_t output = CFG_OUTPUT | CFG_DRIVE_MA(16) | PULL_UP;
	/* Preload low before enabling the output and routing the pad to chip TLMM.
	 * Journal the ownership bit with the other writable configuration fields. */
	if (!qca_change(gpio + 4, IO_LATCH, 0) ||
	    !qca_change(gpio, CFG_GPIO_MASK | ownership, output | ownership)) {
		hakios_tl("qca6390: 2 FAIL WLAN_EN GPIO%u output configuration, cfg=%#x\n",
		    b->qca6390.wlan_en, rd(gpio));
		return false;
	}
	/* pinctrl-sm8150.c:1350: GPIO36 pci_e0 is mux 1; DT pull-up, 2mA. */
	if (!qca_change(qca_tlmm + b->pins.offsets[b->qca6390.clkreq], 0x3ff, 7)) return false;
	/* Nabu CNSS asserts GPIO169 before PCIe enumeration. Allow the endpoint
	 * PMU to settle before starting the PHY, and keep >=100 ms to CFG0. */
	if (power_endpoint) {
		qca_wlan_enabled = true;
		wr(gpio + 4, IO_LATCH);
		sleep_ms(100);
		uint32_t state = rd(gpio + 4);
		hakios_tl("qca6390: 2 WLAN_EN GPIO%u cfg=%#x latch=%u pad=%u after 100 ms\n",
		    b->qca6390.wlan_en, rd(gpio), !!(state & IO_LATCH), !!(state & IO_PAD));
		if ((state & (IO_LATCH | IO_PAD)) != (IO_LATCH | IO_PAD)) {
			hakios_tl("qca6390: 2 FAIL WLAN_EN did not read back high\n");
			return false;
		}
	}
	if (!qca_change(qca_gcc + 0x6b000, 1, 1) || !qca_change(qca_gcc + 0x6c01c, 1, 1)) return false;
	sleep_us(1000); /* pcie-qcom.c:989; QMP minimum 200us at :4774 */
	wr(qca_gcc + 0x6b000, rd(qca_gcc + 0x6b000) & ~1u);
	wr(qca_gcc + 0x6c01c, rd(qca_gcc + 0x6c01c) & ~1u);
	sleep_us(1000);
	if ((rd(qca_gcc + 0x6b000) | rd(qca_gcc + 0x6c01c)) & 1) return false;
	qca_owned = true;
	if (cold && (!qca_change(qca_gcc + qca_refgen_cbcr[0], 1, 1) ||
	    !qca_poll(qca_gcc + qca_refgen_cbcr[0], QCA_CLK_OFF, 0, 100, 100))) return false;
	if (!qca_change(qca_gcc + 0x8c00c, 1, 1) || !qca_change(qca_gcc + 0x6f004, 1, 1)) return false;
	if (!qca_poll(qca_gcc + 0x8c00c, 0x80000000u, 0, 100, 100) ||
	    !qca_poll(qca_gcc + 0x6f004, 0x80000000u, 0, 100, 100)) return false;
	/* pcie-qcom.c:1005-1030. Leave ASPM disabled for first training. */
	wr(qca_win[0] + 0x1000, 4);
	wr(qca_win[0] + 0x40, rd(qca_win[0] + 0x40) & ~1u);
	wr(qca_win[0] + 0x350, b->qca6390.windows[4]); wr(qca_win[0] + 0x354, 0);
	wr(qca_win[0] + 0x634, b->qca6390.windows[8]); wr(qca_win[0] + 0x638, 0);
	wr(qca_win[0] + 0x358, 0); wr(qca_win[0] + 0x35c, 0x80000000u);
	/* Match the Nabu pci-msm PARF_SYS_CTRL setting for first training. */
	wr(qca_win[0], 0x365e);
	wr(qca_win[0] + 0x174, rd(qca_win[0] + 0x174) | 0x10);
	wr(qca_win[0] + 0x20, rd(qca_win[0] + 0x20) | 0x20);
	wr(qca_win[0] + 0x1a8, rd(qca_win[0] + 0x1a8) | 0x80000000u);
	qca_phy_started = true;
	wr(qca_win[1] + 0x840, 3);
	for (unsigned i = 0; i < sizeof(qca_phy_init)/sizeof(qca_phy_init[0]); i++) {
		wr(qca_win[1] + qca_phy_init[i].offset, qca_phy_init[i].value);
	}
	for (unsigned i = 0; i < sizeof(qca_nabu_phy_tuning)/sizeof(qca_nabu_phy_tuning[0]); i++) {
		wr(qca_win[1] + qca_nabu_phy_tuning[i].offset, qca_nabu_phy_tuning[i].value);
	}
	if (!qca_change(qca_gcc + 0x5200c, 0x10, 0x10)) return false; /* PIPE, delay-only */
	wr(qca_win[1] + 0x800, 0); wr(qca_win[1] + 0x844, 3);
	sleep_us(1000); /* phy-qcom-qmp-pcie.c:4862 */
	if ((rd(qca_win[1] + 0x844) & 3) != 3 || (rd(qca_win[1] + 0x840) & 3) != 3 ||
	    (rd(qca_win[1] + 0x800) & 1)) return false;
	if (!qca_poll(qca_win[1] + b->qca6390.phy_status, 1u << b->qca6390.phy_status_bit, 0, 200, 100)) return false;
	uint32_t clkref = rd(qca_gcc + 0x8c00c), pipe = rd(qca_gcc + 0x6b024);
	hakios_tl("qca6390: 2 PASS PHY ready; GCC CLKREF=%#x PIPE=%#x\n", clkref, pipe);
	return true;
}

/* Step 3: BAR mapping, no bus mastering or DMA. DesignWare unrolled region 0,
 * CFG0 type 4, target BDF 01:00.0; pcie-designware.h:245 and .c:461.
 * Config command writes always zero the adjacent W1C status halfword. */
static unsigned
qca_pcie_cap(vm_offset_t cfg)
{
	unsigned off = rd(cfg + 0x34) & 0xff;
	for (unsigned n = 0; n < 48 && off >= 0x40 && off <= 0xfc && !(off & 3); n++) {
		uint32_t header = rd(cfg + off);
		if ((header & 0xff) == 0x10) return off;
		off = (header >> 8) & 0xff;
	}
	return 0;
}
static bool
qca_link(void)
{
	vm_offset_t dbi = qca_win[2], atu = qca_win[4], cfg = qca_win[5];
	const struct hakios_board *b = hakios_board();
	unsigned cap = qca_pcie_cap(dbi);
	if (!cap || cap > 0xe8) {
		hakios_tl("qca6390: 3 FAIL root PCIe capability missing/invalid\n");
		return false;
	}
	wr(dbi + cap + 0x10, (rd(dbi + cap + 0x10) & 0xffff) & ~3u); /* ASPM off */
	if (!qca_change(dbi + 0x18, ~0u, 0x00010100)) return false; /* primary 0, secondary/subordinate 1 */
	/* pci-msm waits ep-latency after PHY ready. RC0 has no PERST GPIO in
	 * the Nabu DT, so there is no separate reset to release here. */
	sleep_ms(b->qca6390.ep_latency_ms);
	vm_offset_t clkreq = qca_tlmm + b->pins.offsets[b->qca6390.clkreq];
	vm_offset_t ltssm = qca_win[0] + QCA_PARF_LTSSM;
	vm_offset_t elbi = qca_win[3] + QCA_ELBI_SYS_STTS;
	hakios_tl("qca6390: 3 training: PHY ready + %u ms, CLKREQ# pad=%u, no board PERST GPIO\n",
	    b->qca6390.ep_latency_ms, rd(clkreq + 4) & 1);
	qca_ltssm_started = true;
	wr(ltssm, rd(ltssm) | QCA_LTSSM_ENABLE);
	uint32_t status = 0, link = 0;
	for (unsigned i = 0; i < 100; i++) {
		sleep_ms(10);
		status = qca_poll_read(elbi);
		if (status & QCA_XMLH_LINK_UP) {
			link = qca_poll_read(dbi + cap + 0x10);
			if (link & QCA_LINK_DLL_ACTIVE)
				break;
		}
	}
	if (!(status & QCA_XMLH_LINK_UP) || !(link & QCA_LINK_DLL_ACTIVE)) {
		hakios_tl("qca6390: 3 FAIL link timeout ELBI=%#x LTSSM=%#x PARF=%#x DEBUG1=%#x link-control/status=%#x\n",
		    status, (status >> 12) & 0x3f, rd(ltssm), rd(dbi + 0x72c), rd(dbi + cap + 0x10));
		return false;
	}
	hakios_tl("qca6390: 3 link up; ELBI=%#x root link-control/status=%#x\n", status, link);
	/* Region 0 starts disabled. No stale outbound mapping survives rollback. */
	qca_cfg_atu_touched = true;
	wr(atu + 4, 0);
	wr(atu + 8, b->qca6390.windows[10]); wr(atu + 0xc, 0);
	wr(atu + 0x10, b->qca6390.windows[10] + 0xfff);
	wr(atu + 0x20, 0);
	wr(atu + 0x14, 1u << 24); wr(atu + 0x18, 0); wr(atu, 4);
	wr(atu + 4, 0x80000000u);
	if (!qca_poll(atu + 4, 0x80000000u, 0x80000000u, 100, 100)) return false;
	uint32_t id = rd(cfg);
	hakios_tl("qca6390: 3 endpoint 01:00.0 ID=%04x:%04x expect=17cb:1101\n", id & 0xffff, id >> 16);
	if (id != 0x110117cb) return false;
	(void)rd(cfg + 8); /* revision and class */
	uint32_t command = rd(cfg + 4) & 0xffff;
	uint32_t bar = rd(cfg + 0x10), high = 0;
	bool wide = (bar & 6) == 4;
	if ((command & 4) || (bar & 1) || ((bar & 6) != 0 && !wide)) {
		hakios_tl("qca6390: 3 FAIL active bus master or unsupported BAR0 type\n");
		return false;
	}
	if (wide) high = rd(cfg + 0x14);
	qca_ep_bar = bar; qca_ep_high = high; qca_ep_command = command;
	qca_ep_wide = wide;
	wr(cfg + 4, command & ~7u);
	if ((rd(cfg + 4) & 7) != 0) { wr(cfg + 4, command); return false; }
	wr(cfg + 0x10, 0xffffffffu);
	if (wide) wr(cfg + 0x14, 0xffffffffu);
	uint64_t mask = rd(cfg + 0x10) & ~15u;
	if (wide) mask |= (uint64_t)rd(cfg + 0x14) << 32;
	uint64_t size = wide ? (~mask + 1) : (uint32_t)(~mask + 1);
	/* Restore even an invalid/zero sizing response before reporting failure. */
	if (wide) wr(cfg + 0x14, high);
	wr(cfg + 0x10, bar); wr(cfg + 4, command);
	bool restored = rd(cfg + 0x10) == bar && (!wide || rd(cfg + 0x14) == high) && (rd(cfg + 4) & 0xffff) == command;
	hakios_tl("qca6390: 3 BAR0 %u-bit mask=%#llx size=%#llx restored=%u (no assignment/DMA)\n",
	    wide ? 64 : 32, (unsigned long long)mask, (unsigned long long)size, restored);
	if (!restored || !mask || !size || (size & (size - 1)) || size > b->qca6390.windows[15]) return false;
	/* A diagnostic level 3 now assigns BAR0, but still never enables DMA. */
	uint64_t assigned = ((uint64_t)b->qca6390.windows[14] + size - 1) & ~(size - 1);
	if (assigned + size > (uint64_t)b->qca6390.windows[14] + b->qca6390.windows[15]) return false;
	qca_ep_saved = true;
	qca_root_command = rd(dbi + 4) & 0xffff;
	wr(cfg + 4, command & ~7u);
	if (wide) wr(cfg + 0x14, 0);
	wr(cfg + 0x10, (uint32_t)assigned | (bar & 15));
	/* Outbound region 1: CPU BAR aperture -> identical PCI memory address. */
	vm_offset_t mem = atu + 0x200;
	qca_mem_atu_touched = true;
	wr(mem + 4, 0); wr(mem + 8, (uint32_t)assigned); wr(mem + 12, 0);
	wr(mem + 16, (uint32_t)(assigned + size - 1));
	wr(mem + 20, (uint32_t)assigned); wr(mem + 24, 0); wr(mem + 32, 0);
	wr(mem, 0); wr(mem + 4, 0x80000000u);
	if (!qca_poll(mem + 4, 0x80000000u, 0x80000000u, 100, 100)) return false;
	/* Root bridge memory window covers the entire board-provided aperture. */
	if (!qca_change(dbi + 0x20, ~0u,
	    ((b->qca6390.windows[14] >> 16) & 0xfff0) |
	    ((b->qca6390.windows[14] + b->qca6390.windows[15] - 1) & 0xfff00000))) return false;
	wr(dbi + 4, (rd(dbi + 4) & 0xffff) | 2); /* status W1C bits always zero */
	wr(cfg + 4, (command & ~7u) | 2);
	if (rd(cfg + 0x10) != ((uint32_t)assigned | (bar & 15)) || (rd(cfg + 4) & 7) != 2) return false;
	qca_bar_size = (uint32_t)size;
	qca_bar = ml_io_map((vm_offset_t)assigned, (vm_size_t)size);
	if (!qca_bar || size < 0x100000) return false;
	uint32_t hw = rd(qca_bar + 0x224);
	hakios_tl("qca6390: 3 BAR0 assigned=%#llx size=%#x SOC_HW_VERSION=%#x major=%u minor=%u\n",
	    (unsigned long long)assigned, qca_bar_size, hw, (hw >> 8) & 15, hw & 255);
	if (hw == ~0u || ((hw >> 8) & 15) != 2) return false;
	hakios_tl("qca6390: 3 PASS expected endpoint and BAR0; QCA6390 hw2.0; bus master disabled\n");
	return true;
}

#include "qca6390_dma.h"
#include "qca6390_mhi.h"
#include "qca6390_ipcr.h"
#include "qca6390_wlfw.h"

static void
qca_run(uint32_t asked)
{
	const struct hakios_board *b = hakios_board();
	if (!b->soc || !b->qca6390.windows[0] || !b->qca6390.gdsc || !b->clocks.gcc || !b->pins.tlmm ||
	    !b->pins.offsets || !b->pins.size || b->qca6390.wlan_en > 255 || b->qca6390.clkreq != 36 ||
	    !b->qca6390.supplies[0] || !b->qca6390.supplies[1] ||
	    strcmp(b->qca6390.supplies[0], "ldoc3") || strcmp(b->qca6390.supplies[1], "ldoa5") ||
	    b->qca6390.supply_mv[0] != 1200 || b->qca6390.supply_mv[1] != 880 ||
	    b->qca6390.ep_latency_ms > 1000 || strcmp(b->soc, "sm8150") || b->qca6390.phy_status != 0x814 ||
	    b->qca6390.phy_power_down != 0x840 || b->qca6390.phy_status_bit != 6 || b->qca6390.phy_version != 0x83e) {
		hakios_tl("qca6390: FAIL incomplete board resources or unsupported PHY layout\n");
		return;
	}
	static const uint32_t minimum[] = {0x1004, 0x1000, 0x730, 0xc, 0x224, 0x1000, 0x1000, 0x1000};
	for (unsigned i = 0; i < 8; i++) {
		uint32_t base = b->qca6390.windows[2*i], size = b->qca6390.windows[2*i+1];
		if (!base || (base & 3) || size < minimum[i] || (uint64_t)base + size > 0x100000000ull) {
			hakios_tl("qca6390: FAIL invalid MMIO window %u\n", i);
			return;
		}
	}
	bool ok = true;
	for (qca_level = 1; qca_level <= asked; qca_level++) {
		hakios_tl("qca6390: %u BEGIN\n", qca_level);
		switch (qca_level) {
		case 1: ok = qca_survey(); break;
		case 2:
			ok = qca_power(asked >= 3);
			qca_power_undo_count = qca_undo_count;
			break;
		case 3: ok = qca_link(); break;
		case 4: ok = qca_dma_start(); break;
		case 5: ok = qca_mhi_boot(asked >= 6); break;
		case 6: ok = qca_wlfw_gate(); break;
		case 7:
			hakios_tl("qca6390: 7 BLOCKED: ath11k PCI runtime needs PCI/MSI/DMA and MHI binding; core, HTC/WMI and scan unavailable\n");
			ok = false;
			break;
		default:
			ok = false;
			break;
		}
		if (!ok) {
			hakios_tl("qca6390: %u FAIL\n", qca_level);
			break;
		}
		hakios_tl("qca6390: %u DONE\n", qca_level);
	}
	unsigned completed = ok ? asked : qca_level - 1;
	if (asked >= 7 && completed < 6)
		hakios_tl("qca6390: 7 BLOCKED: requires successful WLFW gate 6\n");
	if (asked >= 8 && completed < 7)
		hakios_tl("qca6390: 8 BLOCKED: WPA2 join and DHCP require ath11k station and scan\n");
	if (asked >= 9 && completed < 8)
		hakios_tl("qca6390: 9 BLOCKED: ifnet and Apple80211 require a live PCI station\n");
	qca_level = ok ? asked : qca_level;
	if (asked >= 2) {
		/* DMA teardown must precede BAR restore, iATU removal, PHY/clocks. If
		 * quiesce/readback fails, retain mappings and clocks for the live producer. */
		if (qca_ep_saved && !(rd(qca_win[3] + QCA_ELBI_SYS_STTS) & QCA_XMLH_LINK_UP)) {
			hakios_tl("qca6390: FAIL link lost before quiesce; mappings/power retained; reboot required\n");
			return;
		}
		if (!qca_dma_stop()) {
			hakios_tl("qca6390: FAIL quiesce; mappings/power retained; reboot required\n");
			return;
		}
		if (qca_ep_saved) {
			vm_offset_t cfg = qca_win[5];
			wr(cfg + 4, qca_ep_command & ~7u);
			if (qca_ep_wide) wr(cfg + 0x14, qca_ep_high);
			wr(cfg + 0x10, qca_ep_bar); wr(cfg + 4, qca_ep_command);
			wr(qca_win[2] + 4, qca_root_command);
			ok = rd(cfg + 0x10) == qca_ep_bar &&
			    (!qca_ep_wide || rd(cfg + 0x14) == qca_ep_high) &&
			    (rd(cfg + 4) & 0xffff) == qca_ep_command && ok;
		}
		ok = qca_rollback() && !qca_dma.faulted && ok;
	}
	hakios_tl("qca6390: STOP requested=%u completed=%u result=%s\n", asked,
	    completed, ok ? "PASS" : "FAIL-STOP");
}

static void
qca_worker(void *arg, wait_result_t result __unused)
{
	qca_run((uint32_t)(uintptr_t)arg);
	thread_terminate(current_thread());
}

void
hakios_qca6390_init(void)
{
	uint32_t asked = 0;
	if (!PE_parse_boot_argn("qca6390_step", &asked, sizeof(asked)) || !asked ||
	    __atomic_exchange_n(&qca_ran, true, __ATOMIC_RELAXED)) return;
	if (asked > 9 || !hakios_board_has(HAKIOS_HAS_WIFI_QCA6390_PCIE)) {
		hakios_tl("qca6390: FAIL gate=%u requires 1..9 and wifi-qca6390-pcie\n", asked);
		return;
	}

	thread_t thread;
	if (kernel_thread_start(qca_worker, (void *)(uintptr_t)asked, &thread) != KERN_SUCCESS) {
		hakios_tl("qca6390: FAIL cannot start diagnostic worker\n");
		return;
	}
	thread_deallocate(thread);
}
