/* Host test for the nabu Type-C and passive PD PHY monitor. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/pd_pm8150b.h"
#include "../drivers/board/usbhost_pm8150b.h"

struct pd_model {
	uint8_t reg[256];
	unsigned payload_reads;
	unsigned fail_register;
	bool replace_payload, clear_token;
};

static bool
model_read(void *context, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	struct pd_model *model = context;
	assert(count >= 1 && count <= 8 && reg + count <= sizeof(model->reg));
	if (reg == model->fail_register) {
		return false;
	}
	if (reg >= PDPHY_RX_BUFFER) {
		model->payload_reads++;
		if (model->replace_payload && model->payload_reads == 2) {
			model->reg[PDPHY_RX_BUFFER + 1] ^= 2;
		}
		if (model->clear_token) {
			model->reg[PDPHY_RX_ACK] = 0;
		}
	}
	memcpy(bytes, model->reg + reg, count);
	return true;
}

static struct pd_model
pending_frame(unsigned header)
{
	struct pd_model model = {0};
	model.reg[PDPHY_ENABLE] = 1;
	model.reg[PDPHY_FRAME_FILTER] = 0x21;
	model.reg[PDPHY_RX_ACK] = 1;
	model.reg[PDPHY_RX_SIZE] = 1 + 4 * pd_object_count(header);
	model.reg[PDPHY_RX_BUFFER] = (uint8_t)header;
	model.reg[PDPHY_RX_BUFFER + 1] = (uint8_t)(header >> 8);
	return model;
}

static void
put_pdo(struct pd_model *model, unsigned index, uint32_t pdo)
{
	for (unsigned byte = 0; byte < 4; byte++) {
		model->reg[PDPHY_RX_BUFFER + 2 + 4 * index + byte] = (uint8_t)(pdo >> (byte * 8));
	}
}

static void
test_typec(void)
{
	uint8_t connected = TYPEC_ATTACHED | TYPEC_DEBOUNCED;
	uint8_t source = connected | TYPEC_LOCAL_SOURCE;
	assert(typec_attachment(0, TYPEC_SRC_RD_OPEN) == TYPEC_DETACHED);
	assert(typec_attachment(TYPEC_ATTACHED | TYPEC_LOCAL_SOURCE, TYPEC_SRC_RD_OPEN) == TYPEC_UNSTABLE);
	assert(typec_attachment(connected | TYPEC_VBUS_PRESENT, 0) == TYPEC_PARTNER_SOURCE);
	assert(typec_attachment(source, TYPEC_SRC_RD_OPEN) == TYPEC_PARTNER_SINK);
	assert(typec_attachment(source | TYPEC_CC2, TYPEC_SRC_RD_RA | (1u << 5)) == TYPEC_PARTNER_SINK);
	assert(typec_attachment(source, 1) == TYPEC_ACCESSORY);
	assert(typec_attachment(source, 0x10) == TYPEC_ACCESSORY);
	assert(typec_attachment(source | TYPEC_VBUS_ERROR, TYPEC_SRC_RD_OPEN) == TYPEC_FAULT);
	assert(typec_attachment(TYPEC_WATER, 0) == TYPEC_FAULT);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_STD) == 500u);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_1P5) == 1500u);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_3P0) == 3000u);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_SHORT) == 0u);
	assert(typec_sink_rp_ma(0) == 0u);
}

static void
test_source_vbus(void)
{
	uint8_t misc = TYPEC_ATTACHED | TYPEC_DEBOUNCED | TYPEC_LOCAL_SOURCE;
	enum typec_attachment dfp = typec_attachment(misc, TYPEC_SRC_RD_OPEN);
	assert(usbhost_vbus_state(dfp, misc, TYPEC_VSAFE0V) == USBHOST_VBUS_SAFE0);
	assert(usbhost_vbus_state(dfp, misc, 0) == USBHOST_VBUS_WAITING);
	assert(usbhost_vbus_state(dfp, misc | TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V) == USBHOST_VBUS_SAFE5);
	assert(usbhost_vbus_state(dfp, misc, TYPEC_VSAFE0V | TYPEC_VSAFE5V) == USBHOST_VBUS_UNEXPECTED);
	assert(usbhost_vbus_state(dfp, misc | TYPEC_VBUS_PRESENT, TYPEC_VSAFE0V) == USBHOST_VBUS_UNEXPECTED);
	assert(usbhost_vbus_state(TYPEC_PARTNER_SOURCE, TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V) == USBHOST_VBUS_INACTIVE);
	assert(usbhost_vbus_state(TYPEC_DETACHED, 0, TYPEC_VSAFE0V) == USBHOST_VBUS_INACTIVE);
	assert(usbhost_vbus_state(TYPEC_FAULT, misc | TYPEC_WATER, TYPEC_VSAFE5V) == USBHOST_VBUS_INACTIVE);

	struct smb5_spmi_owners otg_ok = {
		.system_ee = 0,
		.dcdc_found = true,
		.dcdc_owner = 0,
		.dcdc_writable = true,
	};
	assert(usbhost_otg_writable(&otg_ok));
	otg_ok.dcdc_owner = 2;
	assert(!usbhost_otg_writable(&otg_ok));
	otg_ok.dcdc_owner = 0;
	otg_ok.dcdc_writable = false;
	assert(!usbhost_otg_writable(&otg_ok));
	assert(!usbhost_otg_writable(NULL));
	assert(usbhost_otg_desired(dfp, 0));
	assert(!usbhost_otg_desired(dfp, DCDC_OTG_HW_ENABLE));
	assert(!usbhost_otg_desired(TYPEC_PARTNER_SOURCE, 0));
	assert(!usbhost_otg_desired(TYPEC_DETACHED, 0));
}

static void
test_source_caps(void)
{
	struct pd_model model = pending_frame(0x31a1);
	struct pd_frame frame;
	unsigned mv, ma;
	put_pdo(&model, 0, (100u << 10) | 300u | (1u << 29));
	put_pdo(&model, 1, (180u << 10) | 200u);
	put_pdo(&model, 2, 3u << 30);
	assert(pd_peek(model_read, &model, &frame) == PD_FRAME && frame.length == 14);
	assert(model.payload_reads == 4);
	assert(model.reg[PDPHY_RX_ACK] == 1);
	assert(pd_fixed_supply(&frame, 0, &mv, &ma) && mv == 5000 && ma == 3000);
	assert(pd_fixed_supply(&frame, 1, &mv, &ma) && mv == 9000 && ma == 2000);
	assert(!pd_fixed_supply(&frame, 2, &mv, &ma));
	assert(!pd_fixed_supply(&frame, 3, &mv, &ma));
	frame.bytes[1] |= 0x80;
	assert(!pd_fixed_supply(&frame, 0, &mv, &ma));
}

static void
test_capture(void)
{
	struct pd_frame frame;
	struct pd_model model = pending_frame(0x0186);
	assert(pd_peek(model_read, &model, &frame) == PD_FRAME && pd_header(&frame) == 0x0186);
	assert(!pd_source_caps(pd_header(&frame)));
	assert(!pd_source_caps(0x1081));
	model = pending_frame(0x7181);
	assert(pd_peek(model_read, &model, &frame) == PD_FRAME && frame.length == PD_MAX_FRAME);
	assert(model.payload_reads == 8);
	model.reg[PDPHY_RX_SIZE]++;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && frame.length == 0);
	model = pending_frame(0x1181);
	model.reg[PDPHY_RX_SIZE] = 1;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && frame.length == 0);
	model = pending_frame(0x0183);
	model.reg[PDPHY_RX_STATUS] = 1;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && model.payload_reads == 0);
	model.reg[PDPHY_RX_STATUS] = 0;
	model.reg[PDPHY_FRAME_FILTER] = 0;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && model.payload_reads == 0);
	model.reg[PDPHY_FRAME_FILTER] = 0x21;
	model.reg[PDPHY_ENABLE] = 0;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && model.payload_reads == 0);
	model.reg[PDPHY_ENABLE] = 1;
	model.reg[PDPHY_RX_ACK] = 0;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && model.payload_reads == 0);
	model.reg[PDPHY_RX_ACK] = 1;
	model.fail_register = PDPHY_RX_BUFFER;
	assert(pd_peek(model_read, &model, &frame) == PD_READ_ERROR && frame.length == 0);
	model.fail_register = 0;
	model.replace_payload = true;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && frame.length == 0);
	model.replace_payload = false;
	model.clear_token = true;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && frame.length == 0);
}

static void
test_fastcharge_plan(void)
{
	const uint8_t jeita_on = 0x1bu;
	struct usbhost_fastcharge_plan p;

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_SDP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(!p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_SDP, TYPEC_SNK_RP_3P0, 0, jeita_on, 25);
	assert(!p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_CDP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(p.permit_write && p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V_9V &&
	    p.voltage_mv == 9000u && p.icl_ma == 2000u && p.fcc_ma == 3000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_QC2, TYPEC_SNK_RP_STD, 0, jeita_on, 10);
	assert(p.permit_write && p.hvdcp_enable && p.voltage_mv == 9000u &&
	    p.icl_ma == 2000u && p.fcc_ma == 3000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_QC3, TYPEC_SNK_RP_STD, 0, jeita_on, 40);
	assert(p.permit_write && p.hvdcp_enable && p.voltage_mv == 9000u &&
	    p.icl_ma == 2000u && p.fcc_ma == 3000u);

	p = usbhost_fastcharge_plan(0, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(!p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_FLOAT, TYPEC_SNK_RP_1P5, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_FLOAT, TYPEC_SNK_RP_3P0, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 2000u && p.fcc_ma == 3000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, 0, 25);
	assert(!p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0,
	    SMB5_JEITA_HOT_SL_CCC | SMB5_JEITA_COLD_SL_CCC, 25);
	assert(!p.permit_write);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0,
	    jeita_on, SMB5_TEMP_UNKNOWN);
	assert(!p.permit_write && p.voltage_mv == 5000u && p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 41);
	assert(p.permit_write && p.hvdcp_enable && p.voltage_mv == 9000u &&
	    p.icl_ma == 2000u && p.fcc_ma == 2000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 44);
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 46);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 8);
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 4);
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD,
	    SMB5_TEMP_SOFT_HOT, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1000u && p.fcc_ma == 1000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD,
	    SMB5_TEMP_SOFT_COLD, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1000u && p.fcc_ma == 1000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD,
	    SMB5_TEMP_HARD_HOT, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD,
	    SMB5_TEMP_HARD_COLD, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 500u && p.fcc_ma == 500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0x04, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 500u && p.fcc_ma == 500u);
}

struct smb5_write_log {
	enum smb5_reg_target target;
	uint8_t reg;
	uint8_t value;
};

struct smb5_mock {
	struct smb5_regs regs;
	struct smb5_write_log log[16];
	unsigned count;
};

static bool
mock_smb5_write(void *context, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	struct smb5_mock *m = context;
	assert(m->count < sizeof(m->log) / sizeof(m->log[0]));
	m->log[m->count++] = (struct smb5_write_log){ .target = target, .reg = reg, .value = value };
	if (target == SMB5_TARGET_USBIN) {
		if (reg == SMB5_REG_USBIN_ADAPTER_ALLOW) m->regs.allow = value;
		else if (reg == SMB5_REG_USBIN_OPTIONS_1) m->regs.options = value;
		else if (reg == SMB5_REG_USBIN_ICL_CFG) m->regs.icl = value;
		else assert(0);
	} else if (target == SMB5_TARGET_CHGR) {
		assert(reg == SMB5_REG_CHGR_FCC_CFG);
		m->regs.fcc = value;
	} else {
		assert(0);
	}
	return true;
}

static void
test_fastcharge_apply(void)
{
	const struct smb5_spmi_owners ee0 = {
		.system_ee = 0,
		.chgr_found = true,
		.dcdc_found = true,
		.usbin_found = true,
		.chgr_owner = 0,
		.dcdc_owner = 0,
		.usbin_owner = 0,
		.chgr_writable = true,
		.usbin_writable = true,
	};
	assert(smb5_fastcharge_writable(&ee0));
	assert(!smb5_fastcharge_writable(NULL));

	struct smb5_spmi_owners non_ee0 = ee0;
	non_ee0.chgr_owner = 2;
	assert(!smb5_fastcharge_writable(&non_ee0));
	non_ee0 = ee0;
	non_ee0.dcdc_owner = 4;
	assert(!smb5_fastcharge_writable(&non_ee0));
	non_ee0 = ee0;
	non_ee0.usbin_owner = 1;
	assert(!smb5_fastcharge_writable(&non_ee0));
	non_ee0 = ee0;
	non_ee0.usbin_writable = false;
	assert(!smb5_fastcharge_writable(&non_ee0));

	struct smb5_mock m = {
		.regs = {
			.apsd_status = 0x11,
			.apsd_result = SMB5_APSD_SDP,
			.typec_sink = TYPEC_SNK_RP_STD,
			.allow = 0x07,
			.options = 0x18,
			.icl = 10,
			.fcc = 30,
			.temp_status = 0x00,
			.jeita_cfg = 0x1b,
		},
	};
	struct smb5_apply_result r = smb5_apply_fastcharge(&ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(r.writable && !r.plan.permit_write && !r.changed && r.writes == 0 && m.count == 0);
	assert(m.regs.icl == 10 && m.regs.options == 0x18);

	m.regs.apsd_result = SMB5_APSD_DCP;
	non_ee0 = ee0;
	non_ee0.usbin_owner = 2;
	r = smb5_apply_fastcharge(&non_ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(!r.writable && !r.changed && r.writes == 0 && m.count == 0);
	assert(!smb5_reset_fastcharge(&non_ee0, m.regs.options, mock_smb5_write, &m));
	assert(m.count == 0);

	r = smb5_apply_fastcharge(&ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(r.writable && r.plan.permit_write && r.changed && r.ok && r.writes == 4 && m.count == 4);
	assert(m.log[0].target == SMB5_TARGET_USBIN && m.log[0].reg == SMB5_REG_USBIN_ADAPTER_ALLOW &&
	    m.log[0].value == SMB5_ADAPTER_ALLOW_5V_9V);
	assert(m.log[1].target == SMB5_TARGET_USBIN && m.log[1].reg == SMB5_REG_USBIN_OPTIONS_1 &&
	    m.log[1].value == (0x18u | SMB5_USBIN_HVDCP_ENABLE));
	assert(m.log[2].target == SMB5_TARGET_USBIN && m.log[2].reg == SMB5_REG_USBIN_ICL_CFG &&
	    m.log[2].value == 40u);
	assert(m.log[3].target == SMB5_TARGET_CHGR && m.log[3].reg == SMB5_REG_CHGR_FCC_CFG &&
	    m.log[3].value == 60u);

	m.count = 0;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(r.writable && r.plan.permit_write && !r.changed && r.writes == 0 && m.count == 0);

	m.regs.temp_status = SMB5_TEMP_SOFT_HOT;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 35, mock_smb5_write, &m);
	assert(r.changed && r.ok && r.writes == 4 && m.count == 4);
	assert(m.log[0].reg == SMB5_REG_USBIN_OPTIONS_1 && m.log[0].value == 0x18u);
	assert(m.log[1].reg == SMB5_REG_USBIN_ADAPTER_ALLOW && m.log[1].value == SMB5_ADAPTER_ALLOW_5V);
	assert(m.log[2].reg == SMB5_REG_USBIN_ICL_CFG && m.log[2].value == 20u);
	assert(m.log[3].reg == SMB5_REG_CHGR_FCC_CFG && m.log[3].value == 20u);

	m.count = 0;
	m.regs.temp_status = SMB5_TEMP_HARD_HOT;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 46, mock_smb5_write, &m);
	assert(r.changed && r.ok && r.writes == 2 && m.count == 2);
	assert(m.regs.allow == SMB5_ADAPTER_ALLOW_5V && (m.regs.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(m.regs.icl == 10u && m.regs.fcc == 10u);

	m.count = 0;
	m.regs.temp_status = 0;
	m.regs.apsd_result = SMB5_APSD_CDP;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(r.changed && r.ok && r.writes == 2 && m.count == 2);
	assert(m.regs.allow == SMB5_ADAPTER_ALLOW_5V && (m.regs.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(m.regs.icl == 30u && m.regs.fcc == 30u);

	m.count = 0;
	m.regs.apsd_result = SMB5_APSD_QC2;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(r.changed && r.ok && r.writes == 4 && m.count == 4);
	assert(m.regs.allow == SMB5_ADAPTER_ALLOW_5V_9V && (m.regs.options & SMB5_USBIN_HVDCP_ENABLE) != 0);
	assert(m.regs.icl == 40u && m.regs.fcc == 60u);

	m.count = 0;
	assert(smb5_reset_fastcharge(&ee0, m.regs.options, mock_smb5_write, &m));
	assert(m.count == 3);
	assert(m.regs.options == 0x18u && m.regs.allow == SMB5_ADAPTER_ALLOW_5V && m.regs.icl == 10u);
}

static void
test_pd_negotiation(void)
{
	struct pd_model model = pending_frame(0x4781);
	struct pd_frame frame, req, crc;
	struct pd_fixed_pdo pdos[PD_MAX_OBJECTS], best;

	put_pdo(&model, 0, (100u << 10) | 300u);
	put_pdo(&model, 1, (180u << 10) | 200u);
	put_pdo(&model, 2, (240u << 10) | 150u);
	put_pdo(&model, 3, 3u << 30);
	assert(pd_peek(model_read, &model, &frame) == PD_FRAME);

	unsigned count = pd_parse_source_caps(&frame, pdos, PD_MAX_OBJECTS);
	assert(count == 3);
	assert(pdos[0].object_pos == 1 && pdos[0].voltage_mv == 5000 && pdos[0].current_ma == 3000);
	assert(pdos[1].object_pos == 2 && pdos[1].voltage_mv == 9000 && pdos[1].current_ma == 2000);
	assert(pdos[2].object_pos == 3 && pdos[2].voltage_mv == 12000 && pdos[2].current_ma == 1500);

	assert(pd_select_best_fixed_pdo(pdos, count, PD_SINK_MAX_MV, PD_SINK_MAX_MA, &best));
	assert(best.object_pos == 2 && best.voltage_mv == 9000 && best.current_ma == 2000);

	struct pd_fixed_pdo high_amp[2] = {
		{ .object_pos = 1, .voltage_mv = 5000, .current_ma = 3000 },
		{ .object_pos = 2, .voltage_mv = 9000, .current_ma = 5000 },
	};
	assert(pd_select_best_fixed_pdo(high_amp, 2, PD_SINK_MAX_MV, PD_SINK_MAX_MA, &best));
	assert(best.object_pos == 2 && best.voltage_mv == 9000 && best.current_ma == 3000);

	struct pd_fixed_pdo five_only[2] = {
		{ .object_pos = 1, .voltage_mv = 5000, .current_ma = 2000 },
		{ .object_pos = 2, .voltage_mv = 15000, .current_ma = 3000 },
	};
	assert(pd_select_best_fixed_pdo(five_only, 2, PD_SINK_MAX_MV, PD_SINK_MAX_MA, &best));
	assert(best.object_pos == 1 && best.voltage_mv == 5000 && best.current_ma == 2000);

	assert(!pd_select_best_fixed_pdo(&five_only[1], 1, PD_SINK_MAX_MV, PD_SINK_MAX_MA, &best));

	assert(pd_build_request(&req, 1, PD_REV_3_0, 2, 2000, 2000));
	assert(req.length == 6);
	assert(pd_header(&req) == 0x1282u);
	assert(pd_object_count(pd_header(&req)) == 1);
	assert(pd_msg_id(pd_header(&req)) == 1);
	assert(pd_spec_rev(pd_header(&req)) == PD_REV_3_0);
	uint32_t rdo = req.bytes[2] | ((uint32_t)req.bytes[3] << 8) |
	    ((uint32_t)req.bytes[4] << 16) | ((uint32_t)req.bytes[5] << 24);
	assert(((rdo >> 28) & 7u) == 2u);
	assert((rdo & PD_RDO_NO_SUSPEND) != 0);
	assert(((rdo >> 10) & 0x3ffu) == 200u);
	assert((rdo & 0x3ffu) == 200u);

	assert(!pd_build_request(&req, 0, PD_REV_3_0, 0, 2000, 2000) && req.length == 0);
	assert(!pd_build_request(&req, 0, PD_REV_3_0, 8, 2000, 2000) && req.length == 0);
	assert(!pd_build_request(&req, 0, PD_REV_3_0, 1, 2000, 1500) && req.length == 0);
	assert(!pd_build_request(&req, 0, PD_REV_3_0, 1, 0, 2000) && req.length == 0);

	pd_build_goodcrc(&crc, pd_msg_id(pd_header(&frame)), pd_spec_rev(pd_header(&frame)));
	assert(crc.length == 2);
	assert(pd_header(&crc) == 0x0681u);
	assert(pd_object_count(pd_header(&crc)) == 0);
	assert(pd_msg_id(pd_header(&crc)) == 3);
	assert(pd_spec_rev(pd_header(&crc)) == PD_REV_3_0);
}

int
main(void)
{
	test_typec();
	test_source_vbus();
	test_source_caps();
	test_capture();
	test_fastcharge_plan();
	test_fastcharge_apply();
	test_pd_negotiation();
	puts("usbhost PM8150B tests passed");
	return 0;
}
