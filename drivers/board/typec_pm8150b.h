/* PM8150B Type-C status on nabu (SPMI SID 2, peripheral 0x15). */
#ifndef HAKIOS_TYPEC_PM8150B_H
#define HAKIOS_TYPEC_PM8150B_H

#include <stdbool.h>
#include <stdint.h>

#define TYPEC_SINK_STATUS      0x06
#define TYPEC_SOURCE_STATUS    0x08
#define TYPEC_SM_STATUS        0x0a
#define TYPEC_MISC_STATUS      0x0b

#define TYPEC_VSAFE0V          (1u << 6)
#define TYPEC_VSAFE5V          (1u << 5)
#define TYPEC_WATER            (1u << 7)
#define TYPEC_LOCAL_SOURCE     (1u << 6)
#define TYPEC_VBUS_PRESENT     (1u << 5)
#define TYPEC_VBUS_ERROR       (1u << 4)
#define TYPEC_DEBOUNCED        (1u << 3)
#define TYPEC_CC2              (1u << 1)
#define TYPEC_ATTACHED         (1u << 0)

#define TYPEC_SRC_RD_OPEN      (1u << 3)
#define TYPEC_SRC_RD_RA        (1u << 2)
#define TYPEC_SRC_MASK         0x1fu

#define TYPEC_SNK_RP_SHORT     (1u << 0)
#define TYPEC_SNK_RP_3P0       (1u << 1)
#define TYPEC_SNK_RP_1P5       (1u << 2)
#define TYPEC_SNK_RP_STD       (1u << 3)
#define TYPEC_SNK_RP_MASK      (TYPEC_SNK_RP_SHORT | TYPEC_SNK_RP_3P0 | TYPEC_SNK_RP_1P5 | TYPEC_SNK_RP_STD)
#define TYPEC_SNK_DAM_3000     (1u << 4)
#define TYPEC_SNK_DAM_1500     (1u << 5)
#define TYPEC_SNK_DAM_500      (1u << 6)
#define TYPEC_SNK_DAM_MASK     (TYPEC_SNK_DAM_3000 | TYPEC_SNK_DAM_1500 | TYPEC_SNK_DAM_500)

static inline unsigned
typec_sink_rp_ma(uint8_t sink)
{
	if (sink & TYPEC_SNK_DAM_MASK) {
		return sink & TYPEC_SNK_DAM_3000 ? 3000u : sink & TYPEC_SNK_DAM_1500 ? 1500u : 500u;
	}
	switch (sink & TYPEC_SNK_RP_MASK) {
	case TYPEC_SNK_RP_3P0: return 3000u;
	case TYPEC_SNK_RP_1P5: return 1500u;
	case TYPEC_SNK_RP_STD: return 500u;
	default:               return 0u;
	}
}

enum typec_attachment {
	TYPEC_DETACHED,
	TYPEC_UNSTABLE,
	TYPEC_FAULT,
	TYPEC_PARTNER_SOURCE,
	TYPEC_PARTNER_SINK,
	TYPEC_ACCESSORY,
};

static inline enum typec_attachment
typec_attachment(uint8_t misc, uint8_t source)
{
	if (!(misc & TYPEC_ATTACHED)) {
		return (misc & TYPEC_WATER) ? TYPEC_FAULT : TYPEC_DETACHED;
	}
	if (!(misc & TYPEC_DEBOUNCED)) {
		return TYPEC_UNSTABLE;
	}
	if (!(misc & TYPEC_LOCAL_SOURCE)) {
		if ((misc & TYPEC_VBUS_ERROR) && !(misc & TYPEC_VBUS_PRESENT)) {
			return TYPEC_FAULT;
		}
		return TYPEC_PARTNER_SOURCE;
	}
	source &= TYPEC_SRC_MASK;
	return source == TYPEC_SRC_RD_OPEN || source == TYPEC_SRC_RD_RA ?
	       TYPEC_PARTNER_SINK : TYPEC_ACCESSORY;
}

static inline bool
typec_sink_fault(uint8_t misc, uint8_t sink)
{
	const uint8_t attached_sink = TYPEC_VBUS_PRESENT | TYPEC_DEBOUNCED | TYPEC_ATTACHED;

	return (misc & TYPEC_VBUS_ERROR) ||
	    ((misc & TYPEC_WATER) &&
	    ((misc & (attached_sink | TYPEC_LOCAL_SOURCE)) != attached_sink ||
	    (sink & TYPEC_SNK_DAM_MASK) || typec_sink_rp_ma(sink) == 0));
}

static inline bool
typec_sink_vbus(enum typec_attachment attachment, uint8_t misc, uint8_t sink)
{
	if (!(misc & TYPEC_VBUS_PRESENT) || (misc & TYPEC_LOCAL_SOURCE)) {
		return false;
	}
	return attachment == TYPEC_PARTNER_SOURCE ||
	    (attachment == TYPEC_FAULT && !(misc & TYPEC_WATER)) ||
	    (attachment == TYPEC_DETACHED && (sink & TYPEC_SNK_DAM_MASK) != 0);
}

#endif
