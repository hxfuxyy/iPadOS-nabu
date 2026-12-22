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
#define LN8000_REG_INT1                 0x01u
#define LN8000_REG_INT1_MSK             0x02u
#define LN8000_REG_SYS_STS              0x03u
#define LN8000_REG_SAFETY_STS           0x04u
#define LN8000_REG_FAULT1_STS           0x05u
#define LN8000_REG_FAULT2_STS           0x06u
#define LN8000_REG_ADC01_STS            0x09u
#define LN8000_REG_ADC02_STS            0x0au
#define LN8000_REG_ADC03_STS            0x0bu
#define LN8000_REG_ADC04_STS            0x0cu
#define LN8000_REG_ADC06_STS            0x0eu
#define LN8000_REG_ADC07_STS            0x0fu
#define LN8000_REG_ADC08_STS            0x10u
#define LN8000_REG_IIN_CTRL             0x1bu
#define LN8000_REG_REGULATION_CTRL      0x1cu
#define LN8000_REG_SYS_CTRL             0x1eu
#define LN8000_REG_GLITCH_CTRL          0x20u
#define LN8000_REG_FAULT_CTRL           0x21u
#define LN8000_REG_ADC_CTRL             0x23u
#define LN8000_REG_ADC_CFG              0x24u
#define LN8000_REG_RECOVERY_CTRL        0x25u
#define LN8000_REG_TIMER_CTRL           0x26u
#define LN8000_REG_THRESHOLD_CTRL       0x27u
#define LN8000_REG_V_FLOAT_CTRL         0x28u
#define LN8000_REG_CHARGE_CTRL          0x29u
#define LN8000_DEVICE_ID                0x42u

#define LN8000_SYS_STS_SWITCHING        (1u << 2)
#define LN8000_SYS_STS_STANDBY          (1u << 1)
#define LN8000_SYS_STS_SHUTDOWN         (1u << 0)

#define LN8000_SAFETY_TEMP_MAX          (1u << 6)
#define LN8000_SAFETY_NTC_SHUTDOWN      (1u << 3)
#define LN8000_SAFETY_REV_IIN           (1u << 2)

#define LN8000_FAULT1_WDT               (1u << 7)
#define LN8000_FAULT1_VBAT_OV           (1u << 6)
#define LN8000_FAULT1_VAC_OV            (1u << 3)
#define LN8000_FAULT1_VIN_OV            (1u << 1)

#define LN8000_FAULT2_IIN_OC            (1u << 7)
#define LN8000_FAULT2_VOLT_FAULT        (1u << 5)

#define LN8000_REG_DISABLE_VFLOAT_LOOP  (1u << 5)
#define LN8000_REG_DISABLE_IIN_LOOP     (1u << 4)
#define LN8000_REG_TEMP_MAX_EN          (1u << 2)
#define LN8000_REG_TEMP_REG_EN          (1u << 1)

#define LN8000_SYS_STANDBY_EN           (1u << 3)
#define LN8000_SYS_REV_IIN_DET          (1u << 2)
#define LN8000_SYS_EN_1TO1              (1u << 0)

#define LN8000_FAULT_DISABLE_IIN_OCP    (1u << 6)
#define LN8000_FAULT_DISABLE_VBAT_OV    (1u << 5)
#define LN8000_FAULT_DISABLE_VAC_OV     (1u << 4)
#define LN8000_FAULT_DISABLE_VIN_OV     (1u << 2)

#define LN8000_VAC_OVP_6P5V             0x00u
#define LN8000_VAC_OVP_11V              0x01u
#define LN8000_VAC_OVP_12V              0x02u
#define LN8000_VAC_OVP_13V              0x03u

#define LN8000_ADC_MODE_SHUTDOWN        (0x02u << 5)
#define LN8000_ADC_MODE_NORMAL          (0x06u << 5)
#define LN8000_ADC_HIB_4S               (0x03u << 3)
#define LN8000_ADC_CFG_ALL              0x3eu

#define LN8000_TIMER_WDT_EN             (1u << 7)
#define LN8000_TIMER_WDT_5S             (0x00u << 5)
#define LN8000_TIMER_CLR_VOLT_FLT       (1u << 2)
#define LN8000_TIMER_PAUSE_ADC          (1u << 1)

#define LN8000_CHG_CTRL_SW_INIT         (1u << 7)
#define LN8000_THRESHOLD_DEFAULT        0x0eu
#define LN8000_VBAT_FLOAT_MIN_MV        3725u
#define LN8000_VBAT_FLOAT_MAX_MV        5000u
#define LN8000_VBAT_FLOAT_STEP_MV       5u
#define LN8000_IIN_CFG_MIN_MA           500u
#define LN8000_IIN_CFG_MAX_MA           6350u
#define LN8000_IIN_CFG_STEP_MA          50u
#define LN8000_IIN_OCP_OFFSET_MA        700u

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
#define BQ25970_REG_CONVERTER_STATE     0x0au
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

#define BQ25970_CTRL1_REG_RST           (1u << 7)
#define BQ25970_CTRL1_FSW_375KHZ        (3u << 4)
#define BQ25970_CTRL1_FSW_500KHZ        (4u << 4)
#define BQ25970_CTRL1_WD_TIMEOUT_FLAG   (1u << 3)
#define BQ25970_CTRL1_WD_DIS            (1u << 2)
#define BQ25970_CTRL1_WD_5S             0x02u
#define BQ25970_CTRL1_WD_30S            0x03u

#define BQ25970_CHG_EN                  (1u << 7)
#define BQ25970_TDIE_DIS                (1u << 0)

#define BQ25970_ADC_EN                  (1u << 7)
#define BQ25970_ADC_AVG                 (1u << 5)

#define BQ25970_CONV_TSHUT_FLT          0xc0u
#define BQ25970_CONV_VBUS_ERR_LO        (1u << 5)
#define BQ25970_CONV_VBUS_ERR_HI        (1u << 4)
#define BQ25970_CONV_SWITCHING          (1u << 2)
#define BQ25970_CONV_FAULT_MASK         0xcbu

#define BQ25970_FLT_BAT_OVP             (1u << 7)
#define BQ25970_FLT_BAT_OCP             (1u << 6)
#define BQ25970_FLT_BUS_OVP             (1u << 5)
#define BQ25970_FLT_BUS_OCP             (1u << 4)
#define BQ25970_FLT_CONV_OCP            (1u << 3)
#define BQ25970_FLT_TSHUT               (1u << 0)
#define BQ25970_FLT_CRITICAL_MASK       0xffu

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

#define BQ25970_ENTRY_VBAT_MIN_MV       3500u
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
#define BQ25970_VBUS_HEADROOM_MV        400u
#define BQ25970_VBUS_MIN_MV             7200u
#define BQ25970_VBUS_MAX_MV             9600u
#define BQ25970_VBUS_ABORT_MV           10200u
#define BQ25970_FIXED_9V_MAX_MV         9450u
#define BQ25970_MAX_IBUS_MA             3000u
#define BQ25970_DERATE_IBUS_MA          2000u
#define BQ25970_MIN_IBUS_MA             1000u
#define BQ25970_SMB5_CP_ICL_MA          100u
#define BQ25970_SMB5_RAMP_ICL_MA        500u
#define BQ25970_FAULT_COOLDOWN_MS       30000u
#define BQ25970_PPS_STEP_MV             40u
#define BQ25970_QC3_STEP_MV             200u
#define BQ25970_QC3_MAX_IBUS_MA         1800u
#define BQ25970_QC3_DERATE_IBUS_MA      1500u
#define BQ25970_QC3_MAX_IBAT_MA         3600u
#define BQ25970_QC3_DERATE_IBAT_MA      3200u
#define BQ25970_QC3_IBUS_HYST_MA        150u
#define BQ25970_QC3_IBAT_HYST_MA        300u
#define BQ25970_QC3_PULSE_MIN_DELTA_MV  80u
#define BQ25970_QC3_MAX_STALL_TRIES     3u
#define BQ25970_QC3_MAX_RAMP_PULSES     28u

typedef bool (*bq25970_read_fn)(void *ctx, uint8_t addr, uint8_t reg, uint8_t *val);
typedef bool (*bq25970_write_fn)(void *ctx, uint8_t addr, uint8_t reg, uint8_t val);

struct bq25970_i2c_ops {
	bq25970_read_fn read_byte;
	bq25970_write_fn write_byte;
	void *ctx;
};

enum bq25970_chip {
	BQ_CHIP_NONE = 0,
	BQ_CHIP_BQ25970,
	BQ_CHIP_SC8551,
	BQ_CHIP_LN8000,
};

struct bq25970_dev {
	struct bq25970_i2c_ops ops;
	uint8_t addr;
	uint8_t part_info;
	enum bq25970_chip chip;
	bool present;
	bool initialized;
	bool dual_mode;
	uint8_t iin_limit;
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
	bool voltage_fault;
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
	bool otg_active;
	bool jeita_ok;
	bool fixed_pd_9v;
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
	if (mv < 3475u) {
		return 0;
	}
	return (uint8_t)(mv >= 5050u ? 63u : (mv - 3475u) / 25u);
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
	if (mv < 5950u) {
		mv = 5950u;
	}
	if (mv > 12300u) {
		mv = 12300u;
	}
	return (uint8_t)((mv - 5950u) / 50u);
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

static inline const char *
bq25970_chip_name(enum bq25970_chip chip)
{
	switch (chip) {
	case BQ_CHIP_BQ25970: return "bq25970";
	case BQ_CHIP_SC8551:  return "sc8551";
	case BQ_CHIP_LN8000:  return "ln8000";
	default:              return "none";
	}
}

static inline uint8_t
ln8000_encode_vbat_float(unsigned mv)
{
	if (mv < LN8000_VBAT_FLOAT_MIN_MV) {
		mv = LN8000_VBAT_FLOAT_MIN_MV;
	}
	if (mv > LN8000_VBAT_FLOAT_MAX_MV) {
		mv = LN8000_VBAT_FLOAT_MAX_MV;
	}
	return (uint8_t)((mv - LN8000_VBAT_FLOAT_MIN_MV) / LN8000_VBAT_FLOAT_STEP_MV);
}

static inline uint8_t
ln8000_encode_iin_limit(unsigned ocp_ma)
{
	unsigned cfg_ma = ocp_ma > LN8000_IIN_OCP_OFFSET_MA ? ocp_ma - LN8000_IIN_OCP_OFFSET_MA : LN8000_IIN_CFG_MIN_MA;

	if (cfg_ma < LN8000_IIN_CFG_MIN_MA) {
		cfg_ma = LN8000_IIN_CFG_MIN_MA;
	}
	if (cfg_ma > LN8000_IIN_CFG_MAX_MA) {
		cfg_ma = LN8000_IIN_CFG_MAX_MA;
	}
	return (uint8_t)((cfg_ma / LN8000_IIN_CFG_STEP_MA) & 0x7fu);
}

static inline uint8_t
ln8000_encode_vac_ovp(unsigned mv)
{
	if (mv <= 6500u) {
		return LN8000_VAC_OVP_6P5V;
	}
	if (mv <= 11000u) {
		return LN8000_VAC_OVP_11V;
	}
	if (mv <= 12000u) {
		return LN8000_VAC_OVP_12V;
	}
	return LN8000_VAC_OVP_13V;
}

static inline unsigned
ln8000_decode_adc_iin_ma(uint8_t lo, uint8_t hi)
{
	unsigned raw = (((unsigned)(hi & 0x03u) << 8) | lo);
	return (raw * 4890u) / 1000u;
}

static inline unsigned
ln8000_decode_adc_vin_mv(uint8_t lo, uint8_t hi)
{
	unsigned raw = (((unsigned)(hi & 0x3fu) << 4) | ((unsigned)(lo & 0xf0u) >> 4));
	return raw * 16u;
}

static inline unsigned
ln8000_decode_adc_vbat_mv(uint8_t lo, uint8_t hi)
{
	unsigned raw = (((unsigned)(hi & 0x03u) << 8) | lo);
	return raw * 5u;
}

static inline int
ln8000_decode_adc_tdie_c(uint8_t lo, uint8_t hi)
{
	int raw = (int)(((unsigned)(hi & 0x0fu) << 6) | ((unsigned)(lo & 0xfcu) >> 2));
	int dc = ((935 - raw) * 4350) / 1000;

	if (dc < -250) {
		dc = -250;
	}
	if (dc > 1600) {
		dc = 1600;
	}
	return dc / 10;
}

static inline bool
bq25970_update_bits(const struct bq25970_dev *dev, uint8_t reg, uint8_t mask, uint8_t val)
{
	uint8_t cur = 0;

	if (dev == NULL || dev->ops.read_byte == NULL || dev->ops.write_byte == NULL) {
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, reg, &cur)) {
		return false;
	}
	uint8_t next = (uint8_t)((cur & ~mask) | (val & mask));
	return dev->ops.write_byte(dev->ops.ctx, dev->addr, reg, next);
}

static inline bool
bq25970_read_u16_be(const struct bq25970_dev *dev, uint8_t reg, uint16_t *out)
{
	uint8_t hi = 0, lo = 0;

	if (dev == NULL || dev->ops.read_byte == NULL || out == NULL) {
		return false;
	}
	uint8_t confirm;
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, reg, &hi) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, (uint8_t)(reg + 1u), &lo) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, reg, &confirm) || confirm != hi) {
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
	dev->chip = BQ_CHIP_NONE;
	dev->present = false;
	dev->initialized = false;
	dev->enabled = false;
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_PART_INFO, &part) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CTRL_1, &ctrl1)) {
		return false;
	}
	if (ctrl1 == 0xffu || (!part && !ctrl1)) {
		return false;
	}
	uint8_t part_num = part & 0x0fu;
	if (part_num != BQ25970_PART_NUM_BQ25970 && part_num != BQ25970_PART_NUM_SC8551) {
		return false;
	}
	dev->part_info = part;
	dev->chip = part_num == BQ25970_PART_NUM_SC8551 ? BQ_CHIP_SC8551 : BQ_CHIP_BQ25970;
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
ln8000_probe(struct bq25970_dev *dev)
{
	uint8_t id = 0;

	if (dev == NULL || dev->ops.read_byte == NULL || dev->ops.write_byte == NULL) {
		return false;
	}
	dev->chip = BQ_CHIP_NONE;
	dev->present = false;
	dev->initialized = false;
	dev->enabled = false;
	if (!bq25970_probe_ln8000_id(&dev->ops, dev->addr, &id)) {
		return false;
	}
	dev->part_info = id;
	dev->chip = BQ_CHIP_LN8000;
	dev->present = true;
	return true;
}

static inline bool
bq25970_reg_matches(const struct bq25970_dev *dev, uint8_t reg, uint8_t mask, uint8_t value)
{
	uint8_t data;
	return dev->ops.read_byte(dev->ops.ctx, dev->addr, reg, &data) && (data & mask) == value;
}

static inline bool
ln8000_config_valid(const struct bq25970_dev *dev)
{
	return bq25970_reg_matches(dev, LN8000_REG_CHARGE_CTRL, 0x80u, LN8000_CHG_CTRL_SW_INIT) &&
	    bq25970_reg_matches(dev, LN8000_REG_V_FLOAT_CTRL, 0xffu,
	    ln8000_encode_vbat_float(BQ25970_SAFE_BAT_OVP_MV * 100u / 102u)) &&
	    bq25970_reg_matches(dev, LN8000_REG_IIN_CTRL, 0x7fu, dev->iin_limit) &&
	    bq25970_reg_matches(dev, LN8000_REG_GLITCH_CTRL, 0x0cu, LN8000_VAC_OVP_11V << 2) &&
	    bq25970_reg_matches(dev, LN8000_REG_FAULT_CTRL, 0x7cu, 0) &&
	    bq25970_reg_matches(dev, LN8000_REG_REGULATION_CTRL, 0x36u,
	    LN8000_REG_TEMP_MAX_EN | LN8000_REG_TEMP_REG_EN) &&
	    bq25970_reg_matches(dev, LN8000_REG_RECOVERY_CTRL, 0xf3u, 0) &&
	    bq25970_reg_matches(dev, LN8000_REG_THRESHOLD_CTRL, 0xffu, LN8000_THRESHOLD_DEFAULT) &&
	    bq25970_reg_matches(dev, LN8000_REG_ADC_CFG, 0xffu, LN8000_ADC_CFG_ALL) &&
	    bq25970_reg_matches(dev, LN8000_REG_ADC_CTRL, 0xe0u, LN8000_ADC_MODE_NORMAL);
}

static inline bool
ln8000_watchdog(const struct bq25970_dev *dev, bool enable)
{
	uint8_t value = enable ? LN8000_TIMER_WDT_EN | LN8000_TIMER_WDT_5S : 0;
	return bq25970_update_bits(dev, LN8000_REG_TIMER_CTRL, 0xe6u, value) &&
	    bq25970_reg_matches(dev, LN8000_REG_TIMER_CTRL, 0xe6u, value);
}

static inline bool
ln8000_set_charge_enable(struct bq25970_dev *dev, bool enable)
{
	uint8_t ctrl = 0, status;
	const uint8_t mask = LN8000_SYS_STANDBY_EN | LN8000_SYS_REV_IIN_DET | LN8000_SYS_EN_1TO1;
	if (!dev || !dev->present || dev->chip != BQ_CHIP_LN8000 ||
	    !dev->ops.read_byte || !dev->ops.write_byte) {
		return false;
	}
	if (enable && (!dev->initialized || dev->enabled || !ln8000_config_valid(dev) ||
	    !bq25970_reg_matches(dev, LN8000_REG_SYS_CTRL, mask, LN8000_SYS_STANDBY_EN) ||
	    !bq25970_reg_matches(dev, LN8000_REG_SYS_STS, 0x0fu, LN8000_SYS_STS_STANDBY) ||
	    !bq25970_reg_matches(dev, LN8000_REG_FAULT1_STS, 0xffu, 0) ||
	    !bq25970_update_bits(dev, LN8000_REG_TIMER_CTRL, LN8000_TIMER_CLR_VOLT_FLT, LN8000_TIMER_CLR_VOLT_FLT) ||
	    !bq25970_update_bits(dev, LN8000_REG_TIMER_CTRL, LN8000_TIMER_CLR_VOLT_FLT, 0) ||
	    !bq25970_reg_matches(dev, LN8000_REG_FAULT2_STS, 0xa0u, 0) ||
	    !bq25970_reg_matches(dev, LN8000_REG_SAFETY_STS, 0x7cu, 0) ||
	    !ln8000_watchdog(dev, true))) {
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_SYS_CTRL, &ctrl)) {
		if (enable) {
			return false;
		}
		ctrl = 0;
	}
	uint8_t mode = enable ? 0 : LN8000_SYS_STANDBY_EN;
	dev->enabled = true;
	if (!dev->ops.write_byte(dev->ops.ctx, dev->addr, LN8000_REG_SYS_CTRL, (ctrl & ~mask) | mode) ||
	    !bq25970_reg_matches(dev, LN8000_REG_SYS_CTRL, mask, mode)) {
		return false;
	}
	if (!enable) {
		if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_SYS_STS, &status) ||
		    (status & 0x0cu) || !(status & (LN8000_SYS_STS_STANDBY | LN8000_SYS_STS_SHUTDOWN))) {
			return false;
		}
		dev->enabled = false;
		return ln8000_watchdog(dev, false);
	}
	return true;
}

static inline bool
ln8000_init_safe(struct bq25970_dev *dev, bool dual_mode)
{
	if (!dev || !dev->present || dev->chip != BQ_CHIP_LN8000) {
		return false;
	}
	dev->initialized = false;
	dev->dual_mode = dual_mode;
	unsigned ocp = dual_mode ? BQ25970_SAFE_BUS_OCP_DUAL_MA : BQ25970_SAFE_BUS_OCP_SINGLE_MA;
	dev->iin_limit = ln8000_encode_iin_limit(ocp);
	dev->initialized = ln8000_set_charge_enable(dev, false) &&
	    dev->ops.write_byte(dev->ops.ctx, dev->addr, LN8000_REG_V_FLOAT_CTRL,
	    ln8000_encode_vbat_float(BQ25970_SAFE_BAT_OVP_MV * 100u / 102u)) &&
	    bq25970_update_bits(dev, LN8000_REG_GLITCH_CTRL, 0x0cu, LN8000_VAC_OVP_11V << 2) &&
	    bq25970_update_bits(dev, LN8000_REG_IIN_CTRL, 0x7fu, dev->iin_limit) &&
	    bq25970_update_bits(dev, LN8000_REG_RECOVERY_CTRL, 0xf3u, 0) &&
	    bq25970_update_bits(dev, LN8000_REG_FAULT_CTRL, 0x7cu, 0) &&
	    bq25970_update_bits(dev, LN8000_REG_REGULATION_CTRL, 0x36u,
	    LN8000_REG_TEMP_MAX_EN | LN8000_REG_TEMP_REG_EN) &&
	    bq25970_update_bits(dev, LN8000_REG_ADC_CTRL, 0xf8u,
	    LN8000_ADC_MODE_SHUTDOWN | LN8000_ADC_HIB_4S) &&
	    dev->ops.write_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC_CFG, LN8000_ADC_CFG_ALL) &&
	    bq25970_update_bits(dev, LN8000_REG_ADC_CTRL, 0xe0u, LN8000_ADC_MODE_NORMAL) &&
	    dev->ops.write_byte(dev->ops.ctx, dev->addr, LN8000_REG_THRESHOLD_CTRL, LN8000_THRESHOLD_DEFAULT) &&
	    bq25970_update_bits(dev, LN8000_REG_CHARGE_CTRL, LN8000_CHG_CTRL_SW_INIT, LN8000_CHG_CTRL_SW_INIT) &&
	    ln8000_config_valid(dev);
	return dev->initialized;
}

static inline bool
ln8000_limit_input(struct bq25970_dev *dev, unsigned ma)
{
	if (!dev || !dev->initialized || dev->chip != BQ_CHIP_LN8000 || ma < LN8000_IIN_CFG_MIN_MA ||
	    ma > BQ25970_MAX_IBUS_MA) {
		return false;
	}
	uint8_t limit = ma / LN8000_IIN_CFG_STEP_MA;
	uint8_t ceiling = ln8000_encode_iin_limit(dev->dual_mode ?
	    BQ25970_SAFE_BUS_OCP_DUAL_MA : BQ25970_SAFE_BUS_OCP_SINGLE_MA);
	if (limit > ceiling) {
		limit = ceiling;
	}
	if (dev->enabled && limit >= dev->iin_limit) {
		return true;
	}
	if (!bq25970_update_bits(dev, LN8000_REG_IIN_CTRL, 0x7fu, limit) ||
	    !bq25970_reg_matches(dev, LN8000_REG_IIN_CTRL, 0x7fu, limit)) {
		return false;
	}
	dev->iin_limit = limit;
	return true;
}

static inline bool
ln8000_pet_watchdog(const struct bq25970_dev *dev)
{
	return dev && dev->initialized && dev->enabled && ln8000_config_valid(dev) &&
	    bq25970_reg_matches(dev, LN8000_REG_SYS_CTRL, 0x0du, LN8000_SYS_REV_IIN_DET) &&
	    ln8000_watchdog(dev, true);
}

static inline bool
ln8000_read_telemetry(const struct bq25970_dev *dev, struct bq25970_telemetry *out)
{
	uint8_t adc_iin[2] = { 0 }, adc_vin[2] = { 0 }, adc_vbat[2] = { 0 }, adc_tdie[2] = { 0 };
	uint8_t sys_sts = 0, safety = 0, fault1 = 0, fault2 = 0;

	if (dev == NULL || !dev->present || dev->chip != BQ_CHIP_LN8000 || out == NULL ||
	    dev->ops.read_byte == NULL || dev->ops.write_byte == NULL) {
		return false;
	}
	if (!bq25970_reg_matches(dev, LN8000_REG_TIMER_CTRL, 0xe6u, dev->enabled ? LN8000_TIMER_WDT_EN : 0)) {
		return false;
	}
	bool adc_ok = bq25970_update_bits(dev, LN8000_REG_TIMER_CTRL, LN8000_TIMER_PAUSE_ADC, LN8000_TIMER_PAUSE_ADC) &&
	    bq25970_reg_matches(dev, LN8000_REG_TIMER_CTRL, LN8000_TIMER_PAUSE_ADC, LN8000_TIMER_PAUSE_ADC) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC01_STS, &adc_iin[0]) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC02_STS, &adc_iin[1]) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC03_STS, &adc_vin[0]) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC04_STS, &adc_vin[1]) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC06_STS, &adc_vbat[0]) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC07_STS, &adc_vbat[1]) &&
	    dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_ADC08_STS, &adc_tdie[1]);
	adc_tdie[0] = adc_vbat[1];
	bool resume_ok = bq25970_update_bits(dev, LN8000_REG_TIMER_CTRL,
	    LN8000_TIMER_PAUSE_ADC, 0u);
	if (!adc_ok || !resume_ok || !bq25970_reg_matches(dev, LN8000_REG_TIMER_CTRL, LN8000_TIMER_PAUSE_ADC, 0)) {
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_SYS_STS, &sys_sts) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_SAFETY_STS, &safety) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_FAULT1_STS, &fault1) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, LN8000_REG_FAULT2_STS, &fault2)) {
		return false;
	}

	uint8_t flt_stat = 0u, temp_flt = 0u;
	if (fault1 & LN8000_FAULT1_VBAT_OV) {
		flt_stat |= BQ25970_FLT_BAT_OVP;
	}
	if (fault1 & (LN8000_FAULT1_VIN_OV | LN8000_FAULT1_VAC_OV)) {
		flt_stat |= BQ25970_FLT_BUS_OVP;
	}
	if (fault2 & LN8000_FAULT2_IIN_OC) {
		flt_stat |= BQ25970_FLT_BUS_OCP;
	}
	if (fault1 & LN8000_FAULT1_WDT) {
		flt_stat |= BQ25970_FLT_CONV_OCP;
	}
	if (safety & LN8000_SAFETY_TEMP_MAX) {
		flt_stat |= BQ25970_FLT_TSHUT;
		temp_flt |= BQ25970_TEMP_TDIE_FLT;
	}
	if (safety & LN8000_SAFETY_NTC_SHUTDOWN) {
		temp_flt |= BQ25970_TEMP_TSBAT_FLT;
	}
	if ((safety & (LN8000_SAFETY_REV_IIN | 0x30u)) || (fault1 & 0x10u) || (sys_sts & 0x08u)) {
		flt_stat |= BQ25970_FLT_CONV_OCP;
	}
	out->voltage_fault = (fault1 & 0x7fu) ||
	    (dev->enabled && (fault2 & LN8000_FAULT2_VOLT_FAULT));
	out->ibus_ma = ln8000_decode_adc_iin_ma(adc_iin[0], adc_iin[1]);
	out->vbus_mv = ln8000_decode_adc_vin_mv(adc_vin[0], adc_vin[1]);
	out->vbat_mv = ln8000_decode_adc_vbat_mv(adc_vbat[0], adc_vbat[1]);
	out->ibat_ma = out->ibus_ma * 2u;
	out->tdie_c = ln8000_decode_adc_tdie_c(adc_tdie[0], adc_tdie[1]);
	out->flt_stat = flt_stat;
	out->flt_flag = 0u;
	out->temp_flt = temp_flt;
	out->switching = (sys_sts & 0x0fu) == LN8000_SYS_STS_SWITCHING;
	out->conv_state = (uint8_t)((out->switching ? BQ25970_CONV_SWITCHING : 0u) |
	    ((safety & LN8000_SAFETY_TEMP_MAX) ? BQ25970_CONV_TSHUT_FLT : 0u));
	return true;
}

static inline bool
bq25970_init_safe(struct bq25970_dev *dev, bool dual_mode)
{
	uint8_t dummy = 0;

	if (dev == NULL || !dev->present || dev->ops.write_byte == NULL || dev->ops.read_byte == NULL) {
		return false;
	}
	if (dev->chip == BQ_CHIP_LN8000) {
		return ln8000_init_safe(dev, dual_mode);
	}
	dev->dual_mode = dual_mode;
	dev->initialized = false;
	dev->enabled = true;
	unsigned bat_ocp_ma = dual_mode ? BQ25970_SAFE_BAT_OCP_DUAL_MA : BQ25970_SAFE_BAT_OCP_SINGLE_MA;
	unsigned bus_ocp_ma = dual_mode ? BQ25970_SAFE_BUS_OCP_DUAL_MA : BQ25970_SAFE_BUS_OCP_SINGLE_MA;

	uint8_t chg_ctrl = 0;
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &chg_ctrl)) {
		return false;
	}
	chg_ctrl = (uint8_t)(chg_ctrl & ~(BQ25970_CHG_EN | BQ25970_TDIE_DIS));
	if (!dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, chg_ctrl) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &dummy) ||
	    (dummy & (BQ25970_CHG_EN | BQ25970_TDIE_DIS)) ||
	    !bq25970_reg_matches(dev, BQ25970_REG_CONVERTER_STATE, BQ25970_CONV_SWITCHING, 0)) {
		return false;
	}
	dev->enabled = false;

	bool ok = true;
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OVP,
	    bq25970_encode_bat_ovp(BQ25970_SAFE_BAT_OVP_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OVP_ALM,
	    (BQ25970_SAFE_BAT_OVP_ALM_MV - 3500u) / 25u);
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OCP,
	    bq25970_encode_bat_ocp(bat_ocp_ma));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BAT_OCP_ALM,
	    bq25970_encode_bat_ocp(bat_ocp_ma - 500u));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_AC_OVP,
	    bq25970_encode_ac_ovp(BQ25970_SAFE_AC_OVP_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OVP,
	    bq25970_encode_bus_ovp(BQ25970_SAFE_BUS_OVP_MV));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OVP_ALM,
	    (BQ25970_SAFE_BUS_OVP_ALM_MV - 6000u) / 50u);
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OCP,
	    bq25970_encode_bus_ocp(bus_ocp_ma));
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_BUS_OCP_ALM,
	    (bus_ocp_ma - 250u) / 50u);
	ok = ok && dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CTRL_1,
	    BQ25970_CTRL1_FSW_500KHZ | BQ25970_CTRL1_WD_DIS | BQ25970_CTRL1_WD_5S);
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
	if (dev->chip == BQ_CHIP_LN8000) {
		return ln8000_pet_watchdog(dev);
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
	if (dev->chip == BQ_CHIP_LN8000) {
		return ln8000_set_charge_enable(dev, enable);
	}
	if (enable && (!dev->initialized || dev->enabled ||
	    !bq25970_reg_matches(dev, BQ25970_REG_BAT_OVP, 0xbfu, bq25970_encode_bat_ovp(BQ25970_SAFE_BAT_OVP_MV)) ||
	    !bq25970_reg_matches(dev, BQ25970_REG_BUS_OVP, 0xffu, bq25970_encode_bus_ovp(BQ25970_SAFE_BUS_OVP_MV)) ||
	    !bq25970_reg_matches(dev, BQ25970_REG_BAT_OCP, 0xffu, bq25970_encode_bat_ocp(dev->dual_mode ?
	    BQ25970_SAFE_BAT_OCP_DUAL_MA : BQ25970_SAFE_BAT_OCP_SINGLE_MA)) ||
	    !bq25970_reg_matches(dev, BQ25970_REG_BUS_OCP, 0x8fu, bq25970_encode_bus_ocp(dev->dual_mode ?
	    BQ25970_SAFE_BUS_OCP_DUAL_MA : BQ25970_SAFE_BUS_OCP_SINGLE_MA)) ||
	    !bq25970_pet_watchdog(dev) ||
	    !bq25970_reg_matches(dev, BQ25970_REG_CTRL_1, 0x0fu, BQ25970_CTRL1_WD_5S))) {
		return false;
	}
	if (!dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &cur)) {
		cur = 0u;
		if (enable) {
			return false;
		}
	}
	want = (uint8_t)((cur & ~(BQ25970_CHG_EN | BQ25970_TDIE_DIS)) | (enable ? BQ25970_CHG_EN : 0u));
	dev->enabled = true;
	if (!dev->ops.write_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, want) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CHG_CTRL, &readback)) {
		return false;
	}
	if ((readback & (BQ25970_CHG_EN | BQ25970_TDIE_DIS)) != (want & BQ25970_CHG_EN)) {
		dev->enabled = (readback & BQ25970_CHG_EN) != 0;
		return false;
	}
	if (!enable) {
		if (!bq25970_reg_matches(dev, BQ25970_REG_CONVERTER_STATE, BQ25970_CONV_SWITCHING, 0)) {
			return false;
		}
		dev->enabled = false;
		return bq25970_update_bits(dev, BQ25970_REG_CTRL_1, BQ25970_CTRL1_WD_DIS, BQ25970_CTRL1_WD_DIS);
	}
	return true;
}

static inline bool
bq25970_read_telemetry(const struct bq25970_dev *dev, struct bq25970_telemetry *out)
{
	uint16_t raw_ibus = 0, raw_vbus = 0, raw_vbat = 0, raw_ibat = 0, raw_tdie = 0;
	uint8_t flt_stat = 0, flt_flag = 0, ctrl = 0, conv = 0;

	if (dev == NULL || !dev->present || out == NULL || dev->ops.read_byte == NULL) {
		return false;
	}
	if (dev->chip == BQ_CHIP_LN8000) {
		return ln8000_read_telemetry(dev, out);
	}
	if (!bq25970_read_u16_be(dev, BQ25970_REG_IBUS_ADC1, &raw_ibus) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_VBUS_ADC1, &raw_vbus) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_VBAT_ADC1, &raw_vbat) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_IBAT_ADC1, &raw_ibat) ||
	    !bq25970_read_u16_be(dev, BQ25970_REG_TDIE_ADC1, &raw_tdie) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_FLT_STAT, &flt_stat) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_FLT_FLAG, &flt_flag) ||
	    !dev->ops.read_byte(dev->ops.ctx, dev->addr, BQ25970_REG_CTRL_1, &ctrl) ||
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
	out->temp_flt = 0;
	out->voltage_fault = (conv & (BQ25970_CONV_VBUS_ERR_LO | BQ25970_CONV_VBUS_ERR_HI)) != 0;
	if ((ctrl & BQ25970_CTRL1_WD_TIMEOUT_FLAG) || (dev->enabled && (ctrl & 7u) != BQ25970_CTRL1_WD_5S)) {
		out->flt_stat |= BQ25970_FLT_CONV_OCP;
	}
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
	return vbat_mv >= BQ25970_ENTRY_VBAT_MIN_MV && vbat_mv < BQ25970_TAPER_VBAT_MV &&
	    vbus_mv >= vbat_mv * 2u + 100u && vbus_mv <= vbat_mv * 2u + 600u &&
	    vbus_mv <= BQ25970_VBUS_MAX_MV;
}

static inline bool
bq25970_start_window(enum bq25970_source source, unsigned bus, unsigned bat)
{
	return bq25970_vbus_in_window(bus, bat) &&
	    (source == BQ_SRC_PPS ? bus >= bat * 2u + 350u :
	    source == BQ_SRC_QC3 && bus >= bat * 2u + 250u && bus <= bat * 2u + 400u);
}

static inline bool
ln8000_arm_reverse_protection(struct bq25970_dev *dev, const struct bq25970_telemetry *tel)
{
	return dev && tel && dev->chip == BQ_CHIP_LN8000 && dev->initialized && dev->enabled &&
	    tel->switching && !tel->voltage_fault && !tel->flt_stat && !tel->temp_flt &&
	    tel->ibus_ma > 200u && tel->vbus_mv >= tel->vbat_mv * 2u + 250u &&
	    bq25970_vbus_in_window(tel->vbus_mv, tel->vbat_mv) &&
	    bq25970_update_bits(dev, LN8000_REG_SYS_CTRL, LN8000_SYS_REV_IIN_DET, LN8000_SYS_REV_IIN_DET) &&
	    bq25970_reg_matches(dev, LN8000_REG_SYS_CTRL, 0x0du, LN8000_SYS_REV_IIN_DET);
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

	if (in && phase != BQ_PHASE_ACTIVE && (in->tel.switching ||
	    (phase == BQ_PHASE_IDLE && in->tel.vbus_mv > 5500u &&
	    (!in->fixed_pd_9v || in->tel.vbus_mv > BQ25970_FIXED_9V_MAX_MV)))) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.reason = "unexpected switching or high VBUS";
		return d;
	}
	if (in == NULL || in->otg_active) {
		d.action = in_flight ? BQ_ACT_ABORT_FAULT : BQ_ACT_IDLE;
		d.reason = in == NULL ? "no vbus or battery" : "otg active";
		return d;
	}
	if (phase == BQ_PHASE_IDLE && in->fixed_pd_9v) {
		return d;
	}
	if (!in->vbus_present || !in->battery_present) {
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

	if (in->vbat_mv < BQ25970_ENTRY_VBAT_MIN_MV || in->tel.vbat_mv < BQ25970_ENTRY_VBAT_MIN_MV ||
	    in->tel.vbus_mv < 4000u || in->soc_percent < BQ25970_ENTRY_SOC_MIN || in->soc_percent > 100 ||
	    in->tel.tdie_c < 0 || (phase == BQ_PHASE_ACTIVE && in->active_source == BQ_SRC_NONE)) {
		d.action = in_flight ? BQ_ACT_ABORT_FAULT : BQ_ACT_IDLE;
		d.reason = "invalid charge pump inputs";
		return d;
	}
	if (phase == BQ_PHASE_ACTIVE && (!in->tel.switching || in->tel.voltage_fault || in->tel.ibus_ma > BQ25970_MAX_IBUS_MA ||
	    in->tel.ibat_ma > 6000u || (in->tel.conv_state &
	    (BQ25970_CONV_VBUS_ERR_LO | BQ25970_CONV_VBUS_ERR_HI)))) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.reason = "unsafe converter state";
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
	    (in->tel.conv_state & BQ25970_CONV_FAULT_MASK) != 0) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.reason = "charge pump hardware fault";
		return d;
	}
	if (in->tel.tdie_c >= BQ25970_TDIE_MAX_C) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "die overtemperature";
		return d;
	}
	if (in->temp_c < BQ25970_RUN_TEMP_MIN_C ||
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

	if (phase != BQ_PHASE_ACTIVE) {
		if (in_flight) {
			d.action = BQ_ACT_ABORT_FAULT;
		}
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
	if (vbat - in->tel.vbat_mv > 100u || vbat - in->vbat_mv > 100u ||
	    (phase == BQ_PHASE_ACTIVE && (!bq25970_vbus_in_window(measured_vbus, in->tel.vbat_mv) ||
	    !bq25970_vbus_in_window(measured_vbus, in->vbat_mv)))) {
		d.action = in_flight ? BQ_ACT_ABORT_FAULT : BQ_ACT_IDLE;
		d.reason = "inconsistent battery or bus voltage";
		return d;
	}
	bool ready = !in->tel.voltage_fault &&
	    !(in->tel.conv_state & (BQ25970_CONV_VBUS_ERR_LO | BQ25970_CONV_VBUS_ERR_HI)) &&
	    bq25970_start_window(src, measured_vbus, in->tel.vbat_mv) &&
	    bq25970_start_window(src, measured_vbus, in->vbat_mv);

	if (src == BQ_SRC_QC3) {
		unsigned want_mv = bq25970_target_vbus_mv(vbat, 0u, 0u);
		unsigned want_ma = bq25970_qc3_target_ibus_ma(in->temp_c);
		unsigned want_ibat_ma = bq25970_qc3_target_ibat_ma(in->temp_c);

		d.target_vbus_mv = want_mv;
		d.target_ibus_ma = want_ma;
		d.smb5_allow_9v = true;
		d.smb5_icl_ma = phase == BQ_PHASE_ACTIVE ? BQ25970_SMB5_CP_ICL_MA : BQ25970_SMB5_RAMP_ICL_MA;

		if (phase == BQ_PHASE_IDLE) {
			d.action = BQ_ACT_STEP_QC3;
			d.qc3_step_dir = measured_vbus > want_mv ? -1 : 1;
			d.enable_cp = false;
			d.reason = "start qc3 vbus ramp";
			return d;
		}

		if (phase == BQ_PHASE_QC3_RAMPING) {
			unsigned ready_hi = (in->tel.vbat_mv < in->vbat_mv ? in->tel.vbat_mv : in->vbat_mv) * 2u + 400u;
			if (ready) {
				d.action = BQ_ACT_ENABLE_CP;
				d.enable_cp = true;
				d.reason = "qc3 vbus ready, enable charge pump";
			} else if (measured_vbus >= vbat * 2u + 250u && measured_vbus <= ready_hi) {
				d.action = BQ_ACT_ABORT_FAULT;
				d.reason = "qc3 voltage not qualified";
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

		if (in->tel.ibus_ma > 2100u || in->tel.ibat_ma > BQ25970_QC3_MAX_IBAT_MA) {
			d.action = BQ_ACT_ABORT_FAULT;
			d.reason = "qc3 overcurrent";
			return d;
		}
		if (in->tel.ibus_ma > want_ma || in->tel.ibat_ma > want_ibat_ma) {
			if (!bq25970_vbus_in_window(measured_vbus - BQ25970_QC3_STEP_MV, vbat)) {
				d.action = BQ_ACT_ABORT_FAULT;
				d.reason = "qc3 current high at minimum voltage";
				return d;
			}
			d.action = BQ_ACT_STEP_QC3;
			d.qc3_step_dir = -1;
			d.enable_cp = true;
			d.reason = "regulate qc3 vbus down";
			return d;
		}

		bool under_ibus = in->tel.ibus_ma + BQ25970_QC3_IBUS_HYST_MA < want_ma;
		bool under_ibat = in->tel.ibat_ma + BQ25970_QC3_IBAT_HYST_MA < want_ibat_ma;
		unsigned max_step_vbus = (in->tel.vbat_mv < in->vbat_mv ? in->tel.vbat_mv : in->vbat_mv) * 2u + 600u;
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
	if (!bq25970_start_window(src, want_mv, in->tel.vbat_mv) ||
	    !bq25970_start_window(src, want_mv, in->vbat_mv) || want_mv < in->pps_min_mv ||
	    want_mv > in->pps_max_mv || want_ma < BQ25970_MIN_IBUS_MA) {
		d.action = phase == BQ_PHASE_IDLE ? BQ_ACT_IDLE : BQ_ACT_ABORT_FAULT;
		d.reason = "pps range incompatible";
		return d;
	}

	d.target_vbus_mv = want_mv;
	d.target_ibus_ma = want_ma;
	d.smb5_allow_9v = true;
	d.smb5_icl_ma = phase == BQ_PHASE_ACTIVE ? BQ25970_SMB5_CP_ICL_MA : BQ25970_SMB5_RAMP_ICL_MA;

	if (phase == BQ_PHASE_IDLE) {
		d.action = BQ_ACT_NEGOTIATE_PPS;
		d.enable_cp = false;
		d.reason = "request pps voltage";
		return d;
	}

	if (phase == BQ_PHASE_PPS_REQUESTED) {
		if (ready && in->negotiated_ma == want_ma && in->negotiated_mv >= in->pps_min_mv &&
		    in->negotiated_mv <= in->pps_max_mv &&
		    bq25970_start_window(src, in->negotiated_mv, in->tel.vbat_mv) &&
		    bq25970_start_window(src, in->negotiated_mv, in->vbat_mv)) {
			d.action = BQ_ACT_ENABLE_CP;
			d.enable_cp = true;
			d.reason = "vbus ready, enable charge pump";
		} else if (in->negotiated_mv == want_mv && in->negotiated_ma == want_ma) {
			d.action = BQ_ACT_IDLE;
			d.reason = "waiting for pps vbus";
		} else {
			d.action = BQ_ACT_NEGOTIATE_PPS;
			d.reason = "adjust pps startup setpoint";
		}
		return d;
	}

	if (in->negotiated_ma < BQ25970_MIN_IBUS_MA || in->negotiated_ma > in->pps_max_ma ||
	    in->negotiated_mv < in->pps_min_mv || in->negotiated_mv > in->pps_max_mv ||
	    in->tel.ibus_ma > in->negotiated_ma ||
	    !bq25970_vbus_in_window(in->negotiated_mv, vbat)) {
		d.action = BQ_ACT_ABORT_FAULT;
		d.enable_cp = false;
		d.smb5_allow_9v = false;
		d.smb5_icl_ma = 0u;
		d.reason = "vbus drifted outside 2:1 window";
		return d;
	}

	unsigned lower_mv = vbat * 2u + 100u;
	unsigned smaller_vbat = in->tel.vbat_mv < in->vbat_mv ? in->tel.vbat_mv : in->vbat_mv;
	unsigned upper_mv = smaller_vbat * 2u + 600u;
	if (lower_mv < in->pps_min_mv) {
		lower_mv = in->pps_min_mv;
	}
	if (upper_mv > in->pps_max_mv) {
		upper_mv = in->pps_max_mv;
	}
	if (upper_mv > BQ25970_VBUS_MAX_MV) {
		upper_mv = BQ25970_VBUS_MAX_MV;
	}
	d.target_vbus_mv = in->negotiated_mv;
	if (in->tel.ibus_ma > want_ma || in->tel.ibat_ma > want_ma * 2u) {
		if (in->negotiated_mv < lower_mv + BQ25970_PPS_STEP_MV) {
			d.action = BQ_ACT_ABORT_FAULT;
			d.reason = "pps current high at minimum voltage";
			return d;
		}
		d.target_vbus_mv -= BQ25970_PPS_STEP_MV;
	} else if (in->tel.ibus_ma + 150u < want_ma && in->tel.ibat_ma + 300u < want_ma * 2u &&
	    in->tel.tdie_c < BQ25970_TDIE_MAX_C - 10 &&
	    in->negotiated_mv + BQ25970_PPS_STEP_MV <= upper_mv) {
		d.target_vbus_mv += BQ25970_PPS_STEP_MV;
	}
	if (d.target_vbus_mv != in->negotiated_mv || want_ma != in->negotiated_ma) {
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
