/* Host test for the nabu Type-C and passive PD PHY monitor. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/dwc3_sm8150.h"
#include "../drivers/board/pd_pm8150b.h"
#include "../drivers/board/usb_msc.h"
#include "../drivers/board/usbhost_pm8150b.h"
#include "../drivers/board/xhci_usb.h"
#include "../include/board/input.h"
#include "../include/board/usbhost_handoff.h"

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
	unsigned ready_polls = 0;
	assert(!usbhost_return_to_loader(TYPEC_DETACHED, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_UNSTABLE, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SINK, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_FAULT, true, &ready_polls));
	assert(ready_polls == 0);
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, false, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, true, &ready_polls));
	assert(usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, true, &ready_polls));
	assert(usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, true, &ready_polls));
	assert(!usbhost_return_to_loader(TYPEC_PARTNER_SOURCE, false, &ready_polls));
	assert(ready_polls == 0);
	bool data_sent = false;
	assert(!usbhost_data_attach_ready(&data_sent, 0, SMB5_APSD_SDP));
	assert(!usbhost_data_attach_ready(&data_sent, SMB5_APSD_DONE, SMB5_APSD_DCP));
	assert(usbhost_data_attach_ready(&data_sent, SMB5_APSD_DONE, SMB5_APSD_SDP));
	assert(!usbhost_data_attach_ready(&data_sent, SMB5_APSD_DONE, SMB5_APSD_SDP));
	data_sent = false;
	assert(usbhost_data_attach_ready(&data_sent, SMB5_APSD_DONE, SMB5_APSD_CDP));
	assert(typec_attachment(TYPEC_ATTACHED | TYPEC_LOCAL_SOURCE, TYPEC_SRC_RD_OPEN) == TYPEC_UNSTABLE);
	assert(typec_attachment(connected | TYPEC_VBUS_PRESENT, 0) == TYPEC_PARTNER_SOURCE);
	assert(typec_attachment(source, TYPEC_SRC_RD_OPEN) == TYPEC_PARTNER_SINK);
	assert(typec_attachment(source | TYPEC_CC2, TYPEC_SRC_RD_RA | (1u << 5)) == TYPEC_PARTNER_SINK);
	assert(typec_attachment(source | TYPEC_CC2 | TYPEC_WATER, TYPEC_SRC_RD_OPEN) == TYPEC_PARTNER_SINK);
	assert(typec_attachment(source | TYPEC_CC2 | TYPEC_VBUS_ERROR, TYPEC_SRC_RD_RA) == TYPEC_PARTNER_SINK);
	assert(typec_attachment(connected | TYPEC_CC2 | TYPEC_VBUS_PRESENT | TYPEC_WATER, 0) == TYPEC_PARTNER_SOURCE);
	assert(typec_attachment(connected | TYPEC_VBUS_PRESENT | TYPEC_VBUS_ERROR, 0) == TYPEC_PARTNER_SOURCE);
	assert(typec_attachment(connected | TYPEC_VBUS_ERROR, 0) == TYPEC_FAULT);
	assert(typec_attachment(source, 1) == TYPEC_ACCESSORY);
	assert(typec_attachment(source, 0x10) == TYPEC_ACCESSORY);
	assert(typec_attachment(TYPEC_WATER, 0) == TYPEC_FAULT);
	assert(typec_sink_vbus(typec_attachment(connected | TYPEC_VBUS_PRESENT | TYPEC_WATER, 0),
	    connected | TYPEC_VBUS_PRESENT | TYPEC_WATER, TYPEC_SNK_RP_STD));
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_STD) == 500u);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_1P5) == 1500u);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_3P0) == 3000u);
	assert(typec_sink_rp_ma(TYPEC_SNK_RP_SHORT) == 0u);
	assert(typec_sink_rp_ma(0) == 0u);
	assert(typec_sink_rp_ma(TYPEC_SNK_DAM_500) == 500u);
	assert(typec_sink_rp_ma(TYPEC_SNK_DAM_1500) == 1500u);
	assert(typec_sink_vbus(typec_attachment(0x28, 0), 0x28, TYPEC_SNK_DAM_500));
	assert(!typec_sink_vbus(typec_attachment(0x08, 0), 0x08, TYPEC_SNK_DAM_500));
	assert(!typec_sink_vbus(typec_attachment(0x28, 0), 0x28, 0));
	assert(typec_sink_vbus(typec_attachment(connected | TYPEC_VBUS_PRESENT, 0), connected | TYPEC_VBUS_PRESENT, TYPEC_SNK_RP_STD));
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
	ctx.boost_active = true;
	assert(!usbhost_otg_desired(&ctx));
	ctx.boost_active = false;
	ctx.typec_sm = 0;
	assert(!usbhost_otg_desired(&ctx));
	ctx.typec_sm = TYPEC_VSAFE0V;
	ctx.dcdc_rt_sts = DCDC_OTG_OC;
	assert(usbhost_otg_fault(ctx.dcdc_rt_sts));
	assert(!usbhost_otg_desired(&ctx));
	ctx.dcdc_rt_sts = DCDC_OTG_FAIL;
	assert(!usbhost_otg_desired(&ctx));
	ctx.dcdc_rt_sts = DCDC_OTG_OC_DIS_SW;
	assert(!usbhost_otg_desired(&ctx));
	ctx.dcdc_rt_sts = 0;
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
test_typec_link_debounce(void)
{
	struct typec_sample host = { .source = 0x28, .fsm = 0x20, .sm = 0xb9, .misc = 0xcb };
	struct typec_sample dip = host;
	dip.sm = 0x99;
	dip.misc &= (uint8_t)~TYPEC_DEBOUNCED;
	struct typec_sample lost = { .sm = 0xd9, .misc = 0xc2 };
	struct typec_sample sink = { .sink = 0x08, .fsm = 0x20, .sm = 0x19, .misc = 0x2b };
	struct typec_sample cc_wait = sink;
	cc_wait.misc &= (uint8_t)~TYPEC_DEBOUNCED;
	struct typec_link link = {0};

	assert(typec_port_attachment(host) == TYPEC_PARTNER_SINK);
	assert(typec_port_attachment(lost) == TYPEC_FAULT);
	assert(typec_source_hold_safe(dip));
	assert(!typec_source_hold_safe(lost));
	assert(typec_update_link(&link, host, TYPEC_PARTNER_SINK, false, 0) == TYPEC_LINK_STABLE);
	assert(typec_update_link(&link, dip, TYPEC_DETACHED, true, 1000) == TYPEC_LINK_HOLD);
	assert(typec_update_link(&link, host, TYPEC_PARTNER_SINK, false, 11000) == TYPEC_LINK_RECOVERED);
	assert(typec_update_link(&link, dip, TYPEC_DETACHED, true, 12000) == TYPEC_LINK_HOLD);
	assert(typec_update_link(&link, dip, TYPEC_DETACHED, true, 22000) == TYPEC_LINK_HOLD);
	assert(typec_update_link(&link, dip, TYPEC_DETACHED, true, 32000) == TYPEC_LINK_LOST);

	assert(typec_update_link(&link, host, TYPEC_PARTNER_SINK, false, 40000) == TYPEC_LINK_STABLE);
	assert(typec_update_link(&link, lost, TYPEC_DETACHED, false, 41000) == TYPEC_LINK_LOST);
	host.fsm = 0;
	assert(typec_port_attachment(host) == TYPEC_UNSTABLE);
	host.misc |= TYPEC_VBUS_ERROR;
	assert(typec_port_attachment(host) == TYPEC_FAULT);
	assert(!typec_source_hold_safe(host));
	host.misc = 0x42;
	assert(typec_source_hold_safe(host));
	host.misc |= TYPEC_WATER;
	assert(!typec_source_hold_safe(host));
	host.misc = 0x42 | TYPEC_VBUS_PRESENT;
	assert(!typec_source_hold_safe(host));

	assert(typec_port_attachment(sink) == TYPEC_PARTNER_SOURCE);
	assert(typec_port_attachment(cc_wait) == TYPEC_UNSTABLE);
	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, false, 50000) == TYPEC_LINK_STABLE);
	assert(typec_update_link(&link, cc_wait, TYPEC_DETACHED, true, 51000) == TYPEC_LINK_HOLD);
	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, false, 71000) == TYPEC_LINK_RECOVERED);
	sink.sink = 0x02;
	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, false, 72000) == TYPEC_LINK_STABLE);
	sink.misc &= (uint8_t)~TYPEC_CC2;
	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, true, 73000) == TYPEC_LINK_LOST);

	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, false, 80000) == TYPEC_LINK_STABLE);
	cc_wait.misc &= (uint8_t)~TYPEC_CC2;
	assert(typec_update_link(&link, cc_wait, TYPEC_DETACHED, true, 81000) == TYPEC_LINK_HOLD);
	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, false, 101001) == TYPEC_LINK_LOST);
	assert(typec_update_link(&link, sink, TYPEC_PARTNER_SOURCE, false, 110000) == TYPEC_LINK_STABLE);
	assert(typec_update_link(&link, cc_wait, TYPEC_DETACHED, true, 111000) == TYPEC_LINK_HOLD);
	assert(typec_update_link(&link, cc_wait, TYPEC_DETACHED, false, 112000) == TYPEC_LINK_LOST);

	sink.misc = 0x39;
	assert(typec_sink_rp_ma(sink.sink) == 3000u);
	assert(typec_sink_fault(sink.misc, sink.sink));
}

static void
test_typec_software_cc_debounce(void)
{
	struct typec_link candidate = {0};
	const uint8_t cc1 = TYPEC_DEBOUNCED | TYPEC_ATTACHED;
	const uint8_t cc2 = cc1 | TYPEC_CC2;

	assert(!typec_cc_debounced(&candidate, TYPEC_PARTNER_SOURCE, cc1, 1000));
	assert(!typec_cc_debounced(&candidate, TYPEC_PARTNER_SOURCE, cc1, 100999));
	assert(typec_cc_debounced(&candidate, TYPEC_PARTNER_SOURCE, cc1, 101000));
	assert(!typec_cc_debounced(&candidate, TYPEC_PARTNER_SOURCE, cc2, 101001));
	assert(!typec_cc_debounced(&candidate, TYPEC_PARTNER_SINK, cc2, 201001));
	assert(!typec_cc_debounced(&candidate, TYPEC_UNSTABLE, cc2, 301001));
	assert(!typec_cc_debounced(&candidate, TYPEC_PARTNER_SINK, cc2, 301002));
	assert(typec_cc_debounced(&candidate, TYPEC_PARTNER_SINK, cc2, 401002));
}

static void
test_sink_ready(void)
{
	const uint8_t sink = 0x02;

	assert(smb5_sink_ready(0x29, sink, 0, 0));
	assert(smb5_sink_ready(0x29, TYPEC_SNK_RP_STD, 0, 0));
	assert(smb5_sink_ready(0x29, TYPEC_SNK_RP_3P0, 0, 0));
	struct typec_sample sample = { .sink = TYPEC_SNK_RP_STD, .fsm = TYPEC_FSM_ATTACHED,
	    .misc = 0x29, .sm = 0x19 };
	assert(typec_sink_sample_ready(sample));
	sample.fsm = 0;
	assert(!typec_sink_sample_ready(sample));
	sample.fsm = TYPEC_FSM_ATTACHED;
	sample.sm |= TYPEC_VSAFE0V;
	assert(!typec_sink_sample_ready(sample));
	assert(smb5_sink_ready(0x2b, sink, 0, 0));
	assert(smb5_sink_ready(0xa9, sink, 0, 0));
	assert(smb5_sink_ready(0xab, sink, 0, 0));
	assert(!typec_sink_fault(0xa9, sink));
	assert(!typec_sink_fault(0xab, sink));
	assert(typec_sink_fault(0x39, sink));
	assert(!smb5_sink_ready(0x39, sink, 0, 0));
	assert(typec_sink_fault(0x3b, sink));
	assert(typec_sink_fault(0xbb, sink));
	assert(!smb5_sink_ready(0x3b, sink, 0, 0));
	assert(!smb5_sink_ready(0xbb, sink, 0, 0));
	assert(!smb5_sink_ready(0xa9, sink, 0, DCDC_OTG_ENABLE));
	assert(!smb5_sink_ready(0x6b, sink, TYPEC_SRC_RD_OPEN, 0));
	assert(!smb5_sink_ready(0xeb, sink, TYPEC_SRC_RD_OPEN, 0));
	assert(!smb5_sink_ready(0x23, sink, 0, 0));
	assert(typec_sink_fault(0xa1, sink));
	assert(typec_sink_fault(0xa8, sink));
	assert(typec_sink_fault(0x89, sink));
	assert(typec_sink_fault(0x80, 0));
	assert(!smb5_sink_ready(0xa1, sink, 0, 0));
	assert(!smb5_sink_ready(0xa8, sink, 0, 0));
	assert(!smb5_sink_ready(0x89, sink, 0, 0));
	assert(!smb5_sink_ready(0xa9, 0, 0, 0));
	assert(!smb5_sink_ready(0xa9, TYPEC_SNK_RP_SHORT, 0, 0));
	assert(!smb5_sink_ready(0xa9, TYPEC_SNK_DAM_3000, 0, 0));
	assert(!smb5_sink_ready(0xa9, TYPEC_SNK_DAM_3000 | sink, 0, 0));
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

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_CDP, TYPEC_SNK_RP_3P0, 0, jeita_on, 25);
	assert(p.permit_write && p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 2000u && p.fcc_ma == 2000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_QC2, TYPEC_SNK_RP_STD, 0, jeita_on, 10);
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 2000u && p.fcc_ma == 2000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_QC3, TYPEC_SNK_RP_STD, 0, jeita_on, 40);
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
	    p.icl_ma == 2000u && p.fcc_ma == 2000u);

	p = usbhost_fastcharge_plan(0, SMB5_APSD_DCP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(!p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_FLOAT, TYPEC_SNK_RP_1P5, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_FLOAT, TYPEC_SNK_RP_3P0, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 3000u && p.fcc_ma == 3000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_FLOAT, TYPEC_SNK_RP_3P0, 0, jeita_on, 42);
	assert(p.permit_write && p.icl_ma == 2000u && p.fcc_ma == 2000u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_OCP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = usbhost_fastcharge_plan(SMB5_APSD_DONE, SMB5_APSD_FLOAT, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1000u && p.fcc_ma == 1000u);

	p = usbhost_fastcharge_plan(0, SMB5_APSD_OCP, TYPEC_SNK_RP_STD, 0, jeita_on, 25);
	assert(!p.permit_write && p.icl_ma == 500u);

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
	assert(p.permit_write && !p.hvdcp_enable && p.voltage_mv == 5000u &&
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
	uint8_t typec_mode;
	uint8_t fail_reg;
	struct smb5_write_log log[16];
	unsigned count;
};

static bool
mock_smb5_write(void *context, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	struct smb5_mock *m = context;
	assert(m->count < sizeof(m->log) / sizeof(m->log[0]));
	m->log[m->count++] = (struct smb5_write_log){ .target = target, .reg = reg, .value = value };
	if (m->fail_reg && reg == m->fail_reg) {
		return false;
	}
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
	} else if (target == SMB5_TARGET_TYPEC) {
		assert(reg == TYPEC_MODE_CFG);
		m->typec_mode = value;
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
	assert(r.writable && r.plan.permit_write && r.changed && r.ok && r.writes == 3 && m.count == 3);
	assert(m.regs.allow == SMB5_ADAPTER_ALLOW_5V && (m.regs.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(m.log[0].target == SMB5_TARGET_USBIN && m.log[0].reg == SMB5_REG_USBIN_ADAPTER_ALLOW &&
	    m.log[0].value == SMB5_ADAPTER_ALLOW_5V);
	assert(m.log[1].target == SMB5_TARGET_USBIN && m.log[1].reg == SMB5_REG_USBIN_ICL_CFG &&
	    m.log[1].value == 40u);
	assert(m.log[2].target == SMB5_TARGET_CHGR && m.log[2].reg == SMB5_REG_CHGR_FCC_CFG &&
	    m.log[2].value == 40u);

	m.count = 0;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 25, mock_smb5_write, &m);
	assert(r.writable && r.plan.permit_write && !r.changed && r.writes == 0 && m.count == 0);

	m.regs.temp_status = SMB5_TEMP_SOFT_HOT;
	r = smb5_apply_fastcharge(&ee0, &m.regs, 35, mock_smb5_write, &m);
	assert(r.changed && r.ok && r.writes == 2 && m.count == 2);
	assert(m.log[0].reg == SMB5_REG_USBIN_ICL_CFG && m.log[0].value == 20u);
	assert(m.log[1].reg == SMB5_REG_CHGR_FCC_CFG && m.log[1].value == 20u);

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
	assert(r.changed && r.ok && r.writes == 2 && m.count == 2);
	assert(m.regs.allow == SMB5_ADAPTER_ALLOW_5V && (m.regs.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(m.regs.icl == 40u && m.regs.fcc == 40u);

	m.count = 0;
	assert(smb5_reset_fastcharge(&ee0, m.regs.options, mock_smb5_write, &m));
	assert(m.count == 3);
	assert(m.regs.options == 0x18u && m.regs.allow == SMB5_ADAPTER_ALLOW_5V && m.regs.icl == 10u);
}

static void
test_qc_fixed_plan(void)
{
	struct smb5_regs regs = {
		.apsd_status = SMB5_APSD_DONE | SMB5_APSD_QC_AUTH_DONE,
		.apsd_result = SMB5_APSD_DCP | SMB5_APSD_QC3,
		.jeita_cfg = SMB5_JEITA_REQUIRED,
	};
	assert(smb5_qc_eligible(regs.apsd_status, regs.apsd_result));
	assert(smb5_type_doubtful(0x01, SMB5_APSD_OCP) && smb5_type_doubtful(0x21, SMB5_APSD_FLOAT));
	assert(!smb5_type_doubtful(0x00, SMB5_APSD_OCP) && !smb5_type_doubtful(0x01, SMB5_APSD_SDP));
	assert(!smb5_type_doubtful(0x01, SMB5_APSD_DCP) && !smb5_type_doubtful(0x01, SMB5_APSD_OCP | SMB5_APSD_QC3));
	assert(smb5_qc_ready(0x10, 0x08, 1, 0, 0, SMB5_JEITA_REQUIRED));
	assert(smb5_qc_ready(0x11, 0x08, 1, 0, 0, SMB5_JEITA_REQUIRED));
	assert(!smb5_qc_ready(0x15, 0x08, 1, 0, 0, SMB5_JEITA_REQUIRED));
	assert(!smb5_qc_ready(0x11, 0x0a, 1, 0, 0, SMB5_JEITA_REQUIRED));
	assert(!smb5_qc_eligible(regs.apsd_status, SMB5_APSD_SDP | SMB5_APSD_QC3));
	assert(smb5_qc_voltage_held(SMB5_QC_STATUS_CONT, 8300));
	assert(smb5_qc_voltage_held(SMB5_QC_STATUS_9V, 8100));
	assert(!smb5_qc_voltage_held(SMB5_QC_STATUS_CONT, 5000));
	assert(!smb5_qc_voltage_held(SMB5_QC_STATUS_CONT, 9800));
	assert(!smb5_qc_voltage_held(SMB5_QC_STATUS_5V, 8300));
	assert(!smb5_qc_voltage_held(SMB5_QC_STATUS_CONT | SMB5_QC_STATUS_12V, 9000));
	struct smb5_qc_retry retry = { 0 };
	assert(smb5_qc_may_try(&retry, 0));
	smb5_qc_retry_later(&retry, 0, false);
	assert(retry.failures == 0 && !smb5_qc_may_try(&retry, SMB5_QC_RETRY_US - 1) && smb5_qc_may_try(&retry, SMB5_QC_RETRY_US));
	for (unsigned i = 1; i <= SMB5_QC_ATTEMPTS; i++) {
		smb5_qc_retry_later(&retry, 0, true);
		assert(retry.next_us == SMB5_QC_RETRY_US * i);
	}
	assert(!smb5_qc_may_try(&retry, UINT64_MAX));
	assert(!smb5_qc_voltage_confirmed(SMB5_QC_STATUS_5V, 0));
	assert(!smb5_qc_voltage_confirmed(SMB5_QC_STATUS_9V, 0));
	assert(!smb5_qc_voltage_confirmed(SMB5_QC_STATUS_9V, 5000));
	assert(smb5_qc_voltage_confirmed(SMB5_QC_STATUS_9V, 9000));
	assert(!smb5_qc_voltage_confirmed(SMB5_QC_STATUS_12V, 9000));
	assert(!smb5_qc_voltage_confirmed(SMB5_QC_STATUS_CONT, 5000));
	assert(smb5_qc_voltage_confirmed(SMB5_QC_STATUS_CONT, 9000));

	struct usbhost_fastcharge_plan plan = smb5_qc_fixed_plan(&regs, 25, true);
	assert(plan.permit_write && plan.hvdcp_enable && plan.voltage_mv == 9000u &&
	    plan.icl_ma == 2000u && plan.fcc_ma == 3000u);
	plan = smb5_qc_fixed_plan(&regs, 25, false);
	assert(plan.permit_write && !plan.hvdcp_enable && plan.voltage_mv == 5000u &&
	    plan.icl_ma == 2000u && plan.fcc_ma == 2000u);
	plan = smb5_qc_fixed_plan(&regs, 42, true);
	assert(plan.permit_write && !plan.hvdcp_enable && plan.voltage_mv == 5000u);
	regs.apsd_status = SMB5_APSD_DONE;
	plan = smb5_qc_fixed_plan(&regs, 25, true);
	assert(plan.permit_write && !plan.hvdcp_enable && plan.voltage_mv == 5000u);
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

	struct pd_model nabu_pd = pending_frame(0x41a1);
	put_pdo(&nabu_pd, 0, (100u << 10) | 300u);
	put_pdo(&nabu_pd, 1, (180u << 10) | 300u);
	put_pdo(&nabu_pd, 2, (300u << 10) | 300u);
	put_pdo(&nabu_pd, 3, (400u << 10) | 325u);
	assert(pd_peek(model_read, &nabu_pd, &frame) == PD_FRAME);
	assert(pd_parse_source_caps(&frame, pdos, PD_MAX_OBJECTS) == 4u);
	struct pd_pps_apdo apdos[PD_MAX_OBJECTS];
	assert(pd_parse_pps_apdos(&frame, apdos, PD_MAX_OBJECTS) == 0u);
	assert(pd_select_best_fixed_pdo(pdos, 4u, PD_SINK_MAX_MV, PD_SINK_MAX_MA, &best));
	assert(best.object_pos == 2u && best.voltage_mv == 9000u && best.current_ma == 3000u);
	unsigned req_ma = best.current_ma > SMB5_PD_9V_ICL_MAX_MA ? SMB5_PD_9V_ICL_MAX_MA : best.current_ma;
	assert(pd_build_request(&req, 0, PD_REV_3_0, best.object_pos, req_ma, req_ma));
	rdo = req.bytes[2] | ((uint32_t)req.bytes[3] << 8) |
	    ((uint32_t)req.bytes[4] << 16) | ((uint32_t)req.bytes[5] << 24);
	assert(((rdo >> 28) & 7u) == 2u && ((rdo >> 10) & 0x3ffu) == 220u && (rdo & 0x3ffu) == 220u);

	const uint8_t jeita_on = 0x1bu;
	struct usbhost_fastcharge_plan p = smb5_pd_fixed_plan(9000u, 3000u, 0, jeita_on, 25);
	assert(p.permit_write && !p.hvdcp_enable && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V_TO_9V &&
	    p.voltage_mv == 9000u && p.icl_ma == 2200u && p.fcc_ma == 3000u);

	p = smb5_pd_fixed_plan(9000u, 500u, 0, jeita_on, 25);
	assert(p.icl_ma == 500u && p.fcc_ma == 1000u);

	p = smb5_pd_fixed_plan(9000u, 2000u, 0, jeita_on, 25);
	assert(p.permit_write && p.voltage_mv == 9000u && p.icl_ma == 2000u && p.fcc_ma == 3000u);

	p = smb5_pd_fixed_plan(9000u, 1670u, 0, jeita_on, 25);
	assert(p.permit_write && p.voltage_mv == 9000u && p.icl_ma == 1650u && p.fcc_ma == 3000u);

	p = smb5_pd_fixed_plan(9000u, 2200u, 0, jeita_on, 41);
	assert(p.permit_write && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 2000u && p.fcc_ma == 2000u);

	p = smb5_pd_fixed_plan(9000u, 2200u, 0, jeita_on, 44);
	assert(p.permit_write && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1500u && p.fcc_ma == 1500u);

	p = smb5_pd_fixed_plan(9000u, 2200u, 0, jeita_on, 46);
	assert(p.permit_write && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 500u && p.fcc_ma == 500u);

	p = smb5_pd_fixed_plan(9000u, 2200u, SMB5_TEMP_SOFT_HOT, jeita_on, 35);
	assert(p.permit_write && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 1000u && p.fcc_ma == 1000u);

	p = smb5_pd_fixed_plan(9000u, 2200u, 0, 0, 25);
	assert(!p.permit_write && p.voltage_mv == 5000u && p.icl_ma == 500u);

	p = smb5_pd_fixed_plan(9000u, 2200u, 0, jeita_on, SMB5_TEMP_UNKNOWN);
	assert(!p.permit_write && p.voltage_mv == 5000u && p.icl_ma == 500u);

	p = smb5_pd_fixed_plan(5000u, 3000u, 0, jeita_on, 25);
	assert(p.permit_write && p.adapter_allow == SMB5_ADAPTER_ALLOW_5V &&
	    p.voltage_mv == 5000u && p.icl_ma == 3000u && p.fcc_ma == 3000u);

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
	struct smb5_mock m = {
		.regs = {
			.allow = 0x00u,
			.options = 0x1cu,
			.icl = 60u,
			.fcc = 30u,
			.temp_status = 0x00u,
			.jeita_cfg = jeita_on,
		},
	};
	m.fail_reg = SMB5_REG_USBIN_ICL_CFG;
	assert(!smb5_prepare_pd_9v(&ee0, m.regs.options, mock_smb5_write, &m));
	assert(m.count == 2u && m.regs.allow == SMB5_ADAPTER_ALLOW_5V && m.regs.icl == 60u);
	m.fail_reg = 0;
	m.count = 0;
	assert(smb5_prepare_pd_9v(&ee0, m.regs.options, mock_smb5_write, &m));
	assert(m.count == 3u && m.regs.allow == SMB5_ADAPTER_ALLOW_5V_TO_9V &&
	    (m.regs.options & SMB5_USBIN_HVDCP_ENABLE) == 0 && m.regs.icl == 10u);
	assert(m.log[1].reg == SMB5_REG_USBIN_ICL_CFG && m.log[1].value == 10u);
	assert(m.log[2].reg == SMB5_REG_USBIN_ADAPTER_ALLOW);
	m.count = 0;
	struct smb5_apply_result r = smb5_apply_pd_fastcharge(&ee0, &m.regs, 9000u, 2200u, 25,
	    mock_smb5_write, &m);
	assert(r.writable && r.plan.permit_write && r.changed && r.ok && r.writes == 2u);
	assert(m.regs.allow == SMB5_ADAPTER_ALLOW_5V_TO_9V && m.regs.icl == 44u && m.regs.fcc == 60u);
	m.count = 0;
	r = smb5_apply_pd_fastcharge(&ee0, &m.regs, 9000u, 2200u, 25, mock_smb5_write, &m);
	assert(!r.changed && r.writes == 0u && m.count == 0u);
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

	m.count = 0;
	m.otg_cmd = DCDC_OTG_ENABLE;
	ctx.otg_cmd = m.otg_cmd;
	ctx.boost_active = true;
	ctx.attachment = TYPEC_PARTNER_SINK;
	ctx.typec_misc = dfp_misc;
	ctx.typec_sm = TYPEC_VSAFE5V;
	ctx.dcdc_rt_sts = DCDC_OTG_OC;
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

static void
test_typec_drp_and_otg_limit(void)
{
	assert(usbhost_otg_limit_ma(0u) == 500u);
	assert(usbhost_otg_limit_ma(1u) == 1000u);
	assert(usbhost_otg_limit_ma(3u) == 2000u);
	assert(usbhost_otg_limit_ma(0xf5u) == 3000u);
	assert(usbhost_otg_limit_ma(0xf7u) == 0u);
	for (unsigned reg = 0; reg <= 255u; reg++) {
		uint8_t next = usbhost_otg_limit_config((uint8_t)reg);
		assert((next & ~DCDC_OTG_LIMIT_MASK) == (reg & ~DCDC_OTG_LIMIT_MASK));
		assert(usbhost_otg_limit_ma(next) == 3000u);
	}
	assert(DCDC_OTG_OC_DIS_SW == 2u && DCDC_OTG_OC == 4u);
	assert(usbhost_otg_ramp_ready(TYPEC_PARTNER_SINK, 0, TYPEC_VSAFE5V, true, 0));
	assert(!usbhost_otg_ramp_ready(TYPEC_PARTNER_SINK, 0, 0, true, 0));
	assert(!usbhost_otg_ramp_ready(TYPEC_PARTNER_SINK, 0, TYPEC_VSAFE5V, false, 0));
	assert(!usbhost_otg_ramp_ready(TYPEC_PARTNER_SINK, 0, TYPEC_VSAFE5V, true, DCDC_OTG_FAIL));
	assert(!usbhost_otg_ramp_ready(TYPEC_PARTNER_SINK, TYPEC_VBUS_PRESENT, TYPEC_VSAFE0V, true, 0));
	assert(!usbhost_otg_ramp_ready(TYPEC_PARTNER_SINK, TYPEC_VBUS_ERROR, TYPEC_VSAFE5V, true, 0));
	assert(!usbhost_otg_ramp_ready(TYPEC_PARTNER_SOURCE, TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V, true, 0));

	assert(!usbhost_typec_needs_drp(0x00u));
	assert(!usbhost_typec_needs_drp(0x80u));
	assert(usbhost_typec_needs_drp(TYPEC_ROLE_SINK));
	assert(usbhost_typec_needs_drp(TYPEC_ROLE_SOURCE));
	assert(usbhost_typec_needs_drp(TYPEC_ROLE_DISABLED));

	struct smb5_mock m = { .typec_mode = 0x40u | TYPEC_ROLE_SINK };
	uint8_t next = 0;
	assert(!smb5_ensure_typec_drp(m.typec_mode, false, mock_smb5_write, &m, &next));
	assert(m.count == 0 && next == (0x40u | TYPEC_ROLE_SINK));

	assert(smb5_ensure_typec_drp(m.typec_mode, true, mock_smb5_write, &m, &next));
	assert(m.count == 1 && next == 0x40u && m.typec_mode == 0x40u);

	m.count = 0;
	assert(smb5_ensure_typec_drp(0x40u, true, mock_smb5_write, &m, &next));
	assert(m.count == 0 && next == 0x40u);
}

struct prim_gcc_mock {
	uint32_t bcr;
	uint32_t gdscr;
	uint32_t cfg_rcgr;
	uint32_t cmd_rcgr;
	uint32_t m_reg, n_reg, d_reg;
	uint32_t cbcr[8];
	unsigned pwr_polls;
};

static uint32_t
prim_cbcr_idx(uint32_t off)
{
	switch (off) {
	case GCC_CFG_NOC_USB3_PRIM_AXI_CBCR: return 0;
	case GCC_AGGRE_USB3_PRIM_AXI_CBCR:   return 1;
	case GCC_USB30_PRIM_MASTER_CBCR:     return 2;
	case GCC_USB30_PRIM_SLEEP_CBCR:      return 3;
	case GCC_USB30_PRIM_MOCK_UTMI_CBCR:  return 4;
	case GCC_USB3_PRIM_PHY_AUX_CBCR:     return 5;
	case GCC_USB3_PRIM_PHY_COM_AUX_CBCR: return 6;
	default:                             return 7;
	}
}

static uint32_t
mock_prim_gcc_read(void *ctx, uint32_t off)
{
	struct prim_gcc_mock *g = ctx;
	if (off == GCC_USB30_PRIM_BCR) return g->bcr;
	if (off == GCC_USB30_PRIM_MASTER_CFG_RCGR) return g->cfg_rcgr;
	if (off == GCC_USB30_PRIM_MASTER_CMD_RCGR) return g->cmd_rcgr;
	if (off == GCC_USB30_PRIM_GDSCR) {
		if ((g->gdscr & GCC_GDSCR_SW_COLLAPSE) == 0 && ++g->pwr_polls >= 2u) {
			g->gdscr |= GCC_GDSCR_PWR_ON;
		}
		return g->gdscr;
	}
	return g->cbcr[prim_cbcr_idx(off)];
}

static void
mock_prim_gcc_write(void *ctx, uint32_t off, uint32_t val)
{
	struct prim_gcc_mock *g = ctx;
	if (off == GCC_USB30_PRIM_BCR) { g->bcr = val; return; }
	if (off == GCC_USB30_PRIM_MASTER_CFG_RCGR) { g->cfg_rcgr = val; return; }
	if (off == GCC_USB30_PRIM_MASTER_M) { g->m_reg = val; return; }
	if (off == GCC_USB30_PRIM_MASTER_N) { g->n_reg = val; return; }
	if (off == GCC_USB30_PRIM_MASTER_D) { g->d_reg = val; return; }
	if (off == GCC_USB30_PRIM_MASTER_CMD_RCGR) { g->cmd_rcgr = val & ~GCC_RCGR_CMD_UPDATE; return; }
	if (off == GCC_USB30_PRIM_GDSCR) { g->gdscr = val; return; }
	uint32_t idx = prim_cbcr_idx(off);
	if ((val & GCC_CBCR_CLK_ENABLE) != 0) {
		val &= ~GCC_CBCR_CLK_OFF;
	}
	g->cbcr[idx] = val;
}

struct femto_phy_mock {
	uint32_t regs[0x100 / 4];
	bool saw_por_hi, saw_por_lo;
};

static uint32_t
mock_femto_read(void *ctx, uint32_t off)
{
	struct femto_phy_mock *p = ctx;
	assert((off & 3u) == 0 && off < sizeof(p->regs));
	return p->regs[off / 4u];
}

static void
mock_femto_write(void *ctx, uint32_t off, uint32_t val)
{
	struct femto_phy_mock *p = ctx;
	assert((off & 3u) == 0 && off < sizeof(p->regs));
	if (off == SNPS_HSPHY_UTMI_CTRL5) {
		if ((val & SNPS_HSPHY_POR) != 0) p->saw_por_hi = true;
		else if (p->saw_por_hi) p->saw_por_lo = true;
	}
	if (off == SNPS_HSPHY_PARAM_OVRD1 || off == SNPS_HSPHY_PARAM_OVRD2 ||
	    off == SNPS_HSPHY_RTUNE_SEL) {
		assert((p->regs[SNPS_HSPHY_UTMI_CTRL5 / 4u] & SNPS_HSPHY_POR) != 0);
	}
	p->regs[off / 4u] = val;
}

static void
mock_femto_delay(unsigned ms)
{
	assert(ms == 1u || ms == 2u);
}

static unsigned clock_steps;
static uint32_t clock_cfg;

static uint32_t
mock_clock_read(void *ctx, uint32_t off)
{
	(void)ctx;
	assert(off == QSCRATCH_GENERAL_CFG);
	return clock_cfg;
}

static void
mock_clock_write(void *ctx, uint32_t off, uint32_t value)
{
	(void)ctx;
	assert(off == QSCRATCH_GENERAL_CFG);
	assert(clock_steps == 0u || clock_steps == 2u || clock_steps == 4u);
	uint32_t expected = 0x80000000u;
	if (clock_steps != 4u) expected |= QSCRATCH_PIPE_UTMI_CLK_DIS;
	if (clock_steps != 0u) expected |= QSCRATCH_PIPE_UTMI_CLK_SEL | QSCRATCH_PIPE3_PHYSTATUS_SW;
	assert(value == expected);
	clock_cfg = value;
	clock_steps++;
}

static void
mock_clock_delay(unsigned ms)
{
	assert(ms == 1u && (clock_steps == 1u || clock_steps == 3u));
	clock_steps++;
}

static void
test_prim_gcc_phy0_and_device_mode(void)
{
	clock_steps = 0;
	clock_cfg = 0x80000000u;
	struct dwc3_mmio clock_io = { .read32 = mock_clock_read, .write32 = mock_clock_write };
	dwc3_qcom_select_utmi_clk(&clock_io, mock_clock_delay);
	assert(clock_steps == 5u && clock_cfg == 0x80000009u);

	struct prim_gcc_mock gm = {
		.bcr = GCC_BCR_BLK_ARES,
		.gdscr = GCC_GDSCR_SW_COLLAPSE,
		.cfg_rcgr = 0x00100000u,
	};
	for (unsigned i = 0; i < 8; i++) gm.cbcr[i] = GCC_CBCR_CLK_OFF;
	struct dwc3_mmio gcc_io = { .read32 = mock_prim_gcc_read, .write32 = mock_prim_gcc_write, .ctx = &gm };

	assert(gcc_usb30_prim_enable(&gcc_io, 16u));
	assert(gm.bcr == 0 && gm.cfg_rcgr == GCC_USB30_PRIM_MASTER_CFG_200MHZ);
	assert(gcc_usb30_prim_powered(&gcc_io, NULL, NULL));

	const struct {
		uint32_t fuse, initial_rtune, expected_rtune;
	} calibration_cases[] = {
		{ 0x00010000u, 0x80u, 0x81u },
		{ 0x00200000u, 0x81u, 0x80u },
		{ 0x01000000u, 0x81u, 0x80u },
		{ UINT32_MAX, 0x80u, 0x80u },
		{ UINT32_MAX, 0x81u, 0x81u },
	};
	for (size_t i = 0; i < sizeof(calibration_cases) / sizeof(calibration_cases[0]); i++) {
		struct femto_phy_mock pm = {0};
		pm.regs[SNPS_HSPHY_CTRL_COMMON0 / 4u] = SNPS_HSPHY_SIDDQ;
		pm.regs[SNPS_HSPHY_RTUNE_SEL / 4u] = calibration_cases[i].initial_rtune;
		struct dwc3_mmio phy_io = { .read32 = mock_femto_read, .write32 = mock_femto_write, .ctx = &pm };
		assert(snps_femto_hsphy_init_ovrd(&phy_io, 0x04u, 0x2cu, calibration_cases[i].fuse,
		    mock_femto_delay));
		assert(pm.saw_por_hi && pm.saw_por_lo);
		assert(pm.regs[SNPS_HSPHY_PARAM_OVRD1 / 4u] == 0x04u);
		assert(pm.regs[SNPS_HSPHY_PARAM_OVRD2 / 4u] == 0x2cu);
		assert(pm.regs[SNPS_HSPHY_RTUNE_SEL / 4u] == calibration_cases[i].expected_rtune);
		assert((pm.regs[SNPS_HSPHY_CTRL_COMMON0 / 4u] & SNPS_HSPHY_SIDDQ) == 0);
		assert((pm.regs[SNPS_HSPHY_REFCLK_CTRL / 4u] & SNPS_HSPHY_REFCLK_MASK) == SNPS_HSPHY_CLKCORE);
		assert((pm.regs[SNPS_HSPHY_CTRL2 / 4u] & SNPS_HSPHY_USB2_SUSPEND_N_SEL) == 0u);
		assert(pm.regs[SNPS_HSPHY_CFG0 / 4u] == 0u);
	}

	struct dwc3_mock dm = { .gctl = (DWC3_GCTL_PRTCAP_HOST << DWC3_GCTL_PRTCAPDIR_SHIFT) };
	struct dwc3_mmio dwc_io = { .read32 = mock_dwc3_read, .write32 = mock_dwc3_write, .ctx = &dm };
	assert(dwc3_set_device_mode(&dwc_io));
	assert(dwc3_gctl_prtcap(dm.gctl) == DWC3_GCTL_PRTCAP_DEVICE);

	uint32_t guctl1 = 0x01010000u;
	assert(dwc31_hs_host_guctl1(guctl1, 0x3136302au) == guctl1);
	assert(dwc31_hs_host_guctl1(guctl1, 0x3137302au) == 0x01210000u);
	assert(dwc31_hs_host_guctl1(guctl1, 0x3139302au) == 0x01210000u);
	assert(dwc31_hs_host_guctl1(guctl1, 0u) == guctl1);
	assert(dwc31_hs_host_guctl1(guctl1, UINT32_MAX) == guctl1);
	assert(dwc31_hs_host_guctl1(0x01210000u, 0x3139302au) == 0x01210000u);
	assert(dwc31_usb20_retry_quirk(0x33313130u, DWC31_REVISION_170A, DWC31_VER_TYPE_GA));
	assert(!dwc31_usb20_retry_quirk(0x55333130u, DWC31_REVISION_170A, DWC31_VER_TYPE_GA));
	assert(!dwc31_usb20_retry_quirk(0x33313130u, 0x3139302au, DWC31_VER_TYPE_GA));
	assert(!dwc31_usb20_retry_quirk(0x33313130u, DWC31_REVISION_170A, 0x65613036u));
	assert(!dwc31_usb20_retry_quirk(0x33313130u, DWC31_REVISION_170A, UINT32_MAX));
	assert(DWC31_GUCTL3_USB20_RETRY_DISABLE == 0x10000u);

	uint64_t since = 0;
	uint32_t connected = XHCI_PORTSC_CCS | XHCI_PORTSC_PP;
	assert(!xhci_root_port_debounced(connected | XHCI_PORTSC_CSC, 1000u, &since));
	assert(!xhci_root_port_debounced(connected, 2000u, &since));
	assert(!xhci_root_port_debounced(connected, 101999u, &since));
	assert(xhci_root_port_debounced(connected, 102000u, &since));
	assert(!xhci_root_port_debounced(connected | XHCI_PORTSC_CSC, 102001u, &since));
	assert(!xhci_root_port_debounced(connected, 103000u, &since));
	assert(!xhci_root_port_debounced(XHCI_PORTSC_PP, 203000u, &since));
	assert(!xhci_root_port_debounced(connected, 204000u, &since));
	assert(!xhci_root_port_debounced(connected | XHCI_PORTSC_OCA, 304000u, &since));
}

static void
test_xhci_hub_routing_and_composite(void)
{
	/* Multi-tier xHCI Route String + TT routing for FS/LS device behind HS Hub. */
	uint32_t r1 = xhci_route_append(0u, 0u, 3u);
	uint32_t r2 = xhci_route_append(r1, 1u, 2u);
	assert(r1 == 0x00003u && r2 == 0x00023u);
	assert(xhci_route_append(0u, 0u, 20u) == 0x0000fu);

	assert(usb_hub_port_speed(USB_HUB_STAT_LOW_SPEED) == XHCI_SPEED_LOW);
	assert(usb_hub_port_speed(USB_HUB_STAT_HIGH_SPEED) == XHCI_SPEED_HIGH);
	assert(usb_hub_port_speed(USB_HUB_STAT_CONNECTION | USB_HUB_STAT_ENABLE) == XHCI_SPEED_FULL);

	uint8_t ctx64[33u * 64u];
	struct xhci_dev_route fs_behind_hs = {
		.root_port = 1u,
		.speed = XHCI_SPEED_FULL,
		.route_str = r1,
		.tt_hub_slot = 2u,
		.tt_port = 3u,
	};
	xhci_build_address_input_ctx_route(ctx64, true, &fs_behind_hs, 8u, 0x80200000ull);
	const uint32_t *slot = (const uint32_t *)(const void *)(ctx64 + 64u);
	assert((slot[0] & 0xfffffu) == 0x3u);
	assert(((slot[0] >> 20) & 0xfu) == XHCI_SPEED_FULL);
	assert(((slot[1] >> 16) & 0xffu) == 1u);
	assert((slot[2] & 0xffu) == 2u && ((slot[2] >> 8) & 0xffu) == 3u);

	/* Configure Hub Slot + Interrupt IN endpoint. */
	struct xhci_dev_route hub_route = {
		.root_port = 1u,
		.speed = XHCI_SPEED_HIGH,
		.is_hub = true,
		.num_ports = 4u,
		.ttt = 2u,
		.mtt = true,
	};
	struct xhci_ep_cfg hub_ep = {
		.ep_addr = 0x81u,
		.ep_type = XHCI_EP_TYPE_INT_IN,
		.max_packet_size = 1u,
		.bInterval = 12u,
		.ring_phys = 0x80201000ull,
	};
	assert(xhci_build_configure_eps_ctx(ctx64, true, &hub_route, &hub_ep, 1u));
	assert((slot[0] & (1u << 26)) != 0 && (slot[0] & (1u << 25)) != 0);
	assert(((slot[1] >> 24) & 0xffu) == 4u);
	assert(((slot[2] >> 16) & 0x3u) == 2u);

	/* Configure Bulk IN + Bulk OUT pair for Mass Storage. */
	struct xhci_dev_route msc_route = { .root_port = 1u, .speed = XHCI_SPEED_HIGH };
	struct xhci_ep_cfg msc_eps[2] = {
		{ .ep_addr = 0x81u, .ep_type = XHCI_EP_TYPE_BULK_IN, .max_packet_size = 512u, .ring_phys = 0x80300000ull },
		{ .ep_addr = 0x02u, .ep_type = XHCI_EP_TYPE_BULK_OUT, .max_packet_size = 512u, .ring_phys = 0x80300400ull },
	};
	assert(xhci_build_configure_eps_ctx(ctx64, true, &msc_route, msc_eps, 2u));
	const uint32_t *icc = (const uint32_t *)(const void *)ctx64;
	assert(icc[1] == ((1u << 0) | (1u << 3) | (1u << 4)));
	assert(((slot[0] >> 27) & 0x1fu) == 4u);
	const uint32_t *ep_in = (const uint32_t *)(const void *)(ctx64 + 4u * 64u);
	const uint32_t *ep_out = (const uint32_t *)(const void *)(ctx64 + 5u * 64u);
	assert(((ep_in[1] >> 3) & 7u) == XHCI_EP_TYPE_BULK_IN && (ep_in[1] >> 16) == 512u);
	assert(((ep_out[1] >> 3) & 7u) == XHCI_EP_TYPE_BULK_OUT && (ep_out[1] >> 16) == 512u);

	/* Recovery TRBs. */
	struct xhci_trb re = xhci_trb_reset_ep(3u, 5u, false);
	assert(xhci_trb_type(&re) == XHCI_TRB_TYPE_RESET_EP && xhci_trb_slot_id(&re) == 3u && xhci_trb_ep_id(&re) == 5u);
	struct xhci_trb dq = xhci_trb_set_tr_deq(3u, 5u, 0x80300040ull, 1u);
	assert(xhci_trb_type(&dq) == XHCI_TRB_TYPE_SET_TR_DEQ && dq.param == 0x80300041ull);
	struct xhci_trb ds = xhci_trb_disable_slot(4u);
	assert(xhci_trb_type(&ds) == XHCI_TRB_TYPE_DISABLE_SLOT && xhci_trb_slot_id(&ds) == 4u);

	/* UTF-16LE String Descriptor decode. */
	static const uint8_t str_desc[] = { 16, USB_DESC_STRING, 'U', 0, 'S', 0, 'B', 0, ' ', 0, 'H', 0, 'u', 0, 'b', 0 };
	char s_out[32];
	assert(usb_decode_string_desc(str_desc, sizeof(str_desc), s_out, sizeof(s_out)) == 7u);
	assert(strcmp(s_out, "USB Hub") == 0);

	/* Composite wireless dongle config (Interface 0 = Boot Kbd, Interface 1 = Boot Mouse). */
	static const uint8_t combo_cfg[] = {
		9, USB_DESC_CONFIGURATION, 59, 0, 2, 1, 0, 0xa0, 50,
		9, USB_DESC_INTERFACE, 0, 0, 1, USB_CLASS_HID, USB_HID_SUBCLASS_BOOT, USB_HID_PROTO_KEYBOARD, 0,
		9, USB_DESC_HID, 0x11, 0x01, 0, 1, 0x22, 63, 0,
		7, USB_DESC_ENDPOINT, 0x81, 0x03, 8, 0, 8,
		9, USB_DESC_INTERFACE, 1, 0, 1, USB_CLASS_HID, USB_HID_SUBCLASS_BOOT, USB_HID_PROTO_MOUSE, 0,
		9, USB_DESC_HID, 0x11, 0x01, 0, 1, 0x22, 52, 0,
		7, USB_DESC_ENDPOINT, 0x82, 0x03, 8, 0, 4,
	};
	struct usb_parsed_config pc = usb_parse_config(combo_cfg, sizeof(combo_cfg));
	assert(pc.kbd.found && pc.kbd.ep_addr == 0x81u && pc.kbd.is_boot_kbd);
	assert(pc.mouse.found && pc.mouse.ep_addr == 0x82u && pc.mouse.is_boot_mouse);
	assert(!pc.msc.found && !pc.hub.found);

	/* Boot Mouse 4-byte packet + 16-bit Report-ID Mouse packet. */
	const uint8_t boot_m[4] = { 0x01u, 0xfeu, 0x05u, 0xffu }; /* Left click, dx=-2, dy=+5, wheel=-1 */
	struct usb_hid_mouse_event mev = usb_hid_mouse_parse_report(boot_m, sizeof(boot_m), 0u, false);
	assert(mev.valid && mev.buttons == 1u && mev.dx == -2 && mev.dy == 5 && mev.wheel == -1);

	const uint8_t rpt16_m[7] = { 0x02u, 0x02u, 0xfe, 0xff, 0x10, 0x00, 0x01 }; /* ID=2, Right click, dx=-2, dy=+16, wheel=+1 */
	mev = usb_hid_mouse_parse_report(rpt16_m, sizeof(rpt16_m), 0x02u, true);
	assert(mev.valid && mev.buttons == 2u && mev.dx == -2 && mev.dy == 16 && mev.wheel == 1);
	/* Wrong Report ID ignored. */
	assert(!usb_hid_mouse_parse_report(rpt16_m, sizeof(rpt16_m), 0x05u, true).valid);

	/* Non-boot HID mouse + vendor HID must NOT be misclassified as keyboard by usb_parse_config. */
	static const uint8_t mouse_plus_vendor_cfg[] = {
		9, USB_DESC_CONFIGURATION, 59, 0, 2, 1, 0, 0xa0, 50,
		9, USB_DESC_INTERFACE, 0, 0, 1, USB_CLASS_HID, USB_HID_SUBCLASS_BOOT, USB_HID_PROTO_MOUSE, 0,
		9, USB_DESC_HID, 0x11, 0x01, 0, 1, 0x22, 64, 0,
		7, USB_DESC_ENDPOINT, 0x81, 0x03, 8, 0, 4,
		9, USB_DESC_INTERFACE, 1, 0, 1, USB_CLASS_HID, 0, 0, 0,
		9, USB_DESC_HID, 0x11, 0x01, 0, 1, 0x22, 32, 0,
		7, USB_DESC_ENDPOINT, 0x82, 0x03, 64, 0, 8,
	};
	struct usb_parsed_config mpc = usb_parse_config(mouse_plus_vendor_cfg, sizeof(mouse_plus_vendor_cfg));
	assert(mpc.has_hid && mpc.mouse.found && !mpc.kbd.found);

	/* 16-bit buttons (2 bytes) + 16-bit signed X/Y + 8-bit wheel gaming mouse layout. */
	static const uint8_t gaming_mouse_rdesc[] = {
		0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
		0x09, 0x01, 0xa1, 0x00,
		0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x10, 0x81, 0x02,
		0x05, 0x01, 0x16, 0x01, 0x80, 0x26, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x02, 0x19, 0x30, 0x29, 0x31, 0x81, 0x06,
		0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0xc0, 0xc0,
	};
	struct usb_hid_mouse_layout gml = usb_hid_find_mouse_layout(gaming_mouse_rdesc, sizeof(gaming_mouse_rdesc));
	assert(gml.found && gml.report_id == 0u && gml.xy_16bit && gml.has_wheel && gml.x_bit_off == 16u && gml.y_bit_off == 32u);
	const uint8_t gmpkt[7] = { 0x05, 0x00, 0xf6, 0xff, 0x2c, 0x01, (uint8_t)(-2) };
	mev = usb_hid_mouse_parse_report_layout(&gml, gmpkt, sizeof(gmpkt));
	assert(mev.valid && mev.buttons == 0x05u && mev.dx == -10 && mev.dy == 300 && mev.wheel == -2 && mev.pan == 0);

	/* 12-bit signed packed X/Y + Report ID 2 + 5 buttons + Wheel + AC Pan. */
	static const uint8_t mouse12_rdesc[] = {
		0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
		0x85, 0x02,
		0x09, 0x01, 0xa1, 0x00,
		0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x05, 0x81, 0x02,
		0x75, 0x03, 0x95, 0x01, 0x81, 0x01,
		0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0xf8, 0x26, 0xff, 0x07, 0x75, 0x0c, 0x95, 0x02, 0x81, 0x06,
		0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0x05, 0x0c, 0x0a, 0x38, 0x02, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0xc0, 0xc0,
	};
	struct usb_hid_mouse_layout m12 = usb_hid_find_mouse_layout(mouse12_rdesc, sizeof(mouse12_rdesc));
	assert(m12.found && m12.report_id == 2u && !m12.xy_16bit && m12.x_bit_size == 12u && m12.has_wheel && m12.has_pan);
	uint32_t x12 = (uint32_t)(-15) & 0xfffu;
	uint32_t y12 = 250u & 0xfffu;
	uint32_t packed = x12 | (y12 << 12);
	const uint8_t m12pkt[7] = { 0x02, 0x03, (uint8_t)(packed & 0xffu), (uint8_t)((packed >> 8) & 0xffu),
		(uint8_t)((packed >> 16) & 0xffu), 0x01, (uint8_t)(-4) };
	mev = usb_hid_mouse_parse_report_layout(&m12, m12pkt, sizeof(m12pkt));
	assert(mev.valid && mev.buttons == 0x03u && mev.dx == -15 && mev.dy == 250 && mev.wheel == 1 && mev.pan == -4);

	/* Mouse without wheel: 4th vendor/padding byte must NOT emit phantom scroll. */
	static const uint8_t nowheel_rdesc[] = {
		0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
		0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02,
		0x75, 0x05, 0x95, 0x01, 0x81, 0x01,
		0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
		0x75, 0x08, 0x95, 0x01, 0x81, 0x01,
		0xc0,
	};
	struct usb_hid_mouse_layout nwl = usb_hid_find_mouse_layout(nowheel_rdesc, sizeof(nowheel_rdesc));
	assert(nwl.found && !nwl.has_wheel);
	const uint8_t nwpkt[4] = { 0x01, 0x04, 0xfc, 0x7f };
	mev = usb_hid_mouse_parse_report_layout(&nwl, nwpkt, sizeof(nwpkt));
	assert(mev.valid && mev.buttons == 1u && mev.dx == 4 && mev.dy == -4 && mev.wheel == 0 && mev.pan == 0);
}

static void
test_usb_msc_and_partitions(void)
{
	uint8_t cdb[16];
	uint8_t len = scsi_cdb_rw10(cdb, false, 0x00010203u, 0x0080u);
	assert(len == 10u && cdb[0] == SCSI_OP_READ10 && cdb[2] == 0x00 && cdb[3] == 0x01 &&
	    cdb[4] == 0x02 && cdb[5] == 0x03 && cdb[7] == 0x00 && cdb[8] == 0x80);

	struct usb_msc_cbw cbw;
	usb_msc_build_cbw(&cbw, 42u, 65536u, true, 0u, cdb, len);
	assert(cbw.signature == USB_MSC_CBW_SIGNATURE && cbw.tag == 42u &&
	    cbw.data_length == 65536u && cbw.flags == USB_MSC_CBW_FLAG_IN && cbw.cb_length == 10u);

	struct usb_msc_csw csw = {
		.signature = USB_MSC_CSW_SIGNATURE,
		.tag = 42u,
		.data_residue = 0u,
		.status = USB_MSC_CSW_OK,
	};
	assert(usb_msc_csw_valid(&csw, 42u, 65536u));
	assert(!usb_msc_csw_valid(&csw, 43u, 65536u));
	csw.data_residue = 70000u;
	assert(!usb_msc_csw_valid(&csw, 42u, 65536u));

	/* READ CAPACITY(10) normal & >2 TiB upgrade to READ CAPACITY(16). */
	uint8_t cap10[8] = { 0x00, 0x1d, 0xff, 0xff, 0x00, 0x00, 0x02, 0x00 }; /* 0x1e0000 blocks x 512B */
	uint64_t nblk = 0;
	uint32_t bsz = 0;
	bool need16 = false;
	assert(scsi_parse_read_capacity10(cap10, &nblk, &bsz, &need16));
	assert(nblk == 0x1e0000ull && bsz == 512u && !need16);

	uint8_t cap10_max[8] = { 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x02, 0x00 };
	assert(scsi_parse_read_capacity10(cap10_max, &nblk, &bsz, &need16) && need16);

	uint8_t cap16[32] = { 0 };
	cap16[3] = 0x01; cap16[7] = 0xff; /* last_lba = 0x1000000ff */
	cap16[10] = 0x02; /* 512B */
	assert(scsi_parse_read_capacity16(cap16, &nblk, &bsz));
	assert(nblk == 0x100000100ull && bsz == 512u);

	/* INQUIRY parsing. */
	uint8_t inq[36] = { 0x00, 0x80 };
	memcpy(inq + 8, "SanDisk ", 8);
	memcpy(inq + 16, "Ultra USB 3.0   ", 16);
	struct usb_msc_inquiry_info ii;
	assert(scsi_parse_inquiry(inq, sizeof(inq), &ii));
	assert(ii.pdt == 0u && ii.removable && strcmp(ii.vendor, "SanDisk") == 0 &&
	    strcmp(ii.product, "Ultra USB 3.0") == 0);

	/* MBR partition parsing + superfloppy FAT32 rejection + GPT parsing. */
	uint8_t mbr[512] = { 0 };
	mbr[510] = 0x55; mbr[511] = 0xaa;
	mbr[446 + 4] = 0x0cu; /* FAT32 LBA */
	mbr[446 + 8] = 0x00; mbr[446 + 9] = 0x08; /* start LBA 2048 */
	mbr[446 + 12] = 0x00; mbr[446 + 13] = 0x00; mbr[446 + 14] = 0x10; /* 0x100000 blocks */
	struct usb_msc_partition parts[USB_MSC_MAX_PARTS];
	bool is_gpt = false;
	assert(usb_msc_parse_mbr(mbr, 0x200000ull, parts, USB_MSC_MAX_PARTS, &is_gpt) == 1u);
	assert(!is_gpt && parts[0].start_lba == 2048u && parts[0].num_blocks == 0x100000u && parts[0].mbr_type == 0x0cu);

	uint8_t fat32_vbr[512] = { 0xeb, 0x58, 0x90 };
	memcpy(fat32_vbr + 82, "FAT32   ", 8);
	fat32_vbr[510] = 0x55; fat32_vbr[511] = 0xaa;
	assert(usb_msc_parse_mbr(fat32_vbr, 0x200000ull, parts, USB_MSC_MAX_PARTS, &is_gpt) == 0u && !is_gpt);

	mbr[446 + 4] = 0xeeu; /* Protective GPT MBR */
	assert(usb_msc_parse_mbr(mbr, 0x200000ull, parts, USB_MSC_MAX_PARTS, &is_gpt) == 0u && is_gpt);

	uint8_t gpt_hdr[512] = { 0 };
	memcpy(gpt_hdr, "EFI PART", 8);
	gpt_hdr[12] = 92; /* header size */
	gpt_hdr[72] = 2;  /* entries_lba = 2 */
	gpt_hdr[80] = 4;  /* entry_count = 4 */
	gpt_hdr[84] = 128; /* entry_size = 128 */
	uint64_t elba = 0; uint32_t ecnt = 0, esz = 0;
	assert(usb_msc_parse_gpt_header(gpt_hdr, sizeof(gpt_hdr), 0x200000ull, &elba, &ecnt, &esz));
	assert(elba == 2u && ecnt == 4u && esz == 128u);

	uint8_t gpt_ent[512] = { 0 };
	gpt_ent[0] = 0xa2; /* non-zero Type GUID for entry 0 */
	gpt_ent[32] = 0x00; gpt_ent[33] = 0x08; /* first = 2048 */
	gpt_ent[40] = 0xff; gpt_ent[41] = 0x0f; /* last = 4095 */
	assert(usb_msc_parse_gpt_entries(gpt_ent, sizeof(gpt_ent), 4u, 128u, 0x200000ull,
	    parts, USB_MSC_MAX_PARTS) == 1u);
	assert(parts[0].start_lba == 2048u && parts[0].num_blocks == 2048u);

	/* Handoff & input struct invariants + DRP detached log spam suppression. */
	assert(sizeof(struct hakios_touch) == 24u);
	assert(HAKIOS_MOUSE_MOVE == 9u && HAKIOS_MOUSE_SCROLL == 10u);
	assert((HK_USBHOST_MAP_SIZE % HK_USBHOST_PAGE) == 0);
	assert(offsetof(struct hk_usbhost_handoff, loader_ack) -
	    offsetof(struct hk_usbhost_handoff, kernel_req) >= 128u);
	assert(usbhost_log_signature(TYPEC_DETACHED, 0x00u, TYPEC_VSAFE0V, 0) ==
	    usbhost_log_signature(TYPEC_DETACHED, TYPEC_LOCAL_SOURCE | TYPEC_CC2 | 0x04u, 0x00u, 0));
	assert(usbhost_log_signature(TYPEC_PARTNER_SINK, TYPEC_CC2, TYPEC_VSAFE5V, 1) !=
	    usbhost_log_signature(TYPEC_DETACHED, TYPEC_CC2, TYPEC_VSAFE0V, 0));
	assert(usbhost_log_signature(TYPEC_PARTNER_SINK, TYPEC_LOCAL_SOURCE | TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V, 1) ==
	    usbhost_log_signature(TYPEC_PARTNER_SINK, TYPEC_DEBOUNCED | TYPEC_VBUS_PRESENT, TYPEC_VSAFE5V, 1));
}

static void
test_usb_msc_recovery(void)
{
	for (unsigned count = 0; count <= USB_MSC_MAX_PARTS; count++) {
		for (unsigned i = 0; i < count; i++)
			assert(usb_msc_publish_slice(i, count) == i + 1u);
		assert(usb_msc_publish_slice(count, count) == 0u);
	}

	struct usb_msc_sense_info si;
	uint8_t fixed_ua[18] = { 0x70, 0, SCSI_SK_UNIT_ATTENTION, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0x29, 0x00 };
	assert(scsi_parse_sense(fixed_ua, sizeof(fixed_ua), &si));
	assert(si.response_code == 0x70u && si.sense_key == SCSI_SK_UNIT_ATTENTION &&
	    si.asc == 0x29u && si.ascq == 0x00u);
	assert(scsi_classify_sense(&si) == USB_MSC_SENSE_RETRY_IMMEDIATE);

	uint8_t fixed_nomed[18] = { 0xf0, 0, SCSI_SK_NOT_READY, 0, 0, 0, 0, 10, 0, 0, 0, 0, SCSI_ASC_NO_MEDIUM, 0x00 };
	assert(scsi_parse_sense(fixed_nomed, sizeof(fixed_nomed), &si));
	assert(si.sense_key == SCSI_SK_NOT_READY && si.asc == SCSI_ASC_NO_MEDIUM);
	assert(scsi_classify_sense(&si) == USB_MSC_SENSE_NO_MEDIA);

	uint8_t fixed_becoming[18] = { 0x70, 0, SCSI_SK_NOT_READY, 0, 0, 0, 0, 10, 0, 0, 0, 0, SCSI_ASC_NOT_READY, 0x01 };
	assert(scsi_parse_sense(fixed_becoming, sizeof(fixed_becoming), &si));
	assert(scsi_classify_sense(&si) == USB_MSC_SENSE_RETRY_DELAY);

	uint8_t desc_aborted[8] = { 0x72, SCSI_SK_ABORTED_CMD, 0x47, 0x00 };
	assert(scsi_parse_sense(desc_aborted, sizeof(desc_aborted), &si));
	assert(si.sense_key == SCSI_SK_ABORTED_CMD && si.asc == 0x47u);
	assert(scsi_classify_sense(&si) == USB_MSC_SENSE_RETRY_IMMEDIATE);

	uint8_t fixed_illegal[18] = { 0x70, 0, SCSI_SK_ILLEGAL_REQ, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0x20, 0x00 };
	assert(scsi_parse_sense(fixed_illegal, sizeof(fixed_illegal), &si));
	assert(scsi_classify_sense(&si) == USB_MSC_SENSE_FATAL);

	uint8_t fixed_recov[18] = { 0x70, 0, SCSI_SK_RECOVERED_ERR, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0x00, 0x00 };
	assert(scsi_parse_sense(fixed_recov, sizeof(fixed_recov), &si));
	assert(scsi_classify_sense(&si) == USB_MSC_SENSE_OK);

	uint8_t bad_sense[18] = { 0x10 };
	assert(!scsi_parse_sense(bad_sense, sizeof(bad_sense), &si));
	assert(!scsi_parse_sense(fixed_ua, 4u, &si));

	uint8_t ctx[33 * 64];
	struct xhci_dev_route route = {
		.root_port = 1u,
		.speed = XHCI_SPEED_HIGH,
		.route_str = 0x11u,
	};
	struct xhci_ep_cfg eps[2] = {
		{ .ep_addr = 0x81u, .ep_type = XHCI_EP_TYPE_BULK_IN, .max_packet_size = 512u, .ring_phys = 0x80001000ull },
		{ .ep_addr = 0x02u, .ep_type = XHCI_EP_TYPE_BULK_OUT, .max_packet_size = 512u, .ring_phys = 0x80002000ull },
	};
	assert(xhci_build_reconfigure_eps_ctx(ctx, true, &route, eps, 2u, 7u));
	uint32_t *icc = (uint32_t *)(void *)ctx;
	uint32_t *slot = (uint32_t *)(void *)(ctx + 64u);
	uint32_t expected_eps = (1u << xhci_ep_dci(0x81u)) | (1u << xhci_ep_dci(0x02u));
	assert(icc[0] == expected_eps);
	assert(icc[1] == (expected_eps | 1u));
	assert(((slot[0] >> 27) & 0x1fu) == 7u);
}

int
main(void)
{
	test_typec();
	test_typec_link_debounce();
	test_typec_software_cc_debounce();
	test_source_vbus();
	test_source_caps();
	test_capture();
	test_sink_ready();
	test_fastcharge_plan();
	test_fastcharge_apply();
	test_qc_fixed_plan();
	test_pd_negotiation();
	test_otg_vbus_apply();
	test_dwc3_xhci();
	test_gcc_and_qusb2();
	test_xhci_trbs_and_rings();
	test_typec_drp_and_otg_limit();
	test_prim_gcc_phy0_and_device_mode();
	test_xhci_hub_routing_and_composite();
	test_usb_msc_and_partitions();
	test_usb_msc_recovery();
	puts("usbhost PM8150B tests passed");
	return 0;
}
