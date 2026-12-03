#ifndef HAKIOS_USBHOST_PM8150B_H
#define HAKIOS_USBHOST_PM8150B_H

#include "typec_pm8150b.h"

#define TYPEC_MODE_CFG          0x44
#define TYPEC_ROLE_MASK         0x07u
#define TYPEC_ROLE_SOURCE       (1u << 2)
#define TYPEC_ROLE_SINK         (1u << 1)
#define TYPEC_ROLE_DISABLED     (1u << 0)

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
