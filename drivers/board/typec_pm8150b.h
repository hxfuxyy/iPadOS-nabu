/* PM8150B Type-C status on nabu (SPMI SID 2, peripheral 0x15). */
#ifndef HAKIOS_TYPEC_PM8150B_H
#define HAKIOS_TYPEC_PM8150B_H

#include <stdbool.h>
#include <stdint.h>

#define TYPEC_SINK_STATUS      0x06
#define TYPEC_SOURCE_STATUS    0x08
#define TYPEC_STATE_MACHINE_STATUS 0x09
#define TYPEC_SM_STATUS        0x0a
#define TYPEC_MISC_STATUS      0x0b
#define TYPEC_VCONN_CONTROL    0x46
#define TYPEC_DEBOUNCE_OPTION  0x62
#define TYPEC_TCC_2MS          (1u << 2)

#define TYPEC_FSM_ATTACHED     (1u << 5)
#define TYPEC_USBIN_LT_LV      (1u << 7)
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

#define TYPEC_CC_DEBOUNCE_US   100000u
#define TYPEC_PD_DEBOUNCE_US   20000u
#define TYPEC_ACTIVE_POLL_MS   10u

struct typec_sample {
	uint8_t sink;
	uint8_t source;
	uint8_t fsm;
	uint8_t sm;
	uint8_t misc;
};

static inline enum typec_attachment
typec_port_attachment(struct typec_sample sample)
{
	enum typec_attachment attachment = typec_attachment(sample.misc, sample.source);
	if (attachment == TYPEC_PARTNER_SINK &&
	    ((sample.misc & TYPEC_VBUS_ERROR) ||
	    (sample.sm & (TYPEC_VSAFE0V | TYPEC_VSAFE5V)) == (TYPEC_VSAFE0V | TYPEC_VSAFE5V))) {
		return TYPEC_FAULT;
	}
	if ((attachment == TYPEC_PARTNER_SINK || attachment == TYPEC_PARTNER_SOURCE) &&
	    !(sample.fsm & TYPEC_FSM_ATTACHED)) {
		return TYPEC_UNSTABLE;
	}
	return attachment;
}

static inline bool
typec_sink_sample_ready(struct typec_sample sample)
{
	return typec_port_attachment(sample) == TYPEC_PARTNER_SOURCE &&
	    (sample.misc & TYPEC_VBUS_PRESENT) && !(sample.sm & TYPEC_VSAFE0V) &&
	    !typec_sink_fault(sample.misc, sample.sink);
}

struct typec_link {
	enum typec_attachment partner;
	bool cc2;
	bool pending;
	uint64_t since_us;
	struct typec_sample first_bad;
};

enum typec_link_result {
	TYPEC_LINK_STABLE,
	TYPEC_LINK_HOLD,
	TYPEC_LINK_RECOVERED,
	TYPEC_LINK_LOST,
};

static inline bool
typec_source_hold_safe(struct typec_sample sample)
{
	uint8_t source = sample.source & TYPEC_SRC_MASK;
	const bool rd = (sample.misc & TYPEC_ATTACHED) &&
	    (source == TYPEC_SRC_RD_OPEN || source == TYPEC_SRC_RD_RA);

	return (sample.misc & TYPEC_LOCAL_SOURCE) &&
	    !(sample.misc & TYPEC_VBUS_ERROR) &&
	    !(sample.sm & TYPEC_VSAFE0V) &&
	    !(sample.sink & (TYPEC_SNK_RP_MASK | TYPEC_SNK_DAM_MASK)) &&
	    (rd || (!(sample.misc & (TYPEC_WATER | TYPEC_ATTACHED | TYPEC_VBUS_PRESENT)) &&
	    (sample.sm & TYPEC_VSAFE5V)));
}

static inline bool
typec_cc_debounced(struct typec_link *candidate, enum typec_attachment attachment,
    uint8_t misc, uint64_t now_us)
{
	if (attachment != TYPEC_PARTNER_SINK && attachment != TYPEC_PARTNER_SOURCE) {
		candidate->pending = false;
		return false;
	}
	bool cc2 = (misc & TYPEC_CC2) != 0;
	if (!candidate->pending || candidate->partner != attachment || candidate->cc2 != cc2) {
		candidate->pending = true;
		candidate->partner = attachment;
		candidate->cc2 = cc2;
		candidate->since_us = now_us;
	}
	return now_us - candidate->since_us >= TYPEC_CC_DEBOUNCE_US;
}

static inline enum typec_link_result
typec_update_link(struct typec_link *link, struct typec_sample sample,
    enum typec_attachment partner, bool can_hold, uint64_t now_us)
{
	bool attached = partner == TYPEC_PARTNER_SOURCE || partner == TYPEC_PARTNER_SINK;
	bool cc2 = (sample.misc & TYPEC_CC2) != 0;
	if (link->partner == TYPEC_DETACHED) {
		if (attached) {
			link->partner = partner;
			link->cc2 = cc2;
		}
		return TYPEC_LINK_STABLE;
	}

	bool orientation_changed = (sample.misc & TYPEC_ATTACHED) && cc2 != link->cc2;
	bool within_window = !link->pending || now_us - link->since_us <= TYPEC_PD_DEBOUNCE_US;
	if (within_window && !orientation_changed && partner == link->partner) {
		bool recovered = link->pending;
		link->pending = false;
		return recovered ? TYPEC_LINK_RECOVERED : TYPEC_LINK_STABLE;
	}
	if (can_hold && !attached && !orientation_changed &&
	    (!link->pending || now_us - link->since_us < TYPEC_PD_DEBOUNCE_US)) {
		if (!link->pending) {
			link->since_us = now_us;
			link->pending = true;
			link->first_bad = sample;
		}
		return TYPEC_LINK_HOLD;
	}
	link->partner = TYPEC_DETACHED;
	link->pending = false;
	return TYPEC_LINK_LOST;
}

#endif
