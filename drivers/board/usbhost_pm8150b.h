#ifndef HAKIOS_USBHOST_PM8150B_H
#define HAKIOS_USBHOST_PM8150B_H

#include <stddef.h>

#include "typec_pm8150b.h"

#define TYPEC_MODE_CFG          0x44
#define TYPEC_ROLE_MASK         0x07u
#define TYPEC_ROLE_SOURCE       (1u << 2)
#define TYPEC_ROLE_SINK         (1u << 1)
#define TYPEC_ROLE_DISABLED     (1u << 0)

#define DCDC_INT_RT_STS         0x10
#define DCDC_OTG_FAIL           (1u << 0)
#define DCDC_INT_LATCHED_STS    0x18
#define DCDC_OTG_OC_DIS_SW      (1u << 1)
#define DCDC_OTG_OC             (1u << 2)
#define DCDC_OTG_FAULT_MASK     (DCDC_OTG_FAIL | DCDC_OTG_OC | DCDC_OTG_OC_DIS_SW)
#define DCDC_OTG_COMMAND        0x40
#define DCDC_OTG_ENABLE         (1u << 0)
#define DCDC_OTG_LIMIT          0x52
#define DCDC_OTG_CONFIG         0x53
#define DCDC_OTG_LIMIT_MASK     0x07u
#define DCDC_OTG_LIMIT_NABU     5u
#define DCDC_OTG_HW_ENABLE      (1u << 1)

#define SMB5_CURRENT_STEP_MA    50u
#define SMB5_USBIN_COLLAPSE     (1u << 0)
#define SMB5_APSD_DONE          (1u << 0)
#define SMB5_APSD_QC_AUTH_DONE  (1u << 2)
#define SMB5_QC_STATUS_5V       (1u << 0)
#define SMB5_QC_STATUS_9V       (1u << 1)
#define SMB5_QC_STATUS_12V      (1u << 2)
#define SMB5_QC_STATUS_CONT     (1u << 3)
#define SMB5_APSD_SDP           (1u << 0)
#define SMB5_APSD_OCP           (1u << 1)
#define SMB5_APSD_CDP           (1u << 2)
#define SMB5_APSD_DCP           (1u << 3)
#define SMB5_APSD_FLOAT         (1u << 4)
#define SMB5_APSD_QC2           (1u << 5)
#define SMB5_APSD_QC3           (1u << 6)
#define SMB5_APSD_FAST_MASK     (SMB5_APSD_DCP | SMB5_APSD_QC2 | SMB5_APSD_QC3)

#define SMB5_ADAPTER_ALLOW_5V        0x00u
#define SMB5_ADAPTER_ALLOW_5V_9V     0x03u
#define SMB5_ADAPTER_ALLOW_5V_TO_9V  0x08u
#define SMB5_ADAPTER_ALLOW_5V_TO_12V 0x0cu
#define SMB5_JEITA_HARDLIMIT     (1u << 4)
#define SMB5_JEITA_HOT_SL_CCC    (1u << 1)
#define SMB5_JEITA_COLD_SL_CCC   (1u << 0)
#define SMB5_JEITA_REQUIRED      (SMB5_JEITA_HARDLIMIT | SMB5_JEITA_HOT_SL_CCC | SMB5_JEITA_COLD_SL_CCC)

#define SMB5_TEMP_SOFT_HOT      (1u << 5)
#define SMB5_TEMP_SOFT_COLD     (1u << 4)
#define SMB5_TEMP_HARD_HOT      (1u << 3)
#define SMB5_TEMP_HARD_COLD     (1u << 2)
#define SMB5_TEMP_SOFT_MASK     (SMB5_TEMP_SOFT_HOT | SMB5_TEMP_SOFT_COLD)
#define SMB5_TEMP_HARD_MASK     (SMB5_TEMP_HARD_HOT | SMB5_TEMP_HARD_COLD)

#define SMB5_REG_CHGR_FCC_CFG        0x61u
#define SMB5_REG_USBIN_CMD_HVDCP_2   0x43u
#define SMB5_REG_USBIN_ADAPTER_ALLOW 0x60u
#define SMB5_REG_USBIN_OPTIONS_1     0x62u
#define SMB5_REG_USBIN_ICL_CFG       0x70u
#define SMB5_REG_USBIN_ICL_CMD       0x42u
#define SMB5_REG_USBIN_LOAD_CFG      0x65u
#define SMB5_REG_USBIN_ICL_OPTIONS   0x66u
#define SMB5_ICL_OVERRIDE           (1u << 0)
#define SMB5_ICL_AFTER_APSD         (1u << 4)
#define SMB5_ICL_MODE_CHG           (1u << 0)
#define SMB5_USBIN_HVDCP_ENABLE      (1u << 2)
#define SMB5_USBIN_HVDCP_AUTONOMOUS  (1u << 5)
#define SMB5_USBIN_HVDCP_AUTH_ALG    (1u << 6)
#define SMB5_HVDCP_SINGLE_INC        (1u << 0)
#define SMB5_HVDCP_SINGLE_DEC        (1u << 1)
#define SMB5_HVDCP_IDLE              (1u << 2)
#define SMB5_HVDCP_FORCE_5V          (1u << 3)
#define SMB5_HVDCP_FORCE_9V          (1u << 4)
#define SMB5_QC2_9V_ICL_MA           2000u
#define SMB5_QC_HELD_MIN_MV          7800u
#define SMB5_QC_HELD_MAX_MV          9700u
#define SMB5_QC_ATTEMPTS             4u
#define SMB5_QC_RETRY_US             30000000ULL
#define SMB5_PD_9V_ICL_MAX_MA        2200u

#define SMB5_DCP_ICL_MAX_MA     2000u
#define SMB5_FAST_ICL_MAX_MA    3000u
#define SMB5_TYPEC_3A_ICL_MA    3000u
#define SMB5_FLOAT_MA           1000u
#define SMB5_FAST_FCC_MAX_MA    3000u
#define SMB5_SOFT_LIMIT_MA      1000u
#define SMB5_UNTYPED_MA         1500u
#define SMB5_SAFE_ICL_MA        500u
#define SMB5_SAFE_FCC_MA        500u
#define SMB5_TEMP_UNKNOWN       (-273)

struct usbhost_fastcharge_plan {
	bool permit_write;
	bool hvdcp_enable;
	uint8_t adapter_allow;
	unsigned voltage_mv;
	unsigned icl_ma;
	unsigned fcc_ma;
};

struct smb5_spmi_owners {
	uint32_t system_ee;
	bool chgr_found;
	bool dcdc_found;
	bool usbin_found;
	uint32_t chgr_owner;
	uint32_t dcdc_owner;
	uint32_t usbin_owner;
	bool chgr_writable;
	bool dcdc_writable;
	bool usbin_writable;
};

enum smb5_reg_target {
	SMB5_TARGET_USBIN,
	SMB5_TARGET_CHGR,
	SMB5_TARGET_DCDC,
	SMB5_TARGET_TYPEC,
};

typedef bool (*smb5_write_fn)(void *context, enum smb5_reg_target target, uint8_t reg, uint8_t value);

struct smb5_regs {
	uint8_t apsd_status;
	uint8_t apsd_result;
	uint8_t typec_sink;
	uint8_t allow;
	uint8_t options;
	uint8_t icl;
	uint8_t fcc;
	uint8_t temp_status;
	uint8_t jeita_cfg;
};

struct smb5_apply_result {
	struct usbhost_fastcharge_plan plan;
	bool writable;
	bool changed;
	bool ok;
	unsigned writes;
};

static inline bool
smb5_fastcharge_writable(const struct smb5_spmi_owners *owners)
{
	if (owners == NULL) {
		return false;
	}
	return owners->chgr_found && owners->dcdc_found && owners->usbin_found &&
	    owners->chgr_owner == owners->system_ee &&
	    owners->dcdc_owner == owners->system_ee &&
	    owners->usbin_owner == owners->system_ee &&
	    owners->chgr_writable && owners->usbin_writable;
}

static inline bool
smb5_sink_ready(uint8_t misc, uint8_t sink, uint8_t source, uint8_t command)
{
	return !(command & DCDC_OTG_ENABLE) && !typec_sink_fault(misc, sink) &&
	    (misc & TYPEC_VBUS_PRESENT) &&
	    typec_attachment(misc, source) == TYPEC_PARTNER_SOURCE;
}

static inline bool
smb5_pump_ready(uint8_t usbin, uint8_t error, uint8_t command, uint8_t pause, uint8_t temp, uint8_t jeita)
{
	return (usbin & 0x3fu) == 0x10u && !(error & 2u) && (command & 1u) && !(pause & 1u) &&
	    temp == 0 && (jeita & SMB5_JEITA_REQUIRED) == SMB5_JEITA_REQUIRED;
}

static inline bool
smb5_qc_ready(uint8_t usbin, uint8_t error, uint8_t command, uint8_t pause, uint8_t temp, uint8_t jeita)
{
	return smb5_pump_ready(usbin & ~SMB5_USBIN_COLLAPSE, error, command, pause, temp, jeita);
}

static inline struct usbhost_fastcharge_plan
usbhost_fastcharge_plan(uint8_t apsd_status, uint8_t apsd_result, uint8_t typec_sink,
    uint8_t temp_status, uint8_t jeita_cfg, int battery_temp_c)
{
	struct usbhost_fastcharge_plan plan = {
		.permit_write = false,
		.hvdcp_enable = false,
		.adapter_allow = SMB5_ADAPTER_ALLOW_5V,
		.voltage_mv = 5000u,
		.icl_ma = SMB5_SAFE_ICL_MA,
		.fcc_ma = SMB5_SAFE_FCC_MA,
	};

	if (apsd_result & SMB5_APSD_SDP) {
		return plan;
	}
	if ((jeita_cfg & SMB5_JEITA_REQUIRED) != SMB5_JEITA_REQUIRED) {
		return plan;
	}
	bool apsd_done = (apsd_status & SMB5_APSD_DONE) != 0;
	bool is_dcp_hvdcp = apsd_done && (apsd_result & SMB5_APSD_FAST_MASK) != 0;
	bool is_cdp = apsd_done && (apsd_result & SMB5_APSD_CDP) != 0;
	bool is_ocp = apsd_done && (apsd_result & SMB5_APSD_OCP) != 0;
	bool is_float = apsd_done && (apsd_result & SMB5_APSD_FLOAT) != 0;
	unsigned rp_ma = typec_sink_rp_ma(typec_sink);
	bool is_typec_high = rp_ma >= 1500u;
	if (!is_dcp_hvdcp && !is_cdp && !is_typec_high && !is_ocp && !is_float) {
		return plan;
	}
	if (battery_temp_c <= -100) {
		return plan;
	}

	plan.permit_write = true;
	if ((temp_status & ~SMB5_TEMP_SOFT_MASK) != 0 || battery_temp_c > 45 || battery_temp_c < 5) {
		return plan;
	}

	unsigned base_icl = is_dcp_hvdcp ? SMB5_DCP_ICL_MAX_MA :
	    is_cdp ? 1500u : rp_ma >= 3000u ? SMB5_TYPEC_3A_ICL_MA :
	    (is_typec_high || is_ocp) ? 1500u : SMB5_FLOAT_MA;
	unsigned base_fcc = is_dcp_hvdcp ? SMB5_DCP_ICL_MAX_MA :
	    is_cdp ? 1500u : rp_ma >= 3000u ? SMB5_FAST_FCC_MAX_MA :
	    (is_typec_high || is_ocp) ? 1500u : SMB5_FLOAT_MA;

	if (!apsd_done) {
		base_icl = base_icl < SMB5_UNTYPED_MA ? base_icl : SMB5_UNTYPED_MA;
		base_fcc = base_fcc < SMB5_UNTYPED_MA ? base_fcc : SMB5_UNTYPED_MA;
	}

	if ((temp_status & SMB5_TEMP_SOFT_MASK) != 0) {
		plan.icl_ma = base_icl < SMB5_SOFT_LIMIT_MA ? base_icl : SMB5_SOFT_LIMIT_MA;
		plan.fcc_ma = base_fcc < SMB5_SOFT_LIMIT_MA ? base_fcc : SMB5_SOFT_LIMIT_MA;
		return plan;
	}

	if (battery_temp_c > 43 || battery_temp_c < 10) {
		plan.icl_ma = base_icl < 1500u ? base_icl : 1500u;
		plan.fcc_ma = base_fcc < 1500u ? base_fcc : 1500u;
		return plan;
	}

	if (battery_temp_c > 40) {
		plan.icl_ma = base_icl < 2000u ? base_icl : 2000u;
		plan.fcc_ma = base_fcc < 2000u ? base_fcc : 2000u;
	} else {
		plan.icl_ma = base_icl;
		plan.fcc_ma = base_fcc;
	}

	return plan;
}

static inline struct usbhost_fastcharge_plan
smb5_pd_fixed_plan(unsigned pd_mv, unsigned pd_ma, uint8_t temp_status, uint8_t jeita_cfg,
    int battery_temp_c)
{
	struct usbhost_fastcharge_plan plan = {
		.permit_write = false,
		.hvdcp_enable = false,
		.adapter_allow = SMB5_ADAPTER_ALLOW_5V,
		.voltage_mv = 5000u,
		.icl_ma = SMB5_SAFE_ICL_MA,
		.fcc_ma = SMB5_SAFE_FCC_MA,
	};

	if ((jeita_cfg & SMB5_JEITA_REQUIRED) != SMB5_JEITA_REQUIRED ||
	    battery_temp_c <= -100 || pd_mv < 5000u || pd_ma < SMB5_SAFE_ICL_MA) {
		return plan;
	}

	plan.permit_write = true;
	if ((temp_status & ~SMB5_TEMP_SOFT_MASK) != 0 || battery_temp_c > 45 || battery_temp_c < 5) {
		return plan;
	}
	if ((temp_status & SMB5_TEMP_SOFT_MASK) != 0) {
		unsigned soft_ma = pd_ma < SMB5_SOFT_LIMIT_MA ? pd_ma : SMB5_SOFT_LIMIT_MA;
		soft_ma -= soft_ma % SMB5_CURRENT_STEP_MA;
		if (soft_ma < SMB5_SAFE_ICL_MA) {
			soft_ma = SMB5_SAFE_ICL_MA;
		}
		plan.icl_ma = soft_ma;
		plan.fcc_ma = soft_ma;
		return plan;
	}

	if (pd_mv >= 9000u && battery_temp_c >= 10 && battery_temp_c <= 40) {
		unsigned icl = pd_ma > SMB5_PD_9V_ICL_MAX_MA ? SMB5_PD_9V_ICL_MAX_MA : pd_ma;
		icl -= icl % SMB5_CURRENT_STEP_MA;
		if (icl < SMB5_SAFE_ICL_MA) {
			icl = SMB5_SAFE_ICL_MA;
		}
		plan.adapter_allow = SMB5_ADAPTER_ALLOW_5V_TO_9V;
		plan.voltage_mv = 9000u;
		plan.icl_ma = icl;
		plan.fcc_ma = icl * 2u < SMB5_FAST_FCC_MAX_MA ? icl * 2u : SMB5_FAST_FCC_MAX_MA;
		return plan;
	}

	unsigned base_ma = pd_ma > SMB5_FAST_ICL_MAX_MA ? SMB5_FAST_ICL_MAX_MA : pd_ma;
	base_ma -= base_ma % SMB5_CURRENT_STEP_MA;
	if (base_ma < SMB5_SAFE_ICL_MA) {
		base_ma = SMB5_SAFE_ICL_MA;
	}
	if (battery_temp_c > 43 || battery_temp_c < 10) {
		plan.icl_ma = base_ma < 1500u ? base_ma : 1500u;
		plan.fcc_ma = base_ma < 1500u ? base_ma : 1500u;
	} else if (battery_temp_c > 40) {
		plan.icl_ma = base_ma < 2000u ? base_ma : 2000u;
		plan.fcc_ma = base_ma < 2000u ? base_ma : 2000u;
	} else {
		plan.icl_ma = base_ma;
		plan.fcc_ma = base_ma < SMB5_FAST_FCC_MAX_MA ? base_ma : SMB5_FAST_FCC_MAX_MA;
	}
	return plan;
}

/* what the detection says when the tablet's own USB pull-up was on the data lines */
static inline bool
smb5_type_doubtful(uint8_t status, uint8_t result)
{
	return (status & SMB5_APSD_DONE) && (result & (SMB5_APSD_OCP | SMB5_APSD_FLOAT)) &&
	    !(result & (SMB5_APSD_SDP | SMB5_APSD_CDP | SMB5_APSD_FAST_MASK));
}

static inline bool
smb5_qc_eligible(uint8_t status, uint8_t result)
{
	return (status & SMB5_APSD_DONE) && (result & SMB5_APSD_FAST_MASK) &&
	    !(result & (SMB5_APSD_SDP | SMB5_APSD_CDP));
}

static inline bool
smb5_qc_voltage_confirmed(uint8_t qc_status, unsigned measured_mv)
{
	if (measured_mv < 8500u || measured_mv > 9500u || (qc_status & SMB5_QC_STATUS_12V)) {
		return false;
	}
	if (qc_status & SMB5_QC_STATUS_CONT) {
		return measured_mv >= 8800u && measured_mv <= 9400u;
	}
	return (qc_status & (SMB5_QC_STATUS_5V | SMB5_QC_STATUS_9V)) == SMB5_QC_STATUS_9V;
}

/* 9 V under load: the cable drops some of it, AICL holds the input above 8 V */
static inline bool
smb5_qc_voltage_held(uint8_t qc_status, unsigned measured_mv)
{
	if (measured_mv < SMB5_QC_HELD_MIN_MV || measured_mv > SMB5_QC_HELD_MAX_MV || (qc_status & SMB5_QC_STATUS_12V)) {
		return false;
	}
	return (qc_status & SMB5_QC_STATUS_CONT) ||
	    (qc_status & (SMB5_QC_STATUS_5V | SMB5_QC_STATUS_9V)) == SMB5_QC_STATUS_9V;
}

struct smb5_qc_retry {
	unsigned failures;
	uint64_t next_us;
};

static inline bool
smb5_qc_may_try(const struct smb5_qc_retry *retry, uint64_t now_us)
{
	return retry->failures < SMB5_QC_ATTEMPTS && now_us >= retry->next_us;
}

/* a charger that cannot hold 9 V counts, a battery that is too warm or too cold does not */
static inline void
smb5_qc_retry_later(struct smb5_qc_retry *retry, uint64_t now_us, bool charger_failed)
{
	if (charger_failed) {
		retry->failures++;
	}
	retry->next_us = now_us + SMB5_QC_RETRY_US * (retry->failures ? retry->failures : 1u);
}

static inline struct usbhost_fastcharge_plan
smb5_qc_fixed_plan(const struct smb5_regs *regs, int temp_c, bool confirmed)
{
	struct usbhost_fastcharge_plan plan = usbhost_fastcharge_plan(regs->apsd_status,
	    regs->apsd_result, regs->typec_sink, regs->temp_status, regs->jeita_cfg, temp_c);
	if (confirmed && smb5_qc_eligible(regs->apsd_status, regs->apsd_result) &&
	    (regs->apsd_status & SMB5_APSD_QC_AUTH_DONE) && plan.permit_write &&
	    regs->temp_status == 0 && temp_c >= 15 && temp_c <= 40) {
		plan.hvdcp_enable = true;
		plan.adapter_allow = SMB5_ADAPTER_ALLOW_5V_TO_9V;
		plan.voltage_mv = 9000u;
		plan.icl_ma = SMB5_QC2_9V_ICL_MA;
		plan.fcc_ma = SMB5_FAST_FCC_MAX_MA;
	}
	return plan;
}

static inline struct smb5_apply_result
smb5_apply_plan(const struct smb5_spmi_owners *owners, const struct smb5_regs *regs,
    struct usbhost_fastcharge_plan plan, smb5_write_fn write, void *context)
{
	struct smb5_apply_result res = {
		.plan = plan,
		.writable = smb5_fastcharge_writable(owners),
		.changed = false,
		.ok = true,
		.writes = 0,
	};

	if (!res.writable || !res.plan.permit_write || write == NULL) {
		return res;
	}

	uint8_t want_allow = res.plan.adapter_allow;
	uint8_t want_options = (uint8_t)((regs->options & ~SMB5_USBIN_HVDCP_ENABLE) |
	    (res.plan.hvdcp_enable ? SMB5_USBIN_HVDCP_ENABLE : 0u));
	uint8_t want_icl = (uint8_t)(res.plan.icl_ma / SMB5_CURRENT_STEP_MA);
	uint8_t want_fcc = (uint8_t)(res.plan.fcc_ma / SMB5_CURRENT_STEP_MA);

	if (regs->options != want_options && !res.plan.hvdcp_enable) {
		res.ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, want_options) && res.ok;
		res.changed = true;
		res.writes++;
	}
	if (regs->allow != want_allow) {
		res.ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ADAPTER_ALLOW, want_allow) && res.ok;
		res.changed = true;
		res.writes++;
	}
	if (regs->options != want_options && res.plan.hvdcp_enable) {
		res.ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, want_options) && res.ok;
		res.changed = true;
		res.writes++;
	}
	if (regs->icl != want_icl) {
		res.ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ICL_CFG, want_icl) && res.ok;
		res.changed = true;
		res.writes++;
	}
	if (regs->fcc != want_fcc) {
		res.ok = write(context, SMB5_TARGET_CHGR, SMB5_REG_CHGR_FCC_CFG, want_fcc) && res.ok;
		res.changed = true;
		res.writes++;
	}
	return res;
}

static inline struct smb5_apply_result
smb5_apply_fastcharge(const struct smb5_spmi_owners *owners, const struct smb5_regs *regs,
    int battery_temp_c, smb5_write_fn write, void *context)
{
	struct usbhost_fastcharge_plan plan = usbhost_fastcharge_plan(regs->apsd_status,
	    regs->apsd_result, regs->typec_sink, regs->temp_status, regs->jeita_cfg,
	    battery_temp_c);
	return smb5_apply_plan(owners, regs, plan, write, context);
}

static inline struct smb5_apply_result
smb5_apply_pd_fastcharge(const struct smb5_spmi_owners *owners, const struct smb5_regs *regs,
    unsigned pd_mv, unsigned pd_ma, int battery_temp_c, smb5_write_fn write, void *context)
{
	struct usbhost_fastcharge_plan plan = smb5_pd_fixed_plan(pd_mv, pd_ma,
	    regs->temp_status, regs->jeita_cfg, battery_temp_c);
	return smb5_apply_plan(owners, regs, plan, write, context);
}

static inline bool
smb5_prepare_pd_9v(const struct smb5_spmi_owners *owners, uint8_t last_options,
    smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL) {
		return false;
	}
	uint8_t safe_options = (uint8_t)(last_options & ~SMB5_USBIN_HVDCP_ENABLE);
	uint8_t safe_icl = (uint8_t)(SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA);

	return write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, safe_options) &&
	    write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ICL_CFG, safe_icl) &&
	    write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V_TO_9V);
}

static inline bool
smb5_reset_fastcharge(const struct smb5_spmi_owners *owners, uint8_t last_options,
    smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL) {
		return false;
	}
	uint8_t safe_options = (uint8_t)(last_options & ~SMB5_USBIN_HVDCP_ENABLE);
	uint8_t safe_icl = (uint8_t)(SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA);
	bool ok = true;

	ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, safe_options) && ok;
	ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V) && ok;
	ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ICL_CFG, safe_icl) && ok;
	return ok;
}

static inline bool
smb5_prepare_charge_pump(const struct smb5_spmi_owners *owners, uint8_t last_options,
    unsigned cp_icl_ma, smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL || cp_icl_ma < SMB5_CURRENT_STEP_MA ||
	    cp_icl_ma > SMB5_SAFE_ICL_MA || cp_icl_ma % SMB5_CURRENT_STEP_MA) {
		return false;
	}
	uint8_t safe_options = (uint8_t)(last_options & ~SMB5_USBIN_HVDCP_ENABLE);
	uint8_t icl_reg = (uint8_t)(cp_icl_ma / SMB5_CURRENT_STEP_MA);
	return write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ICL_CFG, icl_reg) &&
	    write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, safe_options) &&
	    write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V_TO_9V);
}

static inline bool
smb5_prepare_qc3_charge_pump(const struct smb5_spmi_owners *owners, uint8_t last_options,
    unsigned cp_icl_ma, smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL || cp_icl_ma < SMB5_CURRENT_STEP_MA ||
	    cp_icl_ma > SMB5_SAFE_ICL_MA || cp_icl_ma % SMB5_CURRENT_STEP_MA) {
		return false;
	}
	uint8_t qc3_options = (uint8_t)((last_options & ~SMB5_USBIN_HVDCP_AUTONOMOUS) |
	    SMB5_USBIN_HVDCP_ENABLE | SMB5_USBIN_HVDCP_AUTH_ALG);
	uint8_t icl_reg = (uint8_t)(cp_icl_ma / SMB5_CURRENT_STEP_MA);
	return write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ICL_CFG, icl_reg) &&
	    write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, qc3_options) &&
	    write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V_TO_9V);
}

static inline bool
smb5_qc3_pulse(const struct smb5_spmi_owners *owners, bool increment,
    smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL) {
		return false;
	}
	return write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_CMD_HVDCP_2,
	    increment ? SMB5_HVDCP_SINGLE_INC : SMB5_HVDCP_SINGLE_DEC);
}

static inline bool
smb5_force_5v_and_reset(const struct smb5_spmi_owners *owners, uint8_t last_options,
    smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL) {
		return false;
	}
	bool ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_CMD_HVDCP_2, SMB5_HVDCP_FORCE_5V);
	return smb5_reset_fastcharge(owners, last_options, write, context) && ok;
}

static inline bool
smb5_apply_qc2_9v_fallback(const struct smb5_spmi_owners *owners, uint8_t last_options,
    int battery_temp_c, uint8_t temp_status, uint8_t jeita_cfg,
    smb5_write_fn write, void *context)
{
	if (!smb5_fastcharge_writable(owners) || write == NULL) {
		return false;
	}
	if ((jeita_cfg & SMB5_JEITA_REQUIRED) != SMB5_JEITA_REQUIRED ||
	    temp_status != 0 || battery_temp_c < 15 || battery_temp_c > 40) {
		return false;
	}
	uint8_t qc2_options = (uint8_t)((last_options & ~SMB5_USBIN_HVDCP_AUTONOMOUS) |
	    SMB5_USBIN_HVDCP_ENABLE | SMB5_USBIN_HVDCP_AUTH_ALG);
	uint8_t icl_reg = (uint8_t)(SMB5_QC2_9V_ICL_MA / SMB5_CURRENT_STEP_MA);
	uint8_t fcc_reg = (uint8_t)(SMB5_FAST_FCC_MAX_MA / SMB5_CURRENT_STEP_MA);
	bool ok = true;

	ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ADAPTER_ALLOW, SMB5_ADAPTER_ALLOW_5V_9V) && ok;
	ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_OPTIONS_1, qc2_options) && ok;
	ok = write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_ICL_CFG, icl_reg) && ok;
	ok = write(context, SMB5_TARGET_CHGR, SMB5_REG_CHGR_FCC_CFG, fcc_reg) && ok;
	ok = ok && write(context, SMB5_TARGET_USBIN, SMB5_REG_USBIN_CMD_HVDCP_2, SMB5_HVDCP_FORCE_9V);
	return ok;
}

enum usbhost_vbus_state {
	USBHOST_VBUS_INACTIVE,
	USBHOST_VBUS_WAITING,
	USBHOST_VBUS_SAFE0,
	USBHOST_VBUS_SAFE5,
	USBHOST_VBUS_UNEXPECTED,
};

static inline bool
usbhost_return_to_loader(enum typec_attachment attachment, bool safe, unsigned *ready_polls)
{
	if (!safe || attachment != TYPEC_PARTNER_SOURCE) {
		*ready_polls = 0;
		return false;
	}
	if (*ready_polls < 3u) (*ready_polls)++;
	return *ready_polls == 3u;
}

static inline bool
usbhost_data_attach_ready(bool *sent, uint8_t apsd_status, uint8_t apsd_result)
{
	if (*sent || !(apsd_status & SMB5_APSD_DONE) ||
	    !(apsd_result & (SMB5_APSD_SDP | SMB5_APSD_CDP))) return false;
	*sent = true;
	return true;
}

static inline enum usbhost_vbus_state
usbhost_vbus_state(enum typec_attachment attachment, uint8_t misc, uint8_t sm)
{
	if (attachment != TYPEC_PARTNER_SINK) {
		return USBHOST_VBUS_INACTIVE;
	}
	switch (sm & (TYPEC_VSAFE0V | TYPEC_VSAFE5V)) {
	case TYPEC_VSAFE0V:
		return misc & TYPEC_VBUS_PRESENT ? USBHOST_VBUS_UNEXPECTED : USBHOST_VBUS_SAFE0;
	case TYPEC_VSAFE5V:
		return USBHOST_VBUS_SAFE5;
	case 0:
		return USBHOST_VBUS_WAITING;
	default:
		return USBHOST_VBUS_UNEXPECTED;
	}
}

struct smb5_otg_context {
	enum typec_attachment attachment;
	uint8_t typec_misc;
	uint8_t typec_sm;
	uint8_t otg_cmd;
	uint8_t otg_cfg;
	uint8_t dcdc_rt_sts;
	bool host_requested;
	bool usbnet_active;
	bool boost_active;
	bool cp_active;
};

struct smb5_otg_result {
	bool writable;
	bool desired;
	bool enabled;
	bool changed;
	bool ok;
	unsigned writes;
};

static inline bool
usbhost_otg_writable(const struct smb5_spmi_owners *owners)
{
	if (owners == NULL) {
		return false;
	}
	return owners->dcdc_found && owners->dcdc_owner == owners->system_ee &&
	    owners->dcdc_writable;
}

static inline bool
usbhost_otg_fault(uint8_t dcdc_rt_sts)
{
	return (dcdc_rt_sts & DCDC_OTG_FAULT_MASK) != 0;
}

static inline bool
usbhost_otg_desired(const struct smb5_otg_context *ctx)
{
	if (ctx == NULL || !ctx->host_requested || ctx->usbnet_active || ctx->cp_active) {
		return false;
	}
	if (ctx->attachment != TYPEC_PARTNER_SINK || (ctx->typec_misc & TYPEC_VBUS_ERROR)) {
		return false;
	}
	if (usbhost_otg_fault(ctx->dcdc_rt_sts)) {
		return false;
	}
	if ((ctx->otg_cfg & DCDC_OTG_HW_ENABLE) != 0) {
		return false;
	}
	enum usbhost_vbus_state vbus = usbhost_vbus_state(ctx->attachment, ctx->typec_misc, ctx->typec_sm);
	return (ctx->otg_cmd & DCDC_OTG_ENABLE) ? vbus != USBHOST_VBUS_UNEXPECTED :
	    vbus == USBHOST_VBUS_SAFE0;
}

static inline struct smb5_otg_result
smb5_apply_otg_vbus(const struct smb5_spmi_owners *owners, const struct smb5_otg_context *ctx,
    smb5_write_fn write, void *write_ctx)
{
	bool writable = usbhost_otg_writable(owners);
	bool desired = usbhost_otg_desired(ctx);
	bool currently_on = ctx != NULL && (ctx->otg_cmd & DCDC_OTG_ENABLE) != 0;
	struct smb5_otg_result res = {
		.writable = writable,
		.desired = desired,
		.enabled = currently_on,
		.changed = false,
		.ok = true,
		.writes = 0,
	};

	if (ctx == NULL || !writable || write == NULL) {
		return res;
	}

	if (desired && !currently_on) {
		uint8_t next_cmd = (uint8_t)(ctx->otg_cmd | DCDC_OTG_ENABLE);
		res.ok = write(write_ctx, SMB5_TARGET_DCDC, DCDC_OTG_COMMAND, next_cmd);
		res.changed = true;
		res.writes = 1;
		res.enabled = res.ok;
	} else if (!desired && (ctx->boost_active ||
	    (currently_on && ctx->host_requested && !ctx->usbnet_active &&
	    (ctx->otg_cfg & DCDC_OTG_HW_ENABLE) == 0))) {
		uint8_t next_cmd = (uint8_t)(ctx->otg_cmd & ~DCDC_OTG_ENABLE);
		res.ok = write(write_ctx, SMB5_TARGET_DCDC, DCDC_OTG_COMMAND, next_cmd);
		res.changed = true;
		res.writes = 1;
		res.enabled = !res.ok;
	}
	return res;
}

static inline unsigned
usbhost_otg_limit_ma(uint8_t otg_limit_reg)
{
	unsigned code = otg_limit_reg & DCDC_OTG_LIMIT_MASK;
	return code <= DCDC_OTG_LIMIT_NABU ? (code + 1u) * 500u : 0u;
}

static inline uint8_t
usbhost_otg_limit_config(uint8_t reg)
{
	return (uint8_t)((reg & ~DCDC_OTG_LIMIT_MASK) | DCDC_OTG_LIMIT_NABU);
}

static inline bool
usbhost_otg_ramp_ready(enum typec_attachment attachment, uint8_t misc, uint8_t sm,
    bool have_rt, uint8_t rt)
{
	return attachment == TYPEC_PARTNER_SINK && have_rt && !usbhost_otg_fault(rt) &&
	    !(misc & TYPEC_VBUS_ERROR) &&
	    (sm & (TYPEC_VSAFE0V | TYPEC_VSAFE5V)) == TYPEC_VSAFE5V;
}

static inline bool
usbhost_typec_needs_drp(uint8_t mode_cfg)
{
	/* Non-zero role bits (source-only / sink-only / disabled) prevent dual-role OTG detection. */
	return (mode_cfg & TYPEC_ROLE_MASK) != 0;
}

static inline bool
smb5_ensure_typec_drp(uint8_t mode_cfg, bool typec_writable, smb5_write_fn write, void *write_ctx,
    uint8_t *new_cfg_out)
{
	uint8_t next = (uint8_t)(mode_cfg & ~TYPEC_ROLE_MASK);
	if (new_cfg_out != NULL) {
		*new_cfg_out = mode_cfg;
	}
	if (!usbhost_typec_needs_drp(mode_cfg)) {
		return true;
	}
	if (!typec_writable || write == NULL) {
		return false;
	}
	if (!write(write_ctx, SMB5_TARGET_TYPEC, TYPEC_MODE_CFG, next)) {
		return false;
	}
	if (new_cfg_out != NULL) {
		*new_cfg_out = next;
	}
	return true;
}

/*
 * Normalized Type-C status signature for rate-limited console logging.
 * In hardware DRP mode while TYPEC_DETACHED, PM8150B toggles TYPEC_LOCAL_SOURCE, TYPEC_CC2,
 * and TYPEC_VSAFE0V every ~70 ms; masking those bits while detached prevents 10 Hz log floods.
 */
static inline uint32_t
usbhost_log_signature(enum typec_attachment attachment, uint8_t misc, uint8_t sm, int boost)
{
	uint32_t b = (uint32_t)(boost + 2) & 0xfu;
	if (attachment == TYPEC_DETACHED) {
		return ((uint32_t)attachment << 16) | b;
	}
	uint32_t m = (uint32_t)(misc & (TYPEC_CC2 | TYPEC_VBUS_PRESENT));
	uint32_t s = (uint32_t)(sm & (TYPEC_VSAFE0V | TYPEC_VSAFE5V));
	return ((uint32_t)attachment << 16) | (m << 8) | (s << 2) | b;
}

#endif
