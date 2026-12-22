/* Part of the loader (included by loader.c, not compiled alone): the payload: kernel, images and boot arguments, found and taken apart. */
/* ------------------------------------------------------------------------ */
/* Payload                                                                  */

/* The payload stays here unless the board gives it another area at start. */
static uint64_t payload_at = PAYLOAD_BASE;

struct payload_info {
	const uint8_t *kernel;
	const uint8_t *ramdisk;
	uint32_t ramdisk_size;
	const char *cmdline;
	uint64_t checkpoint;
	uint64_t forced_base;
	uint64_t resident_rd;
	int usb_mode;
	int autoboot;
};

static uint64_t
parse_number(const char *c, unsigned base)
{
	uint64_t v = 0;
	for (; *c; c++) {
		uint64_t d = (*c >= '0' && *c <= '9') ? (uint64_t)(*c - '0') : (*c >= 'a' && *c <= 'f') ? (uint64_t)(*c - 'a' + 10) : 16;
		if (d >= base) {
			break;
		}
		v = v * base + d;
	}
	return v;
}

static int
parse_payload(struct payload_info *pi, int verbose)
{
	struct payload_header *ph = (struct payload_header *)payload_at;

	memset(pi, 0, sizeof(*pi));
	pi->cmdline = "";
	if (ph->magic != PAYLOAD_MAGIC) {
		print("no payload at %x (magic %x)\n", payload_at, (uint64_t)ph->magic);
		return 0;
	}
	const uint8_t *p = (const uint8_t *)(ph + 1), *pend = p + ph->size;
	while (p + sizeof(struct payload_entry) <= pend) {
		const struct payload_entry *e = (const struct payload_entry *)p;
		const char *text = (const char *)(p + sizeof(*e));
		if (e->name[0] == 0) {
			break;
		}
		if (verbose) {
			print("payload entry '%s' size %x\n", e->name, (uint64_t)e->size);
		}
		if (str_eq(e->name, "ramdisk")) {
			pi->ramdisk = p + sizeof(*e);
			pi->ramdisk_size = e->size;
		} else if (str_eq(e->name, "kernel")) {
			pi->kernel = p + sizeof(*e);
		} else if (str_eq(e->name, "cmdline")) {
			pi->cmdline = text;
		} else if (str_eq(e->name, "physbase")) {
			pi->forced_base = parse_number(text, 16);
		} else if (str_eq(e->name, "rdres")) {
			pi->resident_rd = parse_number(text, 16);
		} else if (str_eq(e->name, "checkpoint")) {
			pi->checkpoint = parse_number(text, 10);
		} else if (str_eq(e->name, "usb")) {
			pi->usb_mode = 1;
		} else if (str_eq(e->name, "identity")) {
			if (!identity_load(p + sizeof(*e), e->size)) {
				print("payload: the identity entry (%x bytes) is not valid; the built-in identity stays\n", (uint64_t)e->size);
			} else if (verbose) {
				print("identity: %s from the boot image, screen %dx%d\n", id_platform, (uint64_t)id_screen_width,
				    (uint64_t)id_screen_height);
			}
		} else if (str_eq(e->name, "usb-autoboot")) {
			pi->usb_mode = pi->autoboot = 1;
		}
		p += sizeof(*e) + ((e->size + 15) & ~15u);
	}
	return 1;
}
