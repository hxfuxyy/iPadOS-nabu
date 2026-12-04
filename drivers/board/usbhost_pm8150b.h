#ifndef HAKIOS_USBHOST_PM8150B_H
#define HAKIOS_USBHOST_PM8150B_H

#include "typec_pm8150b.h"

#define TYPEC_MODE_CFG          0x44
#define TYPEC_ROLE_MASK         0x07u
#define TYPEC_ROLE_SOURCE       (1u << 2)
#define TYPEC_ROLE_SINK         (1u << 1)
#define TYPEC_ROLE_DISABLED     (1u << 0)

#define SMB5_CURRENT_STEP_MA    50u
#define SMB5_APSD_DONE          (1u << 0)
#define SMB5_APSD_SDP           (1u << 0)
#define SMB5_APSD_OCP           (1u << 1)
#define SMB5_APSD_CDP           (1u << 2)
#define SMB5_APSD_DCP           (1u << 3)
#define SMB5_APSD_FLOAT         (1u << 4)
#define SMB5_APSD_QC2           (1u << 5)
#define SMB5_APSD_QC3           (1u << 6)
#define SMB5_APSD_FAST_MASK     (SMB5_APSD_DCP | SMB5_APSD_QC2 | SMB5_APSD_QC3)

#define SMB5_ADAPTER_ALLOW_5V    0x00u
#define SMB5_ADAPTER_ALLOW_5V_9V 0x03u
#define SMB5_JEITA_HARDLIMIT     (1u << 4)
#define SMB5_JEITA_HOT_SL_CCC    (1u << 1)
#define SMB5_JEITA_COLD_SL_CCC   (1u << 0)
#define SMB5_JEITA_REQUIRED      (SMB5_JEITA_HARDLIMIT | SMB5_JEITA_HOT_SL_CCC | SMB5_JEITA_COLD_SL_CCC)

#define SMB5_FAST_ICL_MAX_MA    2000u
#define SMB5_FAST_FCC_MAX_MA    3200u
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
	bool is_dcp_hvdcp = (apsd_status & SMB5_APSD_DONE) != 0 &&
	    (apsd_result & SMB5_APSD_FAST_MASK) != 0;
	unsigned rp_ma = typec_sink_rp_ma(typec_sink);
	bool is_typec_high = rp_ma >= 1500u;
	if (!is_dcp_hvdcp && !is_typec_high) {
		return plan;
	}
	if (battery_temp_c <= -100) {
		return plan;
	}

	plan.permit_write = true;
	if (temp_status != 0 || battery_temp_c > 45 || battery_temp_c < 5) {
		return plan;
	}

	unsigned base_icl = is_dcp_hvdcp ? SMB5_FAST_ICL_MAX_MA :
	    (rp_ma >= 3000u ? SMB5_FAST_ICL_MAX_MA : 1500u);
	unsigned base_fcc = is_dcp_hvdcp ? SMB5_FAST_FCC_MAX_MA :
	    (rp_ma >= 3000u ? SMB5_FAST_FCC_MAX_MA : 1500u);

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

	if (is_dcp_hvdcp) {
		plan.hvdcp_enable = true;
		plan.adapter_allow = SMB5_ADAPTER_ALLOW_5V_9V;
		plan.voltage_mv = 9000u;
	}
	return plan;
}

enum usbhost_vbus_state {
	USBHOST_VBUS_INACTIVE,
	USBHOST_VBUS_WAITING,
	USBHOST_VBUS_SAFE0,
	USBHOST_VBUS_SAFE5,
	USBHOST_VBUS_UNEXPECTED,
};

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

#endif
