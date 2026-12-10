/* Part of the loader (included by loader.c, not compiled alone): the PM8150B charger's input and charge currents while the system is off, as the kernel sets them. */
/* ------------------------------------------------------------------------ */

#include "../../../../drivers/board/usbhost_pm8150b.h"

#define SMB5_PM_CHGR          0x210u
#define SMB5_PM_DCDC          0x211u
#define SMB5_PM_USBIN         0x213u
#define SMB5_PM_TYPEC         0x215u
#define SMB5_ARB_FEATURES     0x004
#define SMB5_ARB_CHANNEL(n)   (0x900 + 4 * (n))
#define SMB5_ARB_OWNER(n)     (0x700 + 4 * (n))
#define SMB5_ARB_MAX          512u
#define SMB5_OBS_SYSTEM       0x10000u
#define SMB5_OBS_CHANNEL      0x80u
#define SMB5_WR_CHANNEL       0x10000u
#define SMB5_CHGR_TEMP_STATUS 0x0d
#define SMB5_CHGR_FCC         0x61
#define SMB5_CHGR_STATUS_1    0x06
#define SMB5_CHGR_ENABLE_CMD  0x42
#define SMB5_CHGR_CFG2        0x51
#define SMB5_CHG_EN_SRC_PIN   0x80u
#define SMB5_CHG_STATE_MASK   0x07u
#define SMB5_CHG_DISABLED     7u
#define SMB5_CHGR_JEITA       0x90
#define SMB5_USBIN_APSD       0x07
#define SMB5_USBIN_ALLOW      0x60
#define SMB5_USBIN_OPTIONS    0x62
#define SMB5_USBIN_ICL        0x70
#define SMB5_USBIN_CMD_APSD   0x41
#define SMB5_USBIN_CMD_HVDCP2 0x43
#define SMB5_FORCE_5V         0x08u
#define SMB5_USBIN_AICL_CMD   0x50
#define SMB5_RERUN_AICL       0x01u
#define SMB5_AICL_LOW_MA      1000u
#define SMB5_USBIN_QC_STATUS  0x09
#define SMB5_APSD_RERUN       0x01u
#define SMB5_BC12_DETECT      0x08u

struct smb5_chan {
	uint64_t observer, write;
	uint32_t owner;
	int found;
};

static struct smb5_chan smb5_chgr, smb5_dcdc, smb5_usbin, smb5_typec;
static int smb5_ready = -1;
static int smb5_fast;
static uint32_t smb5_shown_qc, smb5_shown_apsd, smb5_shown_icl, smb5_shown_aicl, smb5_shown_fcc;

static uint32_t
smb5_rd(uint64_t a)
{
	return *(volatile uint32_t *)(uintptr_t)a;
}

static void
smb5_wr(uint64_t a, uint32_t v)
{
	*(volatile uint32_t *)(uintptr_t)a = v;
}

static int
smb5_wait(uint64_t ch)
{
	uint64_t freq = READ_SYSREG(CNTFRQ_EL0), start = READ_SYSREG(CNTVCT_EL0);
	uint32_t st;

	do {
		st = smb5_rd(ch + 0x08);
	} while (!(st & 1u) && READ_SYSREG(CNTVCT_EL0) - start < freq / 500);
	return (st & 0xfu) == 1u;
}

static int
smb5_read(const struct smb5_chan *c, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	if (!c->found) return 0;
	smb5_wr(c->observer, (1u << 27) | (uint32_t)reg << 4 | (count - 1));
	if (!smb5_wait(c->observer)) return 0;
	uint32_t d0 = smb5_rd(c->observer + 0x18), d1 = count > 4 ? smb5_rd(c->observer + 0x1c) : 0;
	for (uint32_t i = 0; i < count; i++) bytes[i] = (uint8_t)((i < 4 ? d0 : d1) >> (8 * (i % 4)));
	return 1;
}

static bool
smb5_write(void *context, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	const struct smb5_chan *c = target == SMB5_TARGET_USBIN ? &smb5_usbin :
	    target == SMB5_TARGET_CHGR ? &smb5_chgr : &smb5_dcdc;
	(void)context;
	if (c->write == 0) return false;
	smb5_wr(c->write + 0x10, value);
	smb5_wr(c->write, (uint32_t)reg << 4);
	return smb5_wait(c->write);
}

static int
smb5_find(void)
{
	if (smb5_ready >= 0) return smb5_ready;
	smb5_ready = 0;
	if (PLAT->spmi.core == 0 || PLAT->spmi.channels == 0) return 0;
	uint32_t n_ch = smb5_rd(PLAT->spmi.core + SMB5_ARB_FEATURES) & 0x7ffu;
	if (n_ch == 0 || n_ch > SMB5_ARB_MAX) n_ch = SMB5_ARB_MAX;
	for (uint32_t n = 0; n < n_ch; n++) {
		uint32_t id = (smb5_rd(PLAT->spmi.core + SMB5_ARB_CHANNEL(n)) >> 8) & 0xfffu;
		struct smb5_chan *c = id == SMB5_PM_CHGR ? &smb5_chgr : id == SMB5_PM_DCDC ? &smb5_dcdc :
		    id == SMB5_PM_USBIN ? &smb5_usbin : id == SMB5_PM_TYPEC ? &smb5_typec : NULL;
		if (c == NULL || c->found) continue;
		c->found = 1;
		c->owner = smb5_rd(PLAT->spmi.cnfg + SMB5_ARB_OWNER(n)) & 7u;
		c->observer = PLAT->spmi.observer + SMB5_OBS_SYSTEM * PLAT->spmi.ee + SMB5_OBS_CHANNEL * n;
		c->write = c->owner == PLAT->spmi.ee ? PLAT->spmi.channels + SMB5_WR_CHANNEL * n : 0;
	}
	smb5_ready = smb5_chgr.found && smb5_usbin.found && smb5_typec.found;
	print("smb5: channels chgr %d/%d dcdc %d/%d usbin %d/%d typec %d\n", (uint64_t)smb5_chgr.found,
	    (uint64_t)smb5_chgr.owner, (uint64_t)smb5_dcdc.found, (uint64_t)smb5_dcdc.owner,
	    (uint64_t)smb5_usbin.found, (uint64_t)smb5_usbin.owner, (uint64_t)smb5_typec.found);
	return smb5_ready;
}

static void
smb5_charge_enable(void)
{
	uint8_t cfg2 = 0, cmd = 0, status = 0;

	if (!smb5_find() || smb5_chgr.write == 0) return;
	if (!smb5_read(&smb5_chgr, SMB5_CHGR_CFG2, &cfg2, 1) || (cfg2 & SMB5_CHG_EN_SRC_PIN) != 0) return;
	if (!smb5_read(&smb5_chgr, SMB5_CHGR_ENABLE_CMD, &cmd, 1) || (cmd & 1u) != 0) return;
	bool ok = smb5_write(NULL, SMB5_TARGET_CHGR, SMB5_CHGR_ENABLE_CMD, (uint8_t)(cmd | 1u));
	smb5_read(&smb5_chgr, SMB5_CHGR_STATUS_1, &status, 1);
	print("smb5: charging was off (command %x), enabling it: %s, state now %d\n", (uint64_t)cmd,
	    ok ? "ok" : "write failed", (uint64_t)(status & SMB5_CHG_STATE_MASK));
}

static void
smb5_apsd_kick(int host)
{
	static uint64_t last;
	uint8_t apsd = 0, options = 0;
	uint64_t now = READ_SYSREG(CNTVCT_EL0), freq = READ_SYSREG(CNTFRQ_EL0);

	if (!smb5_find() || smb5_usbin.write == 0) return;
	if (!smb5_read(&smb5_usbin, SMB5_USBIN_OPTIONS, &options, 1)) return;
	if ((options & SMB5_BC12_DETECT) == 0) {
		smb5_write(NULL, SMB5_TARGET_USBIN, SMB5_USBIN_OPTIONS, (uint8_t)(options | SMB5_BC12_DETECT));
	}
	if (host) return;
	if (!smb5_read(&smb5_usbin, SMB5_USBIN_APSD, &apsd, 1) || (apsd & SMB5_APSD_DONE) != 0) return;
	if (last != 0 && now - last < 20 * freq) return;
	last = now;
	bool ok = smb5_write(NULL, SMB5_TARGET_USBIN, SMB5_USBIN_CMD_APSD, SMB5_APSD_RERUN);
	print("smb5: no charger type detected (options %x), detecting again: %s\n", (uint64_t)options,
	    ok ? "ok" : "write failed");
}

static void
smb5_report(void)
{
	uint8_t c[2] = {0}, en = 0, cfg2 = 0, fcc = 0, u_in = 0, apsd[3] = {0}, cmd_il = 0, icl = 0, aicl = 0, path = 0;

	if (!smb5_find()) return;
	smb5_read(&smb5_chgr, 0x06, c, 2);
	smb5_read(&smb5_chgr, 0x42, &en, 1);
	smb5_read(&smb5_chgr, 0x51, &cfg2, 1);
	smb5_read(&smb5_chgr, SMB5_CHGR_FCC, &fcc, 1);
	smb5_read(&smb5_usbin, 0x06, &u_in, 1);
	smb5_read(&smb5_usbin, SMB5_USBIN_APSD, apsd, 3);
	smb5_read(&smb5_usbin, 0x40, &cmd_il, 1);
	smb5_read(&smb5_usbin, SMB5_USBIN_ICL, &icl, 1);
	smb5_read(&smb5_dcdc, 0x08, &aicl, 1);
	smb5_read(&smb5_dcdc, 0x0b, &path, 1);
	print("smb5: SOC %d%% V %d I %d T %d action %d | chg_status %x %x enable_cmd %x cfg2 %x FCC %d | usbin %x apsd %x %x %x "
	    "cmd_il %x ICL %d AICL %d path %x\n",
	    (uint64_t)(int64_t)charger_shared.soc_percent, (uint64_t)(int64_t)charger_shared.voltage_mv,
	    (uint64_t)(int64_t)charger_shared.current_ma, (uint64_t)(int64_t)charger_shared.temperature_c,
	    (uint64_t)charger_shared.charger_action, (uint64_t)c[0], (uint64_t)c[1], (uint64_t)en, (uint64_t)cfg2,
	    (uint64_t)fcc * SMB5_CURRENT_STEP_MA, (uint64_t)u_in, (uint64_t)apsd[0], (uint64_t)apsd[1], (uint64_t)apsd[2],
	    (uint64_t)cmd_il, (uint64_t)icl * SMB5_CURRENT_STEP_MA, (uint64_t)aicl * SMB5_CURRENT_STEP_MA, (uint64_t)path);
}

static void
smb5_fastcharge(int temp_c)
{
	uint8_t apsd[2], sink, allow, options, icl, fcc, temp, jeita;
	static int last_icl = -1, last_fcc = -1;

	if (!smb5_find()) return;
	if (!smb5_read(&smb5_usbin, SMB5_USBIN_APSD, apsd, 2) || !smb5_read(&smb5_typec, TYPEC_SINK_STATUS, &sink, 1) ||
	    !smb5_read(&smb5_usbin, SMB5_USBIN_ALLOW, &allow, 1) || !smb5_read(&smb5_usbin, SMB5_USBIN_OPTIONS, &options, 1) ||
	    !smb5_read(&smb5_usbin, SMB5_USBIN_ICL, &icl, 1) || !smb5_read(&smb5_chgr, SMB5_CHGR_FCC, &fcc, 1) ||
	    !smb5_read(&smb5_chgr, SMB5_CHGR_TEMP_STATUS, &temp, 1) || !smb5_read(&smb5_chgr, SMB5_CHGR_JEITA, &jeita, 1)) {
		return;
	}
	struct smb5_spmi_owners owners = {
		.system_ee = PLAT->spmi.ee,
		.chgr_found = smb5_chgr.found, .dcdc_found = smb5_dcdc.found, .usbin_found = smb5_usbin.found,
		.chgr_owner = smb5_chgr.owner, .dcdc_owner = smb5_dcdc.owner, .usbin_owner = smb5_usbin.owner,
		.chgr_writable = smb5_chgr.write != 0, .dcdc_writable = smb5_dcdc.write != 0,
		.usbin_writable = smb5_usbin.write != 0,
	};
	struct smb5_regs regs = {
		.apsd_status = apsd[0], .apsd_result = apsd[1], .typec_sink = sink, .allow = allow,
		.options = options, .icl = icl, .fcc = fcc, .temp_status = temp, .jeita_cfg = jeita,
	};
	struct smb5_apply_result res = smb5_apply_fastcharge(&owners, &regs, temp_c, smb5_write, NULL);
	smb5_fast = res.writable && res.plan.permit_write && res.ok && res.plan.fcc_ma >= 2000u;
	{
		static int reruns, unforced;
		static uint64_t low_since;
		uint8_t qc_status = 0, aicl_now = 0, icl_now = 0;
		uint64_t t = READ_SYSREG(CNTVCT_EL0), hz = READ_SYSREG(CNTFRQ_EL0);
		smb5_read(&smb5_usbin, SMB5_USBIN_QC_STATUS, &qc_status, 1);
		smb5_read(&smb5_dcdc, 0x08, &aicl_now, 1);
		smb5_read(&smb5_usbin, SMB5_USBIN_ICL, &icl_now, 1);
		if ((qc_status & 0x06u) != 0 && res.writable && !unforced) {
			unforced = 1;
			bool ok = smb5_write(NULL, SMB5_TARGET_USBIN, SMB5_USBIN_CMD_HVDCP2, SMB5_FORCE_5V);
			print("smb5: charger above 5 V (QC status %x), back to 5 V: %s\n", (uint64_t)qc_status, ok ? "ok" : "write failed");
		}
		if (!(apsd[0] & SMB5_APSD_DONE)) {
			reruns = unforced = 0;
			low_since = 0;
		} else if (icl_now * SMB5_CURRENT_STEP_MA >= SMB5_AICL_LOW_MA &&
		    aicl_now * SMB5_CURRENT_STEP_MA < SMB5_AICL_LOW_MA / 2 && res.writable) {
			if (low_since == 0) {
				low_since = t;
			} else if (t - low_since >= 3 * hz && reruns < 5) {
				reruns++;
				low_since = t;
				bool ok = smb5_write(NULL, SMB5_TARGET_USBIN, SMB5_USBIN_AICL_CMD, SMB5_RERUN_AICL);
				print("smb5: input stuck at %d mA of %d, running AICL again (%d): %s\n",
				    (uint64_t)aicl_now * SMB5_CURRENT_STEP_MA, (uint64_t)icl_now * SMB5_CURRENT_STEP_MA,
				    (uint64_t)reruns, ok ? "ok" : "write failed");
			}
		} else {
			low_since = 0;
		}
	}
	{
		uint8_t now_icl = icl, now_fcc = fcc, aicl = 0;
		smb5_read(&smb5_usbin, SMB5_USBIN_ICL, &now_icl, 1);
		smb5_read(&smb5_chgr, SMB5_CHGR_FCC, &now_fcc, 1);
		smb5_read(&smb5_dcdc, 0x08, &aicl, 1);
		uint8_t qc = 0;
		smb5_read(&smb5_usbin, 0x09, &qc, 1);
		smb5_shown_qc = qc;
		smb5_shown_apsd = (apsd[0] & SMB5_APSD_DONE) ? apsd[1] | 0x100u : 0;
		smb5_shown_icl = now_icl * SMB5_CURRENT_STEP_MA;
		smb5_shown_fcc = now_fcc * SMB5_CURRENT_STEP_MA;
		smb5_shown_aicl = aicl * SMB5_CURRENT_STEP_MA;
	}
	if (res.changed || (int)res.plan.icl_ma != last_icl || (int)res.plan.fcc_ma != last_fcc) {
		print("smb5: APSD %x result %x sink %x ICL %d FCC %d -> plan %s %d mV ICL %d mA FCC %d mA T %d%s\n",
		    (uint64_t)apsd[0], (uint64_t)apsd[1], (uint64_t)sink, (uint64_t)icl * SMB5_CURRENT_STEP_MA,
		    (uint64_t)fcc * SMB5_CURRENT_STEP_MA, res.plan.permit_write && res.writable ? "applied" : "kept",
		    (uint64_t)res.plan.voltage_mv, (uint64_t)res.plan.icl_ma, (uint64_t)res.plan.fcc_ma,
		    (uint64_t)(int64_t)temp_c, res.ok ? "" : " (write failed)");
		last_icl = (int)res.plan.icl_ma;
		last_fcc = (int)res.plan.fcc_ma;
	}
}
