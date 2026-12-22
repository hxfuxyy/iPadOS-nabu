#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/bq25970.h"
#include "../drivers/board/pd_pm8150b.h"
#include "../drivers/board/usbhost_pm8150b.h"

struct fake_bq {
	uint8_t regs[0x40];
	bool fail_read;
	bool fail_write;
	bool force_chg_clear;
	bool stuck_switching;
	uint8_t fail_reg;
	unsigned writes;
};

static bool
fake_bq_read(void *ctx, uint8_t addr, uint8_t reg, uint8_t *val)
{
	struct fake_bq *f = (struct fake_bq *)ctx;
	(void)addr;
	if (f->fail_read || (f->fail_reg && reg == f->fail_reg) || reg >= sizeof(f->regs)) {
		return false;
	}
	*val = f->regs[reg];
	return true;
}

static bool
fake_bq_write(void *ctx, uint8_t addr, uint8_t reg, uint8_t val)
{
	struct fake_bq *f = (struct fake_bq *)ctx;
	(void)addr;
	if (f->fail_write || reg >= sizeof(f->regs)) {
		return false;
	}
	if (reg == BQ25970_REG_CHG_CTRL && f->force_chg_clear) {
		val = (uint8_t)(val & ~BQ25970_CHG_EN);
	}
	if (reg == LN8000_REG_SYS_CTRL && f->force_chg_clear) {
		val = (uint8_t)(val | LN8000_SYS_STANDBY_EN);
	}
	if (reg == LN8000_REG_SYS_CTRL) {
		f->regs[LN8000_REG_SYS_STS] = (val & LN8000_SYS_STANDBY_EN) && !f->stuck_switching ?
		    LN8000_SYS_STS_STANDBY : LN8000_SYS_STS_SWITCHING;
	}
	if (reg == LN8000_REG_TIMER_CTRL && (val & LN8000_TIMER_CLR_VOLT_FLT)) {
		f->regs[LN8000_REG_FAULT2_STS] &= ~LN8000_FAULT2_VOLT_FAULT;
	}
	f->regs[reg] = val;
	f->writes++;
	return true;
}

static void
put_be16(uint8_t *regs, uint8_t reg, uint16_t v)
{
	regs[reg] = (uint8_t)(v >> 8);
	regs[reg + 1u] = (uint8_t)(v & 0xffu);
}

static void
test_encodings(void)
{
	assert(bq25970_encode_bat_ovp(3000u) == 0u);
	assert(bq25970_encode_bat_ovp(4450u) == 39u);
	assert(bq25970_encode_bat_ovp(5000u) == 61u);

	assert(bq25970_encode_bat_ocp(1000u) == 0u);
	assert(bq25970_encode_bat_ocp(6500u) == 45u);
	assert(bq25970_encode_bat_ocp(20000u) == 127u);

	assert(bq25970_encode_bus_ovp(5000u) == 0u);
	assert(bq25970_encode_bus_ovp(10500u) == 91u);
	assert(bq25970_encode_bus_ovp(15000u) == 127u);

	assert(bq25970_encode_bus_ocp(500u) == 0u);
	assert(bq25970_encode_bus_ocp(3500u) == 10u);
	assert(bq25970_encode_bus_ocp(6000u) == 15u);

	assert(bq25970_encode_ac_ovp(10000u) == 0u);
	assert(bq25970_encode_ac_ovp(12000u) == 1u);
	assert(bq25970_encode_ac_ovp(20000u) == 7u);
}

static void
test_probe_init_and_telemetry(void)
{
	struct fake_bq f = { 0 };
	struct bq25970_dev dev = {
		.ops = { .read_byte = fake_bq_read, .write_byte = fake_bq_write, .ctx = &f },
		.addr = BQ25970_ADDR_MASTER,
	};

	f.regs[BQ25970_REG_PART_INFO] = 0xffu;
	f.regs[BQ25970_REG_CTRL_1] = 0xffu;
	assert(!bq25970_probe(&dev));

	f.regs[BQ25970_REG_PART_INFO] = 0x05u;
	f.regs[BQ25970_REG_CTRL_1] = 0x00u;
	assert(!bq25970_probe(&dev));

	f.regs[BQ25970_REG_PART_INFO] = BQ25970_PART_NUM_SC8551;
	assert(bq25970_probe(&dev));
	assert(dev.present && !dev.initialized && !dev.enabled);
	assert(!bq25970_set_charge_enable(&dev, true));

	f.regs[BQ25970_REG_PART_INFO] = BQ25970_PART_NUM_BQ25970;
	assert(!bq25970_probe(&dev));
	f.regs[BQ25970_REG_CTRL_1] = 0x42u;
	f.regs[BQ25970_REG_CHG_CTRL] = 0x46u;
	assert(bq25970_probe(&dev));
	assert(bq25970_init_safe(&dev, false));
	assert(dev.initialized && !dev.enabled);
	assert((f.regs[BQ25970_REG_CHG_CTRL] & BQ25970_CHG_EN) == 0);
	assert((f.regs[BQ25970_REG_CHG_CTRL] & BQ25970_TDIE_DIS) == 0);
	assert((f.regs[0x0c] & 0x46u) == 0x46u);
	assert(f.regs[0] == 39 && f.regs[1] == 35 && f.regs[6] == 91 && f.regs[7] == 80);
	assert(f.regs[9] == 65);
	assert((f.regs[BQ25970_REG_CTRL_1] & BQ25970_CTRL1_WD_DIS) != 0);
	assert((f.regs[BQ25970_REG_CTRL_1] & 0x03u) == BQ25970_CTRL1_WD_5S);
	assert(f.regs[BQ25970_REG_BAT_OVP] == bq25970_encode_bat_ovp(BQ25970_SAFE_BAT_OVP_MV));
	assert(f.regs[BQ25970_REG_BUS_OVP] == bq25970_encode_bus_ovp(BQ25970_SAFE_BUS_OVP_MV));
	assert(f.regs[BQ25970_REG_BUS_OCP] == bq25970_encode_bus_ocp(BQ25970_SAFE_BUS_OCP_SINGLE_MA));

	assert(bq25970_pet_watchdog(&dev));
	assert((f.regs[BQ25970_REG_CTRL_1] & BQ25970_CTRL1_WD_DIS) == 0);
	assert((f.regs[BQ25970_REG_CTRL_1] & 0x03u) == BQ25970_CTRL1_WD_5S);

	assert(bq25970_set_charge_enable(&dev, true));
	assert(dev.enabled);
	assert((f.regs[BQ25970_REG_CHG_CTRL] & BQ25970_CHG_EN) != 0);

	assert(bq25970_set_charge_enable(&dev, false));
	assert(!dev.enabled);

	f.force_chg_clear = true;
	assert(!bq25970_set_charge_enable(&dev, true));
	assert(!dev.enabled);
	f.force_chg_clear = false;

	put_be16(f.regs, BQ25970_REG_IBUS_ADC1, 2950u);
	put_be16(f.regs, BQ25970_REG_VBUS_ADC1, 8240u);
	put_be16(f.regs, BQ25970_REG_VBAT_ADC1, 3980u);
	put_be16(f.regs, BQ25970_REG_IBAT_ADC1, 5800u);
	put_be16(f.regs, BQ25970_REG_TDIE_ADC1, 90u);
	f.regs[BQ25970_REG_CONVERTER_STATE] = BQ25970_CONV_SWITCHING;

	struct bq25970_telemetry tel = { 0 };
	assert(bq25970_read_telemetry(&dev, &tel));
	assert(tel.ibus_ma == 2950u);
	assert(tel.vbus_mv == 8240u);
	assert(tel.vbat_mv == 3980u);
	assert(tel.ibat_ma == 5800u);
	assert(tel.tdie_c == 45);
	assert(tel.switching);
}

static struct bq25970_inputs
make_safe_inputs(void)
{
	return (struct bq25970_inputs){
		.battery_present = true,
		.active_source = BQ_SRC_PPS,
		.vbus_present = true,
		.jeita_ok = true,
		.pps_available = true,
		.i2c_ok = true,
		.soc_percent = 50,
		.temp_c = 28,
		.vbat_mv = 3900u,
		.pps_min_mv = 3300u,
		.pps_max_mv = 11000u,
		.pps_max_ma = 3000u,
		.negotiated_mv = 8200u,
		.negotiated_ma = 3000u,
		.tel = {
			.vbus_mv = 8200u,
			.ibus_ma = 2900u,
			.vbat_mv = 3900u,
			.ibat_ma = 5600u,
			.tdie_c = 42,
			.switching = true,
		},
	};
}

static void
test_policy_lifecycle_and_safety(void)
{
	struct bq25970_inputs in = make_safe_inputs();
	in.tel.switching = false;
	in.tel.vbus_mv = 5000u;
	in.negotiated_mv = 5000u;

	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS);
	assert(d.target_vbus_mv == 8200u);
	assert(d.target_ibus_ma == 3000u);
	assert(!d.enable_cp);
	assert(d.smb5_allow_9v);
	assert(d.smb5_icl_ma == BQ25970_SMB5_RAMP_ICL_MA);

	d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS);
	assert(!d.enable_cp);

	in.negotiated_mv = 8200u;
	d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
	assert(d.action == BQ_ACT_IDLE && !d.enable_cp);
	in.tel.vbus_mv = 8200u;
	d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
	assert(d.action == BQ_ACT_ENABLE_CP);
	assert(d.enable_cp);
	in.tel.switching = true;

	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_RUN_CP);
	assert(d.enable_cp);

	in.temp_c = 40;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS);
	assert(d.target_ibus_ma == BQ25970_DERATE_IBUS_MA);
	assert(d.enable_cp);

	in = make_safe_inputs();
	in.vbat_mv = BQ25970_TAPER_VBAT_MV;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STOP_TAPER);
	assert(!d.enable_cp);

	in = make_safe_inputs();
	in.soc_percent = BQ25970_EXIT_SOC_MAX;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STOP_TAPER);

	in = make_safe_inputs();
	in.tel.vbat_mv = BQ25970_ABORT_VBAT_MV;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.tel.vbus_mv = BQ25970_VBUS_ABORT_MV;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.tel.vbus_mv = 5000u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.tel.flt_stat = BQ25970_FLT_BAT_OVP;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.tel.temp_flt = BQ25970_TEMP_TDIE_FLT;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.tel.tdie_c = BQ25970_TDIE_MAX_C;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.temp_c = 46;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.jeita_ok = false;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.i2c_ok = false;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	in = make_safe_inputs();
	in.tel.switching = false;
	d = bq25970_policy_step(BQ_PHASE_COOLDOWN, &in);
	assert(d.action == BQ_ACT_IDLE);
}

static void
test_pps_current_regulation(void)
{
	struct bq25970_inputs in = make_safe_inputs();
	in.tel.ibus_ma = 1500u;
	in.tel.ibat_ma = 3000u;
	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS && d.enable_cp);
	assert(d.target_vbus_mv == 8200u + BQ25970_PPS_STEP_MV);

	in.negotiated_mv = in.tel.vbus_mv = 8400u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_RUN_CP && d.target_vbus_mv == 8400u);

	in.temp_c = 40;
	in.tel.ibus_ma = 2300u;
	in.tel.ibat_ma = 4600u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS && d.enable_cp);
	assert(d.target_vbus_mv == 8400u - BQ25970_PPS_STEP_MV);
	assert(d.target_ibus_ma == BQ25970_DERATE_IBUS_MA);

	in.negotiated_mv = in.tel.vbus_mv = 7900u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);

	in = make_safe_inputs();
	in.tel.switching = false;
	in.tel.vbus_mv = 5000u;
	in.pps_available = false;
	in.qc3_available = false;
	d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.action == BQ_ACT_IDLE && !d.enable_cp);
	in.qc3_available = true;
	d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.smb5_icl_ma == 500u);
	in.qc3_available = false;
	d = bq25970_policy_step(BQ_PHASE_QC3_RAMPING, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);
}

static void
test_fixed_pd_9v(void)
{
	struct bq25970_inputs in = make_safe_inputs();
	in.tel.switching = false;
	in.tel.vbus_mv = 9000u;
	assert(bq25970_policy_step(BQ_PHASE_IDLE, &in).action == BQ_ACT_ABORT_FAULT);

	in.fixed_pd_9v = true;
	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.action == BQ_ACT_IDLE && !d.enable_cp);
	in.tel.switching = true;
	assert(bq25970_policy_step(BQ_PHASE_IDLE, &in).action == BQ_ACT_ABORT_FAULT);
	in.tel.switching = false;
	in.tel.vbus_mv = BQ25970_FIXED_9V_MAX_MV;
	assert(bq25970_policy_step(BQ_PHASE_IDLE, &in).action == BQ_ACT_IDLE);
	in.tel.vbus_mv++;
	assert(bq25970_policy_step(BQ_PHASE_IDLE, &in).action == BQ_ACT_ABORT_FAULT);
}

struct fake_pd_phy {
	uint8_t regs[0xc0];
	struct pd_frame on_open;
	struct pd_frame on_release;
	struct pd_frame on_send;
	struct pd_frame before_send;
	unsigned writes;
	unsigned resets;
	unsigned tx_bytes;
	unsigned sends;
	bool reset_settled;
	bool ignore_irq_enable;
	bool tx_clear_read;
	bool keep_tx_busy;
};

static void
fake_pd_arrive(struct fake_pd_phy *phy, const struct pd_frame *frame)
{
	assert(frame->length >= 2 && !phy->regs[PDPHY_RX_ACK]);
	assert(phy->regs[PDPHY_ENABLE] & 1u);
	assert(phy->regs[PDPHY_FRAME_FILTER] & 1u);
	phy->regs[PDPHY_RX_SIZE] = (uint8_t)(frame->length - 1u);
	phy->regs[PDPHY_RX_STATUS] = 0;
	phy->regs[PDPHY_RX_ACK] = 1;
	phy->regs[PDPHY_INT_LATCHED_STS] |= phy->regs[PDPHY_INT_EN_SET] & PDPHY_INT_MSG_RX;
	memcpy(&phy->regs[PDPHY_RX_BUFFER], frame->bytes, frame->length);
}

static bool
fake_pd_read(void *ctx, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	struct fake_pd_phy *p = (struct fake_pd_phy *)ctx;
	if ((unsigned)reg + count > sizeof(p->regs)) {
		return false;
	}
	memcpy(bytes, p->regs + reg, count);
	if (reg == PDPHY_TX_CONTROL && bytes[0] == 0) {
		p->tx_clear_read = true;
	}
	return true;
}

static bool
fake_pd_write(void *ctx, uint8_t reg, uint8_t value)
{
	struct fake_pd_phy *p = (struct fake_pd_phy *)ctx;
	if (reg >= sizeof(p->regs)) {
		return false;
	}
	if (reg == PDPHY_INT_EN_SET) {
		if (!p->ignore_irq_enable) {
			p->regs[PDPHY_INT_EN_SET] |= value;
		}
	} else if (reg == PDPHY_INT_EN_CLR) {
		p->regs[PDPHY_INT_EN_SET] &= (uint8_t)~value;
	} else if (!(p->keep_tx_busy && reg == PDPHY_TX_CONTROL && value == 0)) {
		p->regs[reg] = value;
	}
	p->writes++;
	if (reg == PDPHY_ENABLE && !value) {
		p->reset_settled = false;
		p->resets++;
	} else if (reg == PDPHY_ENABLE && value) {
		assert(p->reset_settled);
		p->regs[PDPHY_RX_ACK] = 1;
	} else if (reg == PDPHY_RX_ACK && !value) {
		assert(p->regs[PDPHY_ENABLE] & 1u);
	}
	if (reg == PDPHY_INT_LATCHED_CLR) {
		p->regs[PDPHY_INT_LATCHED_STS] &= (uint8_t)~value;
	} else if (reg == PDPHY_FRAME_FILTER && (value & 1u)) {
		assert(p->regs[PDPHY_RX_ACK] == 1);
	} else if (reg == PDPHY_RX_ACK && !value) {
		struct pd_frame *arrival = p->on_open.length ? &p->on_open : &p->on_release;
		if (arrival->length) {
			fake_pd_arrive(p, arrival);
			arrival->length = 0;
		}
	} else if (reg == PDPHY_TX_CONTROL) {
		if (value & PDPHY_TX_CTRL_SEND) {
			assert(p->reset_settled && !p->regs[PDPHY_RX_ACK] && p->tx_clear_read);
			assert(p->regs[PDPHY_TX_SIZE] + 1u == p->tx_bytes);
			p->sends++;
			p->tx_bytes = 0;
			p->regs[PDPHY_INT_LATCHED_STS] |= p->regs[PDPHY_INT_EN_SET] & PDPHY_INT_MSG_TX;
			if (p->on_send.length) {
				fake_pd_arrive(p, &p->on_send);
				p->on_send.length = 0;
			}
		}
		p->tx_clear_read = false;
	}
	return true;
}

static bool
fake_pd_write_bytes(void *ctx, uint8_t reg, const uint8_t *bytes, uint32_t count)
{
	struct fake_pd_phy *p = ctx;
	assert(p->tx_clear_read && !p->regs[PDPHY_TX_CONTROL]);
	if (reg == PDPHY_TX_BUFFER) {
		assert(count == 2u);
		p->tx_bytes = 0;
	} else {
		assert(reg == PDPHY_TX_BUFFER + p->tx_bytes);
		assert(count == 4u || count == 8u);
	}
	memcpy(p->regs + reg, bytes, count);
	p->tx_bytes += count;
	return true;
}

static void
fake_pd_delay(void *ctx, unsigned us)
{
	struct fake_pd_phy *p = ctx;
	if (p->regs[PDPHY_ENABLE] & PDPHY_CONTROL_ENABLE) {
		assert(us >= 2u && p->tx_clear_read);
		if (p->before_send.length) {
			fake_pd_arrive(p, &p->before_send);
			p->before_send.length = 0;
		}
		return;
	}
	assert(!(p->regs[PDPHY_ENABLE] & 1u));
	assert(p->regs[PDPHY_FRAME_FILTER] == 0);
	assert(us >= 400u);
	p->reset_settled = true;
}

static void
fake_pd_contract(struct fake_pd_phy *phy, const struct pd_frame *req)
{
	struct pd_frame out;
	uint8_t rev = pd_spec_rev(pd_header(req));
	pd_build_ctrl_msg(&phy->on_send, 1u, rev, PD_CTRL_ACCEPT);
	phy->on_send.bytes[1] |= 1u;
	pd_build_ctrl_msg(&phy->on_release, 2u, rev, PD_CTRL_PS_RDY);
	phy->on_release.bytes[1] |= 1u;
	assert(pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, phy, req));
	assert(phy->regs[PDPHY_INT_LATCHED_STS] & PDPHY_INT_MSG_TX);
	assert(memcmp(phy->regs + PDPHY_TX_BUFFER, req->bytes, req->length) == 0);
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, phy, &out) == PD_FRAME);
	assert(pd_request_reply(pd_header(&out), rev, true, false) == PD_REPLY_ACCEPT);
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, phy, &out) == PD_FRAME);
	assert(pd_request_reply(pd_header(&out), rev, true, true) == PD_REPLY_READY);
}

static void
test_pd_rx_handoff(void)
{
	struct pd_frame accept, ready, out;
	pd_build_ctrl_msg(&accept, 0u, PD_REV_3_0, PD_CTRL_ACCEPT);
	accept.bytes[1] |= 1u;
	pd_build_ctrl_msg(&ready, 1u, PD_REV_3_0, PD_CTRL_PS_RDY);
	ready.bytes[1] |= 1u;

	struct fake_pd_phy phy = { .on_open = accept, .on_release = {0} };
	phy.regs[PDPHY_INT_POL_LOW] = 0xff;
	phy.regs[PDPHY_INT_EN_SET] = 0x80;
	assert(pd_phy_enable_rx(fake_pd_read, fake_pd_write, fake_pd_delay, &phy));
	assert(phy.regs[PDPHY_INT_EN_SET] == (0x80u | PDPHY_POLL_IRQS));
	assert(phy.regs[PDPHY_INT_POL_LOW] == (uint8_t)~PDPHY_POLL_IRQS);
	assert(phy.regs[PDPHY_INT_LATCHED_STS] == PDPHY_INT_MSG_RX);
	assert(phy.resets == 1);
	assert(phy.regs[PDPHY_RX_ACK] == 1);
	assert(phy.regs[PDPHY_INT_LATCHED_STS] == PDPHY_INT_MSG_RX);

	phy.on_release = ready;
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &out) == PD_FRAME);
	assert(pd_header(&out) == pd_header(&accept));
	assert(phy.regs[PDPHY_INT_LATCHED_STS] == PDPHY_INT_MSG_RX);
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &out) == PD_FRAME);
	assert(pd_header(&out) == pd_header(&ready));
	assert(phy.regs[PDPHY_RX_ACK] == 0);
	assert(phy.regs[PDPHY_INT_LATCHED_STS] == 0);

	fake_pd_arrive(&phy, &accept);
	phy.regs[PDPHY_INT_LATCHED_STS] |= PDPHY_INT_SIG_RX;
	phy.on_open = ready;
	assert(pd_phy_enable_rx(fake_pd_read, fake_pd_write, fake_pd_delay, &phy));
	assert(phy.resets == 2);
	assert(phy.regs[PDPHY_INT_LATCHED_STS] == PDPHY_INT_MSG_RX);
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &out) == PD_FRAME);
	assert(pd_header(&out) == pd_header(&ready));

	fake_pd_arrive(&phy, &accept);
	assert(pd_phy_poll_irqs(fake_pd_read, fake_pd_write, &phy));
	assert(phy.resets == 2);
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &out) == PD_FRAME);
	assert(pd_header(&out) == pd_header(&accept));

	assert(pd_request_reply(pd_header(&accept), PD_REV_3_0, true, false) == PD_REPLY_ACCEPT);
	assert(pd_request_reply(pd_header(&accept), PD_REV_3_0, false, false) == PD_REPLY_FAILED);
	assert(pd_request_reply(pd_header(&ready), PD_REV_3_0, true, true) == PD_REPLY_READY);
	assert(pd_request_reply(pd_header(&ready), PD_REV_3_0, true, false) == PD_REPLY_FAILED);
	assert(pd_request_reply(pd_header(&ready), PD_REV_2_0, true, true) == PD_REPLY_FAILED);
	assert(pd_request_reply(pd_header(&ready) & ~0x100u, PD_REV_3_0, true, true) == PD_REPLY_FAILED);

	phy.ignore_irq_enable = true;
	phy.on_open = accept;
	assert(!pd_phy_enable_rx(fake_pd_read, fake_pd_write, fake_pd_delay, &phy));
	assert(phy.on_open.length == accept.length);
	assert(phy.regs[PDPHY_INT_EN_SET] == 0x80u);
	assert(phy.regs[PDPHY_FRAME_FILTER] == 0);
	assert(phy.regs[PDPHY_ENABLE] == 0);
}

static void
test_pd_pps_and_phy(void)
{
	struct pd_frame caps = { .length = 2 + 4 * 3 };
	uint16_t hdr = (uint16_t)((3u << 12) | (PD_REV_3_0 << 6) | 0x0101u);
	caps.bytes[0] = (uint8_t)hdr;
	caps.bytes[1] = (uint8_t)(hdr >> 8);
	uint32_t pdo1 = (100u << 10) | 300u;
	uint32_t pdo2 = (180u << 10) | 300u;
	uint32_t apdo3 = (3u << 30) | (110u << 17) | (33u << 8) | 60u;
	uint32_t objs[3] = { pdo1, pdo2, apdo3 };
	for (unsigned i = 0; i < 3; i++) {
		caps.bytes[2 + i * 4 + 0] = (uint8_t)objs[i];
		caps.bytes[2 + i * 4 + 1] = (uint8_t)(objs[i] >> 8);
		caps.bytes[2 + i * 4 + 2] = (uint8_t)(objs[i] >> 16);
		caps.bytes[2 + i * 4 + 3] = (uint8_t)(objs[i] >> 24);
	}

	struct pd_pps_apdo apdos[PD_MAX_OBJECTS];
	unsigned n = pd_parse_pps_apdos(&caps, apdos, PD_MAX_OBJECTS);
	assert(n == 1u);
	assert(apdos[0].object_pos == 3u);
	assert(apdos[0].min_mv == 3300u);
	assert(apdos[0].max_mv == 11000u);
	assert(apdos[0].max_ma == 3000u);

	struct pd_pps_apdo best;
	assert(pd_select_best_pps_apdo(apdos, n, 8200u, 3000u, &best));
	assert(best.object_pos == 3u && best.max_ma == 3000u);
	assert(!pd_select_best_pps_apdo(apdos, n, 10500u, 3000u, &best));

	struct pd_frame req;
	assert(pd_build_pps_request(&req, 2u, 3u, 8200u, 3000u));
	assert(req.length == 6u);
	uint32_t rdo = req.bytes[2] | ((uint32_t)req.bytes[3] << 8) |
	    ((uint32_t)req.bytes[4] << 16) | ((uint32_t)req.bytes[5] << 24);
	assert(((rdo >> 28) & 7u) == 3u);
	assert(((rdo >> 9) & 0x7ffu) == 410u);
	assert((rdo & 0x7fu) == 60u);
	assert(!pd_build_pps_request(&req, 2u, 3u, 10000u, 3000u));
	assert(!pd_build_pps_request(&req, 2u, 3u, 8200u, 3500u));
	assert(pd_build_pps_request(&req, 2u, 3u, 8200u, 3000u));

	struct pd_frame ctrl;
	pd_build_ctrl_msg(&ctrl, 1u, PD_REV_3_0, PD_CTRL_ACCEPT);
	assert(pd_is_ctrl_msg(pd_header(&ctrl), PD_CTRL_ACCEPT));
	assert(!pd_is_ctrl_msg(pd_header(&ctrl), PD_CTRL_PS_RDY));

	assert(pd_caps_pending(true, false, 0));
	assert(pd_caps_pending(true, false, 2));
	assert(!pd_caps_pending(true, false, 3));
	assert(!pd_caps_pending(true, true, 0));
	assert(!pd_caps_pending(false, false, 0));
	struct fake_pd_phy phy = { 0 };
	phy.regs[PDPHY_ENABLE] = 1;
	phy.regs[PDPHY_RX_ACK] = 1;
	assert(pd_phy_enable_rx(fake_pd_read, fake_pd_write, fake_pd_delay, &phy));
	assert(phy.regs[PDPHY_ENABLE] == 0x01u);
	assert(phy.regs[PDPHY_RX_ACK] == 0);
	assert(phy.regs[PDPHY_MSG_CONFIG] == PD_REV_2_0);
	assert(phy.regs[PDPHY_FRAME_FILTER] == PDPHY_FILTER_SOP_RESET);
	assert(phy.resets == 1);
	assert((phy.regs[PDPHY_INT_EN_SET] & PDPHY_POLL_IRQS) == PDPHY_POLL_IRQS);
	phy.on_send = caps;
	pd_build_ctrl_msg(&ctrl, 0u, PD_REV_2_0, PD_CTRL_GET_SRC_CAP);
	assert(pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &ctrl));
	uint8_t tx_status;
	assert(pd_phy_tx_status(fake_pd_read, &phy, &tx_status));
	assert(tx_status & PDPHY_INT_MSG_TX);
	struct pd_frame received;
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &received) == PD_FRAME);
	assert(pd_parse_pps_apdos(&received, apdos, PD_MAX_OBJECTS) == 1);
	struct pd_fixed_pdo fixed[PD_MAX_OBJECTS];
	assert(pd_parse_source_caps(&received, fixed, PD_MAX_OBJECTS) == 2);
	assert(fixed[1].voltage_mv == 9000u);
	struct pd_frame fixed_req;
	assert(pd_build_request(&fixed_req, 1u, PD_REV_3_0, fixed[0].object_pos,
	    SMB5_SAFE_ICL_MA, SMB5_SAFE_ICL_MA));
	fake_pd_contract(&phy, &fixed_req);
	assert(pd_build_request(&fixed_req, 2u, PD_REV_3_0, fixed[1].object_pos,
	    SMB5_PD_9V_ICL_MAX_MA, SMB5_PD_9V_ICL_MAX_MA));
	fake_pd_contract(&phy, &fixed_req);
	fake_pd_contract(&phy, &req);
	pd_build_ctrl_msg(&ctrl, 1u, PD_REV_3_0, PD_CTRL_ACCEPT);
	assert(pd_phy_supply_ready(3072, 0x80, 0x80));
	assert(!pd_phy_supply_ready(3072, 0, 0x80));
	assert(!pd_phy_supply_ready(3072, 0x80, 0));
	assert(!pd_phy_supply_ready(3000, 0x80, 0x80));
	assert(pd_phy_contract_quiet(fake_pd_read, &phy));
	phy.regs[0x18] = 2;
	assert(!pd_phy_contract_quiet(fake_pd_read, &phy));
	phy.regs[0x18] = 0;
	assert(pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &req));
	assert(phy.regs[PDPHY_TX_SIZE] == 5u);
	assert(phy.regs[0x44] == 0x41u);
	assert(memcmp(phy.regs + PDPHY_TX_BUFFER, req.bytes, 6u) == 0);

	phy.regs[PDPHY_RX_SIZE] = (uint8_t)(ctrl.length - 1u);
	phy.regs[PDPHY_RX_STATUS] = 0x00u;
	phy.regs[PDPHY_RX_ACK] = 0x01u;
	assert(!pd_phy_contract_quiet(fake_pd_read, &phy));
	phy.regs[PDPHY_FRAME_FILTER] = 0x01u;
	memcpy(phy.regs + PDPHY_RX_BUFFER, ctrl.bytes, ctrl.length);
	struct pd_frame popped;
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &popped) == PD_FRAME);
	assert(pd_is_ctrl_msg(pd_header(&popped), PD_CTRL_ACCEPT));
	assert(phy.regs[PDPHY_RX_ACK] == 0x00u);
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &popped) == PD_NO_FRAME);
	phy.regs[PDPHY_RX_ACK] = 1;
	phy.regs[PDPHY_RX_SIZE] = 0;
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &popped) == PD_NO_FRAME);
	assert(phy.regs[PDPHY_RX_ACK] == 0);
	phy.regs[PDPHY_RX_ACK] = 1;
	phy.regs[PDPHY_RX_SIZE] = 1;
	phy.regs[PDPHY_RX_STATUS] = 1;
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &popped) == PD_NO_FRAME);
	assert(phy.regs[PDPHY_RX_ACK] == 0);
	pd_build_ctrl_msg(&ctrl, 1u, PD_REV_2_0, PD_CTRL_GET_SRC_CAP);
	assert(pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &ctrl));
	assert(phy.regs[0x44] == 0x61u);
	caps.bytes[0] = (uint8_t)((PD_REV_2_0 << 6) | 1u);
	assert(pd_parse_pps_apdos(&caps, apdos, PD_MAX_OBJECTS) == 0);
	assert(pd_phy_configure_sink(fake_pd_read, fake_pd_write, &phy, PD_REV_2_0));
	assert(phy.regs[PDPHY_MSG_CONFIG] == PD_REV_2_0);
	assert(!pd_phy_configure_sink(fake_pd_read, fake_pd_write, &phy, 3u));
	phy.regs[PDPHY_MSG_CONFIG] = 0x80u | PDPHY_ROLE_MASK | PD_REV_2_0;
	assert(pd_phy_configure_sink(fake_pd_read, fake_pd_write, &phy, PD_REV_3_0));
	assert(phy.regs[PDPHY_MSG_CONFIG] == (0x80u | PD_REV_3_0));

	unsigned sends = phy.sends;
	phy.keep_tx_busy = true;
	assert(!pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &ctrl));
	assert(phy.sends == sends && phy.regs[PDPHY_TX_CONTROL] == 0x61u);
	phy.keep_tx_busy = false;
	phy.before_send = caps;
	assert(!pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &req));
	assert(phy.sends == sends && phy.regs[PDPHY_TX_CONTROL] == 0);
	assert(!pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &req));
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &popped) == PD_FRAME);
	assert(pd_source_caps(pd_header(&popped)));
	phy.regs[PDPHY_INT_LATCHED_STS] = PDPHY_INT_SIG_RX;
	assert(!pd_phy_send_frame(fake_pd_read, fake_pd_write, fake_pd_write_bytes, fake_pd_delay, &phy, &req));
	assert(phy.sends == sends);
}

struct fake_smb5 {
	uint8_t allow;
	uint8_t options;
	uint8_t icl;
	uint8_t fcc;
	uint8_t hvdcp_cmd;
	unsigned writes;
};

static bool
fake_smb5_write(void *ctx, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	struct fake_smb5 *s = (struct fake_smb5 *)ctx;
	if (target == SMB5_TARGET_USBIN) {
		if (reg == SMB5_REG_USBIN_OPTIONS_1) {
			s->options = value;
		} else if (reg == SMB5_REG_USBIN_ADAPTER_ALLOW) {
			s->allow = value;
		} else if (reg == SMB5_REG_USBIN_ICL_CFG) {
			s->icl = value;
		} else if (reg == SMB5_REG_USBIN_CMD_HVDCP_2) {
			s->hvdcp_cmd = value;
		} else {
			return false;
		}
	} else if (target == SMB5_TARGET_CHGR && reg == SMB5_REG_CHGR_FCC_CFG) {
		s->fcc = value;
	} else {
		return false;
	}
	s->writes++;
	return true;
}

static void
test_qc3_policy_and_regulation(void)
{
	struct bq25970_inputs in = make_safe_inputs();
	in.qc3_available = true;
	in.tel.switching = false;
	in.tel.vbus_mv = 5000u;

	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.source == BQ_SRC_PPS && d.action == BQ_ACT_NEGOTIATE_PPS);

	in.pps_available = false;
	in.pps_max_ma = 0u;
	d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.source == BQ_SRC_QC3);
	assert(d.action == BQ_ACT_STEP_QC3);
	assert(d.qc3_step_dir == 1);
	assert(!d.enable_cp);
	assert(d.smb5_icl_ma == BQ25970_SMB5_RAMP_ICL_MA);
	assert(d.target_vbus_mv == 8200u);
	assert(d.target_ibus_ma == BQ25970_QC3_MAX_IBUS_MA);

	in.active_source = BQ_SRC_QC3;
	in.tel.vbus_mv = 6400u;
	d = bq25970_policy_step(BQ_PHASE_QC3_RAMPING, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == 1 && !d.enable_cp);

	in.tel.vbus_mv = 9200u;
	d = bq25970_policy_step(BQ_PHASE_QC3_RAMPING, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == -1 && !d.enable_cp);

	in.tel.vbus_mv = 8100u;
	d = bq25970_policy_step(BQ_PHASE_QC3_RAMPING, &in);
	assert(d.action == BQ_ACT_ENABLE_CP && d.enable_cp && d.source == BQ_SRC_QC3);

	in.tel.vbus_mv = 8100u;
	in.tel.switching = true;
	in.tel.ibus_ma = 1400u;
	in.tel.ibat_ma = 2700u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == 1 && d.enable_cp);

	in.qc3_at_ceiling = true;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_RUN_CP && d.enable_cp);
	assert(d.smb5_icl_ma == BQ25970_SMB5_CP_ICL_MA);
	in.qc3_at_ceiling = false;

	in.tel.ibus_ma = 1750u;
	in.tel.ibat_ma = 3500u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_RUN_CP && d.enable_cp);

	in.tel.ibus_ma = 2300u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);

	in.tel.ibus_ma = 1800u;
	in.tel.ibat_ma = 4800u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);

	in.tel.ibus_ma = 1800u;
	in.tel.ibat_ma = 3500u;
	in.temp_c = 40;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == -1);
	assert(d.target_ibus_ma == BQ25970_QC3_DERATE_IBUS_MA);

	in.temp_c = 28;
	in.vbat_mv = BQ25970_TAPER_VBAT_MV;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STOP_TAPER && !d.enable_cp);

	in = make_safe_inputs();
	in.pps_available = false;
	in.qc3_available = true;
	in.active_source = BQ_SRC_QC3;
	in.tel.vbus_mv = 5000u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);
}

static void
test_qc3_pulse_tracker(void)
{
	assert(bq25970_qc3_verify_pulse(1, 5000u, 5200u));
	assert(!bq25970_qc3_verify_pulse(1, 5000u, 5040u));
	assert(bq25970_qc3_verify_pulse(-1, 8200u, 8000u));
	assert(!bq25970_qc3_verify_pulse(-1, 8200u, 8150u));
	assert(!bq25970_qc3_verify_pulse(0, 8000u, 8200u));

	struct bq25970_qc3_tracker tr = { 0 };
	assert(bq25970_qc3_record_pulse(&tr, 1, 5000u, 5200u, false));
	assert(tr.stall_count == 0u && tr.ramp_pulses == 1u && !tr.unresponsive);

	assert(bq25970_qc3_record_pulse(&tr, 1, 5200u, 5210u, false));
	assert(tr.stall_count == 1u && !tr.unresponsive);
	assert(bq25970_qc3_record_pulse(&tr, 1, 5210u, 5220u, false));
	assert(tr.stall_count == 2u && !tr.unresponsive);
	assert(!bq25970_qc3_record_pulse(&tr, 1, 5220u, 5220u, false));
	assert(tr.unresponsive);

	memset(&tr, 0, sizeof(tr));
	assert(bq25970_qc3_record_pulse(&tr, 1, 8200u, 8210u, true));
	assert(bq25970_qc3_record_pulse(&tr, 1, 8210u, 8210u, true));
	assert(bq25970_qc3_record_pulse(&tr, 1, 8210u, 8210u, true));
	assert(tr.at_ceiling && !tr.unresponsive && tr.stall_count == 0u);

	assert(bq25970_qc3_record_pulse(&tr, -1, 8210u, 8000u, true));
	assert(!tr.at_ceiling && !tr.unresponsive);

	assert(bq25970_qc3_record_pulse(&tr, -1, 8000u, 7990u, true));
	assert(bq25970_qc3_record_pulse(&tr, -1, 7990u, 7990u, true));
	assert(!bq25970_qc3_record_pulse(&tr, -1, 7990u, 7990u, true));
	assert(tr.unresponsive);

	memset(&tr, 0, sizeof(tr));
	for (unsigned i = 0; i < BQ25970_QC3_MAX_RAMP_PULSES; i++) {
		assert(bq25970_qc3_record_pulse(&tr, 1, 5000u + i * 100u, 5100u + i * 100u, false));
	}
	assert(!bq25970_qc3_record_pulse(&tr, 1, 8000u, 8200u, false));
	assert(tr.unresponsive);
}

static void
test_smb5_cp_handoff(void)
{
	struct smb5_spmi_owners owners = {
		.system_ee = 0u,
		.chgr_found = true,
		.dcdc_found = true,
		.usbin_found = true,
		.chgr_owner = 0u,
		.dcdc_owner = 0u,
		.usbin_owner = 0u,
		.chgr_writable = true,
		.dcdc_writable = true,
		.usbin_writable = true,
	};
	struct fake_smb5 s = { 0 };
	assert(smb5_prepare_charge_pump(&owners, SMB5_USBIN_HVDCP_ENABLE | 0x40u,
	    BQ25970_SMB5_RAMP_ICL_MA, fake_smb5_write, &s));
	assert((s.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(s.allow == SMB5_ADAPTER_ALLOW_5V_TO_9V);
	assert(s.icl == BQ25970_SMB5_RAMP_ICL_MA / SMB5_CURRENT_STEP_MA);
	assert(!smb5_prepare_charge_pump(&owners, 0u, 0u, fake_smb5_write, &s));

	memset(&s, 0, sizeof(s));
	assert(smb5_prepare_qc3_charge_pump(&owners, SMB5_USBIN_HVDCP_AUTONOMOUS,
	    BQ25970_SMB5_RAMP_ICL_MA, fake_smb5_write, &s));
	assert((s.options & SMB5_USBIN_HVDCP_ENABLE) != 0);
	assert((s.options & SMB5_USBIN_HVDCP_AUTH_ALG) != 0);
	assert((s.options & SMB5_USBIN_HVDCP_AUTONOMOUS) == 0);
	assert(s.allow == SMB5_ADAPTER_ALLOW_5V_TO_9V);
	assert(s.icl == BQ25970_SMB5_RAMP_ICL_MA / SMB5_CURRENT_STEP_MA);

	assert(smb5_qc3_pulse(&owners, true, fake_smb5_write, &s));
	assert(s.hvdcp_cmd == SMB5_HVDCP_SINGLE_INC);
	assert(smb5_qc3_pulse(&owners, false, fake_smb5_write, &s));
	assert(s.hvdcp_cmd == SMB5_HVDCP_SINGLE_DEC);

	assert(!smb5_apply_qc2_9v_fallback(&owners, 0u, 42, 0u, SMB5_JEITA_REQUIRED, fake_smb5_write, &s));
	assert(!smb5_apply_qc2_9v_fallback(&owners, 0u, 25, SMB5_TEMP_SOFT_HOT, SMB5_JEITA_REQUIRED, fake_smb5_write, &s));
	assert(!smb5_apply_qc2_9v_fallback(&owners, 0u, 25, 0u, 0u, fake_smb5_write, &s));
	assert(smb5_apply_qc2_9v_fallback(&owners, 0u, 25, 0u, SMB5_JEITA_REQUIRED, fake_smb5_write, &s));
	assert(s.allow == SMB5_ADAPTER_ALLOW_5V_9V);
	assert(s.icl == SMB5_QC2_9V_ICL_MA / SMB5_CURRENT_STEP_MA);
	assert(s.fcc == SMB5_FAST_FCC_MAX_MA / SMB5_CURRENT_STEP_MA);
	assert(s.hvdcp_cmd == SMB5_HVDCP_FORCE_9V);

	assert(smb5_force_5v_and_reset(&owners, s.options, fake_smb5_write, &s));
	assert(s.hvdcp_cmd == SMB5_HVDCP_FORCE_5V);
	assert((s.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(s.allow == SMB5_ADAPTER_ALLOW_5V);
	assert(s.icl == SMB5_SAFE_ICL_MA / SMB5_CURRENT_STEP_MA);
}

static void
test_board_wiring_and_ln8000_detect(void)
{
	assert(bq25970_bus_config_valid(0x00890000u, 0x66u, 51u, 52u));
	assert(!bq25970_bus_config_valid(0u, 0x66u, 51u, 52u));
	assert(!bq25970_bus_config_valid(0x00890004u, 0x66u, 51u, 52u));
	assert(!bq25970_bus_config_valid(0x00890000u, 0x00u, 51u, 52u));
	assert(!bq25970_bus_config_valid(0x00890000u, 0x07u, 51u, 52u));
	assert(!bq25970_bus_config_valid(0x00890000u, 0x78u, 51u, 52u));
	assert(!bq25970_bus_config_valid(0x00890000u, 0x66u, 51u, 51u));

	struct fake_bq f = { 0 };
	struct bq25970_i2c_ops ops = {
		.read_byte = fake_bq_read,
		.write_byte = fake_bq_write,
		.ctx = &f,
	};
	uint8_t id = 0;

	f.regs[LN8000_REG_DEVICE_ID] = LN8000_DEVICE_ID;
	assert(bq25970_probe_ln8000_id(&ops, LN8000_ADDR_DEFAULT, &id));
	assert(id == LN8000_DEVICE_ID);
	assert(f.writes == 0);

	assert(!bq25970_probe_ln8000_id(&ops, 0x00u, &id));
	f.regs[LN8000_REG_DEVICE_ID] = 0xffu;
	assert(!bq25970_probe_ln8000_id(&ops, LN8000_ADDR_DEFAULT, &id));
	f.fail_read = true;
	assert(!bq25970_probe_ln8000_id(&ops, LN8000_ADDR_DEFAULT, &id));
	assert(f.writes == 0);
}

static void
test_ln8000_driver_and_policy(void)
{
	assert(ln8000_encode_vbat_float(3000u) == 0x00u);
	assert(ln8000_encode_vbat_float(4362u) == 127u);
	assert(ln8000_encode_vbat_float(5200u) == 0xffu);

	assert(ln8000_encode_iin_limit(800u) == 10u);
	assert(ln8000_encode_iin_limit(3500u) == 56u);
	assert(ln8000_encode_iin_limit(2000u) == 26u);
	assert(ln8000_encode_iin_limit(10000u) == 127u);

	assert(ln8000_encode_vac_ovp(6500u) == LN8000_VAC_OVP_6P5V);
	assert(ln8000_encode_vac_ovp(10500u) == LN8000_VAC_OVP_11V);
	assert(ln8000_encode_vac_ovp(12000u) == LN8000_VAC_OVP_12V);
	assert(ln8000_encode_vac_ovp(13000u) == LN8000_VAC_OVP_13V);

	struct fake_bq f = { 0 };
	struct bq25970_dev dev = {
		.ops = { .read_byte = fake_bq_read, .write_byte = fake_bq_write, .ctx = &f },
		.addr = LN8000_ADDR_DEFAULT,
	};

	f.regs[LN8000_REG_DEVICE_ID] = 0x00u;
	assert(!ln8000_probe(&dev));
	assert(dev.chip == BQ_CHIP_NONE && !dev.present);

	f.regs[LN8000_REG_DEVICE_ID] = LN8000_DEVICE_ID;
	f.regs[LN8000_REG_FAULT_CTRL] = LN8000_FAULT_DISABLE_IIN_OCP | LN8000_FAULT_DISABLE_VBAT_OV |
	    LN8000_FAULT_DISABLE_VAC_OV | LN8000_FAULT_DISABLE_VIN_OV;
	f.regs[LN8000_REG_RECOVERY_CTRL] = 0xf3u;
	assert(ln8000_probe(&dev));
	assert(dev.present && dev.chip == BQ_CHIP_LN8000 && !dev.initialized && !dev.enabled);
	assert(!bq25970_set_charge_enable(&dev, true));

	assert(bq25970_init_safe(&dev, false));
	assert(dev.initialized && !dev.enabled);
	assert((f.regs[LN8000_REG_SYS_CTRL] & LN8000_SYS_STANDBY_EN) != 0);
	assert((f.regs[LN8000_REG_SYS_CTRL] & LN8000_SYS_EN_1TO1) == 0);
	assert(f.regs[LN8000_REG_V_FLOAT_CTRL] == ln8000_encode_vbat_float((BQ25970_SAFE_BAT_OVP_MV * 100u) / 102u));
	assert(((f.regs[LN8000_REG_GLITCH_CTRL] >> 2) & 0x03u) == LN8000_VAC_OVP_11V);
	assert((f.regs[LN8000_REG_IIN_CTRL] & 0x7fu) == ln8000_encode_iin_limit(BQ25970_SAFE_BUS_OCP_SINGLE_MA));
	assert((f.regs[LN8000_REG_FAULT_CTRL] & (LN8000_FAULT_DISABLE_IIN_OCP | LN8000_FAULT_DISABLE_VBAT_OV |
	    LN8000_FAULT_DISABLE_VAC_OV | LN8000_FAULT_DISABLE_VIN_OV)) == 0);
	assert((f.regs[LN8000_REG_REGULATION_CTRL] & LN8000_REG_TEMP_MAX_EN) != 0);
	assert(f.regs[LN8000_REG_TIMER_CTRL] == 0);
	assert(f.regs[LN8000_REG_ADC_CFG] == LN8000_ADC_CFG_ALL);
	assert((f.regs[LN8000_REG_ADC_CTRL] & 0xe0u) == LN8000_ADC_MODE_NORMAL);
	assert((f.regs[LN8000_REG_CHARGE_CTRL] & LN8000_CHG_CTRL_SW_INIT) != 0);

	assert(!bq25970_pet_watchdog(&dev));
	assert(ln8000_limit_input(&dev, 1800u) && f.regs[0x1b] == 36);
	assert(ln8000_limit_input(&dev, 3000u) && f.regs[0x1b] == 56);
	assert((f.regs[0x1c] & 0x36u) == 0x06u);
	assert((f.regs[0x21] & 0x7cu) == 0);
	f.regs[0x28]++;
	assert(!bq25970_set_charge_enable(&dev, true));
	f.regs[0x28]--;
	f.regs[LN8000_REG_FAULT2_STS] = LN8000_FAULT2_VOLT_FAULT;
	struct bq25970_telemetry standby;
	assert(bq25970_read_telemetry(&dev, &standby) && !standby.voltage_fault);
	assert(bq25970_set_charge_enable(&dev, true));
	assert(f.regs[LN8000_REG_FAULT2_STS] == 0);
	assert(f.regs[0x26] == 0x80u);
	assert(!bq25970_pet_watchdog(&dev));
	struct bq25970_telemetry start = { .switching = true, .vbus_mv = 8040, .vbat_mv = 3900, .ibus_ma = 300 };
	assert(!ln8000_arm_reverse_protection(&dev, &start));
	start.vbus_mv = 8120;
	start.ibus_ma = 200;
	assert(!ln8000_arm_reverse_protection(&dev, &start));
	start.ibus_ma++;
	assert(ln8000_arm_reverse_protection(&dev, &start));
	assert((f.regs[0x1e] & 0x0d) == 4);
	assert(bq25970_pet_watchdog(&dev));
	assert(ln8000_limit_input(&dev, 1500u) && f.regs[0x1b] == 30);
	assert(ln8000_limit_input(&dev, 3000u) && f.regs[0x1b] == 30);
	assert(dev.enabled);
	assert((f.regs[LN8000_REG_SYS_CTRL] & (LN8000_SYS_STANDBY_EN | LN8000_SYS_EN_1TO1)) == 0);

	assert(bq25970_set_charge_enable(&dev, false));
	assert(!dev.enabled);
	assert((f.regs[LN8000_REG_SYS_CTRL] & LN8000_SYS_STANDBY_EN) != 0);

	f.force_chg_clear = true;
	assert(!bq25970_set_charge_enable(&dev, true));
	assert(dev.enabled);
	f.force_chg_clear = false;
	assert(bq25970_set_charge_enable(&dev, false));
	assert(bq25970_set_charge_enable(&dev, true));
	f.fail_write = true;
	assert(!bq25970_set_charge_enable(&dev, false) && dev.enabled);
	f.fail_write = false;
	f.stuck_switching = true;
	assert(!bq25970_set_charge_enable(&dev, false) && dev.enabled);
	assert(f.regs[0x26] == 0x80);
	f.stuck_switching = false;
	assert(bq25970_set_charge_enable(&dev, false) && !dev.enabled);
	assert(f.regs[0x26] == 0);
	assert(bq25970_set_charge_enable(&dev, true));

	unsigned raw_iin = 500u;
	unsigned raw_vin = 505u;
	unsigned raw_vbat = 780u;
	unsigned raw_tdie = 835u;
	f.regs[LN8000_REG_ADC01_STS] = (uint8_t)(raw_iin & 0xffu);
	f.regs[LN8000_REG_ADC02_STS] = (uint8_t)((raw_iin >> 8) & 0x03u);
	f.regs[LN8000_REG_ADC03_STS] = (uint8_t)((raw_vin & 0x0fu) << 4);
	f.regs[LN8000_REG_ADC04_STS] = (uint8_t)((raw_vin >> 4) & 0x3fu);
	f.regs[LN8000_REG_ADC06_STS] = (uint8_t)(raw_vbat & 0xffu);
	f.regs[LN8000_REG_ADC07_STS] = (uint8_t)(((raw_vbat >> 8) & 0x03u) | ((raw_tdie & 0x3fu) << 2));
	f.regs[LN8000_REG_ADC08_STS] = (uint8_t)((raw_tdie >> 6) & 0x0fu);
	f.regs[LN8000_REG_SYS_STS] = LN8000_SYS_STS_SWITCHING;

	struct bq25970_telemetry tel = { 0 };
	assert(bq25970_read_telemetry(&dev, &tel));
	assert((f.regs[LN8000_REG_TIMER_CTRL] & LN8000_TIMER_PAUSE_ADC) == 0);
	assert(tel.ibus_ma == (500u * 4890u) / 1000u);
	assert(tel.ibat_ma == tel.ibus_ma * 2u);
	assert(tel.vbus_mv == 8080u);
	assert(tel.vbat_mv == 3900u);
	assert(tel.tdie_c == 43);
	assert(tel.switching);
	assert(tel.flt_stat == 0u && tel.temp_flt == 0u);

	struct bq25970_inputs in = make_safe_inputs();
	in.tel = tel;
	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS && d.enable_cp);
	assert(d.target_vbus_mv == in.negotiated_mv + BQ25970_PPS_STEP_MV);

	f.regs[LN8000_REG_FAULT1_STS] = LN8000_FAULT1_VBAT_OV;
	assert(bq25970_read_telemetry(&dev, &tel));
	assert((tel.flt_stat & BQ25970_FLT_BAT_OVP) != 0);
	in.tel = tel;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT);

	f.regs[LN8000_REG_FAULT1_STS] = 0u;
	f.regs[LN8000_REG_FAULT2_STS] = LN8000_FAULT2_IIN_OC;
	assert(bq25970_read_telemetry(&dev, &tel));
	assert((tel.flt_stat & BQ25970_FLT_BUS_OCP) != 0);

	f.regs[LN8000_REG_FAULT2_STS] = 0u;
	f.regs[LN8000_REG_SAFETY_STS] = LN8000_SAFETY_TEMP_MAX;
	assert(bq25970_read_telemetry(&dev, &tel));
	assert((tel.flt_stat & BQ25970_FLT_TSHUT) != 0);
	assert((tel.temp_flt & BQ25970_TEMP_TDIE_FLT) != 0);
	assert((tel.conv_state & BQ25970_CONV_TSHUT_FLT) != 0);

	f.regs[LN8000_REG_SAFETY_STS] = 0u;
	f.regs[LN8000_REG_FAULT1_STS] = LN8000_FAULT1_WDT;
	assert(bq25970_read_telemetry(&dev, &tel));
	assert((tel.flt_stat & BQ25970_FLT_CRITICAL_MASK) != 0);
	f.regs[0x05] = 0;
	for (unsigned bit = 0; bit < 7; bit++) {
		f.regs[0x05] = 1u << bit;
		assert(bq25970_read_telemetry(&dev, &in.tel) && in.tel.voltage_fault);
		assert(bq25970_policy_step(BQ_PHASE_ACTIVE, &in).action == BQ_ACT_ABORT_FAULT);
	}
	f.regs[0x05] = 0;
	f.regs[0x06] = 0x20;
	assert(bq25970_read_telemetry(&dev, &in.tel) && in.tel.voltage_fault);
	f.regs[0x06] = 0;
	f.regs[0x04] = 4;
	assert(bq25970_read_telemetry(&dev, &in.tel) && in.tel.flt_stat);
	f.regs[0x04] = 0;
	f.fail_reg = 0x0f;
	assert(!bq25970_read_telemetry(&dev, &tel));
	assert(f.regs[0x26] == 0x80);
	f.fail_reg = 0;
	f.regs[0x26] |= 2;
	assert(!bq25970_read_telemetry(&dev, &tel));
	f.fail_write = true;
	assert(!bq25970_init_safe(&dev, false) && !dev.initialized && dev.enabled);
}

static bool
fake_otg_write(void *ctx, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	uint8_t *cmd = (uint8_t *)ctx;
	if (target != SMB5_TARGET_DCDC || reg != DCDC_OTG_COMMAND) {
		return false;
	}
	*cmd = value;
	return true;
}

static void
test_otg_interlock(void)
{
	struct bq25970_inputs in = make_safe_inputs();
	in.otg_active = true;
	assert(bq25970_policy_step(BQ_PHASE_IDLE, &in).action == BQ_ACT_ABORT_FAULT);
	in.tel.switching = false;
	in.tel.vbus_mv = 5000u;

	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.action == BQ_ACT_IDLE && !d.enable_cp);

	d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);

	d = bq25970_policy_step(BQ_PHASE_QC3_RAMPING, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);

	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_ABORT_FAULT && !d.enable_cp);

	struct smb5_spmi_owners owners = {
		.system_ee = 0u,
		.dcdc_found = true,
		.dcdc_owner = 0u,
		.dcdc_writable = true,
	};
	struct smb5_otg_context otg = {
		.attachment = TYPEC_PARTNER_SINK,
		.typec_misc = TYPEC_ATTACHED | TYPEC_DEBOUNCED | TYPEC_LOCAL_SOURCE,
		.typec_sm = TYPEC_VSAFE0V,
		.otg_cmd = 0u,
		.otg_cfg = 0u,
		.dcdc_rt_sts = 0u,
		.host_requested = true,
		.usbnet_active = false,
		.boost_active = false,
		.cp_active = true,
	};
	uint8_t otg_cmd = 0u;
	assert(!usbhost_otg_desired(&otg));
	struct smb5_otg_result res = smb5_apply_otg_vbus(&owners, &otg, fake_otg_write, &otg_cmd);
	assert(!res.desired && !res.enabled && !res.changed && res.writes == 0u);

	otg.otg_cmd = DCDC_OTG_ENABLE;
	otg.boost_active = true;
	otg_cmd = DCDC_OTG_ENABLE;
	res = smb5_apply_otg_vbus(&owners, &otg, fake_otg_write, &otg_cmd);
	assert(!res.desired && !res.enabled && res.changed && res.ok && otg_cmd == 0u);

	otg.cp_active = false;
	otg.otg_cmd = 0u;
	otg.boost_active = false;
	assert(usbhost_otg_desired(&otg));
	res = smb5_apply_otg_vbus(&owners, &otg, fake_otg_write, &otg_cmd);
	assert(res.desired && res.enabled && res.changed && res.ok && otg_cmd == DCDC_OTG_ENABLE);
}

static void
test_voltage_interlocks(void)
{
	for (unsigned bus = 4000; bus <= 11000; bus++) {
		struct bq25970_inputs in = make_safe_inputs();
		in.tel.switching = false;
		in.tel.vbus_mv = bus;
		struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
		assert(d.enable_cp == (bus >= 8150 && bus <= 8400));
		in.qc3_available = true;
		in.pps_available = false;
		d = bq25970_policy_step(BQ_PHASE_QC3_RAMPING, &in);
		assert(d.enable_cp == (bus >= 8050 && bus <= 8200));
	}
	struct bq25970_inputs in = make_safe_inputs();
	in.tel.switching = false;
	assert(bq25970_policy_step(BQ_PHASE_ACTIVE, &in).action == BQ_ACT_ABORT_FAULT);
	in.negotiated_ma = 0;
	assert(!bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in).enable_cp);
	assert(bq25970_policy_step(BQ_PHASE_IDLE, &in).action == BQ_ACT_ABORT_FAULT);
	in.negotiated_ma = 3000;
	in.tel.voltage_fault = true;
	assert(!bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in).enable_cp);
	in.tel.voltage_fault = false;
	in.temp_c = 43;
	assert(!bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in).enable_cp);
	in = make_safe_inputs();
	in.tel.vbat_mv = 0;
	assert(!bq25970_policy_step(BQ_PHASE_ACTIVE, &in).enable_cp);
	in = make_safe_inputs();
	in.tel.ibus_ma = 3001;
	assert(!bq25970_policy_step(BQ_PHASE_ACTIVE, &in).enable_cp);
	in = make_safe_inputs();
	in.active_source = BQ_SRC_QC3;
	in.qc3_available = true;
	in.tel.vbus_mv = 8099;
	assert(!bq25970_policy_step(BQ_PHASE_ACTIVE, &in).enable_cp);
	assert(SMB5_TEMP_HARD_MASK == 0x0cu);
	assert(smb5_pump_ready(0x10, 0, 1, 0, 0, 0x1b));
	for (unsigned bit = 0; bit < 6; bit++) {
		assert(!smb5_pump_ready(0x10, 0, 1, 0, 1u << bit, 0x1b));
		assert(!smb5_pump_ready(0x10 ^ (1u << bit), 0, 1, 0, 0, 0x1b));
	}
	assert(!smb5_pump_ready(0x10, 2, 1, 0, 0, 0x1b));
	assert(!smb5_pump_ready(0x10, 0, 0, 0, 0, 0x1b));
	assert(!smb5_pump_ready(0x10, 0, 1, 1, 0, 0x1b));
}

int
main(void)
{
	test_encodings();
	test_voltage_interlocks();
	test_probe_init_and_telemetry();
	test_policy_lifecycle_and_safety();
	test_qc3_policy_and_regulation();
	test_qc3_pulse_tracker();
	test_fixed_pd_9v();
	test_pps_current_regulation();
	test_pd_rx_handoff();
	test_pd_pps_and_phy();
	test_smb5_cp_handoff();
	test_board_wiring_and_ln8000_detect();
	test_ln8000_driver_and_policy();
	test_otg_interlock();
	printf("bq25970_test: ok\n");
	return 0;
}
