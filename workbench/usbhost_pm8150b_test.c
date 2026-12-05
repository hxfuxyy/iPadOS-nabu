/* Host test for the nabu Type-C and passive PD PHY monitor. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/dwc3_sm8150.h"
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

	struct smb5_otg_context ctx = {
		.attachment = dfp,
		.typec_misc = misc,
		.typec_sm = TYPEC_VSAFE0V,
		.otg_cmd = 0,
		.otg_cfg = 0,
		.host_requested = true,
		.usbnet_active = false,
		.boost_active = false,
	};
	assert(usbhost_otg_desired(&ctx));
	ctx.otg_cfg = DCDC_OTG_HW_ENABLE;
	assert(!usbhost_otg_desired(&ctx));
	ctx.otg_cfg = 0;
	ctx.usbnet_active = true;
	assert(!usbhost_otg_desired(&ctx));
	ctx.usbnet_active = false;
	ctx.host_requested = false;
	assert(!usbhost_otg_desired(&ctx));
	ctx.host_requested = true;
	ctx.typec_misc = misc | TYPEC_VBUS_PRESENT;
	assert(!usbhost_otg_desired(&ctx));
	ctx.typec_misc = misc;
	ctx.typec_sm = TYPEC_VSAFE5V;
	assert(!usbhost_otg_desired(&ctx));
	ctx.typec_sm = TYPEC_VSAFE0V;
	ctx.attachment = TYPEC_PARTNER_SOURCE;
	assert(!usbhost_otg_desired(&ctx));
	ctx.attachment = TYPEC_DETACHED;
	assert(!usbhost_otg_desired(&ctx));
	assert(!usbhost_otg_desired(NULL));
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
	uint8_t otg_cmd;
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
	} else if (target == SMB5_TARGET_DCDC) {
		assert(reg == DCDC_OTG_COMMAND);
		m->otg_cmd = value;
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

static void
test_otg_vbus_apply(void)
{
	const uint8_t dfp_misc = TYPEC_ATTACHED | TYPEC_DEBOUNCED | TYPEC_LOCAL_SOURCE;
	const struct smb5_spmi_owners ee0 = {
		.system_ee = 0,
		.dcdc_found = true,
		.dcdc_owner = 0,
		.dcdc_writable = true,
	};
	struct smb5_spmi_owners non_ee0 = ee0;
	non_ee0.dcdc_owner = 2;

	struct smb5_mock m = { .otg_cmd = 0 };
	struct smb5_otg_context ctx = {
		.attachment = TYPEC_PARTNER_SINK,
		.typec_misc = dfp_misc,
		.typec_sm = TYPEC_VSAFE0V,
		.otg_cmd = m.otg_cmd,
		.otg_cfg = 0,
		.host_requested = true,
		.usbnet_active = false,
		.boost_active = false,
	};

	struct smb5_otg_result r = smb5_apply_otg_vbus(&non_ee0, &ctx, mock_smb5_write, &m);
	assert(!r.writable && r.desired && !r.changed && r.writes == 0 && m.count == 0);

	ctx.usbnet_active = true;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && !r.desired && !r.changed && r.writes == 0 && m.count == 0);
	ctx.usbnet_active = false;

	ctx.typec_misc = dfp_misc | TYPEC_VBUS_PRESENT;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && !r.desired && !r.changed && r.writes == 0 && m.count == 0);

	ctx.attachment = TYPEC_PARTNER_SOURCE;
	ctx.typec_misc = TYPEC_ATTACHED | TYPEC_DEBOUNCED | TYPEC_VBUS_PRESENT;
	ctx.typec_sm = TYPEC_VSAFE5V;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && !r.desired && !r.changed && r.writes == 0 && m.count == 0);

	ctx.attachment = TYPEC_PARTNER_SINK;
	ctx.typec_misc = dfp_misc;
	ctx.typec_sm = TYPEC_VSAFE0V;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && r.desired && r.enabled && r.changed && r.ok && r.writes == 1 && m.count == 1);
	assert(m.log[0].target == SMB5_TARGET_DCDC && m.log[0].reg == DCDC_OTG_COMMAND &&
	    m.log[0].value == DCDC_OTG_ENABLE && m.otg_cmd == DCDC_OTG_ENABLE);

	m.count = 0;
	ctx.otg_cmd = m.otg_cmd;
	ctx.boost_active = true;
	ctx.typec_misc = dfp_misc | TYPEC_VBUS_PRESENT;
	ctx.typec_sm = TYPEC_VSAFE5V;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && r.desired && r.enabled && !r.changed && r.writes == 0 && m.count == 0);

	ctx.attachment = TYPEC_DETACHED;
	ctx.typec_misc = 0;
	ctx.typec_sm = TYPEC_VSAFE0V;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && !r.desired && !r.enabled && r.changed && r.ok && r.writes == 1 && m.count == 1);
	assert(m.log[0].target == SMB5_TARGET_DCDC && m.log[0].reg == DCDC_OTG_COMMAND &&
	    m.log[0].value == 0 && m.otg_cmd == 0);

	m.count = 0;
	m.otg_cmd = DCDC_OTG_ENABLE;
	ctx.otg_cmd = m.otg_cmd;
	ctx.boost_active = true;
	ctx.attachment = TYPEC_FAULT;
	ctx.typec_misc = dfp_misc | TYPEC_VBUS_ERROR;
	r = smb5_apply_otg_vbus(&ee0, &ctx, mock_smb5_write, &m);
	assert(r.writable && !r.desired && !r.enabled && r.changed && r.ok && r.writes == 1 && m.otg_cmd == 0);
}

struct dwc3_mock {
	uint32_t snpsid;
	uint32_t gctl;
	uint32_t cap0;
	uint32_t hcsparams1;
	uint32_t hccparams1;
	uint32_t dboff;
	uint32_t rtsoff;
	uint32_t usbcmd;
	uint32_t usbsts;
	uint32_t pagesize;
	unsigned halt_polls;
	unsigned reset_polls;
	unsigned writes;
};

static uint32_t
mock_dwc3_read(void *ctx, uint32_t offset)
{
	struct dwc3_mock *m = ctx;
	uint32_t op = xhci_caplength(m->cap0);
	if (offset == DWC3_GSNPSID) return m->snpsid;
	if (offset == DWC3_GCTL) return m->gctl;
	if (offset == XHCI_CAP_CAPLENGTH) return m->cap0;
	if (offset == XHCI_CAP_HCSPARAMS1) return m->hcsparams1;
	if (offset == XHCI_CAP_HCCPARAMS1) return m->hccparams1;
	if (offset == XHCI_CAP_DBOFF) return m->dboff;
	if (offset == XHCI_CAP_RTSOFF) return m->rtsoff;
	if (offset == op + XHCI_OP_USBCMD) {
		if ((m->usbcmd & XHCI_CMD_HCRST) != 0) {
			if (m->reset_polls > 0) {
				m->reset_polls--;
			} else {
				m->usbcmd &= ~XHCI_CMD_HCRST;
				m->usbsts &= ~XHCI_STS_CNR;
			}
		}
		return m->usbcmd;
	}
	if (offset == op + XHCI_OP_USBSTS) {
		if ((m->usbcmd & XHCI_CMD_RUN) == 0 && (m->usbsts & XHCI_STS_HCH) == 0) {
			if (m->halt_polls > 0) {
				m->halt_polls--;
			} else {
				m->usbsts |= XHCI_STS_HCH;
			}
		}
		return m->usbsts;
	}
	if (offset == op + XHCI_OP_PAGESIZE) return m->pagesize;
	assert(0);
	return 0;
}

static void
mock_dwc3_write(void *ctx, uint32_t offset, uint32_t value)
{
	struct dwc3_mock *m = ctx;
	uint32_t op = xhci_caplength(m->cap0);
	m->writes++;
	if (offset == DWC3_GCTL) {
		m->gctl = value;
		return;
	}
	if (offset == op + XHCI_OP_USBCMD) {
		m->usbcmd = value;
		if ((value & XHCI_CMD_HCRST) != 0) {
			m->usbsts |= XHCI_STS_CNR;
		}
		return;
	}
	assert(0);
}

static void
test_dwc3_xhci(void)
{
	struct dwc3_mock m = {
		.snpsid = DWC3_GSNPSID_DWC3 | 0x310au,
		.gctl = (DWC3_GCTL_PRTCAP_DEVICE << DWC3_GCTL_PRTCAPDIR_SHIFT) | DWC3_GCTL_DSBLCLKGTNG,
		.cap0 = (0x0110u << 16) | 0x20u,
		.hcsparams1 = (2u << 24) | (1u << 8) | 32u,
		.hccparams1 = 0x0220f065u,
		.dboff = 0x00000480u,
		.rtsoff = 0x00000440u,
		.usbcmd = XHCI_CMD_RUN,
		.usbsts = 0,
		.pagesize = 1u,
		.halt_polls = 2,
		.reset_polls = 3,
	};
	struct dwc3_mmio io = {
		.read32 = mock_dwc3_read,
		.write32 = mock_dwc3_write,
		.ctx = &m,
	};
	uint32_t snpsid = 0;

	assert(!dwc3_set_host_mode(&io, true, &snpsid));
	assert(m.writes == 0 && dwc3_gctl_prtcap(m.gctl) == DWC3_GCTL_PRTCAP_DEVICE);

	assert(dwc3_set_host_mode(&io, false, &snpsid));
	assert(snpsid == (DWC3_GSNPSID_DWC3 | 0x310au));
	assert(dwc3_gctl_prtcap(m.gctl) == DWC3_GCTL_PRTCAP_HOST);
	assert((m.gctl & DWC3_GCTL_DSBLCLKGTNG) != 0);

	m.snpsid = 0xdeadbeefu;
	assert(!dwc3_set_host_mode(&io, false, &snpsid));
	m.snpsid = DWC3_GSNPSID_DWC3 | 0x310au;

	struct xhci_probe_info info;
	assert(!xhci_reset_and_probe(&io, true, 16, &info));
	assert(xhci_reset_and_probe(&io, false, 16, &info));
	assert(info.caplength == 0x20u && info.hciversion == 0x0110u);
	assert(info.max_slots == 32u && info.max_intrs == 1u && info.max_ports == 2u);
	assert(info.dboff == 0x480u && info.rtsoff == 0x440u && info.pagesize == 1u);
	assert((info.usbcmd & (XHCI_CMD_RUN | XHCI_CMD_HCRST)) == 0);
	assert((info.usbsts & XHCI_STS_HCH) != 0 && (info.usbsts & XHCI_STS_CNR) == 0);

	m.usbcmd = XHCI_CMD_RUN;
	m.usbsts = 0;
	m.halt_polls = 10;
	assert(!xhci_reset_and_probe(&io, false, 2, &info));

	uint32_t portsc_hs = XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_PP |
	    (XHCI_SPEED_HIGH << XHCI_PORTSC_SPEED_SHIFT) | XHCI_PORTSC_CSC;
	struct xhci_port_status pst = xhci_decode_portsc(portsc_hs);
	assert(pst.connected && pst.enabled && !pst.overcurrent && !pst.reset &&
	    pst.powered && pst.connect_change && !pst.reset_change &&
	    pst.link_state == 0 && pst.speed == XHCI_SPEED_HIGH);

	uint32_t portsc_ss = XHCI_PORTSC_CCS | XHCI_PORTSC_PP | XHCI_PORTSC_PR |
	    XHCI_PORTSC_OCA | (7u << XHCI_PORTSC_PLS_SHIFT) |
	    (XHCI_SPEED_SUPER << XHCI_PORTSC_SPEED_SHIFT) | XHCI_PORTSC_PRC;
	pst = xhci_decode_portsc(portsc_ss);
	assert(pst.connected && !pst.enabled && pst.overcurrent && pst.reset &&
	    pst.powered && !pst.connect_change && pst.reset_change &&
	    pst.link_state == 7u && pst.speed == XHCI_SPEED_SUPER);
}

struct gcc_mock {
	uint32_t gdscr;
	uint32_t master_cbcr;
};

static uint32_t
mock_gcc_read(void *ctx, uint32_t offset)
{
	struct gcc_mock *m = ctx;
	if (offset == GCC_USB30_PRIM_GDSCR) return m->gdscr;
	if (offset == GCC_USB30_PRIM_MASTER_CBCR) return m->master_cbcr;
	assert(0);
	return 0;
}

struct qusb2_mock {
	uint32_t regs[0x240u / 4u];
	unsigned lock_polls;
	unsigned writes;
	bool saw_pwr_down;
	bool saw_pwr_up;
};

static uint32_t
mock_qusb2_read(void *ctx, uint32_t offset)
{
	struct qusb2_mock *m = ctx;
	assert((offset & 3u) == 0 && offset < sizeof(m->regs));
	if (offset == QUSB2PHY_PLL_STATUS) {
		if (m->saw_pwr_up) {
			if (m->lock_polls > 0) {
				m->lock_polls--;
			} else {
				m->regs[offset / 4u] |= QUSB2PHY_PLL_LOCK;
			}
		}
	}
	return m->regs[offset / 4u];
}

static void
mock_qusb2_write(void *ctx, uint32_t offset, uint32_t value)
{
	struct qusb2_mock *m = ctx;
	assert((offset & 3u) == 0 && offset < sizeof(m->regs));
	m->writes++;
	m->regs[offset / 4u] = value;
	if (offset == QUSB2PHY_PWR_CTRL1) {
		if ((value & QUSB2PHY_PWR_CTRL1_PWR_DOWN) != 0) {
			m->saw_pwr_down = true;
		} else if (m->saw_pwr_down) {
			m->saw_pwr_up = true;
		}
	}
}

static void
test_gcc_and_qusb2(void)
{
	struct gcc_mock gm = {
		.gdscr = GCC_GDSCR_PWR_ON,
		.master_cbcr = GCC_CBCR_CLK_ENABLE,
	};
	struct dwc3_mmio gcc_io = { .read32 = mock_gcc_read, .write32 = NULL, .ctx = &gm };
	uint32_t gdscr = 0, master = 0;

	assert(gcc_usb30_prim_powered(&gcc_io, &gdscr, &master));
	assert(gdscr == GCC_GDSCR_PWR_ON && master == GCC_CBCR_CLK_ENABLE);

	gm.gdscr = GCC_GDSCR_SW_COLLAPSE;
	assert(!gcc_usb30_prim_powered(&gcc_io, &gdscr, &master));
	gm.gdscr = GCC_GDSCR_PWR_ON;
	gm.master_cbcr = GCC_CBCR_CLK_OFF;
	assert(!gcc_usb30_prim_powered(&gcc_io, &gdscr, &master));
	assert(!gcc_usb30_prim_powered(NULL, NULL, NULL));

	struct qusb2_mock qm = {0};
	qm.regs[QUSB2PHY_PWR_CTRL1 / 4u] = 0x22u;
	qm.lock_polls = 3;
	struct dwc3_mmio phy_io = { .read32 = mock_qusb2_read, .write32 = mock_qusb2_write, .ctx = &qm };

	assert(!qusb2_sm8150_init(&phy_io, true, 16));
	assert(qm.writes == 0 && !qm.saw_pwr_down && !qm.saw_pwr_up);
	assert(!qusb2_sm8150_init(&phy_io, false, 0));
	assert(qm.writes == 0);
	assert(!qusb2_sm8150_init(NULL, false, 16));

	assert(qusb2_sm8150_init(&phy_io, false, 16));
	assert(qm.saw_pwr_down && qm.saw_pwr_up);
	assert(qm.writes == 19);
	assert(qm.regs[QUSB2PHY_PWR_CTRL1 / 4u] == 0x22u);
	assert(qm.regs[QUSB2PHY_PORT_TUNE1 / 4u] == 0xc5u);
	assert(qm.regs[QUSB2PHY_PORT_TUNE2 / 4u] == 0xb3u);
	assert(qm.regs[QUSB2PHY_PORT_TUNE3 / 4u] == 0x83u);
	assert(qm.regs[QUSB2PHY_PORT_TUNE4 / 4u] == 0xc0u);
	assert(qm.regs[QUSB2PHY_PORT_TUNE5 / 4u] == 0x30u);
	assert(qm.regs[QUSB2PHY_PLL_CMODE / 4u] == 0x80u);
	assert(qm.regs[QUSB2PHY_INTR_CTRL / 4u] == 0x00u);
	assert((qm.regs[QUSB2PHY_PLL_STATUS / 4u] & QUSB2PHY_PLL_LOCK) != 0);

	memset(&qm, 0, sizeof(qm));
	qm.lock_polls = 20;
	assert(!qusb2_sm8150_init(&phy_io, false, 4));
}

static void
test_xhci_trbs_and_rings(void)
{
	assert(sizeof(struct xhci_trb) == 16);
	assert(sizeof(struct xhci_erst_entry) == 16);

	struct xhci_trb noop = xhci_trb_noop();
	assert(noop.param == 0 && noop.status == 0 && xhci_trb_type(&noop) == XHCI_TRB_TYPE_NOOP_CMD);

	struct xhci_trb es = xhci_trb_enable_slot(3u);
	assert(es.param == 0 && es.status == 0);
	assert(xhci_trb_type(&es) == XHCI_TRB_TYPE_ENABLE_SLOT);
	assert(((es.control >> 16) & 0x1fu) == 3u);

	struct xhci_trb ad = xhci_trb_address_device(0x80001000ULL, 5u, true);
	assert(ad.param == 0x80001000ULL && ad.status == 0);
	assert(xhci_trb_type(&ad) == XHCI_TRB_TYPE_ADDRESS_DEVICE);
	assert(xhci_trb_slot_id(&ad) == 5u && (ad.control & XHCI_TRB_BSR) != 0);

	struct xhci_trb ad2 = xhci_trb_address_device(0x80002000ULL, 7u, false);
	assert(xhci_trb_slot_id(&ad2) == 7u && (ad2.control & XHCI_TRB_BSR) == 0);

	struct xhci_trb gd = xhci_trb_get_descriptor(0x01u, 0x00u, 0x0000u, 18u);
	assert(xhci_trb_type(&gd) == XHCI_TRB_TYPE_SETUP_STAGE);
	assert(gd.status == 8u);
	assert((gd.control & XHCI_TRB_IDT) != 0);
	assert(((gd.control >> XHCI_TRB_TRT_SHIFT) & 3u) == XHCI_TRB_TRT_IN_DATA);
	assert((gd.param & 0xffu) == 0x80u);
	assert(((gd.param >> 8) & 0xffu) == 0x06u);
	assert(((gd.param >> 16) & 0xffffu) == 0x0100u);
	assert(((gd.param >> 32) & 0xffffu) == 0x0000u);
	assert(((gd.param >> 48) & 0xffffu) == 18u);

	struct xhci_trb ds_in = xhci_trb_data_stage(0x90004000ULL, 18u, true);
	assert(ds_in.param == 0x90004000ULL && ds_in.status == 18u);
	assert(xhci_trb_type(&ds_in) == XHCI_TRB_TYPE_DATA_STAGE && (ds_in.control & XHCI_TRB_DIR_IN) != 0);

	struct xhci_trb ds_out = xhci_trb_data_stage(0x90005000ULL, 64u, false);
	assert(ds_out.param == 0x90005000ULL && ds_out.status == 64u);
	assert(xhci_trb_type(&ds_out) == XHCI_TRB_TYPE_DATA_STAGE && (ds_out.control & XHCI_TRB_DIR_IN) == 0);

	struct xhci_trb st = xhci_trb_status_stage(false, true);
	assert(st.param == 0 && st.status == 0);
	assert(xhci_trb_type(&st) == XHCI_TRB_TYPE_STATUS_STAGE);
	assert((st.control & XHCI_TRB_DIR_IN) == 0 && (st.control & XHCI_TRB_IOC) != 0);

	struct xhci_trb st_in = xhci_trb_status_stage(true, false);
	assert((st_in.control & XHCI_TRB_DIR_IN) != 0 && (st_in.control & XHCI_TRB_IOC) == 0);

	struct xhci_trb cmd_buf[4];
	struct xhci_ring cmd_ring;
	assert(!xhci_ring_init(NULL, cmd_buf, 0x81000000ULL, 4));
	assert(!xhci_ring_init(&cmd_ring, cmd_buf, 0x81000000ULL, 1));
	assert(xhci_ring_init(&cmd_ring, cmd_buf, 0x81000000ULL, 4));
	assert(cmd_ring.index == 0 && cmd_ring.cycle == 1u);
	assert(xhci_trb_type(&cmd_buf[3]) == XHCI_TRB_TYPE_LINK);
	assert(cmd_buf[3].param == 0x81000000ULL && (cmd_buf[3].control & XHCI_TRB_LINK_TC) != 0);
	assert((cmd_buf[3].control & XHCI_TRB_CYCLE) == 0);

	assert(xhci_ring_push(&cmd_ring, noop));
	assert(cmd_ring.index == 1 && cmd_ring.cycle == 1u);
	assert((cmd_buf[0].control & XHCI_TRB_CYCLE) == 1u);

	assert(xhci_ring_push(&cmd_ring, es));
	assert(cmd_ring.index == 2 && cmd_ring.cycle == 1u);
	assert((cmd_buf[1].control & XHCI_TRB_CYCLE) == 1u);

	assert(xhci_ring_push(&cmd_ring, ad));
	assert(cmd_ring.index == 0 && cmd_ring.cycle == 0u);
	assert((cmd_buf[2].control & XHCI_TRB_CYCLE) == 1u);
	assert(xhci_trb_type(&cmd_buf[3]) == XHCI_TRB_TYPE_LINK);
	assert((cmd_buf[3].control & XHCI_TRB_LINK_TC) != 0);
	assert((cmd_buf[3].control & XHCI_TRB_CYCLE) == 1u);

	assert(xhci_ring_push(&cmd_ring, gd));
	assert(cmd_ring.index == 1 && cmd_ring.cycle == 0u);
	assert((cmd_buf[0].control & XHCI_TRB_CYCLE) == 0u);
	assert(xhci_trb_type(&cmd_buf[0]) == XHCI_TRB_TYPE_SETUP_STAGE);

	assert(xhci_ring_push(&cmd_ring, ds_in));
	assert(xhci_ring_push(&cmd_ring, st));
	assert(cmd_ring.index == 0 && cmd_ring.cycle == 1u);
	assert((cmd_buf[3].control & XHCI_TRB_CYCLE) == 0u);

	struct xhci_trb ev_buf[3];
	struct xhci_event_ring ev_ring;
	struct xhci_trb ev;
	assert(!xhci_event_ring_init(NULL, ev_buf, 0x82000000ULL, 3));
	assert(!xhci_event_ring_init(&ev_ring, ev_buf, 0x82000000ULL, 0));
	assert(xhci_event_ring_init(&ev_ring, ev_buf, 0x82000000ULL, 3));
	assert(xhci_event_ring_erdp(&ev_ring) == 0x82000000ULL);
	assert(!xhci_event_pop(&ev_ring, &ev));

	ev_buf[0] = (struct xhci_trb){
		.param = 0x81000000ULL,
		.status = (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
		.control = (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
		    (1u << XHCI_TRB_SLOT_SHIFT) | XHCI_TRB_CYCLE,
	};
	ev_buf[1] = (struct xhci_trb){
		.param = 0x81000010ULL,
		.status = (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
		.control = (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
		    (2u << XHCI_TRB_SLOT_SHIFT) | XHCI_TRB_CYCLE,
	};
	ev_buf[2] = (struct xhci_trb){
		.param = 0x01000000ULL,
		.status = (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
		.control = (XHCI_TRB_TYPE_PORT_STATUS_CHG << XHCI_TRB_TYPE_SHIFT) | XHCI_TRB_CYCLE,
	};

	assert(xhci_event_pop(&ev_ring, &ev));
	assert(xhci_trb_type(&ev) == XHCI_TRB_TYPE_CMD_COMPLETION &&
	    xhci_trb_slot_id(&ev) == 1u && xhci_trb_comp_code(&ev) == XHCI_TRB_COMP_SUCCESS);
	assert(xhci_event_ring_erdp(&ev_ring) == 0x82000010ULL);

	assert(xhci_event_pop(&ev_ring, &ev) && xhci_trb_slot_id(&ev) == 2u);
	assert(xhci_event_ring_erdp(&ev_ring) == 0x82000020ULL);

	assert(xhci_event_pop(&ev_ring, &ev) && xhci_trb_type(&ev) == XHCI_TRB_TYPE_PORT_STATUS_CHG);
	assert(ev_ring.index == 0 && ev_ring.cycle == 0u);
	assert(xhci_event_ring_erdp(&ev_ring) == 0x82000000ULL);
	assert(!xhci_event_pop(&ev_ring, &ev));

	ev_buf[0].control = (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
	    (3u << XHCI_TRB_SLOT_SHIFT);
	assert(xhci_event_pop(&ev_ring, &ev));
	assert(xhci_trb_type(&ev) == XHCI_TRB_TYPE_TRANSFER_EVENT && xhci_trb_slot_id(&ev) == 3u);
	assert(ev_ring.index == 1 && ev_ring.cycle == 0u);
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
	test_otg_vbus_apply();
	test_dwc3_xhci();
	test_gcc_and_qusb2();
	test_xhci_trbs_and_rings();
	puts("usbhost PM8150B tests passed");
	return 0;
}
