#include "bt_hid_parser.h"

#include <string.h>

#define HID_ITEM_TYPE_MAIN   0
#define HID_ITEM_TYPE_GLOBAL 1
#define HID_ITEM_TYPE_LOCAL  2

#define HID_MAIN_INPUT          0x08
#define HID_MAIN_OUTPUT         0x09
#define HID_MAIN_COLLECTION     0x0a
#define HID_MAIN_FEATURE        0x0b
#define HID_MAIN_END_COLLECTION 0x0c

#define HID_GLOBAL_USAGE_PAGE   0x00
#define HID_GLOBAL_LOGICAL_MIN  0x01
#define HID_GLOBAL_LOGICAL_MAX  0x02
#define HID_GLOBAL_REPORT_SIZE  0x07
#define HID_GLOBAL_REPORT_ID    0x08
#define HID_GLOBAL_REPORT_COUNT 0x09
#define HID_GLOBAL_PUSH         0x0a
#define HID_GLOBAL_POP          0x0b

#define HID_LOCAL_USAGE     0x00
#define HID_LOCAL_USAGE_MIN 0x01
#define HID_LOCAL_USAGE_MAX 0x02

#define HID_GLOBAL_STACK_DEPTH 8

struct hid_global_state {
	uint16_t usage_page;
	int32_t logical_min;
	int32_t logical_max;
	uint16_t report_size;
	uint16_t report_count;
	uint8_t report_id;
};

struct hid_local_state {
	uint32_t usages[BT_HID_MAX_FIELD_USAGES];
	uint16_t usage_count;
	uint32_t usage_min;
	uint32_t usage_max;
	bool has_range;
};

static uint32_t
read_u32_le(const uint8_t *p, uint8_t size)
{
	uint32_t v = 0;

	for (uint8_t i = 0; i < size; i++) {
		v |= (uint32_t)p[i] << (8u * i);
	}
	return v;
}

static int32_t
read_s32_le(const uint8_t *p, uint8_t size)
{
	uint32_t v = read_u32_le(p, size);

	if (size == 1 && (v & 0x80u)) {
		v |= 0xffffff00u;
	} else if (size == 2 && (v & 0x8000u)) {
		v |= 0xffff0000u;
	}
	return (int32_t)v;
}

static uint32_t
extract_bits_u32(const uint8_t *buf, size_t buf_len, uint32_t bit_offset, uint16_t bit_size)
{
	uint32_t val = 0;

	if (bit_size == 0 || bit_size > 32) {
		return 0;
	}
	if ((uint64_t)bit_offset + (uint64_t)bit_size > (uint64_t)buf_len * 8u) {
		return 0;
	}
	for (uint16_t i = 0; i < bit_size; i++) {
		uint32_t pos = bit_offset + i;
		uint8_t bit = (uint8_t)((buf[pos >> 3] >> (pos & 7u)) & 1u);

		val |= (uint32_t)bit << i;
	}
	return val;
}

static int32_t
extract_bits_s32(const uint8_t *buf, size_t buf_len, uint32_t bit_offset, uint16_t bit_size)
{
	uint32_t val = extract_bits_u32(buf, buf_len, bit_offset, bit_size);

	if (bit_size > 0 && bit_size < 32) {
		uint32_t sign = 1u << (bit_size - 1u);
		if (val & sign) {
			val |= ~((1u << bit_size) - 1u);
		}
	}
	return (int32_t)val;
}

static void
update_caps_from_usage(struct bt_hid_parsed *out, uint16_t page, uint32_t usage)
{
	if (page == BT_HID_PAGE_GENERIC_DESKTOP) {
		if (usage == BT_HID_USAGE_GD_KEYBOARD || usage == BT_HID_USAGE_GD_KEYPAD) {
			out->caps |= BT_HID_CAP_KEYBOARD;
		} else if (usage == BT_HID_USAGE_GD_MOUSE || usage == BT_HID_USAGE_GD_POINTER ||
		    usage == BT_HID_USAGE_GD_X || usage == BT_HID_USAGE_GD_Y || usage == BT_HID_USAGE_GD_WHEEL) {
			out->caps |= BT_HID_CAP_MOUSE;
		}
	} else if (page == BT_HID_PAGE_KEYBOARD) {
		out->caps |= BT_HID_CAP_KEYBOARD;
	} else if (page == BT_HID_PAGE_BUTTON) {
		out->caps |= BT_HID_CAP_MOUSE;
	} else if (page == BT_HID_PAGE_CONSUMER) {
		if (usage == BT_HID_USAGE_AC_PAN) {
			out->caps |= BT_HID_CAP_MOUSE;
		} else {
			out->caps |= BT_HID_CAP_CONSUMER;
		}
	}
}

bool
bt_hid_parse_descriptor(struct bt_hid_parsed *out, const uint8_t *desc, size_t len)
{
	struct hid_global_state global;
	struct hid_global_state stack[HID_GLOBAL_STACK_DEPTH];
	struct hid_local_state local;
	uint32_t bit_offsets[256];
	size_t sp = 0;
	size_t i = 0;

	if (out == NULL || desc == NULL || len == 0) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	memset(&global, 0, sizeof(global));
	memset(&local, 0, sizeof(local));
	memset(bit_offsets, 0, sizeof(bit_offsets));

	while (i < len) {
		uint8_t prefix = desc[i++];

		if (prefix == 0xfe) {
			if (i + 2 > len) {
				break;
			}
			uint8_t dsize = desc[i];
			i += 2u + (size_t)dsize;
			continue;
		}
		uint8_t size_code = prefix & 0x03u;
		uint8_t dsize = size_code == 3 ? 4 : size_code;
		uint8_t type = (prefix >> 2) & 0x03u;
		uint8_t tag = (prefix >> 4) & 0x0fu;

		if (i + dsize > len) {
			break;
		}
		const uint8_t *data = desc + i;
		i += dsize;

		if (type == HID_ITEM_TYPE_GLOBAL) {
			switch (tag) {
			case HID_GLOBAL_USAGE_PAGE:
				global.usage_page = (uint16_t)read_u32_le(data, dsize);
				break;
			case HID_GLOBAL_LOGICAL_MIN:
				global.logical_min = read_s32_le(data, dsize);
				break;
			case HID_GLOBAL_LOGICAL_MAX:
				global.logical_max = read_s32_le(data, dsize);
				break;
			case HID_GLOBAL_REPORT_SIZE:
				global.report_size = (uint16_t)read_u32_le(data, dsize);
				break;
			case HID_GLOBAL_REPORT_ID:
				global.report_id = (uint8_t)read_u32_le(data, dsize);
				out->uses_report_ids = true;
				break;
			case HID_GLOBAL_REPORT_COUNT:
				global.report_count = (uint16_t)read_u32_le(data, dsize);
				break;
			case HID_GLOBAL_PUSH:
				if (sp < HID_GLOBAL_STACK_DEPTH) {
					stack[sp++] = global;
				}
				break;
			case HID_GLOBAL_POP:
				if (sp > 0) {
					global = stack[--sp];
				}
				break;
			default:
				break;
			}
		} else if (type == HID_ITEM_TYPE_LOCAL) {
			uint32_t val = read_u32_le(data, dsize);

			switch (tag) {
			case HID_LOCAL_USAGE:
				if (local.usage_count < BT_HID_MAX_FIELD_USAGES) {
					local.usages[local.usage_count++] = dsize == 4 ? (val & 0xffffu) : val;
				}
				break;
			case HID_LOCAL_USAGE_MIN:
				local.usage_min = dsize == 4 ? (val & 0xffffu) : val;
				local.has_range = true;
				break;
			case HID_LOCAL_USAGE_MAX:
				local.usage_max = dsize == 4 ? (val & 0xffffu) : val;
				local.has_range = true;
				break;
			default:
				break;
			}
		} else if (type == HID_ITEM_TYPE_MAIN) {
			uint32_t flags = read_u32_le(data, dsize);

			if (tag == HID_MAIN_COLLECTION) {
				if (local.usage_count > 0) {
					update_caps_from_usage(out, global.usage_page, local.usages[0]);
				}
			} else if (tag == HID_MAIN_INPUT) {
				uint32_t bits = (uint32_t)global.report_size * (uint32_t)global.report_count;
				bool is_constant = (flags & 0x01u) != 0;

				if (!is_constant && bits > 0 && out->field_count < BT_HID_MAX_FIELDS) {
					struct bt_hid_field *f = &out->fields[out->field_count++];

					memset(f, 0, sizeof(*f));
					f->report_id = global.report_id;
					f->bit_offset = (uint16_t)bit_offsets[global.report_id];
					f->bit_size = global.report_size;
					f->report_count = global.report_count;
					f->usage_page = global.usage_page;
					f->logical_min = global.logical_min;
					f->logical_max = global.logical_max;
					f->is_variable = (flags & 0x02u) != 0;
					f->is_relative = (flags & 0x04u) != 0;
					f->is_signed = global.logical_min < 0;
					if (local.has_range) {
						f->usage_min = local.usage_min;
						f->usage_max = local.usage_max;
						update_caps_from_usage(out, f->usage_page, f->usage_min);
					} else if (local.usage_count > 0) {
						f->usage_count = local.usage_count;
						memcpy(f->usages, local.usages, sizeof(uint32_t) * local.usage_count);
						f->usage_min = local.usages[0];
						f->usage_max = local.usages[local.usage_count - 1];
						for (uint16_t u = 0; u < local.usage_count; u++) {
							update_caps_from_usage(out, f->usage_page, local.usages[u]);
						}
					} else {
						update_caps_from_usage(out, f->usage_page, 0);
					}
				}
				bit_offsets[global.report_id] += bits;
			}
			memset(&local, 0, sizeof(local));
		}
	}
	return out->field_count > 0;
}

void
bt_hid_init_boot_keyboard(struct bt_hid_parsed *out)
{
	if (out == NULL) {
		return;
	}
	memset(out, 0, sizeof(*out));
	out->caps = BT_HID_CAP_KEYBOARD;
	out->uses_report_ids = false;
	out->field_count = 2;

	out->fields[0].report_id = 0;
	out->fields[0].bit_offset = 0;
	out->fields[0].bit_size = 1;
	out->fields[0].report_count = 8;
	out->fields[0].usage_page = BT_HID_PAGE_KEYBOARD;
	out->fields[0].usage_min = 0xe0;
	out->fields[0].usage_max = 0xe7;
	out->fields[0].logical_min = 0;
	out->fields[0].logical_max = 1;
	out->fields[0].is_variable = true;

	out->fields[1].report_id = 0;
	out->fields[1].bit_offset = 16;
	out->fields[1].bit_size = 8;
	out->fields[1].report_count = 6;
	out->fields[1].usage_page = BT_HID_PAGE_KEYBOARD;
	out->fields[1].usage_min = 0x00;
	out->fields[1].usage_max = 0xff;
	out->fields[1].logical_min = 0;
	out->fields[1].logical_max = 0xff;
	out->fields[1].is_variable = false;
}

void
bt_hid_init_boot_mouse(struct bt_hid_parsed *out)
{
	if (out == NULL) {
		return;
	}
	memset(out, 0, sizeof(*out));
	out->caps = BT_HID_CAP_MOUSE;
	out->uses_report_ids = false;
	out->field_count = 2;

	out->fields[0].report_id = 0;
	out->fields[0].bit_offset = 0;
	out->fields[0].bit_size = 1;
	out->fields[0].report_count = 3;
	out->fields[0].usage_page = BT_HID_PAGE_BUTTON;
	out->fields[0].usage_min = 1;
	out->fields[0].usage_max = 3;
	out->fields[0].logical_min = 0;
	out->fields[0].logical_max = 1;
	out->fields[0].is_variable = true;

	out->fields[1].report_id = 0;
	out->fields[1].bit_offset = 8;
	out->fields[1].bit_size = 8;
	out->fields[1].report_count = 2;
	out->fields[1].usage_page = BT_HID_PAGE_GENERIC_DESKTOP;
	out->fields[1].logical_min = -127;
	out->fields[1].logical_max = 127;
	out->fields[1].is_variable = true;
	out->fields[1].is_relative = true;
	out->fields[1].is_signed = true;
	out->fields[1].usage_count = 2;
	out->fields[1].usages[0] = BT_HID_USAGE_GD_X;
	out->fields[1].usages[1] = BT_HID_USAGE_GD_Y;
}

void
bt_hid_state_init(struct bt_hid_state *state)
{
	if (state != NULL) {
		memset(state, 0, sizeof(*state));
	}
}

static uint32_t
field_usage_at(const struct bt_hid_field *f, uint16_t index)
{
	if (f->usage_count > 0) {
		return index < f->usage_count ? f->usages[index] : f->usages[f->usage_count - 1];
	}
	uint32_t u = f->usage_min + index;

	if (f->usage_max >= f->usage_min && u > f->usage_max) {
		return f->usage_max;
	}
	return u;
}

static bool
key_list_contains(const struct bt_hid_key_entry *list, size_t count, uint8_t report_id, uint16_t page, uint32_t usage)
{
	for (size_t i = 0; i < count; i++) {
		if (list[i].report_id == report_id && list[i].usage_page == page && list[i].usage == usage) {
			return true;
		}
	}
	return false;
}

static void
key_list_add(struct bt_hid_key_entry *list, size_t *count, uint8_t report_id, uint16_t page, uint32_t usage)
{
	if (usage == 0 || *count >= BT_HID_MAX_PRESSED) {
		return;
	}
	if (page == BT_HID_PAGE_KEYBOARD && usage <= 3u) {
		return;
	}
	if (!key_list_contains(list, *count, report_id, page, usage)) {
		list[*count].report_id = report_id;
		list[*count].usage_page = page;
		list[*count].usage = usage;
		(*count)++;
	}
}

size_t
bt_hid_decode_report(const struct bt_hid_parsed *parsed, struct bt_hid_state *state,
    const uint8_t *report, size_t len, struct bt_hid_event *events, size_t max_events)
{
	struct bt_hid_key_entry cur_keys[BT_HID_MAX_PRESSED];
	size_t cur_key_count = 0;
	uint8_t report_id = 0;
	const uint8_t *payload = report;
	size_t payload_len = len;
	size_t emitted = 0;
	bool saw_key_fields = false;
	bool saw_pointer = false;
	bool saw_buttons = false;
	bool saw_scroll = false;
	int32_t dx = 0;
	int32_t dy = 0;
	int32_t scroll_x = 0;
	int32_t scroll_y = 0;
	uint32_t buttons = 0;

	if (parsed == NULL || state == NULL || report == NULL || len == 0 || events == NULL || max_events == 0) {
		return 0;
	}
	if (parsed->uses_report_ids) {
		report_id = report[0];
		payload = report + 1;
		payload_len = len - 1;
	}

	for (size_t fi = 0; fi < parsed->field_count; fi++) {
		const struct bt_hid_field *f = &parsed->fields[fi];

		if (f->report_id != report_id) {
			continue;
		}
		if (f->usage_page == BT_HID_PAGE_KEYBOARD) {
			saw_key_fields = true;
			if (f->is_variable) {
				for (uint16_t k = 0; k < f->report_count; k++) {
					uint32_t v = extract_bits_u32(payload, payload_len,
					    (uint32_t)f->bit_offset + (uint32_t)k * f->bit_size, f->bit_size);
					if (v != 0) {
						key_list_add(cur_keys, &cur_key_count, report_id,
						    BT_HID_PAGE_KEYBOARD, field_usage_at(f, k));
					}
				}
			} else {
				for (uint16_t k = 0; k < f->report_count; k++) {
					uint32_t v = extract_bits_u32(payload, payload_len,
					    (uint32_t)f->bit_offset + (uint32_t)k * f->bit_size, f->bit_size);
					if (v != 0) {
						uint32_t usage = v;
						if (f->usage_min > 0) {
							if ((int64_t)v < f->logical_min) {
								continue;
							}
							usage = f->usage_min + (v - (uint32_t)f->logical_min);
						}
						key_list_add(cur_keys, &cur_key_count, report_id,
						    BT_HID_PAGE_KEYBOARD, usage);
					}
				}
			}
		} else if (f->usage_page == BT_HID_PAGE_CONSUMER) {
			if (f->is_variable) {
				for (uint16_t k = 0; k < f->report_count; k++) {
					uint32_t usage = field_usage_at(f, k);
					uint32_t boff = (uint32_t)f->bit_offset + (uint32_t)k * f->bit_size;

					if (usage == BT_HID_USAGE_AC_PAN) {
						int32_t v = f->is_signed ?
						    extract_bits_s32(payload, payload_len, boff, f->bit_size) :
						    (int32_t)extract_bits_u32(payload, payload_len, boff, f->bit_size);
						scroll_x += v;
						if (v != 0) {
							saw_scroll = true;
						}
					} else {
						saw_key_fields = true;
						if (extract_bits_u32(payload, payload_len, boff, f->bit_size) != 0) {
							key_list_add(cur_keys, &cur_key_count, report_id,
							    BT_HID_PAGE_CONSUMER, usage);
						}
					}
				}
			} else {
				saw_key_fields = true;
				for (uint16_t k = 0; k < f->report_count; k++) {
					uint32_t v = extract_bits_u32(payload, payload_len,
					    (uint32_t)f->bit_offset + (uint32_t)k * f->bit_size, f->bit_size);
					if (v != 0) {
						uint32_t usage = v;
						if (f->usage_count > 0) {
							if (v > f->usage_count) {
								continue;
							}
							usage = f->usages[v - 1];
						} else if (f->usage_min > 0) {
							if ((int64_t)v < f->logical_min) {
								continue;
							}
							usage = f->usage_min + (v - (uint32_t)f->logical_min);
						}
						key_list_add(cur_keys, &cur_key_count, report_id,
						    BT_HID_PAGE_CONSUMER, usage);
					}
				}
			}
		} else if (f->usage_page == BT_HID_PAGE_BUTTON && f->is_variable) {
			saw_buttons = true;
			for (uint16_t k = 0; k < f->report_count; k++) {
				uint32_t btn = field_usage_at(f, k);
				uint32_t v = extract_bits_u32(payload, payload_len,
				    (uint32_t)f->bit_offset + (uint32_t)k * f->bit_size, f->bit_size);
				if (v != 0 && btn >= 1 && btn <= 32) {
					buttons |= 1u << (btn - 1u);
				}
			}
		} else if (f->usage_page == BT_HID_PAGE_GENERIC_DESKTOP && f->is_variable) {
			for (uint16_t k = 0; k < f->report_count; k++) {
				uint32_t usage = field_usage_at(f, k);
				uint32_t boff = (uint32_t)f->bit_offset + (uint32_t)k * f->bit_size;
				int32_t v = f->is_signed ?
				    extract_bits_s32(payload, payload_len, boff, f->bit_size) :
				    (int32_t)extract_bits_u32(payload, payload_len, boff, f->bit_size);

				if (usage == BT_HID_USAGE_GD_X) {
					dx += v;
					saw_pointer = true;
				} else if (usage == BT_HID_USAGE_GD_Y) {
					dy += v;
					saw_pointer = true;
				} else if (usage == BT_HID_USAGE_GD_WHEEL) {
					scroll_y += v;
					if (v != 0) {
						saw_scroll = true;
					}
				}
			}
		}
	}

	if (saw_key_fields) {
		for (size_t i = 0; i < state->pressed_count; i++) {
			if (state->pressed[i].report_id != report_id) {
				continue;
			}
			if (!key_list_contains(cur_keys, cur_key_count, report_id,
			    state->pressed[i].usage_page, state->pressed[i].usage)) {
				if (emitted < max_events) {
					struct bt_hid_event *e = &events[emitted++];
					memset(e, 0, sizeof(*e));
					e->type = BT_HID_EVT_KEY;
					e->usage_page = state->pressed[i].usage_page;
					e->usage = state->pressed[i].usage;
					e->down = 0;
				}
			}
		}
		for (size_t i = 0; i < cur_key_count; i++) {
			if (!key_list_contains(state->pressed, state->pressed_count, report_id,
			    cur_keys[i].usage_page, cur_keys[i].usage)) {
				if (emitted < max_events) {
					struct bt_hid_event *e = &events[emitted++];
					memset(e, 0, sizeof(*e));
					e->type = BT_HID_EVT_KEY;
					e->usage_page = cur_keys[i].usage_page;
					e->usage = cur_keys[i].usage;
					e->down = 1;
				}
			}
		}
		struct bt_hid_key_entry next_pressed[BT_HID_MAX_PRESSED];
		size_t next_count = 0;

		for (size_t i = 0; i < state->pressed_count; i++) {
			if (state->pressed[i].report_id != report_id && next_count < BT_HID_MAX_PRESSED) {
				next_pressed[next_count++] = state->pressed[i];
			}
		}
		for (size_t i = 0; i < cur_key_count && next_count < BT_HID_MAX_PRESSED; i++) {
			next_pressed[next_count++] = cur_keys[i];
		}
		memcpy(state->pressed, next_pressed, sizeof(struct bt_hid_key_entry) * next_count);
		state->pressed_count = next_count;
	}

	if (saw_pointer || saw_buttons) {
		uint32_t next_buttons = saw_buttons ? buttons : state->buttons;

		if (dx != 0 || dy != 0 || next_buttons != state->buttons) {
			state->buttons = next_buttons;
			if (emitted < max_events) {
				struct bt_hid_event *e = &events[emitted++];
				memset(e, 0, sizeof(*e));
				e->type = BT_HID_EVT_POINTER;
				e->x = dx;
				e->y = dy;
				e->buttons = next_buttons;
			}
		}
	}

	if (saw_scroll && (scroll_x != 0 || scroll_y != 0) && emitted < max_events) {
		struct bt_hid_event *e = &events[emitted++];
		memset(e, 0, sizeof(*e));
		e->type = BT_HID_EVT_SCROLL;
		e->x = scroll_x;
		e->y = scroll_y;
	}

	return emitted;
}
