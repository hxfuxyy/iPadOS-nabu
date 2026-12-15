#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../arch/arm64/boot/src/ramlog.h"
#include "../darwin/userland/bootlog_persist.h"

static void
write_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void
test_ramlog_basic_and_panic(void)
{
	uint8_t *region = calloc(1, HK_RAMLOG_SIZE);
	char *out = malloc(HK_RAMLOG_SIZE);
	char panic_out[4096];

	assert(region != NULL && out != NULL);
	assert(!hk_ramlog_valid((const struct hakios_ramlog_header *)region));

	hk_ramlog_init(region, 7, 1700000000ULL);
	assert(!hk_ramlog_valid((const struct hakios_ramlog_header *)region));

	const char *msg = "loader line 1\r\nkernel line 2\n";
	hk_ramlog_append_bytes(region, msg, strlen(msg));
	assert(hk_ramlog_valid((const struct hakios_ramlog_header *)region));

	struct hakios_ramlog_header *h = (struct hakios_ramlog_header *)region;
	assert(h->boot_seq == 7);
	assert(h->boot_epoch == 1700000000ULL);
	assert(h->head_len == strlen("loader line 1\nkernel line 2\n"));
	assert(h->ring_len == 0);

	uint64_t n = hk_ramlog_extract_log(region, out, HK_RAMLOG_SIZE);
	assert(n > 0);
	assert(strstr(out, "seq=7 epoch=1700000000 status=unclean") != NULL);
	assert(strstr(out, "loader line 1\nkernel line 2\n") != NULL);
	assert(strstr(out, "\r") == NULL);

	h->flags |= HK_RAMLOG_FLAG_CLEAN;
	n = hk_ramlog_extract_log(region, out, HK_RAMLOG_SIZE);
	assert(n > 0 && strstr(out, "status=clean") != NULL);

	const char *panic_msg = "panic(cpu 0): test fault\n";
	hk_ramlog_record_panic(region, panic_msg, strlen(panic_msg));
	assert(h->flags & HK_RAMLOG_FLAG_PANIC);
	assert(h->panic_len == strlen(panic_msg));

	n = hk_ramlog_extract_log(region, out, HK_RAMLOG_SIZE);
	assert(n > 0 && strstr(out, "status=panic") != NULL);
	assert(strstr(out, "== PANIC LOG ==\npanic(cpu 0): test fault\n") != NULL);

	uint64_t pn = hk_ramlog_extract_panic(region, panic_out, sizeof(panic_out));
	assert(pn == strlen(panic_msg));
	assert(strcmp(panic_out, panic_msg) == 0);

	h->header_crc ^= 1u;
	assert(!hk_ramlog_valid(h));
	assert(hk_ramlog_extract_log(region, out, HK_RAMLOG_SIZE) == 0);
	assert(hk_ramlog_extract_panic(region, panic_out, sizeof(panic_out)) == 0);

	free(out);
	free(region);
}

static void
test_ramlog_wrap(void)
{
	uint8_t *region = calloc(1, HK_RAMLOG_SIZE);
	char *out = malloc(HK_RAMLOG_SIZE + 4096);

	assert(region != NULL && out != NULL);
	hk_ramlog_init(region, 2, 12345ULL);

	const char *head_tag = "HEAD_START\n";
	hk_ramlog_append_bytes(region, head_tag, strlen(head_tag));
	for (uint32_t i = (uint32_t)strlen(head_tag); i < HK_RAMLOG_HEAD_SIZE; i++) {
		hk_ramlog_putc(region, 'A');
	}

	const char *dropped_tag = "DROPPED_OLD\n";
	hk_ramlog_append_bytes(region, dropped_tag, strlen(dropped_tag));
	for (uint32_t i = (uint32_t)strlen(dropped_tag); i < HK_RAMLOG_RING_SIZE; i++) {
		hk_ramlog_putc(region, 'B');
	}

	const char *tail_tag = "TAIL_NEWEST\n";
	hk_ramlog_append_bytes(region, tail_tag, strlen(tail_tag));

	struct hakios_ramlog_header *h = (struct hakios_ramlog_header *)region;
	assert(h->flags & HK_RAMLOG_FLAG_WRAPPED);
	assert(h->ring_len == HK_RAMLOG_RING_SIZE);
	assert(h->ring_pos == strlen(tail_tag));

	uint64_t n = hk_ramlog_extract_log(region, out, HK_RAMLOG_SIZE + 4096);
	assert(n > HK_RAMLOG_HEAD_SIZE + HK_RAMLOG_RING_SIZE);
	assert(strstr(out, "HEAD_START\n") != NULL);
	assert(strstr(out, "[... ramlog ring wrapped ...]") != NULL);
	assert(strstr(out, "DROPPED_OLD\n") == NULL);
	assert(strstr(out, "TAIL_NEWEST\n") != NULL);
	assert(strcmp(out + n - strlen(tail_tag), tail_tag) == 0);

	free(out);
	free(region);
}

static void
test_pram_extract(void)
{
	uint8_t pram[4096];
	char out[256];
	const char *text = "panic(cpu 3): embedded header test\n";
	uint32_t off = 0xc8;
	uint32_t len = (uint32_t)strlen(text);

	memset(pram, 0, sizeof(pram));
	assert(hk_pram_extract_panic(pram, sizeof(pram), out, sizeof(out)) == 0);

	write_le32(pram + 0x00, HK_EMBEDDED_PANIC_MAGIC);
	write_le32(pram + 0x14, off);
	write_le32(pram + 0x18, len);
	memcpy(pram + off, text, len);

	uint64_t n = hk_pram_extract_panic(pram, sizeof(pram), out, sizeof(out));
	assert(n == len);
	assert(strcmp(out, text) == 0);

	write_le32(pram + 0x18, (uint32_t)sizeof(pram));
	assert(hk_pram_extract_panic(pram, sizeof(pram), out, sizeof(out)) == 0);
}

static void
read_file_text(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY);
	assert(fd >= 0);
	ssize_t n = read(fd, buf, cap - 1);
	close(fd);
	assert(n >= 0);
	buf[n] = 0;
}

static void
test_persist_rotation(void)
{
	char tmpl[] = "/tmp/hakios-ramlog-test-XXXXXX";
	char *root = mkdtemp(tmpl);
	char dir[256], path[300], buf[128];

	assert(root != NULL);
	snprintf(dir, sizeof(dir), "%s/private/var/log/hakios", root);

	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-A", 6, 3) == 1);
	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-A", 6, 3) == 0);
	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-B", 6, 3) == 1);
	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-C", 6, 3) == 1);
	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-D", 6, 3) == 1);

	snprintf(path, sizeof(path), "%s/boot-1.log", dir);
	read_file_text(path, buf, sizeof(buf));
	assert(strcmp(buf, "boot-D") == 0);

	snprintf(path, sizeof(path), "%s/boot-2.log", dir);
	read_file_text(path, buf, sizeof(buf));
	assert(strcmp(buf, "boot-C") == 0);

	snprintf(path, sizeof(path), "%s/boot-3.log", dir);
	read_file_text(path, buf, sizeof(buf));
	assert(strcmp(buf, "boot-B") == 0);

	snprintf(path, sizeof(path), "%s/boot-4.log", dir);
	struct stat st;
	assert(stat(path, &st) != 0);

	assert(hk_save_current_log(dir, "current-boot.log", "live-1", 6) == 0);
	assert(hk_save_current_log(dir, "current-boot.log", "live-2", 6) == 0);
	snprintf(path, sizeof(path), "%s/current-boot.log", dir);
	read_file_text(path, buf, sizeof(buf));
	assert(strcmp(buf, "live-2") == 0);

	snprintf(path, sizeof(path), "%s/boot-1.log", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/boot-2.log", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/boot-3.log", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/.last-boot-hash", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/current-boot.log", dir);
	unlink(path);
	rmdir(dir);
	snprintf(dir, sizeof(dir), "%s/private/var/log", root);
	rmdir(dir);
	snprintf(dir, sizeof(dir), "%s/private/var", root);
	rmdir(dir);
	snprintf(dir, sizeof(dir), "%s/private", root);
	rmdir(dir);
	rmdir(root);
}

int
main(void)
{
	test_ramlog_basic_and_panic();
	test_ramlog_wrap();
	test_pram_extract();
	test_persist_rotation();
	puts("ramlog_test: ok");
	return 0;
}
