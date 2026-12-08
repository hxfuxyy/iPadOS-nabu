#ifndef HAKIOS_BT_HID_PARSER_H
#define HAKIOS_BT_HID_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BT_HID_SOCK_PATH "/tmp/hakios-bthid.sock"

#define BT_HID_CAP_KEYBOARD (1u << 0)
#define BT_HID_CAP_MOUSE    (1u << 1)
#define BT_HID_CAP_CONSUMER (1u << 2)

#define BT_HID_PAGE_GENERIC_DESKTOP 0x01u
#define BT_HID_PAGE_KEYBOARD        0x07u
#define BT_HID_PAGE_BUTTON          0x09u
#define BT_HID_PAGE_CONSUMER        0x0cu

#define BT_HID_USAGE_GD_POINTER       0x01u
#define BT_HID_USAGE_GD_MOUSE         0x02u
#define BT_HID_USAGE_GD_KEYBOARD      0x06u
#define BT_HID_USAGE_GD_KEYPAD        0x07u
#define BT_HID_USAGE_GD_X             0x30u
#define BT_HID_USAGE_GD_Y             0x31u
#define BT_HID_USAGE_GD_WHEEL         0x38u
#define BT_HID_USAGE_CONSUMER_CONTROL 0x01u
#define BT_HID_USAGE_AC_PAN           0x0238u

#define BT_HID_MAX_FIELDS       128
#define BT_HID_MAX_FIELD_USAGES 32
#define BT_HID_MAX_PRESSED      64

enum bt_hid_event_type {
	BT_HID_EVT_KEY = 1,
	BT_HID_EVT_POINTER = 2,
	BT_HID_EVT_SCROLL = 3,
};

struct bt_hid_event {
	uint32_t type;
	uint32_t usage_page;
	uint32_t usage;
	int32_t x;
	int32_t y;
	uint32_t buttons;
	uint32_t down;
};

struct bt_hid_field {
	uint8_t report_id;
	uint16_t bit_offset;
	uint16_t bit_size;
	uint16_t report_count;
	uint16_t usage_page;
	uint32_t usage_min;
	uint32_t usage_max;
	int32_t logical_min;
	int32_t logical_max;
	bool is_variable;
	bool is_relative;
	bool is_signed;
	uint16_t usage_count;
	uint32_t usages[BT_HID_MAX_FIELD_USAGES];
};

struct bt_hid_parsed {
	uint32_t caps;
	bool uses_report_ids;
	size_t field_count;
	struct bt_hid_field fields[BT_HID_MAX_FIELDS];
};

struct bt_hid_key_entry {
	uint8_t report_id;
	uint16_t usage_page;
	uint32_t usage;
};

struct bt_hid_state {
	struct bt_hid_key_entry pressed[BT_HID_MAX_PRESSED];
	size_t pressed_count;
	uint32_t buttons;
};

enum bt_hid_wire_type {
	BT_HID_WIRE_REGISTER = 1,
	BT_HID_WIRE_UNREGISTER = 2,
	BT_HID_WIRE_EVENT = 3,
};

struct bt_hid_wire_msg {
	uint32_t type;
	uint32_t device_id;
	uint32_t caps;
	uint32_t vendor_id;
	uint32_t product_id;
	uint32_t country_code;
	uint64_t timestamp;
	struct bt_hid_event event;
	char product[64];
	char transport[32];
};

bool bt_hid_parse_descriptor(struct bt_hid_parsed *out, const uint8_t *desc, size_t len);
void bt_hid_init_boot_keyboard(struct bt_hid_parsed *out);
void bt_hid_init_boot_mouse(struct bt_hid_parsed *out);
void bt_hid_state_init(struct bt_hid_state *state);
size_t bt_hid_decode_report(const struct bt_hid_parsed *parsed, struct bt_hid_state *state,
    const uint8_t *report, size_t len, struct bt_hid_event *events, size_t max_events);

#endif
