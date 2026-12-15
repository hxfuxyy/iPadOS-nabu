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
	unsigned writes;
};

static bool
fake_bq_read(void *ctx, uint8_t addr, uint8_t reg, uint8_t *val)
{
	struct fake_bq *f = (struct fake_bq *)ctx;
	(void)addr;
	if (f->fail_read || reg >= sizeof(f->regs)) {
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
	assert(bq25970_encode_bat_ovp(4450u) == 95u);
	assert(bq25970_encode_bat_ovp(5000u) == 127u);

	assert(bq25970_encode_bat_ocp(1000u) == 0u);
	assert(bq25970_encode_bat_ocp(6500u) == 45u);
	assert(bq25970_encode_bat_ocp(20000u) == 127u);

	assert(bq25970_encode_bus_ovp(5000u) == 0u);
	assert(bq25970_encode_bus_ovp(10500u) == 90u);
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
	f.regs[BQ25970_REG_CHG_CTRL] = 0x06u;
	assert(bq25970_probe(&dev));
	assert(bq25970_init_safe(&dev, false));
	assert(dev.initialized && !dev.enabled);
	assert((f.regs[BQ25970_REG_CHG_CTRL] & BQ25970_CHG_EN) == 0);
	assert((f.regs[BQ25970_REG_CHG_CTRL] & BQ25970_VOUT_OVP_DIS) == 0);
	assert((f.regs[BQ25970_REG_CHG_CTRL] & 0x06u) == 0x06u);
	assert((f.regs[BQ25970_REG_CTRL_1] & BQ25970_CTRL1_WD_DIS) == 0);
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
		.negotiated_mv = 8080u,
		.negotiated_ma = 3000u,
		.tel = {
			.vbus_mv = 8080u,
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
	in.tel.vbus_mv = 5000u;
	in.negotiated_mv = 5000u;

	struct bq25970_decision d = bq25970_policy_step(BQ_PHASE_IDLE, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS);
	assert(d.target_vbus_mv == 8080u);
	assert(d.target_ibus_ma == 3000u);
	assert(!d.enable_cp);
	assert(d.smb5_allow_9v);
	assert(d.smb5_icl_ma == BQ25970_SMB5_CP_ICL_MA);

	d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
	assert(d.action == BQ_ACT_NEGOTIATE_PPS);
	assert(!d.enable_cp);

	in.tel.vbus_mv = 8080u;
	in.negotiated_mv = 8080u;
	d = bq25970_policy_step(BQ_PHASE_PPS_REQUESTED, &in);
	assert(d.action == BQ_ACT_ENABLE_CP);
	assert(d.enable_cp);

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
	d = bq25970_policy_step(BQ_PHASE_COOLDOWN, &in);
	assert(d.action == BQ_ACT_IDLE);
}

struct fake_pd_phy {
	uint8_t regs[0xc0];
	unsigned writes;
};

static bool
fake_pd_read(void *ctx, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	struct fake_pd_phy *p = (struct fake_pd_phy *)ctx;
	if ((unsigned)reg + count > sizeof(p->regs)) {
		return false;
	}
	memcpy(bytes, p->regs + reg, count);
	return true;
}

static bool
fake_pd_write(void *ctx, uint8_t reg, uint8_t value)
{
	struct fake_pd_phy *p = (struct fake_pd_phy *)ctx;
	if (reg >= sizeof(p->regs)) {
		return false;
	}
	p->regs[reg] = value;
	p->writes++;
	return true;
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

	struct fake_pd_phy phy = { 0 };
	assert(pd_phy_enable_rx(fake_pd_write, &phy));
	assert(phy.regs[PDPHY_ENABLE] == 0x01u);
	assert(pd_phy_send_frame(fake_pd_write, &phy, &req));
	assert(phy.regs[PDPHY_TX_SIZE] == 5u);
	assert(memcmp(phy.regs + PDPHY_TX_BUFFER, req.bytes, 6u) == 0);

	phy.regs[PDPHY_RX_SIZE] = (uint8_t)(ctrl.length - 1u);
	phy.regs[PDPHY_RX_STATUS] = 0x00u;
	phy.regs[PDPHY_RX_ACK] = 0x01u;
	phy.regs[PDPHY_FRAME_FILTER] = 0x01u;
	memcpy(phy.regs + PDPHY_RX_BUFFER, ctrl.bytes, ctrl.length);
	struct pd_frame popped;
	assert(pd_phy_rx_pop(fake_pd_read, fake_pd_write, &phy, &popped) == PD_FRAME);
	assert(pd_is_ctrl_msg(pd_header(&popped), PD_CTRL_ACCEPT));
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
	assert(d.smb5_icl_ma == BQ25970_SMB5_CP_ICL_MA);
	assert(d.target_vbus_mv == 8080u);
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
	in.tel.ibus_ma = 1400u;
	in.tel.ibat_ma = 2700u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == 1 && d.enable_cp);

	in.qc3_at_ceiling = true;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_RUN_CP && d.enable_cp);
	in.qc3_at_ceiling = false;

	in.tel.ibus_ma = 1950u;
	in.tel.ibat_ma = 3800u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_RUN_CP && d.enable_cp);

	in.tel.ibus_ma = 2300u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == -1 && d.enable_cp);

	in.tel.ibus_ma = 1800u;
	in.tel.ibat_ma = 4800u;
	d = bq25970_policy_step(BQ_PHASE_ACTIVE, &in);
	assert(d.action == BQ_ACT_STEP_QC3 && d.qc3_step_dir == -1 && d.enable_cp);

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
	    BQ25970_SMB5_CP_ICL_MA, fake_smb5_write, &s));
	assert((s.options & SMB5_USBIN_HVDCP_ENABLE) == 0);
	assert(s.allow == SMB5_ADAPTER_ALLOW_5V_9V);
	assert(s.icl == BQ25970_SMB5_CP_ICL_MA / SMB5_CURRENT_STEP_MA);
	assert(!smb5_prepare_charge_pump(&owners, 0u, 0u, fake_smb5_write, &s));

	memset(&s, 0, sizeof(s));
	assert(smb5_prepare_qc3_charge_pump(&owners, SMB5_USBIN_HVDCP_AUTONOMOUS,
	    BQ25970_SMB5_CP_ICL_MA, fake_smb5_write, &s));
	assert((s.options & SMB5_USBIN_HVDCP_ENABLE) != 0);
	assert((s.options & SMB5_USBIN_HVDCP_AUTH_ALG) != 0);
	assert((s.options & SMB5_USBIN_HVDCP_AUTONOMOUS) == 0);
	assert(s.allow == SMB5_ADAPTER_ALLOW_5V_TO_12V);
	assert(s.icl == BQ25970_SMB5_CP_ICL_MA / SMB5_CURRENT_STEP_MA);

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

int
main(void)
{
	test_encodings();
	test_probe_init_and_telemetry();
	test_policy_lifecycle_and_safety();
	test_qc3_policy_and_regulation();
	test_qc3_pulse_tracker();
	test_pd_pps_and_phy();
	test_smb5_cp_handoff();
	test_board_wiring_and_ln8000_detect();
	printf("bq25970_test: ok\n");
	return 0;
}
