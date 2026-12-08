/* Host test for the nabu Type-C and passive PD PHY monitor. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/dwc3_sm8150.h"
#include "../drivers/board/pd_pm8150b.h"
#include "../drivers/board/usb_msc.h"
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

struct xhci_full_mock {
	uint32_t cap0;
	uint32_t hcsparams1;
	uint32_t hccparams1;
	uint32_t dboff;
	uint32_t rtsoff;
	uint32_t usbcmd;
	uint32_t usbsts;
	uint32_t pagesize;
	uint32_t config;
	uint64_t dcbaap;
	uint64_t crcr;
	uint32_t erstsz;
	uint64_t erstba;
	uint64_t erdp;
	uint32_t iman;
	uint32_t portsc[2];
	uint8_t port_reset_speed[2];
	unsigned port_reset_polls[2];
	bool port_reset_fail[2];
	uint8_t *dma_va;
	uint64_t dma_pa;
	uint32_t cmd_idx;
	uint32_t ev_idx;
	uint8_t ev_cycle;
	uint32_t ep0_idx;
	uint32_t intr_idx;
	bool saw_erstsz;
	bool saw_erdp_before_erstba;
	bool saw_ped_written;
	bool fail_enable_slot;
	bool bad_descriptor;
	bool saw_set_config;
	bool saw_set_protocol;
	bool saw_set_idle;
	bool saw_configure_ep;
	uint8_t configured_value;
	uint8_t hid_protocol;
	uint8_t hid_idle;
	uint8_t configured_dci;
	const uint8_t *config_desc;
	size_t config_desc_len;
	bool intr_auto_complete;
	bool intr_trb_armed;
	uint64_t last_intr_buf_pa;
	uint32_t last_intr_req_len;
	uint32_t last_intr_trb_idx;
	uint8_t intr_report[8];
	uint16_t intr_report_len;
	uint8_t intr_comp_code;
	unsigned writes;
	unsigned cache_clean_calls;
	unsigned cache_inv_calls;
};

static void *
mock_pa_to_va(struct xhci_full_mock *m, uint64_t pa)
{
	assert(pa >= m->dma_pa && pa < m->dma_pa + XHCI_DMA_POOL_SIZE);
	return m->dma_va + (pa - m->dma_pa);
}

static void
mock_push_event(struct xhci_full_mock *m, uint64_t param, uint32_t status, uint32_t control)
{
	struct xhci_erst_entry *erst = mock_pa_to_va(m, m->erstba);
	struct xhci_trb *ev_trbs = mock_pa_to_va(m, erst[0].base);
	ev_trbs[m->ev_idx] = (struct xhci_trb){
		.param = param,
		.status = status,
		.control = (control & ~XHCI_TRB_CYCLE) | (m->ev_cycle & 1u),
	};
	m->ev_idx++;
	if (m->ev_idx == erst[0].size) {
		m->ev_idx = 0;
		m->ev_cycle ^= 1u;
	}
}

static void
mock_deliver_intr_report(struct xhci_full_mock *m, const uint8_t *report, uint16_t len, uint8_t comp)
{
	assert(m->intr_trb_armed);
	assert(len <= m->last_intr_req_len);
	uint8_t *buf = mock_pa_to_va(m, m->last_intr_buf_pa);
	memcpy(buf, report, len);
	uint32_t residual = m->last_intr_req_len - len;
	mock_push_event(m,
	    m->dma_pa + XHCI_DMA_INTR_RING_OFF + (uint64_t)m->last_intr_trb_idx * 16u,
	    ((uint32_t)comp << XHCI_TRB_COMP_CODE_SHIFT) | (residual & XHCI_TRB_XFER_LEN_MASK),
	    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
	    ((uint32_t)m->configured_dci << XHCI_TRB_EP_ID_SHIFT) |
	    (1u << XHCI_TRB_SLOT_SHIFT));
	m->intr_trb_armed = false;
}

static uint32_t
mock_full_read(void *ctx, uint32_t offset)
{
	struct xhci_full_mock *m = ctx;
	uint32_t op = xhci_caplength(m->cap0);
	if (offset == XHCI_CAP_CAPLENGTH) return m->cap0;
	if (offset == XHCI_CAP_HCSPARAMS1) return m->hcsparams1;
	if (offset == XHCI_CAP_HCCPARAMS1) return m->hccparams1;
	if (offset == XHCI_CAP_DBOFF) return m->dboff;
	if (offset == XHCI_CAP_RTSOFF) return m->rtsoff;
	if (offset == op + XHCI_OP_USBCMD) return m->usbcmd;
	if (offset == op + XHCI_OP_USBSTS) return m->usbsts;
	if (offset == op + XHCI_OP_PAGESIZE) return m->pagesize;
	for (uint8_t p = 0; p < 2u; p++) {
		if (offset == op + XHCI_OP_PORTSC(p)) {
			if ((m->portsc[p] & XHCI_PORTSC_PR) != 0 && !m->port_reset_fail[p]) {
				if (m->port_reset_polls[p] > 0) {
					m->port_reset_polls[p]--;
				} else {
					m->portsc[p] &= ~XHCI_PORTSC_PR;
					m->portsc[p] |= XHCI_PORTSC_PED | XHCI_PORTSC_PRC |
					    ((uint32_t)m->port_reset_speed[p] << XHCI_PORTSC_SPEED_SHIFT);
				}
			}
			return m->portsc[p];
		}
	}
	assert(0);
	return 0;
}

static void
mock_full_write(void *ctx, uint32_t offset, uint32_t value)
{
	struct xhci_full_mock *m = ctx;
	uint32_t op = xhci_caplength(m->cap0);
	uint32_t ir0 = (m->rtsoff & XHCI_RTSOFF_MASK) + XHCI_IR_BASE(0u);
	uint32_t dboff = m->dboff & XHCI_DBOFF_MASK;
	m->writes++;

	if (offset == op + XHCI_OP_USBCMD) {
		m->usbcmd = value;
		if ((value & XHCI_CMD_RUN) != 0) {
			m->usbsts &= ~XHCI_STS_HCH;
		} else {
			m->usbsts |= XHCI_STS_HCH;
		}
		if ((value & XHCI_CMD_HCRST) != 0) {
			m->usbcmd &= ~XHCI_CMD_HCRST;
			m->usbsts = XHCI_STS_HCH;
		}
		return;
	}
	if (offset == op + XHCI_OP_CONFIG) { m->config = value; return; }
	if (offset == op + XHCI_OP_DCBAAP_LO) { m->dcbaap = (m->dcbaap & ~0xffffffffULL) | value; return; }
	if (offset == op + XHCI_OP_DCBAAP_HI) { m->dcbaap = (m->dcbaap & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == op + XHCI_OP_CRCR_LO) { m->crcr = (m->crcr & ~0xffffffffULL) | value; return; }
	if (offset == op + XHCI_OP_CRCR_HI) { m->crcr = (m->crcr & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == ir0 + XHCI_IR_ERSTSZ) { m->erstsz = value; m->saw_erstsz = true; return; }
	if (offset == ir0 + XHCI_IR_ERDP_LO) { m->erdp = (m->erdp & ~0xffffffffULL) | (value & ~0xfu); return; }
	if (offset == ir0 + XHCI_IR_ERDP_HI) { m->erdp = (m->erdp & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == ir0 + XHCI_IR_ERSTBA_LO) {
		if (m->saw_erstsz && m->erdp != 0) {
			m->saw_erdp_before_erstba = true;
		}
		m->erstba = (m->erstba & ~0xffffffffULL) | value;
		return;
	}
	if (offset == ir0 + XHCI_IR_ERSTBA_HI) { m->erstba = (m->erstba & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == ir0 + XHCI_IR_IMAN) { m->iman = value; return; }

	for (uint8_t p = 0; p < 2u; p++) {
		if (offset == op + XHCI_OP_PORTSC(p)) {
			if ((value & XHCI_PORTSC_PED) != 0) {
				m->saw_ped_written = true;
			}
			m->portsc[p] &= ~(value & XHCI_PORTSC_CHANGE_MASK);
			if ((value & XHCI_PORTSC_PP) != 0) {
				m->portsc[p] |= XHCI_PORTSC_PP;
			}
			if ((value & XHCI_PORTSC_PR) != 0) {
				m->portsc[p] |= XHCI_PORTSC_PR;
				m->portsc[p] &= ~XHCI_PORTSC_PED;
			}
			return;
		}
	}

	if (offset == XHCI_DB_OFFSET(dboff, 0u)) {
		assert(value == 0u);
		struct xhci_trb *cmd_trbs = mock_pa_to_va(m, m->crcr & ~0x3fULL);
		struct xhci_trb trb = cmd_trbs[m->cmd_idx++];
		uint32_t type = xhci_trb_type(&trb);
		if (type == XHCI_TRB_TYPE_ENABLE_SLOT) {
			mock_push_event(m, 0x01000000ULL,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_PORT_STATUS_CHG << XHCI_TRB_TYPE_SHIFT));
			uint8_t comp = m->fail_enable_slot ? 9u : XHCI_TRB_COMP_SUCCESS;
			uint8_t slot = m->fail_enable_slot ? 0u : 1u;
			mock_push_event(m, (m->crcr & ~0x3fULL) + (uint64_t)(m->cmd_idx - 1u) * 16u,
			    ((uint32_t)comp << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)slot << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		if (type == XHCI_TRB_TYPE_ADDRESS_DEVICE) {
			uint8_t slot = xhci_trb_slot_id(&trb);
			assert(slot == 1u);
			struct xhci_dcbaa *dcbaa = mock_pa_to_va(m, m->dcbaap);
			assert(dcbaa->entries[slot] == m->dma_pa + XHCI_DMA_DEV_CTX_OFF);
			uint32_t csz = xhci_context_size(m->hccparams1);
			uint8_t *ictx = mock_pa_to_va(m, trb.param);
			uint32_t *icc = (uint32_t *)(void *)(ictx + 0u * csz);
			uint32_t *sctx = (uint32_t *)(void *)(ictx + 1u * csz);
			uint32_t *ep0 = (uint32_t *)(void *)(ictx + 2u * csz);
			assert(icc[0] == 0u && icc[1] == 3u);
			assert(((sctx[0] >> 27) & 0x1fu) == 1u);
			assert(((sctx[1] >> 16) & 0xffu) == 1u);
			assert(((ep0[1] >> 3) & 7u) == XHCI_EP_TYPE_CONTROL);
			assert(((uint64_t)ep0[3] << 32 | (ep0[2] & ~0xfu)) == m->dma_pa + XHCI_DMA_EP0_RING_OFF);
			assert((ep0[2] & 1u) == 1u);
			uint8_t *dctx = mock_pa_to_va(m, dcbaa->entries[slot]);
			memcpy(dctx, sctx, csz);
			m->ep0_idx = 0;
			mock_push_event(m, (m->crcr & ~0x3fULL) + (uint64_t)(m->cmd_idx - 1u) * 16u,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)slot << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		if (type == XHCI_TRB_TYPE_CONFIGURE_EP) {
			uint8_t slot = xhci_trb_slot_id(&trb);
			assert(slot == 1u);
			uint32_t csz = xhci_context_size(m->hccparams1);
			uint8_t *ictx = mock_pa_to_va(m, trb.param);
			uint32_t *icc = (uint32_t *)(void *)(ictx + 0u * csz);
			uint32_t *sctx = (uint32_t *)(void *)(ictx + 1u * csz);
			assert(icc[0] == 0u && (icc[1] & 1u) != 0);
			uint32_t ep_mask = icc[1] & ~1u;
			assert(ep_mask != 0 && (ep_mask & (ep_mask - 1u)) == 0);
			uint8_t dci = 0;
			while (((ep_mask >> dci) & 1u) == 0) {
				dci++;
			}
			assert(dci >= 3u && dci <= 31u);
			assert(((sctx[0] >> 27) & 0x1fu) >= dci);
			uint32_t *ep = (uint32_t *)(void *)(ictx + (1u + dci) * csz);
			assert(((ep[1] >> 3) & 7u) == XHCI_EP_TYPE_INTR_IN);
			assert(((uint64_t)ep[3] << 32 | (ep[2] & ~0xfu)) == m->dma_pa + XHCI_DMA_INTR_RING_OFF);
			assert((ep[2] & 1u) == 1u);
			m->saw_configure_ep = true;
			m->configured_dci = dci;
			m->intr_idx = 0;
			mock_push_event(m, (m->crcr & ~0x3fULL) + (uint64_t)(m->cmd_idx - 1u) * 16u,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)slot << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		assert(0);
	}

	if (offset == XHCI_DB_OFFSET(dboff, 1u)) {
		if (value == XHCI_EP0_DCI) {
			struct xhci_trb *ep0_trbs = mock_pa_to_va(m, m->dma_pa + XHCI_DMA_EP0_RING_OFF);
			struct xhci_trb setup = ep0_trbs[m->ep0_idx++];
			assert(xhci_trb_type(&setup) == XHCI_TRB_TYPE_SETUP_STAGE);
			uint32_t trt = (setup.control >> XHCI_TRB_TRT_SHIFT) & 3u;
			if (trt == XHCI_TRB_TRT_NO_DATA) {
				struct xhci_trb status = ep0_trbs[m->ep0_idx++];
				assert(xhci_trb_type(&status) == XHCI_TRB_TYPE_STATUS_STAGE);
				assert((status.control & XHCI_TRB_DIR_IN) != 0);
				assert((status.control & XHCI_TRB_IOC) != 0);
				uint8_t bm = (uint8_t)(setup.param & 0xffu);
				uint8_t req = (uint8_t)((setup.param >> 8) & 0xffu);
				uint16_t wval = (uint16_t)((setup.param >> 16) & 0xffffu);
				if (bm == 0x00u && req == USB_REQ_SET_CONFIGURATION) {
					m->saw_set_config = true;
					m->configured_value = (uint8_t)wval;
				} else if (bm == 0x21u && req == USB_HID_REQ_SET_PROTOCOL) {
					m->saw_set_protocol = true;
					m->hid_protocol = (uint8_t)wval;
				} else if (bm == 0x21u && req == USB_HID_REQ_SET_IDLE) {
					m->saw_set_idle = true;
					m->hid_idle = (uint8_t)(wval >> 8);
				} else {
					assert(0);
				}
				mock_push_event(m,
				    m->dma_pa + XHCI_DMA_EP0_RING_OFF + (uint64_t)(m->ep0_idx - 1u) * 16u,
				    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
				    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
				    ((uint32_t)XHCI_EP0_DCI << XHCI_TRB_EP_ID_SHIFT) |
				    (1u << XHCI_TRB_SLOT_SHIFT));
				return;
			}
			struct xhci_trb data = ep0_trbs[m->ep0_idx++];
			struct xhci_trb status = ep0_trbs[m->ep0_idx++];
			assert(xhci_trb_type(&data) == XHCI_TRB_TYPE_DATA_STAGE &&
			    (data.control & XHCI_TRB_DIR_IN) != 0);
			assert(xhci_trb_type(&status) == XHCI_TRB_TYPE_STATUS_STAGE &&
			    (status.control & XHCI_TRB_IOC) != 0);
			uint8_t *buf = mock_pa_to_va(m, data.param);
			uint8_t desc_type = (uint8_t)((setup.param >> 24) & 0xffu);
			uint16_t wlen = (uint16_t)((setup.param >> 48) & 0xffffu);
			if (desc_type == USB_DESC_TYPE_DEVICE) {
				if (m->bad_descriptor) {
					buf[0] = 4u;
					buf[1] = 0xffu;
				} else {
					static const uint8_t dev_desc[18] = {
						18, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 64,
						0x6d, 0x04, 0x2b, 0xc5, 0x01, 0x12, 1, 2, 0, 1,
					};
					memcpy(buf, dev_desc, sizeof(dev_desc));
				}
			} else if (desc_type == USB_DESC_TYPE_CONFIGURATION) {
				assert(m->config_desc != NULL && m->config_desc_len >= USB_CONFIG_DESC_LEN);
				size_t n = wlen < m->config_desc_len ? wlen : m->config_desc_len;
				memcpy(buf, m->config_desc, n);
			} else {
				assert(0);
			}
			mock_push_event(m,
			    m->dma_pa + XHCI_DMA_EP0_RING_OFF + (uint64_t)(m->ep0_idx - 1u) * 16u,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)XHCI_EP0_DCI << XHCI_TRB_EP_ID_SHIFT) |
			    (1u << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		if (m->saw_configure_ep && value == m->configured_dci) {
			struct xhci_trb *intr_trbs = mock_pa_to_va(m, m->dma_pa + XHCI_DMA_INTR_RING_OFF);
			struct xhci_trb trb = intr_trbs[m->intr_idx++];
			assert(xhci_trb_type(&trb) == XHCI_TRB_TYPE_NORMAL);
			assert((trb.control & XHCI_TRB_IOC) != 0);
			m->last_intr_buf_pa = trb.param;
			m->last_intr_req_len = trb.status & 0x1ffffu;
			m->last_intr_trb_idx = m->intr_idx - 1u;
			m->intr_trb_armed = true;
			if (m->intr_auto_complete) {
				mock_deliver_intr_report(m, m->intr_report, m->intr_report_len,
				    m->intr_comp_code != 0 ? m->intr_comp_code : XHCI_TRB_COMP_SUCCESS);
			}
			return;
		}
		assert(0);
	}
	assert(0);
}

static void
mock_cache_sync(void *ctx, uintptr_t va, size_t len, bool to_device)
{
	struct xhci_full_mock *m = ctx;
	assert(va >= (uintptr_t)m->dma_va && va + len <= (uintptr_t)m->dma_va + XHCI_DMA_POOL_SIZE);
	if (to_device) {
		m->cache_clean_calls++;
	} else {
		m->cache_inv_calls++;
	}
}

static void
test_xhci_enumeration(void)
{
	assert(xhci_context_size(0u) == 32u);
	assert(xhci_context_size(XHCI_HCC_CSZ) == 64u);
	assert(xhci_ep0_max_packet_size(XHCI_SPEED_LOW) == 8u);
	assert(xhci_ep0_max_packet_size(XHCI_SPEED_FULL) == 8u);
	assert(xhci_ep0_max_packet_size(XHCI_SPEED_HIGH) == 64u);
	assert(xhci_ep0_max_packet_size(XHCI_SPEED_SUPER) == 512u);
	assert(xhci_ep0_max_packet_size(0u) == 0u);

	uint8_t ctx_buf[33 * 64];
	assert(!xhci_build_address_device_input_ctx(ctx_buf, 16u, 1u, XHCI_SPEED_HIGH, 0x80001000ULL));
	assert(!xhci_build_address_device_input_ctx(ctx_buf, 32u, 0u, XHCI_SPEED_HIGH, 0x80001000ULL));
	assert(!xhci_build_address_device_input_ctx(ctx_buf, 32u, 1u, 0u, 0x80001000ULL));
	assert(xhci_build_address_device_input_ctx(ctx_buf, 32u, 2u, XHCI_SPEED_SUPER, 0x100001000ULL));
	uint32_t *s32 = (uint32_t *)(void *)(ctx_buf + 32u);
	uint32_t *e32 = (uint32_t *)(void *)(ctx_buf + 64u);
	assert(((s32[0] >> 20) & 0xfu) == XHCI_SPEED_SUPER && ((s32[1] >> 16) & 0xffu) == 2u);
	assert(((e32[1] >> 16) & 0xffffu) == 512u && e32[2] == 0x00001001u && e32[3] == 1u && e32[4] == 8u);

	static uint8_t dma_pool[XHCI_DMA_POOL_SIZE];
	struct xhci_full_mock m = {
		.cap0 = (0x0110u << 16) | 0x20u,
		.hcsparams1 = (2u << 24) | (1u << 8) | 32u,
		.hccparams1 = 0x0220f065u,
		.dboff = 0x00000483u,
		.rtsoff = 0x0000045fu,
		.usbcmd = 0,
		.usbsts = XHCI_STS_HCH,
		.pagesize = 1u,
		.portsc = { XHCI_PORTSC_CCS | XHCI_PORTSC_PP | XHCI_PORTSC_CSC, XHCI_PORTSC_PP },
		.port_reset_speed = { XHCI_SPEED_HIGH, 0 },
		.port_reset_polls = { 2, 0 },
		.dma_va = dma_pool,
		.dma_pa = 0x90000000ULL,
		.ev_cycle = 1u,
	};
	struct dwc3_mmio io = { .read32 = mock_full_read, .write32 = mock_full_write, .ctx = &m };

	struct xhci_probe_info info;
	assert(xhci_reset_and_probe(&io, false, 16u, &info));
	assert(info.dboff == 0x480u && info.rtsoff == 0x440u);

	struct xhci_ctrl ctrl;
	assert(!xhci_ctrl_init(&ctrl, &io, &info, dma_pool, m.dma_pa + 4u, XHCI_DMA_POOL_SIZE, NULL, NULL));
	assert(!xhci_ctrl_init(&ctrl, &io, &info, dma_pool, m.dma_pa, 1024u, NULL, NULL));
	assert(xhci_ctrl_init(&ctrl, &io, &info, dma_pool, m.dma_pa, XHCI_DMA_POOL_SIZE,
	    mock_cache_sync, &m));
	assert(ctrl.ctx_size == 64u && ctrl.max_slots_en == 32u);

	unsigned before_writes = m.writes;
	assert(!xhci_ctrl_start(&ctrl, true, 16u));
	assert(m.writes == before_writes && !ctrl.running);

	assert(xhci_ctrl_start(&ctrl, false, 16u));
	assert(ctrl.running && m.config == 32u && m.erstsz == 1u);
	assert(m.dcbaap == m.dma_pa + XHCI_DMA_DCBAA_OFF);
	assert(m.crcr == ((m.dma_pa + XHCI_DMA_CMD_RING_OFF) | XHCI_CRCR_RCS));
	assert(m.erstba == m.dma_pa + XHCI_DMA_ERST_OFF);
	assert(m.saw_erdp_before_erstba);

	struct xhci_enum_result res;
	assert(!xhci_enumerate_port(&ctrl, 1u, 16u, &res));
	assert(res.stage == XHCI_ENUM_NO_DEVICE && res.port == 2u);

	assert(xhci_enumerate_port(&ctrl, 0u, 16u, &res));
	assert(!m.saw_ped_written);
	assert(res.stage == XHCI_ENUM_OK && res.port == 1u && res.slot_id == 1u);
	assert(res.speed == XHCI_SPEED_HIGH && res.comp_code == XHCI_TRB_COMP_SUCCESS);
	assert(res.desc.bLength == 18u && res.desc.bDescriptorType == USB_DESC_TYPE_DEVICE);
	assert(res.desc.bcdUSB == 0x0200u && res.desc.idVendor == 0x046du && res.desc.idProduct == 0xc52bu);
	assert(res.desc.bMaxPacketSize0 == 64u && res.desc.bNumConfigurations == 1u);
	assert(m.cache_clean_calls > 0 && m.cache_inv_calls > 0);
	assert((m.portsc[0] & (XHCI_PORTSC_PRC | XHCI_PORTSC_CSC)) == 0);

	m.bad_descriptor = true;
	assert(!xhci_enumerate_port(&ctrl, 0u, 16u, &res));
	assert(res.stage == XHCI_ENUM_BAD_DESCRIPTOR);
	m.bad_descriptor = false;

	m.fail_enable_slot = true;
	assert(!xhci_enumerate_port(&ctrl, 0u, 16u, &res));
	assert(res.stage == XHCI_ENUM_ENABLE_SLOT_FAILED && res.comp_code == 9u);
	m.fail_enable_slot = false;

	m.port_reset_fail[0] = true;
	assert(!xhci_enumerate_port(&ctrl, 0u, 4u, &res));
	assert(res.stage == XHCI_ENUM_RESET_FAILED);
	m.port_reset_fail[0] = false;

	assert(xhci_ctrl_stop(&ctrl, 16u));
	assert(!ctrl.running && (m.usbsts & XHCI_STS_HCH) != 0);
}

static void
test_xhci_config_and_hid(void)
{
	assert(xhci_ep_dci(0x00u) == 1u);
	assert(xhci_ep_dci(0x81u) == 3u);
	assert(xhci_ep_dci(0x01u) == 2u);
	assert(xhci_ep_dci(0x82u) == 5u);
	assert(xhci_ep_dci(0x8fu) == 31u);

	assert(xhci_intr_interval(XHCI_SPEED_LOW, 1u) == 3u);
	assert(xhci_intr_interval(XHCI_SPEED_LOW, 8u) == 6u);
	assert(xhci_intr_interval(XHCI_SPEED_FULL, 10u) == 6u);
	assert(xhci_intr_interval(XHCI_SPEED_FULL, 255u) == 10u);
	assert(xhci_intr_interval(XHCI_SPEED_HIGH, 4u) == 3u);
	assert(xhci_intr_interval(XHCI_SPEED_SUPER, 1u) == 0u);

	struct xhci_trb sc = xhci_trb_set_configuration(1u);
	assert(xhci_trb_type(&sc) == XHCI_TRB_TYPE_SETUP_STAGE);
	assert(((sc.control >> XHCI_TRB_TRT_SHIFT) & 3u) == XHCI_TRB_TRT_NO_DATA);
	assert((sc.param & 0xffu) == 0x00u && ((sc.param >> 8) & 0xffu) == USB_REQ_SET_CONFIGURATION);
	assert(((sc.param >> 16) & 0xffffu) == 1u);

	struct xhci_trb sp = xhci_trb_hid_set_protocol(0u, 0u);
	assert((sp.param & 0xffu) == 0x21u && ((sp.param >> 8) & 0xffu) == USB_HID_REQ_SET_PROTOCOL);
	assert(((sp.param >> 16) & 0xffffu) == 0u && ((sp.param >> 32) & 0xffffu) == 0u);

	struct xhci_trb si = xhci_trb_hid_set_idle(1u, 0u, 0u);
	assert((si.param & 0xffu) == 0x21u && ((si.param >> 8) & 0xffu) == USB_HID_REQ_SET_IDLE);
	assert(((si.param >> 32) & 0xffffu) == 1u);

	struct xhci_trb ce = xhci_trb_configure_endpoint(0x90001400ULL, 1u, false);
	assert(xhci_trb_type(&ce) == XHCI_TRB_TYPE_CONFIGURE_EP && xhci_trb_slot_id(&ce) == 1u);
	assert((ce.control & XHCI_TRB_DC) == 0);

	struct xhci_trb norm = xhci_trb_normal(0x90003400ULL, 8u, true, true);
	assert(xhci_trb_type(&norm) == XHCI_TRB_TYPE_NORMAL && norm.param == 0x90003400ULL);
	assert(norm.status == 8u && (norm.control & (XHCI_TRB_IOC | XHCI_TRB_ISP)) == (XHCI_TRB_IOC | XHCI_TRB_ISP));

	static const uint8_t composite_cfg[] = {
		9, USB_DESC_TYPE_CONFIGURATION, 82, 0, 4, 1, 0, 0xa0, 50,
		9, USB_DESC_TYPE_INTERFACE, 0, 0, 1, USB_CLASS_HID, USB_HID_SUBCLASS_BOOT, USB_HID_PROTO_KEYBOARD, 0,
		9, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 63, 0,
		7, USB_DESC_TYPE_ENDPOINT, 0x81, USB_EP_XFER_INTR, 8, 0, 10,
		9, USB_DESC_TYPE_INTERFACE, 1, 0, 1, USB_CLASS_HID, USB_HID_SUBCLASS_BOOT, USB_HID_PROTO_MOUSE, 0,
		7, USB_DESC_TYPE_ENDPOINT, 0x82, USB_EP_XFER_INTR, 8, 0, 4,
		9, USB_DESC_TYPE_INTERFACE, 2, 0, 2, USB_CLASS_MASS_STORAGE, 0x06, 0x50, 0,
		7, USB_DESC_TYPE_ENDPOINT, 0x83, USB_EP_XFER_BULK, 0x00, 0x02, 0,
		7, USB_DESC_TYPE_ENDPOINT, 0x04, USB_EP_XFER_BULK, 0x00, 0x02, 0,
		9, USB_DESC_TYPE_INTERFACE, 3, 0, 0, USB_CLASS_AUDIO, 0x01, 0x00, 0,
	};
	assert(sizeof(composite_cfg) == 82u);

	struct usb_config_summary cfg;
	assert(!usb_parse_config_descriptor(composite_cfg, 4u, &cfg));
	assert(usb_parse_config_descriptor(composite_cfg, sizeof(composite_cfg), &cfg));
	assert(cfg.config_value == 1u && cfg.total_length == 82u && cfg.num_interfaces == 4u);
	assert(cfg.iface_count == 4u);
	assert(cfg.hid_kbd_index == 0 && cfg.hid_mouse_index == 1);
	assert(cfg.has_mass_storage && cfg.has_audio);

	assert(cfg.ifaces[0].kind == USB_IFACE_HID_KEYBOARD && cfg.ifaces[0].has_intr_in);
	assert(cfg.ifaces[0].intr_in.ep_addr == 0x81u && cfg.ifaces[0].intr_in.max_packet == 8u &&
	    cfg.ifaces[0].intr_in.interval == 10u);
	assert(cfg.ifaces[1].kind == USB_IFACE_HID_MOUSE && cfg.ifaces[1].has_intr_in);
	assert(cfg.ifaces[1].intr_in.ep_addr == 0x82u && cfg.ifaces[1].intr_in.max_packet == 8u &&
	    cfg.ifaces[1].intr_in.interval == 4u);
	assert(cfg.ifaces[2].kind == USB_IFACE_MASS_STORAGE &&
	    cfg.ifaces[2].has_bulk_in && cfg.ifaces[2].has_bulk_out);
	assert(cfg.ifaces[2].bulk_in.ep_addr == 0x83u && cfg.ifaces[2].bulk_in.max_packet == 512u);
	assert(cfg.ifaces[2].bulk_out.ep_addr == 0x04u && cfg.ifaces[2].bulk_out.max_packet == 512u);
	assert(cfg.ifaces[3].kind == USB_IFACE_AUDIO);

	uint8_t ictx_buf[33 * 64];
	uint8_t dci = 0;
	struct usb_endpoint_info bad_ep = { .ep_addr = 0x01u, .max_packet = 8u, .interval = 10u };
	assert(!xhci_build_configure_intr_in_input_ctx(ictx_buf, NULL, 64u, 1u, XHCI_SPEED_FULL,
	    &bad_ep, 0x90003000ULL, &dci));
	assert(xhci_build_configure_intr_in_input_ctx(ictx_buf, NULL, 64u, 1u, XHCI_SPEED_FULL,
	    &cfg.ifaces[0].intr_in, 0x90003000ULL, &dci));
	assert(dci == 3u);
	uint32_t *icc = (uint32_t *)(void *)(ictx_buf + 0u * 64u);
	uint32_t *sctx = (uint32_t *)(void *)(ictx_buf + 1u * 64u);
	uint32_t *epctx = (uint32_t *)(void *)(ictx_buf + 4u * 64u);
	assert(icc[0] == 0u && icc[1] == ((1u << 0) | (1u << 3)));
	assert(((sctx[0] >> 27) & 0x1fu) == 3u && ((sctx[0] >> 20) & 0xfu) == XHCI_SPEED_FULL);
	assert(((epctx[0] >> 16) & 0xffu) == 6u);
	assert(((epctx[1] >> 3) & 7u) == XHCI_EP_TYPE_INTR_IN && ((epctx[1] >> 16) & 0xffffu) == 8u);
	assert(epctx[2] == 0x90003001u && epctx[3] == 0u);

	static uint8_t dma_pool[XHCI_DMA_POOL_SIZE];
	struct xhci_full_mock m = {
		.cap0 = (0x0110u << 16) | 0x20u,
		.hcsparams1 = (2u << 24) | (1u << 8) | 32u,
		.hccparams1 = 0x0220f065u,
		.dboff = 0x00000480u,
		.rtsoff = 0x00000440u,
		.usbcmd = 0,
		.usbsts = XHCI_STS_HCH,
		.pagesize = 1u,
		.portsc = { XHCI_PORTSC_CCS | XHCI_PORTSC_PP, XHCI_PORTSC_PP },
		.port_reset_speed = { XHCI_SPEED_FULL, 0 },
		.port_reset_polls = { 1, 0 },
		.dma_va = dma_pool,
		.dma_pa = 0x90000000ULL,
		.ev_cycle = 1u,
		.config_desc = composite_cfg,
		.config_desc_len = sizeof(composite_cfg),
	};
	struct dwc3_mmio io = { .read32 = mock_full_read, .write32 = mock_full_write, .ctx = &m };

	struct xhci_probe_info info;
	struct xhci_ctrl ctrl;
	struct xhci_enum_result res;
	assert(xhci_reset_and_probe(&io, false, 16u, &info));
	assert(xhci_ctrl_init(&ctrl, &io, &info, dma_pool, m.dma_pa, XHCI_DMA_POOL_SIZE,
	    mock_cache_sync, &m));
	assert(xhci_ctrl_start(&ctrl, false, 16u));
	assert(xhci_enumerate_port(&ctrl, 0u, 16u, &res));
	assert(res.stage == XHCI_ENUM_OK && res.slot_id == 1u && res.speed == XHCI_SPEED_FULL);

	struct usb_config_summary parsed;
	uint8_t comp = 0;
	assert(xhci_get_config_descriptor(&ctrl, res.slot_id, 0u, 16u, &parsed, &comp));
	assert(comp == XHCI_TRB_COMP_SUCCESS);
	assert(parsed.config_value == 1u && parsed.iface_count == 4u);
	assert(parsed.hid_kbd_index == 0 && parsed.hid_mouse_index == 1);
	assert(parsed.has_mass_storage && parsed.has_audio);

	assert(xhci_control_no_data(&ctrl, res.slot_id,
	    xhci_trb_set_configuration(parsed.config_value), 16u, &comp));
	assert(m.saw_set_config && m.configured_value == 1u && comp == XHCI_TRB_COMP_SUCCESS);

	const struct usb_interface_info *kbd = &parsed.ifaces[parsed.hid_kbd_index];
	assert(xhci_control_no_data(&ctrl, res.slot_id,
	    xhci_trb_hid_set_protocol(kbd->iface_num, 0u), 16u, &comp));
	assert(m.saw_set_protocol && m.hid_protocol == 0u);
	assert(xhci_control_no_data(&ctrl, res.slot_id,
	    xhci_trb_hid_set_idle(kbd->iface_num, 0u, 0u), 16u, &comp));
	assert(m.saw_set_idle && m.hid_idle == 0u);

	assert(xhci_configure_intr_in_ep(&ctrl, res.slot_id, res.port, res.speed,
	    &kbd->intr_in, 16u, &comp));
	assert(m.saw_configure_ep && m.configured_dci == 3u && ctrl.intr_configured && ctrl.intr_dci == 3u);

	uint8_t report[8] = {0};
	assert(xhci_poll_intr_in(&ctrl, report, sizeof(report), &comp) == 0);
	assert(ctrl.intr_pending && m.intr_trb_armed);

	static const uint8_t kbd_report[8] = { 0x02, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 };
	mock_deliver_intr_report(&m, kbd_report, sizeof(kbd_report), XHCI_TRB_COMP_SUCCESS);
	assert(xhci_poll_intr_in(&ctrl, report, sizeof(report), &comp) == 8);
	assert(!ctrl.intr_pending && comp == XHCI_TRB_COMP_SUCCESS);
	assert(memcmp(report, kbd_report, sizeof(kbd_report)) == 0);

	static const uint8_t mouse_report[4] = { 0x01, 0x05, 0xfb, 0x00 };
	m.intr_auto_complete = true;
	memcpy(m.intr_report, mouse_report, sizeof(mouse_report));
	m.intr_report_len = sizeof(mouse_report);
	m.intr_comp_code = XHCI_TRB_COMP_SHORT_PACKET;
	memset(report, 0, sizeof(report));
	assert(xhci_poll_intr_in(&ctrl, report, sizeof(report), &comp) == 4);
	assert(!ctrl.intr_pending && comp == XHCI_TRB_COMP_SHORT_PACKET);
	assert(memcmp(report, mouse_report, sizeof(mouse_report)) == 0);

	assert(xhci_ctrl_stop(&ctrl, 16u));
	assert(!ctrl.running && !ctrl.intr_configured && !ctrl.intr_pending);
}

struct msc_xhci_mock {
	uint32_t cap0;
	uint32_t hcsparams1;
	uint32_t hccparams1;
	uint32_t dboff;
	uint32_t rtsoff;
	uint32_t usbcmd;
	uint32_t usbsts;
	uint32_t pagesize;
	uint32_t config;
	uint64_t dcbaap;
	uint64_t crcr;
	uint32_t erstsz;
	uint64_t erstba;
	uint64_t erdp;
	uint32_t iman;
	uint8_t *dma_va;
	uint64_t dma_pa;
	uint32_t cmd_idx;
	uint32_t ev_idx;
	uint8_t ev_cycle;
	uint32_t ep0_idx;
	uint32_t bulk_out_idx;
	uint32_t bulk_in_idx;
	uint8_t bulk_out_dci;
	uint8_t bulk_in_dci;
	bool saw_bulk_cfg;
	bool saw_control_out;
	uint8_t last_control_out[16];
	uint32_t last_control_out_len;
	unsigned reset_ep_count;
	unsigned set_deq_count;
	unsigned clear_halt_count;
	unsigned bomsr_count;
	bool inject_stall_next_in;
	bool tur_unit_attention;
	uint8_t disk[8 * 512];
	uint8_t pending_op;
	uint32_t pending_tag;
	uint32_t pending_lba;
	uint16_t pending_blocks;
	uint8_t pending_status;
	bool csw_ready;
	uint8_t sense_key;
	uint8_t sense_asc;
	uint8_t sense_ascq;
};

static void *
msc_pa_to_va(struct msc_xhci_mock *m, uint64_t pa)
{
	assert(pa >= m->dma_pa && pa < m->dma_pa + XHCI_DMA_POOL_SIZE);
	return m->dma_va + (pa - m->dma_pa);
}

static void
msc_push_event(struct msc_xhci_mock *m, uint64_t param, uint32_t status, uint32_t control)
{
	struct xhci_erst_entry *erst = msc_pa_to_va(m, m->erstba);
	struct xhci_trb *ev_trbs = msc_pa_to_va(m, erst[0].base);
	ev_trbs[m->ev_idx] = (struct xhci_trb){
		.param = param,
		.status = status,
		.control = (control & ~XHCI_TRB_CYCLE) | (m->ev_cycle & 1u),
	};
	m->ev_idx++;
	if (m->ev_idx == erst[0].size) {
		m->ev_idx = 0;
		m->ev_cycle ^= 1u;
	}
}

static uint32_t
msc_mock_read(void *ctx, uint32_t offset)
{
	struct msc_xhci_mock *m = ctx;
	uint32_t op = xhci_caplength(m->cap0);
	if (offset == XHCI_CAP_CAPLENGTH) return m->cap0;
	if (offset == XHCI_CAP_HCSPARAMS1) return m->hcsparams1;
	if (offset == XHCI_CAP_HCCPARAMS1) return m->hccparams1;
	if (offset == XHCI_CAP_DBOFF) return m->dboff;
	if (offset == XHCI_CAP_RTSOFF) return m->rtsoff;
	if (offset == op + XHCI_OP_USBCMD) return m->usbcmd;
	if (offset == op + XHCI_OP_USBSTS) return m->usbsts;
	if (offset == op + XHCI_OP_PAGESIZE) return m->pagesize;
	assert(0);
	return 0;
}

static void
msc_mock_write(void *ctx, uint32_t offset, uint32_t value)
{
	struct msc_xhci_mock *m = ctx;
	uint32_t op = xhci_caplength(m->cap0);
	uint32_t ir0 = (m->rtsoff & XHCI_RTSOFF_MASK) + XHCI_IR_BASE(0u);
	uint32_t dboff = m->dboff & XHCI_DBOFF_MASK;

	if (offset == op + XHCI_OP_USBCMD) {
		m->usbcmd = value;
		if ((value & XHCI_CMD_RUN) != 0) m->usbsts &= ~XHCI_STS_HCH;
		else m->usbsts |= XHCI_STS_HCH;
		if ((value & XHCI_CMD_HCRST) != 0) {
			m->usbcmd &= ~XHCI_CMD_HCRST;
			m->usbsts = XHCI_STS_HCH;
		}
		return;
	}
	if (offset == op + XHCI_OP_CONFIG) { m->config = value; return; }
	if (offset == op + XHCI_OP_DCBAAP_LO) { m->dcbaap = (m->dcbaap & ~0xffffffffULL) | value; return; }
	if (offset == op + XHCI_OP_DCBAAP_HI) { m->dcbaap = (m->dcbaap & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == op + XHCI_OP_CRCR_LO) { m->crcr = (m->crcr & ~0xffffffffULL) | value; return; }
	if (offset == op + XHCI_OP_CRCR_HI) { m->crcr = (m->crcr & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == ir0 + XHCI_IR_ERSTSZ) { m->erstsz = value; return; }
	if (offset == ir0 + XHCI_IR_ERDP_LO) { m->erdp = (m->erdp & ~0xffffffffULL) | (value & ~0xfu); return; }
	if (offset == ir0 + XHCI_IR_ERDP_HI) { m->erdp = (m->erdp & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == ir0 + XHCI_IR_ERSTBA_LO) { m->erstba = (m->erstba & ~0xffffffffULL) | value; return; }
	if (offset == ir0 + XHCI_IR_ERSTBA_HI) { m->erstba = (m->erstba & 0xffffffffULL) | ((uint64_t)value << 32); return; }
	if (offset == ir0 + XHCI_IR_IMAN) { m->iman = value; return; }

	if (offset == XHCI_DB_OFFSET(dboff, 0u)) {
		struct xhci_trb *cmd_trbs = msc_pa_to_va(m, m->crcr & ~0x3fULL);
		struct xhci_trb trb = cmd_trbs[m->cmd_idx++];
		if (m->cmd_idx == XHCI_RING_TRBS - 1u) m->cmd_idx = 0;
		uint32_t type = xhci_trb_type(&trb);
		uint8_t slot = xhci_trb_slot_id(&trb);
		if (type == XHCI_TRB_TYPE_CONFIGURE_EP) {
			uint32_t csz = xhci_context_size(m->hccparams1);
			uint8_t *ictx = msc_pa_to_va(m, trb.param);
			uint32_t *icc = (uint32_t *)(void *)(ictx + 0u * csz);
			uint32_t *ep_out = (uint32_t *)(void *)(ictx + (1u + 4u) * csz);
			uint32_t *ep_in = (uint32_t *)(void *)(ictx + (1u + 5u) * csz);
			assert(icc[0] == 0u && icc[1] == ((1u << 0) | (1u << 4) | (1u << 5)));
			assert(((ep_out[1] >> 3) & 7u) == XHCI_EP_TYPE_BULK_OUT);
			assert(((ep_in[1] >> 3) & 7u) == XHCI_EP_TYPE_BULK_IN);
			m->saw_bulk_cfg = true;
			m->bulk_out_dci = 4u;
			m->bulk_in_dci = 5u;
			m->bulk_out_idx = 0;
			m->bulk_in_idx = 0;
		} else if (type == XHCI_TRB_TYPE_RESET_EP) {
			m->reset_ep_count++;
		} else if (type == XHCI_TRB_TYPE_SET_TR_DEQUEUE) {
			m->set_deq_count++;
		} else {
			assert(0);
		}
		msc_push_event(m, 0u,
		    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
		    (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot << XHCI_TRB_SLOT_SHIFT));
		return;
	}

	if (offset == XHCI_DB_OFFSET(dboff, 1u)) {
		if (value == XHCI_EP0_DCI) {
			struct xhci_trb *ep0 = msc_pa_to_va(m, m->dma_pa + XHCI_DMA_EP0_RING_OFF);
			struct xhci_trb setup = ep0[m->ep0_idx++];
			if (m->ep0_idx == XHCI_RING_TRBS - 1u) m->ep0_idx = 0;
			uint32_t trt = (setup.control >> XHCI_TRB_TRT_SHIFT) & 3u;
			uint8_t bm = (uint8_t)(setup.param & 0xffu);
			uint8_t req = (uint8_t)((setup.param >> 8) & 0xffu);
			if (trt == XHCI_TRB_TRT_NO_DATA) {
				m->ep0_idx++;
				if (m->ep0_idx == XHCI_RING_TRBS - 1u) m->ep0_idx = 0;
				if (bm == 0x02u && req == USB_REQ_CLEAR_FEATURE) m->clear_halt_count++;
				else if (bm == 0x21u && req == USB_MSC_REQ_BOMSR) m->bomsr_count++;
				else assert(0);
			} else if (trt == XHCI_TRB_TRT_IN_DATA) {
				struct xhci_trb data = ep0[m->ep0_idx++];
				if (m->ep0_idx == XHCI_RING_TRBS - 1u) m->ep0_idx = 0;
				m->ep0_idx++;
				if (m->ep0_idx == XHCI_RING_TRBS - 1u) m->ep0_idx = 0;
				assert(bm == 0xa1u && req == USB_MSC_REQ_GET_MAX_LUN);
				uint8_t *buf = msc_pa_to_va(m, data.param);
				buf[0] = 0u;
			} else if (trt == XHCI_TRB_TRT_OUT_DATA) {
				struct xhci_trb data = ep0[m->ep0_idx++];
				if (m->ep0_idx == XHCI_RING_TRBS - 1u) m->ep0_idx = 0;
				m->ep0_idx++;
				if (m->ep0_idx == XHCI_RING_TRBS - 1u) m->ep0_idx = 0;
				uint8_t *buf = msc_pa_to_va(m, data.param);
				uint32_t len = data.status & 0x1ffffu;
				assert(len <= sizeof(m->last_control_out));
				memcpy(m->last_control_out, buf, len);
				m->last_control_out_len = len;
				m->saw_control_out = true;
			} else {
				assert(0);
			}
			msc_push_event(m, 0u,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)XHCI_EP0_DCI << XHCI_TRB_EP_ID_SHIFT) |
			    (1u << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		if (value == m->bulk_out_dci) {
			struct xhci_trb *ring = msc_pa_to_va(m, m->dma_pa + XHCI_DMA_BULK_OUT_RING_OFF);
			struct xhci_trb trb = ring[m->bulk_out_idx++];
			if (m->bulk_out_idx == XHCI_RING_TRBS - 1u) m->bulk_out_idx = 0;
			uint8_t *buf = msc_pa_to_va(m, trb.param);
			uint32_t len = trb.status & 0x1ffffu;
			if (!m->csw_ready && len == USB_MSC_CBW_LEN &&
			    usb_msc_get_le32(buf) == USB_MSC_CBW_SIGNATURE) {
				m->pending_tag = usb_msc_get_le32(buf + 4u);
				m->pending_op = buf[15];
				m->pending_status = USB_MSC_CSW_STATUS_PASSED;
				m->pending_lba = usb_msc_get_be32(buf + 17u);
				m->pending_blocks = (uint16_t)(((uint16_t)buf[22] << 8) | buf[23]);
				if (m->pending_op == SCSI_OP_TEST_UNIT_READY) {
					if (m->tur_unit_attention) {
						m->tur_unit_attention = false;
						m->pending_status = USB_MSC_CSW_STATUS_FAILED;
						m->sense_key = SCSI_SENSE_UNIT_ATTENTION;
						m->sense_asc = 0x28u;
						m->sense_ascq = 0x00u;
					}
					m->csw_ready = true;
				} else if (m->pending_op == SCSI_OP_SYNCHRONIZE_CACHE_10) {
					m->csw_ready = true;
				}
			} else if (m->pending_op == SCSI_OP_WRITE_10) {
				assert(len == (uint32_t)m->pending_blocks * 512u);
				memcpy(m->disk + (size_t)m->pending_lba * 512u, buf, len);
				m->csw_ready = true;
			} else {
				assert(0);
			}
			msc_push_event(m, 0u,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)m->bulk_out_dci << XHCI_TRB_EP_ID_SHIFT) |
			    (1u << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		if (value == m->bulk_in_dci) {
			struct xhci_trb *ring = msc_pa_to_va(m, m->dma_pa + XHCI_DMA_BULK_IN_RING_OFF);
			struct xhci_trb trb = ring[m->bulk_in_idx++];
			if (m->bulk_in_idx == XHCI_RING_TRBS - 1u) m->bulk_in_idx = 0;
			uint8_t *buf = msc_pa_to_va(m, trb.param);
			uint32_t len = trb.status & 0x1ffffu;
			if (m->inject_stall_next_in) {
				m->inject_stall_next_in = false;
				m->pending_status = USB_MSC_CSW_STATUS_FAILED;
				m->sense_key = 0x03u;
				m->sense_asc = 0x11u;
				m->sense_ascq = 0x00u;
				m->csw_ready = true;
				msc_push_event(m, 0u,
				    (XHCI_TRB_COMP_STALL << XHCI_TRB_COMP_CODE_SHIFT) | len,
				    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
				    ((uint32_t)m->bulk_in_dci << XHCI_TRB_EP_ID_SHIFT) |
				    (1u << XHCI_TRB_SLOT_SHIFT));
				return;
			}
			if (m->csw_ready && len == USB_MSC_CSW_LEN) {
				usb_msc_put_le32(buf + 0u, USB_MSC_CSW_SIGNATURE);
				usb_msc_put_le32(buf + 4u, m->pending_tag);
				usb_msc_put_le32(buf + 8u, 0u);
				buf[12] = m->pending_status;
				m->csw_ready = false;
			} else if (m->pending_op == SCSI_OP_INQUIRY) {
				memset(buf, 0, len);
				buf[0] = 0x00u;
				buf[1] = 0x80u;
				memcpy(buf + 8u, "HAKIOS  ", 8u);
				memcpy(buf + 16u, "USB FLASH DISK  ", 16u);
				memcpy(buf + 32u, "1.00", 4u);
				m->csw_ready = true;
			} else if (m->pending_op == SCSI_OP_REQUEST_SENSE) {
				memset(buf, 0, len);
				buf[0] = 0x70u;
				buf[2] = m->sense_key;
				buf[12] = m->sense_asc;
				buf[13] = m->sense_ascq;
				m->sense_key = 0u;
				m->sense_asc = 0u;
				m->sense_ascq = 0u;
				m->csw_ready = true;
			} else if (m->pending_op == SCSI_OP_READ_CAPACITY_10) {
				usb_msc_put_be32(buf + 0u, 7u);
				usb_msc_put_be32(buf + 4u, 512u);
				m->csw_ready = true;
			} else if (m->pending_op == SCSI_OP_READ_10) {
				assert(len == (uint32_t)m->pending_blocks * 512u);
				memcpy(buf, m->disk + (size_t)m->pending_lba * 512u, len);
				m->csw_ready = true;
			} else {
				assert(0);
			}
			msc_push_event(m, 0u,
			    (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
			    (XHCI_TRB_TYPE_TRANSFER_EVENT << XHCI_TRB_TYPE_SHIFT) |
			    ((uint32_t)m->bulk_in_dci << XHCI_TRB_EP_ID_SHIFT) |
			    (1u << XHCI_TRB_SLOT_SHIFT));
			return;
		}
		assert(0);
	}
	assert(0);
}

static void
test_xhci_bulk_and_msc(void)
{
	assert(XHCI_XFER_BUF_SIZE == 4096u);
	assert(USB_MAX_INTERFACES == 16u);
	assert(XHCI_DMA_POOL_SIZE == 0x20000u);

	struct xhci_trb re = xhci_trb_reset_endpoint(2u, 5u, false);
	assert(xhci_trb_type(&re) == XHCI_TRB_TYPE_RESET_EP);
	assert(xhci_trb_slot_id(&re) == 2u && xhci_trb_ep_id(&re) == 5u);
	assert((re.control & XHCI_TRB_TSP) == 0);

	struct xhci_trb dq = xhci_trb_set_tr_dequeue(0x90003c30ULL, 1u, 2u, 5u);
	assert(xhci_trb_type(&dq) == XHCI_TRB_TYPE_SET_TR_DEQUEUE);
	assert(dq.param == 0x90003c31ULL);
	assert(xhci_trb_slot_id(&dq) == 2u && xhci_trb_ep_id(&dq) == 5u);

	struct usb_endpoint_info bulk_out = { .ep_addr = 0x02u, .attributes = USB_EP_XFER_BULK, .max_packet = 512u };
	struct usb_endpoint_info bulk_in = { .ep_addr = 0x82u, .attributes = USB_EP_XFER_BULK, .max_packet = 512u };
	uint8_t ictx[33 * 64];
	uint8_t out_dci = 0, in_dci = 0;
	assert(!xhci_build_configure_bulk_input_ctx(ictx, NULL, 64u, 1u, XHCI_SPEED_HIGH,
	    &bulk_in, &bulk_in, 0x90003800ULL, 0x90003c00ULL, &out_dci, &in_dci));
	assert(xhci_build_configure_bulk_input_ctx(ictx, NULL, 64u, 1u, XHCI_SPEED_HIGH,
	    &bulk_out, &bulk_in, 0x90003800ULL, 0x90003c00ULL, &out_dci, &in_dci));
	assert(out_dci == 4u && in_dci == 5u);

	uint32_t *icc = (uint32_t *)(void *)(ictx + 0u * 64u);
	uint32_t *sctx = (uint32_t *)(void *)(ictx + 1u * 64u);
	uint32_t *ep_o = (uint32_t *)(void *)(ictx + 5u * 64u);
	uint32_t *ep_i = (uint32_t *)(void *)(ictx + 6u * 64u);
	assert(icc[0] == 0u && icc[1] == ((1u << 0) | (1u << 4) | (1u << 5)));
	assert(((sctx[0] >> 27) & 0x1fu) == 5u && ((sctx[0] >> 20) & 0xfu) == XHCI_SPEED_HIGH);
	assert(ep_o[0] == 0u && ((ep_o[1] >> 3) & 7u) == XHCI_EP_TYPE_BULK_OUT &&
	    ((ep_o[1] >> 16) & 0xffffu) == 512u && ep_o[2] == 0x90003801u && ep_o[4] == 3072u);
	assert(ep_i[0] == 0u && ((ep_i[1] >> 3) & 7u) == XHCI_EP_TYPE_BULK_IN &&
	    ((ep_i[1] >> 16) & 0xffffu) == 512u && ep_i[2] == 0x90003c01u && ep_i[4] == 3072u);

	uint8_t cdb[16];
	assert(usb_msc_cdb_read_capacity_10(cdb) == 10u && cdb[0] == SCSI_OP_READ_CAPACITY_10);
	assert(usb_msc_cdb_read_10(cdb, 0x12345678u, 0x0040u) == 10u);
	assert(cdb[0] == SCSI_OP_READ_10 && cdb[2] == 0x12u && cdb[3] == 0x34u &&
	    cdb[4] == 0x56u && cdb[5] == 0x78u && cdb[7] == 0x00u && cdb[8] == 0x40u);
	assert(usb_msc_cdb_write_10(cdb, 0x00000010u, 0x0102u) == 10u);
	assert(cdb[0] == SCSI_OP_WRITE_10 && cdb[5] == 0x10u && cdb[7] == 0x01u && cdb[8] == 0x02u);

	struct usb_msc_cbw cbw = {
		.tag = 0x11223344u,
		.data_len = 512u,
		.flags = USB_MSC_CBW_FLAG_IN,
		.lun = 0u,
		.cdb_len = 10u,
	};
	memcpy(cbw.cdb, cdb, 10u);
	uint8_t cbw_raw[USB_MSC_CBW_LEN];
	assert(usb_msc_encode_cbw(&cbw, cbw_raw));
	assert(usb_msc_get_le32(cbw_raw + 0u) == USB_MSC_CBW_SIGNATURE);
	assert(usb_msc_get_le32(cbw_raw + 4u) == 0x11223344u);
	assert(usb_msc_get_le32(cbw_raw + 8u) == 512u);
	assert(cbw_raw[12] == USB_MSC_CBW_FLAG_IN && cbw_raw[13] == 0u && cbw_raw[14] == 10u);
	assert(cbw_raw[15] == SCSI_OP_WRITE_10);

	uint8_t csw_raw[USB_MSC_CSW_LEN] = {
		0x55, 0x53, 0x42, 0x53,
		0x44, 0x33, 0x22, 0x11,
		0x00, 0x02, 0x00, 0x00,
		USB_MSC_CSW_STATUS_PASSED,
	};
	struct usb_msc_csw csw;
	assert(usb_msc_decode_csw(csw_raw, &csw));
	assert(csw.signature == USB_MSC_CSW_SIGNATURE && csw.tag == 0x11223344u &&
	    csw.data_residue == 512u && csw.status == USB_MSC_CSW_STATUS_PASSED);
	csw_raw[0] = 0x00u;
	assert(!usb_msc_decode_csw(csw_raw, &csw));

	uint8_t cap_raw[8] = { 0x00, 0x00, 0x0f, 0xff, 0x00, 0x00, 0x02, 0x00 };
	uint64_t cap_blocks = 0;
	uint32_t cap_bsize = 0;
	assert(usb_msc_parse_read_capacity_10(cap_raw, sizeof(cap_raw), &cap_blocks, &cap_bsize));
	assert(cap_blocks == 4096u && cap_bsize == 512u);

	static uint8_t dma_pool[XHCI_DMA_POOL_SIZE];
	struct msc_xhci_mock m = {
		.cap0 = (0x0110u << 16) | 0x20u,
		.hcsparams1 = (2u << 24) | (1u << 8) | 32u,
		.hccparams1 = 0x0220f065u,
		.dboff = 0x00000480u,
		.rtsoff = 0x00000440u,
		.usbcmd = 0,
		.usbsts = XHCI_STS_HCH,
		.pagesize = 1u,
		.dma_va = dma_pool,
		.dma_pa = 0x90000000ULL,
		.ev_cycle = 1u,
		.tur_unit_attention = true,
	};
	for (size_t i = 0; i < sizeof(m.disk); i++) {
		m.disk[i] = (uint8_t)(i ^ 0x5au);
	}
	struct dwc3_mmio io = { .read32 = msc_mock_read, .write32 = msc_mock_write, .ctx = &m };
	struct xhci_probe_info info;
	struct xhci_ctrl ctrl;
	assert(xhci_reset_and_probe(&io, false, 16u, &info));
	assert(xhci_ctrl_init(&ctrl, &io, &info, dma_pool, m.dma_pa, XHCI_DMA_POOL_SIZE, NULL, NULL));
	assert(xhci_ctrl_start(&ctrl, false, 16u));

	uint8_t comp = 0;
	static const uint8_t ctrl_payload[4] = { 0xde, 0xad, 0xbe, 0xef };
	assert(xhci_control_out(&ctrl, 1u,
	    xhci_trb_setup_stage(0x21u, 0x09u, 0x0200u, 0u, 4u, XHCI_TRB_TRT_OUT_DATA),
	    ctrl_payload, sizeof(ctrl_payload), 16u, &comp));
	assert(m.saw_control_out && m.last_control_out_len == 4u &&
	    memcmp(m.last_control_out, ctrl_payload, 4u) == 0);

	assert(xhci_configure_bulk_eps(&ctrl, 1u, 1u, XHCI_SPEED_HIGH, &bulk_out, &bulk_in, 16u, &comp));
	assert(m.saw_bulk_cfg && ctrl.bulk_configured && ctrl.bulk_out_dci == 4u && ctrl.bulk_in_dci == 5u);

	struct usb_msc_dev msc;
	assert(usb_msc_attach(&msc, &ctrl, 0u, 32u));
	assert(msc.ready && msc.block_count == 8u && msc.block_size == 512u);
	assert(strcmp(msc.inquiry.vendor, "HAKIOS") == 0);
	assert(strcmp(msc.inquiry.product, "USB FLASH DISK") == 0);

	uint8_t sector[1024] = {0};
	assert(usb_msc_read_10(&msc, 2u, 2u, sector, 32u));
	assert(memcmp(sector, m.disk + 2u * 512u, sizeof(sector)) == 0);

	for (size_t i = 0; i < 512u; i++) {
		sector[i] = (uint8_t)(0xa5u ^ i);
	}
	assert(usb_msc_write_10(&msc, 3u, 1u, sector, 32u));
	assert(memcmp(m.disk + 3u * 512u, sector, 512u) == 0);
	assert(usb_msc_sync_cache_10(&msc, 32u));

	m.inject_stall_next_in = true;
	assert(!usb_msc_read_10(&msc, 0u, 1u, sector, 32u));
	assert(m.reset_ep_count == 1u && m.clear_halt_count == 1u && m.set_deq_count == 1u);

	assert(usb_msc_read_10(&msc, 3u, 1u, sector, 32u));
	assert(memcmp(sector, m.disk + 3u * 512u, 512u) == 0);

	assert(xhci_ctrl_stop(&ctrl, 16u));
	assert(!ctrl.running && !ctrl.bulk_configured);
}

struct hotplug_xhci_mock {
	uint32_t portsc[2];
	uint32_t usbcmd;
	uint32_t usbsts;
	struct xhci_ctrl *ctrl;
	bool saw_disable_slot;
	uint8_t disabled_slot_id;
	bool halt_never;
};

static uint32_t
mock_hotplug_read(void *ctx, uint32_t offset)
{
	struct hotplug_xhci_mock *m = ctx;
	if (offset == 0x20u + XHCI_OP_USBCMD) {
		return m->usbcmd;
	}
	if (offset == 0x20u + XHCI_OP_USBSTS) {
		return m->usbsts;
	}
	if (offset == 0x20u + XHCI_OP_PORTSC(0)) {
		return m->portsc[0];
	}
	if (offset == 0x20u + XHCI_OP_PORTSC(1)) {
		return m->portsc[1];
	}
	return 0;
}

static void
mock_hotplug_write(void *ctx, uint32_t offset, uint32_t value)
{
	struct hotplug_xhci_mock *m = ctx;
	if (offset == 0x20u + XHCI_OP_USBCMD) {
		m->usbcmd = value;
		if ((value & XHCI_CMD_RUN) == 0 && !m->halt_never) {
			m->usbsts |= XHCI_STS_HCH;
		}
		return;
	}
	if (offset == 0x20u + XHCI_OP_PORTSC(0)) {
		m->portsc[0] &= ~(value & XHCI_PORTSC_CHANGE_MASK);
		return;
	}
	if (offset == 0x20u + XHCI_OP_PORTSC(1)) {
		m->portsc[1] &= ~(value & XHCI_PORTSC_CHANGE_MASK);
		return;
	}
	if (offset == XHCI_DB_OFFSET(0x480u, 0u)) {
		struct xhci_ctrl *ctrl = m->ctrl;
		uint32_t last = ctrl->cmd_ring.index == 0 ?
		    ctrl->cmd_ring.count - 2u : ctrl->cmd_ring.index - 1u;
		struct xhci_trb trb = ctrl->cmd_ring.trbs[last];
		if (xhci_trb_type(&trb) == XHCI_TRB_TYPE_DISABLE_SLOT) {
			m->saw_disable_slot = true;
			m->disabled_slot_id = xhci_trb_slot_id(&trb);
			ctrl->ev_ring.trbs[ctrl->ev_ring.index] = (struct xhci_trb){
				.param = ctrl->cmd_ring.phys_base + (uint64_t)last * sizeof(struct xhci_trb),
				.status = (XHCI_TRB_COMP_SUCCESS << XHCI_TRB_COMP_CODE_SHIFT),
				.control = (XHCI_TRB_TYPE_CMD_COMPLETION << XHCI_TRB_TYPE_SHIFT) |
				    ((uint32_t)m->disabled_slot_id << XHCI_TRB_SLOT_SHIFT) |
				    (ctrl->ev_ring.cycle & 1u),
			};
		}
	}
}

static void
test_hotplug_and_role_switch(void)
{
	struct dwc3_mock dm = {
		.snpsid = DWC3_GSNPSID_DWC3 | 0x310au,
		.gctl = (DWC3_GCTL_PRTCAP_HOST << DWC3_GCTL_PRTCAPDIR_SHIFT) | DWC3_GCTL_DSBLCLKGTNG,
	};
	struct dwc3_mmio dio = {
		.read32 = mock_dwc3_read,
		.write32 = mock_dwc3_write,
		.ctx = &dm,
	};
	uint32_t snpsid = 0;

	assert(!dwc3_set_device_mode(&dio, true, &snpsid));
	assert(dwc3_gctl_prtcap(dm.gctl) == DWC3_GCTL_PRTCAP_HOST);
	assert(dwc3_set_device_mode(&dio, false, &snpsid));
	assert(dwc3_gctl_prtcap(dm.gctl) == DWC3_GCTL_PRTCAP_DEVICE);
	assert((dm.gctl & DWC3_GCTL_DSBLCLKGTNG) != 0);
	dm.snpsid = 0x12345678u;
	assert(!dwc3_set_device_mode(&dio, false, &snpsid));

	assert(usbhost_default_monitor(false, 0u, false));
	assert(!usbhost_default_monitor(false, 0u, true));
	assert(usbhost_default_monitor(true, 1u, true));
	assert(!usbhost_default_monitor(true, 0u, false));

	uint8_t sink_misc = TYPEC_ATTACHED | TYPEC_DEBOUNCED | TYPEC_LOCAL_SOURCE;
	assert(usbhost_vbus_ready(TYPEC_PARTNER_SINK, sink_misc | TYPEC_VBUS_PRESENT,
	    TYPEC_VSAFE5V, true, 0u));
	assert(!usbhost_vbus_ready(TYPEC_PARTNER_SINK, sink_misc, TYPEC_VSAFE0V, true, 0u));
	assert(usbhost_vbus_ready(TYPEC_PARTNER_SINK, sink_misc | TYPEC_VBUS_PRESENT,
	    0u, true, DCDC_OTG_HW_ENABLE));
	assert(!usbhost_vbus_ready(TYPEC_PARTNER_SOURCE, sink_misc | TYPEC_VBUS_PRESENT,
	    TYPEC_VSAFE5V, true, 0u));
	assert(usbhost_should_run_host(true, false, TYPEC_PARTNER_SINK,
	    sink_misc | TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V, true, 0u));
	assert(!usbhost_should_run_host(true, true, TYPEC_PARTNER_SINK,
	    sink_misc | TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V, true, 0u));
	assert(!usbhost_should_run_host(false, false, TYPEC_PARTNER_SINK,
	    sink_misc | TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V, true, 0u));

	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP, false, false) == XHCI_PORT_ACTION_NONE);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_CSC,
	    false, false) == XHCI_PORT_ACTION_ATTACH);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS,
	    false, true) == XHCI_PORT_ACTION_NONE);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_OCA,
	    false, false) == XHCI_PORT_ACTION_NONE);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CSC,
	    false, false) == XHCI_PORT_ACTION_CLEAR_CHANGES);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_PED,
	    true, true) == XHCI_PORT_ACTION_NONE);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CSC,
	    true, true) == XHCI_PORT_ACTION_DETACH);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_OCA,
	    true, true) == XHCI_PORT_ACTION_DETACH);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_CSC,
	    true, true) == XHCI_PORT_ACTION_REATTACH);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS,
	    true, true) == XHCI_PORT_ACTION_REATTACH);
	assert(xhci_port_hotplug_action(XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_PRC,
	    true, true) == XHCI_PORT_ACTION_CLEAR_CHANGES);

	static uint8_t dma[XHCI_DMA_POOL_SIZE] __attribute__((aligned(64)));
	struct hotplug_xhci_mock hm = {
		.portsc = {
			XHCI_PORTSC_PP | XHCI_PORTSC_CCS | XHCI_PORTSC_CSC | XHCI_PORTSC_PRC,
			XHCI_PORTSC_PP,
		},
		.usbcmd = XHCI_CMD_RUN,
		.usbsts = 0,
	};
	struct xhci_probe_info info = {
		.caplength = 0x20u,
		.hciversion = 0x0110u,
		.max_slots = 8u,
		.max_intrs = 1u,
		.max_ports = 2u,
		.hccparams1 = XHCI_HCC_CSZ,
		.dboff = 0x480u,
		.rtsoff = 0x440u,
	};
	struct dwc3_mmio hio = {
		.read32 = mock_hotplug_read,
		.write32 = mock_hotplug_write,
		.ctx = &hm,
	};
	struct xhci_ctrl ctrl;
	assert(xhci_ctrl_init(&ctrl, &hio, &info, dma, 0x80000000ULL, sizeof(dma), NULL, NULL));
	hm.ctrl = &ctrl;
	ctrl.running = true;
	ctrl.dcbaa->entries[1] = ctrl.dev_ctx_pa;
	ctrl.intr_slot_id = 1u;
	ctrl.intr_configured = true;
	ctrl.intr_pending = true;
	ctrl.bulk_slot_id = 1u;
	ctrl.bulk_configured = true;

	uint8_t comp = 0;
	assert(xhci_disable_slot(&ctrl, 1u, 16u, &comp));
	assert(hm.saw_disable_slot && hm.disabled_slot_id == 1u && comp == XHCI_TRB_COMP_SUCCESS);
	assert(ctrl.dcbaa->entries[1] == 0);
	assert(!ctrl.intr_configured && !ctrl.intr_pending && ctrl.intr_slot_id == 0);
	assert(!ctrl.bulk_configured && ctrl.bulk_slot_id == 0);

	xhci_port_clear_changes(&ctrl, 0u);
	assert((hm.portsc[0] & XHCI_PORTSC_CHANGE_MASK) == 0);
	assert((hm.portsc[0] & (XHCI_PORTSC_PP | XHCI_PORTSC_CCS)) == (XHCI_PORTSC_PP | XHCI_PORTSC_CCS));

	hm.halt_never = true;
	ctrl.running = true;
	ctrl.intr_configured = true;
	ctrl.bulk_configured = true;
	assert(!xhci_ctrl_stop(&ctrl, 4u));
	assert(!ctrl.running && !ctrl.intr_configured && !ctrl.bulk_configured);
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
	test_xhci_enumeration();
	test_xhci_config_and_hid();
	test_xhci_bulk_and_msc();
	test_hotplug_and_role_switch();
	puts("usbhost PM8150B tests passed");
	return 0;
}
