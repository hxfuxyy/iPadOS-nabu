/*
 * The loader's identity entry (arch/arm64/boot/src/identity.c) against blobs made by
 * arch/arm64/boot/mkidentity.py --blob: a valid blob replaces the built-in identity, a broken one
 * leaves it as it was.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "identity_placeholder.h"

#include "src/identity.c"

static void
fail(const char *what)
{
	fprintf(stderr, "loader_identity_test: %s\n", what);
	exit(1);
}

static size_t
put32(unsigned char *p, uint32_t v)
{
	p[0] = v;
	p[1] = v >> 8;
	p[2] = v >> 16;
	p[3] = v >> 24;
	return 4;
}

static size_t
section(unsigned char *p, const char *name, const char *value)
{
	size_t n = 0;
	if (!name) {
		n += put32(p + n, 0);
		n += put32(p + n, 0);
		n += put32(p + n, 0);
		return n;
	}
	uint32_t name_len = (uint32_t)strlen(name) + 1, value_len = (uint32_t)strlen(value);
	n += put32(p + n, 1);
	n += put32(p + n, name_len);
	n += put32(p + n, value_len);
	n += put32(p + n, 0);
	n += put32(p + n, 0);
	n += put32(p + n, value_len);
	memcpy(p + n, name, name_len);
	n += name_len;
	memcpy(p + n, value, value_len);
	return n + value_len;
}

static size_t
make(unsigned char *p)
{
	size_t n = 0;
	memcpy(p, "HKID", 4);
	n = 4;
	n += put32(p + n, 1);
	memset(p + n, 0, 16);
	memcpy(p + n, "t8030", 5);
	n += 16;
	n += put32(p + n, 1620);
	n += put32(p + n, 2160);
	n += put32(p + n, 2);
	n += put32(p + n, 0xffffffffu);
	n += section(p + n, "model", "iPad12,1");
	n += section(p + n, "product-name", "iPad");
	n += section(p + n, NULL, NULL);
	n += section(p + n, NULL, NULL);
	return n;
}

int
main(void)
{
	static unsigned char blob[512];
	size_t size = make(blob);

	if (identity_load(blob, (uint32_t)size - 1)) fail("a truncated blob was accepted");
	if (strcmp(id_platform, "unknown") || id_screen_width != 1125) fail("a truncated blob changed the identity");
	blob[4] = 2;
	if (identity_load(blob, (uint32_t)size)) fail("an unknown version was accepted");
	blob[4] = 1;
	if (!identity_load(blob, (uint32_t)size)) fail("a valid blob was refused");
	if (strcmp(id_platform, "t8030") || id_screen_width != 1620 || id_screen_height != 2160 || id_screen_scale != 2)
		fail("the header was not taken");
	if (id_root.count != 1 || strcmp(id_root.props[0].name, "model") || id_root.props[0].length != 8 ||
	    memcmp(id_root.data + id_root.props[0].offset, "iPad12,1", 8))
		fail("the root section was not taken");
	if (strcmp(id_haptics.props[0].name, "hakios-placeholder")) fail("an empty section is not the placeholder");
	if (id_acoustic != 0xffffffffu) fail("no acoustic id should stay none");
	puts("loader_identity_test: ok");
	return 0;
}
