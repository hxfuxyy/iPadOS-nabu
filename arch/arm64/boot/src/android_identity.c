/* Part of the loader (included by loader.c). ABL's Linux arm64 entry passes its FDT in x0. */
static char nabu_serial[] = "NABU00HXFF";
static const char *nabu_serial_source;
static uint64_t nabu_bt_seed;
static int nabu_bt_seed_valid;
static uint64_t nabu_unit_seed;
static int nabu_unit_seed_valid;

static uint32_t
fdt_word(const uint8_t *p)
{
	const volatile uint8_t *b = p;

	return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}

static const uint8_t *
fdt_string_end(const uint8_t *p, const uint8_t *end)
{
	while (p < end && *p) {
		p++;
	}
	return p;
}

/* Copy a complete whitespace-delimited token, preserving the bootloader's spelling. */
static void
android_serial_from_bootargs(const uint8_t *p, const uint8_t *end, char serial[ANDROID_SERIAL_SIZE])
{
	static const char key[] = "androidboot.serialno=";

	while (p < end) {
		while (p < end && *p <= ' ') {
			p++;
		}
		const uint8_t *start = p;
		while (p < end && *p > ' ') {
			p++;
		}
		size_t len = (size_t)(p - start);
		if (len <= sizeof(key) - 1 || memcmp(start, key, sizeof(key) - 1)) {
			continue;
		}
		start += sizeof(key) - 1;
		len = (size_t)(p - start);
		if (len >= ANDROID_SERIAL_SIZE) {
			return;
		}
		for (size_t i = 0; i < len; i++) {
			uint8_t c = start[i];
			if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
			    (c >= 'A' && c <= 'Z') || c == '-' || c == '_')) {
				return;
			}
		}
		memcpy(serial, start, len);
		serial[len] = '\0';
		return;
	}
}

static void
android_serial_from_fdt(const uint8_t *fdt, uint32_t capacity, char serial[ANDROID_SERIAL_SIZE])
{
	enum { FDT_BEGIN_NODE = 1, FDT_END_NODE = 2, FDT_PROP = 3, FDT_NOP = 4 };

	serial[0] = '\0';
	if (capacity < 40 || fdt_word(fdt) != 0xd00dfeed) {
		return;
	}
	uint32_t size = fdt_word(fdt + 4), struct_off = fdt_word(fdt + 8);
	uint32_t strings_off = fdt_word(fdt + 12), strings_size = fdt_word(fdt + 32);
	uint32_t struct_size = fdt_word(fdt + 36);
	if (size < 40 || size > capacity || fdt_word(fdt + 20) < 17 ||
	    struct_off < 40 || struct_off > size || struct_size > size - struct_off ||
	    strings_off < 40 || strings_off > size || strings_size > size - strings_off ||
	    (struct_off & 3)) {
		return;
	}

	const uint8_t *strings = fdt + strings_off, *strings_end = strings + strings_size;
	const uint8_t *p = fdt + struct_off, *end = p + struct_size;
	unsigned depth = 0;
	int in_chosen = 0;
	while (end - p >= 4) {
		uint32_t tag = fdt_word(p);
		p += 4;
		if (tag == FDT_BEGIN_NODE) {
			const uint8_t *nul = fdt_string_end(p, end);
			size_t padded = ((size_t)(nul - p) + 4) & ~(size_t)3;
			if (padded > (size_t)(end - p)) {
				return;
			}
			if (depth == 1) {
				in_chosen = nul - p == 6 && !memcmp(p, "chosen", 6);
			}
			depth++;
			p += padded;
		} else if (tag == FDT_END_NODE) {
			if (depth == 0 || (depth == 2 && in_chosen)) {
				return;
			}
			depth--;
		} else if (tag == FDT_PROP) {
			if (end - p < 8) {
				return;
			}
			uint32_t len = fdt_word(p), nameoff = fdt_word(p + 4);
			p += 8;
			size_t padded = ((size_t)len + 3) & ~(size_t)3;
			if (padded > (size_t)(end - p) || nameoff >= strings_size) {
				return;
			}
			const uint8_t *name = strings + nameoff;
			if (in_chosen && depth == 2 && (size_t)(strings_end - name) >= sizeof("bootargs") &&
			    !memcmp(name, "bootargs", sizeof("bootargs"))) {
				const uint8_t *nul = fdt_string_end(p, p + len);
				if (nul < p + len) {
					android_serial_from_bootargs(p, nul, serial);
				}
				return;
			}
			p += padded;
		} else if (tag != FDT_NOP) {
			return;
		}
	}
}

static uint32_t
smem_word(const volatile uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Qualcomm socinfo, SMEM_HW_SW_BUILD_ID (137), version 0.10 and later. */
static uint32_t
socinfo_serial(const volatile uint8_t *item, uint32_t size)
{
	const unsigned serial_offset = 96;
	if (size < serial_offset + 4 || smem_word(item) < 10) {
		return 0;
	}
	uint32_t serial = smem_word(item + serial_offset);
	return serial == UINT32_MAX ? 0 : serial;
}

/* Read the boot firmware's global SMEM item. The area is reserved and mapped by nabu UEFI. */
static uint32_t
smem_chip_serial(const volatile uint8_t *base, uint32_t size)
{
	enum { SOCINFO = 137, TOC_SIZE = 4096 };
	const uint32_t global_hosts = 0xfffefffe;
	if (size < 3 * TOC_SIZE || smem_word(base + 192) != 1 || smem_word(base + 204) != 0) {
		return 0;
	}
	uint32_t version = smem_word(base + 64 + 7 * 4) >> 16;
	if (version == 11) {
		const volatile uint8_t *entry = base + 208 + SOCINFO * 16;
		uint32_t offset = smem_word(entry + 4), length = smem_word(entry + 8);
		if (smem_word(entry) == 1 && !(smem_word(entry + 12) & ~3u) &&
		    offset >= 208 + 512 * 16 && offset <= size && length <= size - offset) {
			return socinfo_serial(base + offset, length);
		}
	}
	if (version != 12) {
		return 0;
	}

	const volatile uint8_t *toc = base + size - TOC_SIZE;
	uint32_t count = smem_word(toc + 8);
	if (smem_word(toc) != 0x434f5424 || smem_word(toc + 4) != 1 || count > (TOC_SIZE - 32) / 48) {
		return 0;
	}
	for (uint32_t i = 0; i < count; i++) {
		const volatile uint8_t *entry = toc + 32 + i * 48;
		if (smem_word(entry + 12) != global_hosts) {
			continue;
		}
		uint32_t offset = smem_word(entry), length = smem_word(entry + 4);
		if (offset == 0 || offset > size - TOC_SIZE || length < 32 || length > size - TOC_SIZE - offset) {
			break;
		}
		const volatile uint8_t *part = base + offset;
		uint32_t uncached_end = smem_word(part + 12);
		if (smem_word(part) != 0x54525024 || smem_word(part + 4) != global_hosts ||
		    smem_word(part + 8) != length || uncached_end < 32 || uncached_end > length) {
			break;
		}
		for (uint32_t at = 32; uncached_end - at >= 16;) {
			const volatile uint8_t *item = part + at;
			uint32_t tag = smem_word(item), bytes = smem_word(item + 4), padding = smem_word(item + 8);
			uint32_t data_pad = padding & 0xffff, header_pad = padding >> 16;
			at += 16;
			if ((tag & 0xffff) != 0xa5a5 || header_pad > uncached_end - at ||
			    bytes > uncached_end - at - header_pad || data_pad > bytes) {
				break;
			}
			if ((tag >> 16) == SOCINFO) {
				return socinfo_serial(part + at + header_pad, bytes - data_pad);
			}
			at += header_pad + bytes;
		}
		break;
	}
	return 0;
}

static uint64_t
nabu_serial_hash(const uint8_t *bytes, size_t length)
{
	uint64_t hash = 14695981039346656037ULL;
	for (size_t i = 0; i < length; i++) {
		hash = (hash ^ bytes[i]) * 1099511628211ULL;
	}
	return hash;
}

static void
nabu_format_serial(const uint8_t *bytes, size_t length)
{
	static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
	uint64_t hash = nabu_serial_hash(bytes, length);

	nabu_serial[4] = digits[(hash / 36) % 36];
	nabu_serial[5] = digits[hash % 36];
}

static void
nabu_read_serial(int preloaded)
{
	char android[ANDROID_SERIAL_SIZE];
	android[0] = '\0';
	if (!preloaded) {
		android_serial_from_fdt((const void *)(uintptr_t)(PAYLOAD_BASE + ABL_FDT_OFFSET), ABL_FDT_CAPACITY, android);
	}

	uint32_t chip = smem_chip_serial((const void *)(uintptr_t)0x86000000, 0x00200000);
	uint8_t bytes[] = { chip, chip >> 8, chip >> 16, chip >> 24 };
	/* The chip's serial only: Android's is not there on every way to boot, and the identity must not change with it. */
	if (chip) {
		nabu_unit_seed = nabu_serial_hash(bytes, sizeof(bytes)) ^ 0x756e69742d6e6162ULL;
		nabu_unit_seed_valid = 1;
	}
	if (chip || android[0]) {
		nabu_bt_seed = (chip ? nabu_serial_hash(bytes, sizeof(bytes)) :
		    nabu_serial_hash((const uint8_t *)android, str_len(android))) ^ 0x62742d6e61627531ULL;
		nabu_bt_seed_valid = 1;
	}
	if (android[0]) {
		nabu_format_serial((const uint8_t *)android, str_len(android));
		nabu_serial_source = "Android FDT";
	} else if (chip) {
		nabu_format_serial(bytes, sizeof(bytes));
		nabu_serial_source = "Qualcomm chip serial";
	}
}
