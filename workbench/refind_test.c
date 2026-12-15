#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../arch/arm64/boot/refind/hakios_core.h"

static size_t
append_entry(uint8_t *buf, size_t pos, const char *name, const void *data, uint32_t size)
{
	size_t aligned = ((size_t)size + 15U) & ~(size_t)15U;
	memset(buf + pos, 0, 24U + aligned);
	size_t nlen = strlen(name);
	assert(nlen < 16);
	memcpy(buf + pos, name, nlen);
	hakios_wr32(buf + pos + 16, size);
	hakios_wr32(buf + pos + 20, 0);
	if (size > 0) {
		memcpy(buf + pos + 24, data, size);
	}
	return pos + 24U + aligned;
}

static size_t
finalize_xnup(uint8_t *buf, size_t pos)
{
	memset(buf + pos, 0, 24);
	pos += 24;
	hakios_wr32(buf, HAKIOS_XNUP_MAGIC);
	hakios_wr32(buf + 4, (uint32_t)(pos - 8));
	return pos;
}

static const char *
last_cmdline(const uint8_t *buf, size_t cap)
{
	uint32_t body = 0;
	assert(hakios_xnup_validate(buf, cap, &body));
	size_t pos = 8;
	size_t limit = 8 + (size_t)body;
	const char *res = NULL;
	while (pos + 24 <= limit) {
		if (buf[pos] == 0) {
			break;
		}
		uint32_t esz = hakios_rd32(buf + pos + 16);
		size_t data_off = pos + 24;
		assert(esz <= limit - data_off);
		if (hakios_name_eq16(buf + pos, "cmdline")) {
			res = (const char *)(buf + data_off);
		}
		pos = data_off + (((size_t)esz + 15U) & ~(size_t)15U);
	}
	return res;
}

static void
test_xnup_find_and_validate(void)
{
	uint8_t buf[4096];
	memset(buf, 0, sizeof(buf));
	const char kernel[] = "MACH64_KERNEL";
	const char loader[] = "MZ_LOADER_DATA";
	const char cmd[] = "ufs=2 dsudata=auto hfs=1";

	size_t pos = 8;
	pos = append_entry(buf, pos, "kernel", kernel, (uint32_t)sizeof(kernel));
	pos = append_entry(buf, pos, "loader.efi", loader, (uint32_t)sizeof(loader));
	pos = append_entry(buf, pos, "cmdline", cmd, (uint32_t)sizeof(cmd));
	size_t total = finalize_xnup(buf, pos);

	size_t off = 0;
	uint32_t sz = 0;
	assert(hakios_xnup_find_entry(buf, total, "loader.efi", &off, &sz));
	assert(sz == sizeof(loader));
	assert(memcmp(buf + off, loader, sz) == 0);

	assert(hakios_xnup_find_entry(buf, total, "kernel", &off, &sz));
	assert(sz == sizeof(kernel));
	assert(!hakios_xnup_find_entry(buf, total, "missing", &off, &sz));

	assert(!hakios_xnup_validate(buf, total - 1, NULL));
	buf[0] = 'Y';
	assert(!hakios_xnup_validate(buf, total, NULL));
	buf[0] = 'X';
	hakios_wr32(buf + 8 + 16, 0x7fffffffU);
	assert(!hakios_xnup_find_entry(buf, total, "loader.efi", &off, &sz));
}

static void
test_cmdline_override(void)
{
	uint8_t buf[4096];
	memset(buf, 0, sizeof(buf));
	const char initial[] = "ufs=2 dsudata=auto ufs_write=1 hfs=1";
	size_t pos = 8;
	pos = append_entry(buf, pos, "cmdline", initial, (uint32_t)sizeof(initial));
	finalize_xnup(buf, pos);

	const char *short_cmd = "  ufs=2\t\ndsudata=1  \r\n";
	assert(hakios_xnup_apply_cmdline(buf, sizeof(buf), (const uint8_t *)short_cmd, strlen(short_cmd)));
	assert(strcmp(last_cmdline(buf, sizeof(buf)), "ufs=2 dsudata=1") == 0);

	const char *long_cmd = "ufs=2 dsudata=auto ufs_write=1 hfs=1 venus=2 bootcpu=7 cpus=8 debug=0x8";
	assert(hakios_xnup_apply_cmdline(buf, sizeof(buf), (const uint8_t *)long_cmd, strlen(long_cmd)));
	assert(strcmp(last_cmdline(buf, sizeof(buf)), long_cmd) == 0);

	const char *blank = " \t\r\n ";
	assert(!hakios_xnup_apply_cmdline(buf, sizeof(buf), (const uint8_t *)blank, strlen(blank)));
	assert(strcmp(last_cmdline(buf, sizeof(buf)), long_cmd) == 0);

	memset(buf, 0, sizeof(buf));
	pos = 8;
	pos = append_entry(buf, pos, "kernel", "K", 1);
	size_t total = finalize_xnup(buf, pos);
	assert(hakios_xnup_apply_cmdline(buf, sizeof(buf), (const uint8_t *)"hfs=1", 5));
	assert(strcmp(last_cmdline(buf, sizeof(buf)), "hfs=1") == 0);

	assert(!hakios_xnup_apply_cmdline(buf, total, (const uint8_t *)"too_long_for_window", 19));
}

static void
test_device_path(void)
{
	uint8_t dp[256];
	size_t p = 0;
	const uint16_t n1[] = { '\\', 'E', 'F', 'I', 0 };
	const uint16_t n2[] = { 'H', 'a', 'k', 'i', 'O', 'S', '\\', 'h', 'a', 'k', 'i', 'o', 's', '.', 'e', 'f', 'i', 0 };

	dp[p] = 4; dp[p + 1] = 4;
	uint16_t l1 = (uint16_t)(4 + sizeof(n1));
	dp[p + 2] = (uint8_t)(l1 & 0xff); dp[p + 3] = (uint8_t)(l1 >> 8);
	memcpy(dp + p + 4, n1, sizeof(n1));
	p += l1;

	dp[p] = 4; dp[p + 1] = 4;
	uint16_t l2 = (uint16_t)(4 + sizeof(n2));
	dp[p + 2] = (uint8_t)(l2 & 0xff); dp[p + 3] = (uint8_t)(l2 >> 8);
	memcpy(dp + p + 4, n2, sizeof(n2));
	p += l2;

	dp[p] = 0x7f; dp[p + 1] = 0xff; dp[p + 2] = 4; dp[p + 3] = 0;
	p += 4;

	uint16_t dir[64];
	size_t dlen = hakios_dir_from_device_path(dp, p, dir, 64);
	const uint16_t expect[] = { '\\', 'E', 'F', 'I', '\\', 'H', 'a', 'k', 'i', 'O', 'S', '\\', 0 };
	assert(dlen == 12);
	assert(memcmp(dir, expect, sizeof(expect)) == 0);

	uint16_t joined[64];
	const uint16_t leaf[] = { 'h', 'a', 'k', 'i', 'o', 's', '.', 'x', 'n', 'u', 'p', 0 };
	size_t jlen = hakios_join_path16(dir, leaf, joined, 64);
	assert(jlen == 23);
	assert(joined[12] == 'h' && joined[22] == 'p' && joined[23] == 0);

	uint8_t root_dp[64];
	const uint16_t rleaf[] = { '/', 'h', 'a', 'k', 'i', 'o', 's', '.', 'e', 'f', 'i', 0 };
	root_dp[0] = 4; root_dp[1] = 4;
	uint16_t rl = (uint16_t)(4 + sizeof(rleaf));
	root_dp[2] = (uint8_t)(rl & 0xff); root_dp[3] = (uint8_t)(rl >> 8);
	memcpy(root_dp + 4, rleaf, sizeof(rleaf));
	root_dp[rl] = 0x7f; root_dp[rl + 1] = 0xff; root_dp[rl + 2] = 4; root_dp[rl + 3] = 0;
	dlen = hakios_dir_from_device_path(root_dp, rl + 4, dir, 64);
	assert(dlen == 1 && dir[0] == '\\' && dir[1] == 0);

	uint8_t empty_dp[4] = { 0x7f, 0xff, 4, 0 };
	assert(hakios_dir_from_device_path(empty_dp, sizeof(empty_dp), dir, 64) == 0);
}

static void
test_real_loader_pe_patch(const char *loader_path)
{
	FILE *f = fopen(loader_path, "rb");
	assert(f != NULL);
	assert(fseek(f, 0, SEEK_END) == 0);
	long sz = ftell(f);
	assert(sz > 0x1000);
	assert(fseek(f, 0, SEEK_SET) == 0);

	uint8_t *buf = malloc((size_t)sz);
	assert(buf != NULL);
	assert(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
	fclose(f);

	uint8_t *dup = malloc((size_t)sz);
	assert(dup != NULL);
	memcpy(dup, buf, (size_t)sz);

	assert(!hakios_pe_patch_payload_at(buf, (size_t)sz, 0));
	assert(!hakios_pe_patch_payload_at(buf, (size_t)sz, HAKIOS_DEFAULT_PAYLOAD_PA));
	assert(hakios_pe_patch_payload_at(buf, (size_t)sz, HAKIOS_PREFERRED_PAYLOAD));
	assert(!hakios_pe_patch_payload_at(buf, (size_t)sz, 0xA8000000ULL));

	uint32_t pe_off = hakios_rd32(buf + 0x3c);
	size_t chksum_off = (size_t)pe_off + 24U + 64U;
	uint32_t stored = hakios_rd32(buf + chksum_off);
	assert(stored == hakios_pe_checksum(buf, (size_t)sz, chksum_off));

	uint16_t nsec = hakios_rd16(buf + pe_off + 6);
	uint16_t opt_sz = hakios_rd16(buf + pe_off + 20);
	size_t sec_off = (size_t)pe_off + 24U + (size_t)opt_sz;
	size_t data_off = 0, data_sz = 0;
	for (uint16_t si = 0; si < nsec; si++, sec_off += 40U) {
		if (memcmp(buf + sec_off, ".data\0", 6) == 0) {
			data_sz = hakios_rd32(buf + sec_off + 16);
			data_off = hakios_rd32(buf + sec_off + 20);
			break;
		}
	}
	assert(data_off != 0 && data_sz >= 16);
	unsigned found_new = 0, found_old = 0;
	for (size_t off = 0; off + 8 <= data_sz; off += 8) {
		uint64_t v = hakios_rd64(buf + data_off + off);
		if (v == HAKIOS_PREFERRED_PAYLOAD) {
			found_new++;
		}
		if (v == HAKIOS_DEFAULT_PAYLOAD_PA) {
			found_old++;
		}
	}
	assert(found_new == 1 && found_old == 0);

	for (size_t off = 0; off + 8 <= data_sz; off += 8) {
		if (hakios_rd64(dup + data_off + off) != HAKIOS_DEFAULT_PAYLOAD_PA) {
			hakios_wr64(dup + data_off + off, HAKIOS_DEFAULT_PAYLOAD_PA);
			break;
		}
	}
	assert(!hakios_pe_patch_payload_at(dup, (size_t)sz, HAKIOS_PREFERRED_PAYLOAD));

	dup[0] = 'X';
	assert(!hakios_pe_patch_payload_at(dup, (size_t)sz, HAKIOS_PREFERRED_PAYLOAD));

	free(dup);
	free(buf);
}

int
main(int argc, char **argv)
{
	test_xnup_find_and_validate();
	test_cmdline_override();
	test_device_path();
	if (argc > 1) {
		test_real_loader_pe_patch(argv[1]);
	}
	printf("refind_test: ok\n");
	return 0;
}
