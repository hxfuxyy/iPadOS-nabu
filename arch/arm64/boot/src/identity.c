/* Part of the loader (included by loader.c, not compiled alone): who Darwin shall think we are, from the boot image's identity entry or else from identity.h. */
#define IDENTITY_MAX_PROPS 192

struct identity_section {
	const struct identity_prop *props;
	uint32_t count;
	const unsigned char *data;
};

static struct identity_section id_root = { identity_root, sizeof(identity_root) / sizeof(identity_root[0]), identity_root_data };
static struct identity_section id_product = { identity_product, sizeof(identity_product) / sizeof(identity_product[0]),
	identity_product_data };
static struct identity_section id_haptics = { identity_haptics, sizeof(identity_haptics) / sizeof(identity_haptics[0]),
	identity_haptics_data };
static struct identity_section id_camera = { identity_camera, sizeof(identity_camera) / sizeof(identity_camera[0]),
	identity_camera_data };
static const char *id_platform = IDENTITY_PLATFORM_NAME;
static uint32_t id_screen_width = IDENTITY_SCREEN_WIDTH, id_screen_height = IDENTITY_SCREEN_HEIGHT,
	id_screen_scale = IDENTITY_SCREEN_SCALE;
#ifdef IDENTITY_ACOUSTIC_ID
static uint32_t id_acoustic = IDENTITY_ACOUSTIC_ID;
#else
static uint32_t id_acoustic = 0xffffffffu;
#endif
static int id_from_payload;
static char id_platform_buf[17];
static struct identity_prop id_props[4][IDENTITY_MAX_PROPS];
static const struct identity_prop id_empty[] = { { "hakios-placeholder", 0, 0 } };
static const unsigned char id_empty_data[] = { 0 };

static uint32_t
id_u32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static const unsigned char *
id_section(const unsigned char *p, const unsigned char *end, struct identity_prop *props, struct identity_section *out)
{
	if (end - p < 12) return 0;
	uint32_t count = id_u32(p), names_len = id_u32(p + 4), data_len = id_u32(p + 8);
	p += 12;
	if (count > IDENTITY_MAX_PROPS || (uint64_t)(end - p) < (uint64_t)count * 12 + names_len + data_len) return 0;
	const unsigned char *table = p, *names = p + count * 12, *data = names + names_len;
	if (names_len && names[names_len - 1] != 0) return 0;
	for (uint32_t i = 0; i < count; i++) {
		uint32_t name = id_u32(table + i * 12), off = id_u32(table + i * 12 + 4), len = id_u32(table + i * 12 + 8);
		if (name >= names_len || off > data_len || len > data_len - off) return 0;
		props[i].name = (const char *)names + name;
		props[i].offset = off;
		props[i].length = len;
	}
	if (count == 0) {
		out->props = id_empty;
		out->count = 1;
		out->data = id_empty_data;
	} else {
		out->props = props;
		out->count = count;
		out->data = data;
	}
	return data + data_len;
}

static int
identity_load(const unsigned char *p, uint32_t size)
{
	const unsigned char *end = p + size;
	struct identity_section sections[4];

	if (size < 40 || p[0] != 'H' || p[1] != 'K' || p[2] != 'I' || p[3] != 'D' || id_u32(p + 4) != 1) return 0;
	for (int i = 0; i < 16; i++) {
		id_platform_buf[i] = (char)p[8 + i];
	}
	id_platform_buf[16] = 0;
	uint32_t width = id_u32(p + 24), height = id_u32(p + 28), scale = id_u32(p + 32), acoustic = id_u32(p + 36);
	const unsigned char *q = p + 40;
	for (int i = 0; i < 4 && q; i++) {
		q = id_section(q, end, id_props[i], &sections[i]);
	}
	if (!q || !width || !height || !scale) return 0;
	id_root = sections[0];
	id_product = sections[1];
	id_haptics = sections[2];
	id_camera = sections[3];
	id_platform = id_platform_buf;
	id_screen_width = width;
	id_screen_height = height;
	id_screen_scale = scale;
	id_acoustic = acoustic;
	id_from_payload = 1;
	return 1;
}
