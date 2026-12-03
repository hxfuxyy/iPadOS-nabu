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
			model->reg[PDPHY_RX_BUFFER + 1] ^= 2; /* different message ID */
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
	assert(typec_attachment(source, 1) == TYPEC_ACCESSORY); /* Ra/Ra */
	assert(typec_attachment(source, 0x10) == TYPEC_ACCESSORY); /* debug */
	assert(typec_attachment(source | TYPEC_VBUS_ERROR, TYPEC_SRC_RD_OPEN) == TYPEC_FAULT);
	assert(typec_attachment(TYPEC_WATER, 0) == TYPEC_FAULT);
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
}

static void
test_source_caps(void)
{
	struct pd_model model = pending_frame(0x31a1);
	struct pd_frame frame;
	unsigned mv, ma;
	put_pdo(&model, 0, (100u << 10) | 300u | (1u << 29));
	put_pdo(&model, 1, (180u << 10) | 200u);
	put_pdo(&model, 2, 3u << 30); /* APDO */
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
	struct pd_model model = pending_frame(0x0186); /* PS_RDY */
	assert(pd_peek(model_read, &model, &frame) == PD_FRAME && pd_header(&frame) == 0x0186);
	assert(!pd_source_caps(pd_header(&frame)));
	assert(!pd_source_caps(0x1081)); /* sink role */
	model = pending_frame(0x7181);
	assert(pd_peek(model_read, &model, &frame) == PD_FRAME && frame.length == PD_MAX_FRAME);
	assert(model.payload_reads == 8);
	model.reg[PDPHY_RX_SIZE]++;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && frame.length == 0);
	model = pending_frame(0x1181);
	model.reg[PDPHY_RX_SIZE] = 1;
	assert(pd_peek(model_read, &model, &frame) == PD_NO_FRAME && frame.length == 0);
	model = pending_frame(0x0183); /* Accept */
	model.reg[PDPHY_RX_STATUS] = 1; /* SOP prime */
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

int
main(void)
{
	test_typec();
	test_source_vbus();
	test_source_caps();
	test_capture();
	puts("usbhost PM8150B tests passed");
	return 0;
}
