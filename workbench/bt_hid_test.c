#include "../darwin/userland/bt_hid_parser.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void
test_boot_keyboard_descriptor(void)
{
	static const uint8_t desc[] = {
		0x05, 0x01,       /* Usage Page (Generic Desktop) */
		0x09, 0x06,       /* Usage (Keyboard) */
		0xa1, 0x01,       /* Collection (Application) */
		0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
		0x19, 0xe0,       /*   Usage Minimum (0xE0) */
		0x29, 0xe7,       /*   Usage Maximum (0xE7) */
		0x15, 0x00,       /*   Logical Minimum (0) */
		0x25, 0x01,       /*   Logical Maximum (1) */
		0x75, 0x01,       /*   Report Size (1) */
		0x95, 0x08,       /*   Report Count (8) */
		0x81, 0x02,       /*   Input (Data, Var, Abs) */
		0x95, 0x01,       /*   Report Count (1) */
		0x75, 0x08,       /*   Report Size (8) */
		0x81, 0x01,       /*   Input (Const) */
		0x95, 0x06,       /*   Report Count (6) */
		0x75, 0x08,       /*   Report Size (8) */
		0x15, 0x00,       /*   Logical Minimum (0) */
		0x25, 0x65,       /*   Logical Maximum (101) */
		0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
		0x19, 0x00,       /*   Usage Minimum (0) */
		0x29, 0x65,       /*   Usage Maximum (101) */
		0x81, 0x00,       /*   Input (Data, Array) */
		0xc0,             /* End Collection */
	};
	struct bt_hid_parsed parsed;
	struct bt_hid_state state;
	struct bt_hid_event ev[16];

	assert(bt_hid_parse_descriptor(&parsed, desc, sizeof(desc)));
	assert((parsed.caps & BT_HID_CAP_KEYBOARD) != 0);
	assert((parsed.caps & BT_HID_CAP_MOUSE) == 0);
	assert(!parsed.uses_report_ids);
	bt_hid_state_init(&state);

	uint8_t r1[8] = { 0x02, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00 };
	size_t n = bt_hid_decode_report(&parsed, &state, r1, sizeof(r1), ev, 16);
	assert(n == 2);
	assert(ev[0].type == BT_HID_EVT_KEY && ev[0].usage_page == 0x07 && ev[0].usage == 0xe1 && ev[0].down == 1);
	assert(ev[1].type == BT_HID_EVT_KEY && ev[1].usage_page == 0x07 && ev[1].usage == 0x04 && ev[1].down == 1);

	uint8_t r2[8] = { 0x02, 0x00, 0x04, 0x05, 0x00, 0x00, 0x00, 0x00 };
	n = bt_hid_decode_report(&parsed, &state, r2, sizeof(r2), ev, 16);
	assert(n == 1);
	assert(ev[0].type == BT_HID_EVT_KEY && ev[0].usage == 0x05 && ev[0].down == 1);

	uint8_t r3[8] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
	n = bt_hid_decode_report(&parsed, &state, r3, sizeof(r3), ev, 16);
	assert(n == 3);
	for (size_t i = 0; i < n; i++) {
		assert(ev[i].type == BT_HID_EVT_KEY && ev[i].down == 0);
	}
}

static void
test_combo_report_ids_and_12bit_mouse(void)
{
	static const uint8_t desc[] = {
		/* Report ID 1: Keyboard */
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x85, 0x01,
		0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
		0x75, 0x08, 0x95, 0x06, 0x15, 0x00, 0x25, 0x65, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
		0xc0,
		/* Report ID 2: 12-bit Mouse + 5 buttons + Wheel + AC Pan */
		0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
		0x85, 0x02,
		0x09, 0x01, 0xa1, 0x00,
		0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x05, 0x81, 0x02,
		0x75, 0x03, 0x95, 0x01, 0x81, 0x01,
		0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0xf8, 0x26, 0xff, 0x07, 0x75, 0x0c, 0x95, 0x02, 0x81, 0x06,
		0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0x05, 0x0c, 0x0a, 0x38, 0x02, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0xc0, 0xc0,
		/* Report ID 3: Consumer Control */
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x85, 0x03,
		0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03,
		0x09, 0xe9, 0x09, 0xea, 0x09, 0xcd, 0x81, 0x02,
		0x75, 0x05, 0x95, 0x01, 0x81, 0x01,
		0xc0,
	};
	struct bt_hid_parsed parsed;
	struct bt_hid_state state;
	struct bt_hid_event ev[16];

	assert(bt_hid_parse_descriptor(&parsed, desc, sizeof(desc)));
	assert(parsed.caps == (BT_HID_CAP_KEYBOARD | BT_HID_CAP_MOUSE | BT_HID_CAP_CONSUMER));
	assert(parsed.uses_report_ids);
	bt_hid_state_init(&state);

	/* Press key 'A' on Report ID 1 */
	uint8_t k1[8] = { 0x01, 0x00, 0x04, 0, 0, 0, 0, 0 };
	assert(bt_hid_decode_report(&parsed, &state, k1, sizeof(k1), ev, 16) == 1);
	assert(ev[0].type == BT_HID_EVT_KEY && ev[0].usage_page == 0x07 && ev[0].usage == 0x04 && ev[0].down == 1);

	/* Press Volume Up (0xE9) on Report ID 3 — must NOT release key 'A' from Report ID 1 */
	uint8_t c1[2] = { 0x03, 0x01 };
	assert(bt_hid_decode_report(&parsed, &state, c1, sizeof(c1), ev, 16) == 1);
	assert(ev[0].type == BT_HID_EVT_KEY && ev[0].usage_page == 0x0c && ev[0].usage == 0xe9 && ev[0].down == 1);

	/* Release Volume Up on Report ID 3 */
	uint8_t c2[2] = { 0x03, 0x00 };
	assert(bt_hid_decode_report(&parsed, &state, c2, sizeof(c2), ev, 16) == 1);
	assert(ev[0].type == BT_HID_EVT_KEY && ev[0].usage_page == 0x0c && ev[0].usage == 0xe9 && ev[0].down == 0);

	/* 12-bit signed mouse: buttons=0x05 (left + middle), dx=-10 (0xFF6), dy=+300 (0x12C), wheel=-2, pan=+3 */
	uint32_t x12 = (uint32_t)(-10) & 0xfffu;
	uint32_t y12 = 300u & 0xfffu;
	uint32_t packed = x12 | (y12 << 12);
	uint8_t m1[7] = {
		0x02,
		0x05,
		(uint8_t)(packed & 0xffu),
		(uint8_t)((packed >> 8) & 0xffu),
		(uint8_t)((packed >> 16) & 0xffu),
		(uint8_t)(-2),
		0x03,
	};
	size_t n = bt_hid_decode_report(&parsed, &state, m1, sizeof(m1), ev, 16);
	assert(n == 2);
	assert(ev[0].type == BT_HID_EVT_POINTER && ev[0].x == -10 && ev[0].y == 300 && ev[0].buttons == 0x05);
	assert(ev[1].type == BT_HID_EVT_SCROLL && ev[1].x == 3 && ev[1].y == -2);

	/* Release buttons with zero movement still emits pointer event */
	uint8_t m2[7] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
	n = bt_hid_decode_report(&parsed, &state, m2, sizeof(m2), ev, 16);
	assert(n == 1);
	assert(ev[0].type == BT_HID_EVT_POINTER && ev[0].x == 0 && ev[0].y == 0 && ev[0].buttons == 0);
}

static void
test_boot_fallbacks(void)
{
	struct bt_hid_parsed parsed;
	struct bt_hid_state state;
	struct bt_hid_event ev[8];

	bt_hid_init_boot_keyboard(&parsed);
	bt_hid_state_init(&state);
	uint8_t k[8] = { 0x01, 0x00, 0x06, 0, 0, 0, 0, 0 };
	assert(bt_hid_decode_report(&parsed, &state, k, sizeof(k), ev, 8) == 2);
	assert(ev[0].usage == 0xe0 && ev[0].down == 1);
	assert(ev[1].usage == 0x06 && ev[1].down == 1);

	bt_hid_init_boot_mouse(&parsed);
	bt_hid_state_init(&state);
	uint8_t m[3] = { 0x01, (uint8_t)(-5), 12 };
	assert(bt_hid_decode_report(&parsed, &state, m, sizeof(m), ev, 8) == 1);
	assert(ev[0].type == BT_HID_EVT_POINTER && ev[0].x == -5 && ev[0].y == 12 && ev[0].buttons == 0x01);
}

static void
test_consumer_array_and_16bit_mouse(void)
{
	static const uint8_t desc[] = {
		/* Report ID 1: 16-bit Consumer Control Array */
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x85, 0x01,
		0x15, 0x00, 0x26, 0xff, 0x03,
		0x19, 0x00, 0x2a, 0xff, 0x03,
		0x75, 0x10, 0x95, 0x01,
		0x81, 0x00,
		0xc0,
		/* Report ID 2: 16-bit buttons + 16-bit signed X/Y + 8-bit wheel */
		0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
		0x85, 0x02,
		0x09, 0x01, 0xa1, 0x00,
		0x05, 0x09, 0x19, 0x01, 0x29, 0x10, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x10, 0x81, 0x02,
		0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,
		0x09, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0xc0, 0xc0,
	};
	struct bt_hid_parsed parsed;
	struct bt_hid_state state;
	struct bt_hid_event ev[16];

	assert(bt_hid_parse_descriptor(&parsed, desc, sizeof(desc)));
	assert(parsed.uses_report_ids);
	assert((parsed.caps & (BT_HID_CAP_CONSUMER | BT_HID_CAP_MOUSE)) == (BT_HID_CAP_CONSUMER | BT_HID_CAP_MOUSE));
	bt_hid_state_init(&state);

	/* Press Play/Pause (0x00CD) */
	uint8_t c1[3] = { 0x01, 0xcd, 0x00 };
	assert(bt_hid_decode_report(&parsed, &state, c1, sizeof(c1), ev, 16) == 1);
	assert(ev[0].type == BT_HID_EVT_KEY && ev[0].usage_page == BT_HID_PAGE_CONSUMER &&
	    ev[0].usage == 0x00cd && ev[0].down == 1);

	/* Switch directly to Volume Up (0x00E9): emits up for 0x00CD then down for 0x00E9 */
	uint8_t c2[3] = { 0x01, 0xe9, 0x00 };
	assert(bt_hid_decode_report(&parsed, &state, c2, sizeof(c2), ev, 16) == 2);
	assert(ev[0].usage == 0x00cd && ev[0].down == 0);
	assert(ev[1].usage == 0x00e9 && ev[1].down == 1);

	/* Release */
	uint8_t c3[3] = { 0x01, 0x00, 0x00 };
	assert(bt_hid_decode_report(&parsed, &state, c3, sizeof(c3), ev, 16) == 1);
	assert(ev[0].usage == 0x00e9 && ev[0].down == 0);

	/* 16-bit buttons (bit 0 + bit 4 = 0x0011), dx = -500 (0xFE0C), dy = +1000 (0x03E8), wheel = -3 */
	uint8_t m1[8] = { 0x02, 0x11, 0x00, 0x0c, 0xfe, 0xe8, 0x03, (uint8_t)(-3) };
	assert(bt_hid_decode_report(&parsed, &state, m1, sizeof(m1), ev, 16) == 2);
	assert(ev[0].type == BT_HID_EVT_POINTER && ev[0].buttons == 0x11u && ev[0].x == -500 && ev[0].y == 1000);
	assert(ev[1].type == BT_HID_EVT_SCROLL && ev[1].x == 0 && ev[1].y == -3);
}

static void
test_boot_keyboard_6kro_and_modifiers(void)
{
	struct bt_hid_parsed parsed;
	struct bt_hid_state state;
	struct bt_hid_event ev[16];

	bt_hid_init_boot_keyboard(&parsed);
	bt_hid_state_init(&state);

	/* Press Left Ctrl (bit 0 = 0xE0) + Right GUI (bit 7 = 0xE7) + 6 keys (0x04..0x09) */
	uint8_t r1[8] = { 0x81, 0x00, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09 };
	size_t n = bt_hid_decode_report(&parsed, &state, r1, sizeof(r1), ev, 16);
	assert(n == 8);
	assert(ev[0].usage == 0xe0 && ev[0].down == 1);
	assert(ev[1].usage == 0xe7 && ev[1].down == 1);
	assert(ev[7].usage == 0x09 && ev[7].down == 1);

	/* Release 0x05 and 0x08, press 0x0a: ups emitted before downs */
	uint8_t r2[8] = { 0x81, 0x00, 0x04, 0x06, 0x07, 0x09, 0x0a, 0x00 };
	n = bt_hid_decode_report(&parsed, &state, r2, sizeof(r2), ev, 16);
	assert(n == 3);
	assert(ev[0].usage == 0x05 && ev[0].down == 0);
	assert(ev[1].usage == 0x08 && ev[1].down == 0);
	assert(ev[2].usage == 0x0a && ev[2].down == 1);
}

int
main(void)
{
	test_boot_keyboard_descriptor();
	test_combo_report_ids_and_12bit_mouse();
	test_boot_fallbacks();
	test_consumer_array_and_16bit_mouse();
	test_boot_keyboard_6kro_and_modifiers();
	puts("bt_hid_test: ok");
	return 0;
}
