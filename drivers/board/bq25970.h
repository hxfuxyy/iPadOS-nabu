#ifndef HAKIOS_BQ25970_H
#define HAKIOS_BQ25970_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BQ25970_ADDR_MASTER             0x66u
#define BQ25970_ADDR_SLAVE              0x65u

#define BQ25970_PART_NUM_BQ25970        0x00u
#define BQ25970_PART_NUM_SC8551         0x03u

#define LN8000_ADDR_DEFAULT             0x51u
#define LN8000_REG_DEVICE_ID            0x00u
#define LN8000_DEVICE_ID                0x42u

#define BQ25970_REG_BAT_OVP             0x00u
#define BQ25970_REG_BAT_OVP_ALM         0x01u
#define BQ25970_REG_BAT_OCP             0x02u
#define BQ25970_REG_BAT_OCP_ALM         0x03u
#define BQ25970_REG_BAT_UCP_ALM         0x04u
#define BQ25970_REG_AC_OVP              0x05u
#define BQ25970_REG_BUS_OVP             0x06u
#define BQ25970_REG_BUS_OVP_ALM         0x07u
#define BQ25970_REG_BUS_OCP             0x08u
#define BQ25970_REG_BUS_OCP_ALM         0x09u
#define BQ25970_REG_TEMP_FLT            0x0au
#define BQ25970_REG_CTRL_1              0x0bu
#define BQ25970_REG_CHG_CTRL            0x0cu
#define BQ25970_REG_INT_STAT            0x0du
#define BQ25970_REG_INT_FLAG            0x0eu
#define BQ25970_REG_INT_MASK            0x0fu
#define BQ25970_REG_FLT_STAT            0x10u
#define BQ25970_REG_FLT_FLAG            0x11u
#define BQ25970_REG_FLT_MASK            0x12u
#define BQ25970_REG_PART_INFO           0x13u
#define BQ25970_REG_ADC_CTRL            0x14u
#define BQ25970_REG_ADC_FN_DIS          0x15u
#define BQ25970_REG_IBUS_ADC1           0x16u
#define BQ25970_REG_VBUS_ADC1           0x18u
#define BQ25970_REG_VAC_ADC1            0x1au
#define BQ25970_REG_VOUT_ADC1           0x1cu
#define BQ25970_REG_VBAT_ADC1           0x1eu
#define BQ25970_REG_IBAT_ADC1           0x20u
#define BQ25970_REG_TSBUS_ADC1          0x22u
#define BQ25970_REG_TSBAT_ADC1          0x24u
#define BQ25970_REG_TDIE_ADC1           0x26u
#define BQ25970_REG_CONVERTER_STATE     0x2au

#define BQ25970_CTRL1_REG_RST           (1u << 7)
#define BQ25970_CTRL1_FSW_375KHZ        (3u << 4)
#define BQ25970_CTRL1_FSW_500KHZ        (4u << 4)
#define BQ25970_CTRL1_WD_TIMEOUT_FLAG   (1u << 3)
#define BQ25970_CTRL1_WD_DIS            (1u << 2)
#define BQ25970_CTRL1_WD_5S             0x02u
#define BQ25970_CTRL1_WD_30S            0x03u

#define BQ25970_CHG_EN                  (1u << 7)
#define BQ25970_VOUT_OVP_DIS            (1u << 6)
#define BQ25970_SS_TIMEOUT_100MS        (3u << 1)

#define BQ25970_ADC_EN                  (1u << 7)
#define BQ25970_ADC_AVG                 (1u << 5)

#define BQ25970_CONV_TSHUT_FLT          (1u << 7)
#define BQ25970_CONV_VBUS_ERR_LO        (1u << 2)
#define BQ25970_CONV_VBUS_ERR_HI        (1u << 1)
#define BQ25970_CONV_SWITCHING          (1u << 0)

#define BQ25970_FLT_VOUT_OVP            (1u << 7)
#define BQ25970_FLT_BAT_OVP             (1u << 6)
#define BQ25970_FLT_BAT_OCP             (1u << 5)
#define BQ25970_FLT_BUS_OVP             (1u << 4)
#define BQ25970_FLT_BUS_OCP             (1u << 3)
#define BQ25970_FLT_BUS_UCP             (1u << 2)
#define BQ25970_FLT_CONV_OCP            (1u << 1)
#define BQ25970_FLT_TSHUT               (1u << 0)
#define BQ25970_FLT_CRITICAL_MASK       (BQ25970_FLT_VOUT_OVP | BQ25970_FLT_BAT_OVP | \
					 BQ25970_FLT_BAT_OCP | BQ25970_FLT_BUS_OVP | \
					 BQ25970_FLT_BUS_OCP | BQ25970_FLT_CONV_OCP | \
					 BQ25970_FLT_TSHUT)

#define BQ25970_TEMP_TDIE_FLT           (1u << 7)
#define BQ25970_TEMP_TSBUS_FLT          (1u << 4)
#define BQ25970_TEMP_TSBAT_FLT          (1u << 1)
#define BQ25970_TEMP_CRITICAL_MASK      (BQ25970_TEMP_TDIE_FLT | BQ25970_TEMP_TSBUS_FLT | \
					 BQ25970_TEMP_TSBAT_FLT)

#define BQ25970_SAFE_BAT_OVP_MV         4450u
#define BQ25970_SAFE_BAT_OVP_ALM_MV     4380u
#define BQ25970_SAFE_BAT_OCP_SINGLE_MA  6500u
#define BQ25970_SAFE_BAT_OCP_DUAL_MA    3500u
#define BQ25970_SAFE_BUS_OVP_MV         10500u
#define BQ25970_SAFE_BUS_OVP_ALM_MV     10000u
#define BQ25970_SAFE_BUS_OCP_SINGLE_MA  3500u
#define BQ25970_SAFE_BUS_OCP_DUAL_MA    2000u
#define BQ25970_SAFE_AC_OVP_MV          12000u

#define BQ25970_ENTRY_VBAT_MIN_MV       3400u
#define BQ25970_ENTRY_VBAT_MAX_MV       4320u
#define BQ25970_TAPER_VBAT_MV           4350u
#define BQ25970_ABORT_VBAT_MV           4400u
#define BQ25970_ENTRY_SOC_MIN           5
#define BQ25970_ENTRY_SOC_MAX           85
#define BQ25970_EXIT_SOC_MAX            90
#define BQ25970_ENTRY_TEMP_MIN_C        15
#define BQ25970_ENTRY_TEMP_MAX_C        42
#define BQ25970_RUN_TEMP_MIN_C          10
#define BQ25970_RUN_TEMP_MAX_C          45
#define BQ25970_DERATE_TEMP_C           38
#define BQ25970_TDIE_MAX_C              80
#define BQ25970_VBUS_HEADROOM_MV        280u
#define BQ25970_VBUS_MIN_MV             7200u
#define BQ25970_VBUS_MAX_MV             9600u
#define BQ25970_VBUS_ABORT_MV           10200u
#define BQ25970_MAX_IBUS_MA             3000u
#define BQ25970_DERATE_IBUS_MA          2000u
#define BQ25970_MIN_IBUS_MA             1000u
#define BQ25970_SMB5_CP_ICL_MA          100u
#define BQ25970_FAULT_COOLDOWN_MS       30000u
#define BQ25970_QC3_STEP_MV             200u
#define BQ25970_QC3_MAX_IBUS_MA         2000u
#define BQ25970_QC3_DERATE_IBUS_MA      1500u
#define BQ25970_QC3_MAX_IBAT_MA         4400u
#define BQ25970_QC3_DERATE_IBAT_MA      3200u
#define BQ25970_QC3_IBUS_HYST_MA        150u
#define BQ25970_QC3_IBAT_HYST_MA        300u
#define BQ25970_QC3_PULSE_MIN_DELTA_MV  80u
#define BQ25970_QC3_MAX_STALL_TRIES     3u
#define BQ25970_QC3_MAX_RAMP_PULSES     28u
#define BQ25970_QC3_RAMP_BATCH          4u

typedef bool (*bq25970_read_fn)(void *ctx, uint8_t addr, uint8_t reg, uint8_t *val);
typedef bool (*bq25970_write_fn)(void *ctx, uint8_t addr, uint8_t reg, uint8_t val);

struct bq25970_i2c_ops {
	bq25970_read_fn read_byte;
	bq25970_write_fn write_byte;
	void *ctx;
};

struct bq25970_dev {
	struct bq25970_i2c_ops ops;
	uint8_t addr;
	uint8_t part_info;
	bool present;
	bool initialized;
	bool enabled;
};

struct bq25970_telemetry {
	unsigned vbus_mv;
	unsigned ibus_ma;
	unsigned vbat_mv;
	unsigned ibat_ma;
	int tdie_c;
	uint8_t flt_stat;
	uint8_t flt_flag;
	uint8_t temp_flt;
	uint8_t conv_state;
	bool switching;
};

enum bq25970_source {
	BQ_SRC_NONE = 0,
	BQ_SRC_PPS,
	BQ_SRC_QC3,
};

enum bq25970_phase {
	BQ_PHASE_IDLE = 0,
	BQ_PHASE_PPS_REQUESTED,
	BQ_PHASE_QC3_RAMPING,
	BQ_PHASE_ACTIVE,
	BQ_PHASE_COOLDOWN,
};

enum bq25970_action {
	BQ_ACT_IDLE = 0,
	BQ_ACT_NEGOTIATE_PPS,
	BQ_ACT_STEP_QC3,
	BQ_ACT_ENABLE_CP,
	BQ_ACT_RUN_CP,
	BQ_ACT_STOP_TAPER,
	BQ_ACT_ABORT_FAULT,
};

struct bq25970_qc3_tracker {
	unsigned stall_count;
	unsigned ramp_pulses;
	bool at_ceiling;
	bool unresponsive;
};

struct bq25970_inputs {
	bool battery_present;
	bool vbus_present;
	bool jeita_ok;
	bool pps_available;
	bool qc3_available;
	bool qc3_at_ceiling;
	bool i2c_ok;
	enum bq25970_source active_source;
	int soc_percent;
	int temp_c;
	unsigned vbat_mv;
	unsigned pps_min_mv;
	unsigned pps_max_mv;
	unsigned pps_max_ma;
	unsigned negotiated_mv;
	unsigned negotiated_ma;
	struct bq25970_telemetry tel;
};

struct bq25970_decision {
	enum bq25970_action action;
	enum bq25970_source source;
	unsigned target_vbus_mv;
	unsigned target_ibus_ma;
	int qc3_step_dir;
	bool enable_cp;
	bool smb5_allow_9v;
	unsigned smb5_icl_ma;
	const char *reason;
};

static inline uint8_t
bq25970_encode_bat_ovp(unsigned mv)
{
	if (mv < 3500u) {
		mv = 3500u;
	}
	if (mv > 4770u) {
		mv = 4770u;
	}
	return (uint8_t)((mv - 3500u) / 10u);
}

static inline uint8_t
bq25970_encode_bat_ocp(unsigned ma)
{
	if (ma < 2000u) {
		ma = 2000u;
	}
	if (ma > 14700u) {
		ma = 14700u;
	}
	return (uint8_t)((ma - 2000u) / 100u);
}

static inline uint8_t
bq25970_encode_bus_ovp(unsigned mv)
{
	if (mv < 6000u) {
		mv = 6000u;
	}
	if (mv > 12350u) {
		mv = 12350u;
	}
	return (uint8_t)((mv - 6000u) / 50u);
}

static inline uint8_t
bq25970_encode_bus_ocp(unsigned ma)
{
	if (ma < 1000u) {
		ma = 1000u;
	}
	if (ma > 4750u) {
		ma = 4750u;
	}
	return (uint8_t)((ma - 1000u) / 250u);
}

static inline uint8_t
bq25970_encode_ac_ovp(unsigned mv)
{
	if (mv < 11000u) {
		mv = 11000u;
	}
	if (mv > 18000u) {
		mv = 18000u;
	}
	return (uint8_t)((mv - 11000u) / 1000u);
}

static inline bool
bq25970_read_u16_be(const struct bq25970_dev *dev, uint8_t reg, uint16_t *out)
{
	uint8_t hi = 0, lo = 0;

	if (dev == NULL || dev->ops.read_byte == NULL || out == NULL) {
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, reg, &hi) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, (uint8_t)(reg + 1u), &lo)) {
		return false;
	}
	*out = (uint16_t)(((uint16_t)hi << 8) | lo);
	return true;
}

static inline bool
bq25970_probe(struct bq25970_dev *dev)
{
	uint8_t part = 0xffu, ctrl1 = 0xffu;

	if (dev == NULL || dev->ops.read_byte == NULL || dev->ops.write_byte == NULL) {
		return false;
	}
	dev->present = false;
	dev->initialized = false;
	dev->enabled = false;
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_PART_INFO, &part) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CTRL_1, &ctrl1)) {
		return false;
	}
	if (part == 0xffu && ctrl1 == 0xffu) {
		return false;
	}
	uint8_t part_num = part & 0x0fu;
	if (part_num != BQ25970_PART_NUM_BQ25970 && part_num != BQ25970_PART_NUM_SC8551) {
		return false;
	}
	dev->part_info = part;
	dev->present = true;
	return true;
}

static inline bool
bq25970_bus_config_valid(uint32_t i2c, uint8_t address, uint8_t sda, uint8_t scl)
{
	if (i2c == 0 || (i2c & 0xfffu) != 0) {
		return false;
	}
	if (address < 0x08u || address > 0x77u) {
		return false;
	}
	if (sda == scl) {
		return false;
	}
	return true;
}

static inline bool
bq25970_probe_ln8000_id(const struct bq25970_i2c_ops *ops, uint8_t addr, uint8_t *id_out)
{
	uint8_t id = 0;

	if (ops == NULL || ops->read_byte == NULL || addr < 0x08u || addr > 0x77u) {
		return false;
	}
	if (!ops->read_byte(ops->ctx, addr, LN8000_REG_DEVICE_ID, &id)) {
		return false;
	}
	if (id_out != NULL) {
		*id_out = id;
	}
	return id == LN8000_DEVICE_ID;
}

static inline bool
bq25970_init_safe(struct bq25970_dev *dev, bool dual_mode)
{
	uint8_t dummy = 0;

	if (dev == NULL || !dev->present || dev->ops.write_byte == NULL || dev->ops.read_byte == NULL) {
		return false;
	}
	unsigned bat_ocp_ma = dual_mode ? BQ25970_SAFE_BAT_OCP_DUAL_MA : BQ25970_SAFE_BAT_OCP_SINGLE_MA;
	unsigned bus_ocp_ma = dual_mode ? BQ25970_SAFE_BUS_OCP_DUAL_MA : BQ25970_SAFE_BUS_OCP_SINGLE_MA;

	uint8_t chg_ctrl = 0;
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &chg_ctrl)) {
		return false;
	}
	chg_ctrl = (uint8_t)(chg_ctrl & ~(BQ25970_CHG_EN | BQ25970_VOUT_OVP_DIS));
	if (!dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, chg_ctrl)) {
		return false;
	}
	dev->enabled = false;

	bool ok = true;
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OVP,
	    bq25970_encode_bat_ovp(BQ25970_SAFE_BAT_OVP_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OVP_ALM,
	    bq25970_encode_bat_ovp(BQ25970_SAFE_BAT_OVP_ALM_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OCP,
	    bq25970_encode_bat_ocp(bat_ocp_ma));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OCP_ALM,
	    bq25970_encode_bat_ocp(bat_ocp_ma - 500u));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_AC_OVP,
	    bq25970_encode_ac_ovp(BQ25970_SAFE_AC_OVP_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OVP,
	    bq25970_encode_bus_ovp(BQ25970_SAFE_BUS_OVP_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OVP_ALM,
	    bq25970_encode_bus_ovp(BQ25970_SAFE_BUS_OVP_ALM_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OCP,
	    bq25970_encode_bus_ocp(bus_ocp_ma));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OCP_ALM,
	    bq25970_encode_bus_ocp(bus_ocp_ma - 250u));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CTRL_1,
	    BQ25970_CTRL1_FSW_500KHZ | BQ25970_CTRL1_WD_5S);
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_ADC_FN_DIS, 0x00u);
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_ADC_CTRL,
	    BQ25970_ADC_EN | BQ25970_ADC_AVG);
	ok = ok && dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_INT_FLAG, &dummy);
	ok = ok && dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_FLT_FLAG, &dummy);
	dev->initialized = ok;
	return ok;
}

static inline bool
bq25970_pet_watchdog(const struct bq25970_dev *dev)
{
	if (dev == NULL || !dev->present || dev->ops.write_byte == NULL) {
		return false;
	}
	return dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CTRL_1,
	    BQ25970_CTRL1_FSW_500KHZ | BQ25970_CTRL1_WD_5S);
}

static inline bool
bq25970_set_charge_enable(struct bq25970_dev *dev, bool enable)
{
	uint8_t cur = 0, want, readback = 0;

	if (dev == NULL || !dev->present || dev->ops.write_byte == NULL || dev->ops.read_byte == NULL) {
		return false;
	}
	if (enable && !dev->initialized) {
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &cur)) {
		cur = 0u;
		if (enable) {
			return false;
		}
	}
	want = (uint8_t)((cur & ~(BQ25970_CHG_EN | BQ25970_VOUT_OVP_DIS)) | (enable ? BQ25970_CHG_EN : 0u));
	if (!dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, want)) {
		if (!enable) {
			dev->enabled = false;
		}
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &readback)) {
		dev->enabled = false;
		return false;
	}
	bool actual = (readback & BQ25970_CHG_EN) != 0;
	dev->enabled = actual;
	return actual == enable;
}

static inline bool
bq25970_read_telemetry(const struct bq25970_dev *dev, struct bq25970_telemetry *out)
{
	uint16_t raw_ibus = 0, raw_vbus = 0, raw_vbat = 0, raw_ibat = 0, raw_tdie = 0;
	uint8_t flt_stat = 0, flt_flag = 0, temp_flt = 0, conv = 0;

	if (dev == NULL || !dev->present || out == NULL || dev->ops.read_byte == NULL) {
		return false;
	}
	if (!bq25970_read_u16_be(dev, BQ25970_REG_IBUS_ADC1, &raw_ibus) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_VBUS_ADC1, &raw_vbus) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_VBAT_ADC1, &raw_vbat) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_IBAT_ADC1, &raw_ibat) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_TDIE_ADC1, &raw_tdie) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_FLT_STAT, &flt_stat) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_FLT_FLAG, &flt_flag) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_TEMP_FLT, &temp_flt) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CONVERTER_STATE, &conv)) {
		return false;
	}
	out->ibus_ma = raw_ibus;
	out->vbus_mv = raw_vbus;
	out->vbat_mv = raw_vbat;
	out->ibat_ma = raw_ibat;
	out->tdie_c = (int)(raw_tdie / 2u);
	out->flt_stat = flt_stat;
	out->flt_flag = flt_flag;
	out->temp_flt = temp_flt;
	out->conv_state = conv;
	out->switching = (conv & BQ25970_CONV_SWITCHING) != 0;
	return true;
}

static inline unsigned
bq25970_target_vbus_mv(unsigned vbat_mv, unsigned pps_min_mv, unsigned pps_max_mv)
{
	unsigned want = vbat_mv * 2u + BQ25970_VBUS_HEADROOM_MV;

	if (want < BQ25970_VBUS_MIN_MV) {
		want = BQ25970_VBUS_MIN_MV;
	}
	if (want > BQ25970_VBUS_MAX_MV) {
		want = BQ25970_VBUS_MAX_MV;
	}
	if (pps_min_mv > 0 && want < pps_min_mv) {
		want = pps_min_mv;
	}
	if (pps_max_mv > 0 && want > pps_max_mv) {
		want = pps_max_mv;
	}
	return (want / 20u) * 20u;
}

static inline unsigned
bq25970_target_ibus_ma(int temp_c, unsigned pps_max_ma)
{
	unsigned cap = temp_c > BQ25970_DERATE_TEMP_C ? BQ25970_DERATE_IBUS_MA : BQ25970_MAX_IBUS_MA;

	if (pps_max_ma < cap) {
		cap = pps_max_ma;
	}
	return (cap / 50u) * 50u;
}

static inline bool
bq25970_vbus_in_window(unsigned vbus_mv, unsigned vbat_mv)
{
	unsigned lo = vbat_mv * 2u + 100u;
	unsigned hi = vbat_mv * 2u + 1200u;

	if (hi > BQ25970_VBUS_ABORT_MV) {
		hi = BQ25970_VBUS_ABORT_MV;
	}
	return vbus_mv >= lo && vbus_mv <= hi && vbus_mv <= BQ25970_SAFE_BUS_OVP_ALM_MV;
}

static inline unsigned
bq25970_qc3_target_ibus_ma(int temp_c)
{
	return temp_c > BQ25970_DERATE_TEMP_C ? BQ25970_QC3_DERATE_IBUS_MA : BQ25970_QC3_MAX_IBUS_MA;
}

static inline unsigned
bq25970_qc3_target_ibat_ma(int temp_c)
{
	return temp_c > BQ25970_DERATE_TEMP_C ? BQ25970_QC3_DERATE_IBAT_MA : BQ25970_QC3_MAX_IBAT_MA;
}

static inline bool
bq25970_qc3_verify_pulse(int dir, unsigned vbus_before_mv, unsigned vbus_after_mv)
{
	if (dir > 0) {
		return vbus_after_mv >= vbus_before_mv + BQ25970_QC3_PULSE_MIN_DELTA_MV;
	}
	if (dir < 0) {
		return vbus_before_mv >= vbus_after_mv + BQ25970_QC3_PULSE_MIN_DELTA_MV;
	}
	return false;
}

static inline bool
bq25970_qc3_record_pulse(struct bq25970_qc3_tracker *tr, int dir, unsigned before_mv,
    unsigned after_mv, bool active_cp)
{
	if (tr == NULL || dir == 0) {
		return false;
	}
	if (!active_cp) {
		tr->ramp_pulses++;
	}
	if (bq25970_qc3_verify_pulse(dir, before_mv, after_mv)) {
		tr->stall_count = 0u;
		if (dir < 0) {
			tr->at_ceiling = false;
		}
		if (!active_cp && tr->ramp_pulses > BQ25970_QC3_MAX_RAMP_PULSES) {
			tr->unresponsive = true;
			return false;
		}
		return true;
	}
	tr->stall_count++;
	if (tr->stall_count >= BQ25970_QC3_MAX_STALL_TRIES) {
		if (active_cp && dir > 0) {
			tr->at_ceiling = true;
			tr->stall_count = 0u;
			return true;
		}
		tr->unresponsive = true;
		return false;
	}
	if (!active_cp && tr->ramp_pulses >= BQ25970_QC3_MAX_RAMP_PULSES) {
		tr->unresponsive = true;
		return false;
	}
	return true;
}

static inline struct bq25970_decision
bq25970_policy_step(enum bq25970_phase phase, const struct bq25970_inputs *in)
{
	struct bq25970_decision d = {
		.action = BQ_ACT_IDLE,
		.source = BQ_SRC_NONE,
		.target_vbus_mv = 5000u,
		.target_ibus_ma = 0u,
		.qc3_step_dir = 0,
		.enable_cp = false,
		.smb5_allow_9v = false,
		.smb5_icl_ma = 0u,
		.reason = "idle",
	};

	bool in_flight = phase == BQ_PHASE_ACTIVE || phase == BQ_PHASE_PPS_REQUESTED ||
	    phase == BQ_PHASE_QC3_RAMPING;

	if (in == NULL || !in->vbus_present || !in->battery_present) {
		d.action = in_flight ? BQ_ACT_ABORT_FAULT : BQ_ACT_IDLE;
		d.reason = "no vbus or battery";
		return d;
	}
	if (!in->i2c_ok) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "i2c error";
		return d;
	}
	if (phase == BQ_PHASE_COOLDOWN) {
		d.reason = "fault cooldown";
		return d;
	}
	if (!in->jeita_ok) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "jeita limit";
		return d;
	}

	unsigned vbat = in->vbat_mv;
	if (in->tel.vbat_mv > vbat) {
		vbat = in->tel.vbat_mv;
	}
	if (vbat >= BQ25970_ABORT_VBAT_MV) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "vbat overvoltage guard";
		return d;
	}
	if (in->tel.vbus_mv >= BQ25970_VBUS_ABORT_MV) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.reason = "vbus overvoltage guard";
		return d;
	}
	if ((in->tel.flt_stat & BQ25970_FLT_CRITICAL_MASK) != 0 ||
	    (in->tel.flt_flag & BQ25970_FLT_CRITICAL_MASK) != 0 ||
	    (in->tel.temp_flt & BQ25970_TEMP_CRITICAL_MASK) != 0 ||
	    (in->tel.conv_state & BQ25970_CONV_TSHUT_FLT) != 0) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.reason = "bq25970 hardware fault";
		return d;
	}
	if (in->tel.tdie_c >= BQ25970_TDIE_MAX_C) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "die overtemperature";
		return d;
	}
	if (in->temp_c <= -100 || in->temp_c < BQ25970_RUN_TEMP_MIN_C ||
	    in->temp_c > BQ25970_RUN_TEMP_MAX_C) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "battery temperature out of safe range";
		return d;
	}

	bool pps_ok = in->pps_available && in->pps_max_ma >= BQ25970_MIN_IBUS_MA;
	bool qc3_ok = in->qc3_available;
	enum bq25970_source src = BQ_SRC_NONE;
	if (phase == BQ_PHASE_PPS_REQUESTED || (phase == BQ_PHASE_ACTIVE && in->active_source == BQ_SRC_PPS)) {
		src = pps_ok ? BQ_SRC_PPS : BQ_SRC_NONE;
	} else if (phase == BQ_PHASE_QC3_RAMPING || (phase == BQ_PHASE_ACTIVE && in->active_source == BQ_SRC_QC3)) {
		src = qc3_ok ? BQ_SRC_QC3 : BQ_SRC_NONE;
	} else if (pps_ok) {
		src = BQ_SRC_PPS;
	} else if (qc3_ok) {
		src = BQ_SRC_QC3;
	}
	if (src == BQ_SRC_NONE) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "no pps or qc3 source";
		return d;
	}
	d.source = src;

	if (phase == BQ_PHASE_IDLE) {
		if (vbat < BQ25970_ENTRY_VBAT_MIN_MV || vbat > BQ25970_ENTRY_VBAT_MAX_MV) {
			d.reason = "vbat outside entry window";
			return d;
		}
		if (in->soc_percent < BQ25970_ENTRY_SOC_MIN || in->soc_percent > BQ25970_ENTRY_SOC_MAX) {
			d.reason = "soc outside entry window";
			return d;
		}
		if (in->temp_c < BQ25970_ENTRY_TEMP_MIN_C || in->temp_c > BQ25970_ENTRY_TEMP_MAX_C) {
			d.reason = "temp outside entry window";
			return d;
		}
	} else {
		if (vbat >= BQ25970_TAPER_VBAT_MV || in->soc_percent >= BQ25970_EXIT_SOC_MAX) {
			d.action = BQ_ACT_STOP_TAPER;
			d.reason = "cv taper handoff to smb5";
			return d;
		}
	}

	unsigned measured_vbus = in->tel.vbus_mv;

	if (src == BQ_SRC_QC3) {
		unsigned want_mv = bq25970_target_vbus_mv(vbat, 0u, 0u);
		unsigned want_ma = bq25970_qc3_target_ibus_ma(in->temp_c);
		unsigned want_ibat_ma = bq25970_qc3_target_ibat_ma(in->temp_c);

		d.target_vbus_mv = want_mv;
		d.target_ibus_ma = want_ma;
		d.smb5_allow_9v = true;
		d.smb5_icl_ma = BQ25970_SMB5_CP_ICL_MA;

		if (phase == BQ_PHASE_IDLE) {
			d.action = BQ_ACT_STEP_QC3;
			d.qc3_step_dir = measured_vbus > want_mv + BQ25970_QC3_STEP_MV ? -1 : 1;
			d.enable_cp = false;
			d.reason = "start qc3 vbus ramp";
			return d;
		}

		if (phase == BQ_PHASE_QC3_RAMPING) {
			unsigned ready_lo = vbat * 2u + 200u;
			unsigned ready_hi = vbat * 2u + 1000u;
			if (ready_hi > BQ25970_VBUS_MAX_MV) {
				ready_hi = BQ25970_VBUS_MAX_MV;
			}
			if (measured_vbus >= ready_lo && measured_vbus <= ready_hi &&
			    bq25970_vbus_in_window(measured_vbus, vbat)) {
				d.action = BQ_ACT_ENABLE_CP;
				d.enable_cp = true;
				d.reason = "qc3 vbus ready, enable charge pump";
			} else if (measured_vbus > ready_hi) {
				d.action = BQ_ACT_STEP_QC3;
				d.qc3_step_dir = -1;
				d.enable_cp = false;
				d.reason = "step qc3 vbus down";
			} else {
				d.action = BQ_ACT_STEP_QC3;
				d.qc3_step_dir = 1;
				d.enable_cp = false;
				d.reason = "step qc3 vbus up";
			}
			return d;
		}

		if (!bq25970_vbus_in_window(measured_vbus, vbat)) {
			d.action = BQ_ACT_ABORT_FAULT;
			d.enable_cp = false;
			d.smb5_allow_9v = false;
			d.smb5_icl_ma = 0u;
			d.reason = "vbus drifted outside 2:1 window";
			return d;
		}

		bool over_ibus = in->tel.ibus_ma > want_ma + BQ25970_QC3_IBUS_HYST_MA;
		bool over_ibat = in->tel.ibat_ma > want_ibat_ma + BQ25970_QC3_IBAT_HYST_MA;
		bool over_vbus = measured_vbus > BQ25970_VBUS_MAX_MV ||
		    (in->tel.conv_state & BQ25970_CONV_VBUS_ERR_HI) != 0;
		if ((over_ibus || over_ibat || over_vbus) && measured_vbus > vbat * 2u + 150u) {
			d.action = BQ_ACT_STEP_QC3;
			d.qc3_step_dir = -1;
			d.enable_cp = true;
			d.reason = "regulate qc3 vbus down";
			return d;
		}

		bool under_ibus = in->tel.ibus_ma + BQ25970_QC3_IBUS_HYST_MA < want_ma;
		bool under_ibat = in->tel.ibat_ma + BQ25970_QC3_IBAT_HYST_MA < want_ibat_ma;
		unsigned max_step_vbus = vbat * 2u + 1000u;
		if (max_step_vbus > BQ25970_VBUS_MAX_MV) {
			max_step_vbus = BQ25970_VBUS_MAX_MV;
		}
		if (!in->qc3_at_ceiling && under_ibus && under_ibat &&
		    in->tel.tdie_c < BQ25970_TDIE_MAX_C - 10 &&
		    (in->tel.conv_state & BQ25970_CONV_VBUS_ERR_HI) == 0 &&
		    measured_vbus + BQ25970_QC3_STEP_MV <= max_step_vbus) {
			d.action = BQ_ACT_STEP_QC3;
			d.qc3_step_dir = 1;
			d.enable_cp = true;
			d.reason = "regulate qc3 vbus up";
			return d;
		}

		d.action = BQ_ACT_RUN_CP;
		d.enable_cp = true;
		d.reason = "charge pump active";
		return d;
	}

	unsigned want_mv = bq25970_target_vbus_mv(vbat, in->pps_min_mv, in->pps_max_mv);
	unsigned want_ma = bq25970_target_ibus_ma(in->temp_c, in->pps_max_ma);
	if (want_mv < in->pps_min_mv || want_mv > in->pps_max_mv || want_ma < BQ25970_MIN_IBUS_MA) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "pps range incompatible";
		return d;
	}

	d.target_vbus_mv = want_mv;
	d.target_ibus_ma = want_ma;
	d.smb5_allow_9v = true;
	d.smb5_icl_ma = BQ25970_SMB5_CP_ICL_MA;

	if (phase == BQ_PHASE_IDLE) {
		d.action = BQ_ACT_NEGOTIATE_PPS;
		d.enable_cp = false;
		d.reason = "request pps voltage";
		return d;
	}

	if (phase == BQ_PHASE_PPS_REQUESTED) {
		if (bq25970_vbus_in_window(measured_vbus, vbat)) {
			d.action = BQ_ACT_ENABLE_CP;
			d.enable_cp = true;
			d.reason = "vbus ready, enable charge pump";
		} else {
			d.action = BQ_ACT_NEGOTIATE_PPS;
			d.enable_cp = false;
			d.reason = "waiting for pps vbus";
		}
		return d;
	}

	if (!bq25970_vbus_in_window(measured_vbus, vbat)) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.enable_cp = false;
		d.smb5_allow_9v = false;
		d.smb5_icl_ma = 0u;
		d.reason = "vbus drifted outside 2:1 window";
		return d;
	}

	unsigned mv_diff = want_mv > in->negotiated_mv ? want_mv - in->negotiated_mv : in->negotiated_mv - want_mv;
	if (mv_diff >= 100u || want_ma != in->negotiated_ma) {
		d.action = BQ_ACT_NEGOTIATE_PPS;
		d.enable_cp = true;
		d.reason = "adjust pps setpoint";
		return d;
	}

	d.action = BQ_ACT_RUN_CP;
	d.enable_cp = true;
	d.reason = "charge pump active";
	return d;
}

#endif
