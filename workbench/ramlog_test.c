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

#include "../arch/arm64/boot/efi.h"
#include "../arch/arm64/boot/src/conventions.h"

static efi_boot_services *BS;
static char log_buf[32768];
static uint32_t log_len;
static uint64_t test_base;
static void print(const char *fmt, ...) { (void)fmt; }
static void put_char(char c) { (void)c; }
static void flush_dcache(uint64_t start, uint64_t end) { assert(start < end); }
static void clean_dcache(uint64_t start, uint64_t end) { assert(start < end); }
static int hc_list_is_uefis(void) { return 0; }
static void hc_print_state(const char *when) { (void)when; }
static void hc_take_back(const char *when) { (void)when; }
static int find_window_range(uint64_t *base, uint64_t *size)
{
	*base = test_base;
	*size = TAIL_RESERVE + 4096;
	return 1;
}

#include "../arch/arm64/boot/src/logstore.c"

static void read_file_text(const char *path, char *buf, size_t cap);

static void
test_boot_cycle(void)
{
	uint8_t *window = calloc(1, TAIL_RESERVE + 4096);
	assert(window);
	test_base = (uintptr_t)window;
	struct hakios_ramlog_header *h = (void *)(window + 4096);
	logs_ram_only = 1;
	hc_take_back("test");
	strcpy(log_buf, "loader\n");
	log_len = strlen(log_buf);
	flush_log();
	ramlog_prepare_boot((uintptr_t)h, 101);
	assert(h->boot_seq == 1);
	hk_ramlog_append_bytes(h, "first\n", 6);
	h->flags |= HK_RAMLOG_FLAG_CLEAN;
	ramlog_finish_from_loader("first\n", 6, 0);
	ramlog_active_pa = 0;
	lastlog_load();
	assert(last_boot_seq == 1 && lastpanic_len == 0);
	assert(strstr(lastlog_buf, "status=clean") && strstr(lastlog_buf, "loader\nfirst\n"));
	assert(!strstr(lastlog_buf, "KERNEL LOG"));
	ramlog_prepare_boot((uintptr_t)h, 102);
	assert(h->boot_seq == 2);
	assert(strstr(lastlog_buf, "first\n"));
	ramlog_finish_from_loader("fault\n", 6, 1);
	lastlog_load_range(test_base, TAIL_RESERVE + 4096);
	assert(last_boot_seq == 2 && lastpanic_len == 6);
	assert(!memcmp(lastpanic_buf, "fault\n", 6));
	assert(strstr(lastlog_buf, "seq=2 epoch=102 status=panic"));
	assert(!strstr(lastlog_buf, "first\n"));
	char dir[] = "/tmp/hakios-recovery-XXXXXX", path[128], copy[256];
	assert(mkdtemp(dir));
	assert(hk_rotate_and_save(dir, "boot", ".boot", lastlog_buf, lastlog_len, 10) == 1);
	assert(hk_rotate_and_save(dir, "panic", ".panic", lastpanic_buf, lastpanic_len, 10) == 1);
	snprintf(path, sizeof(path), "%s/boot-1.log", dir);
	read_file_text(path, copy, sizeof(copy));
	assert(!strcmp(copy, lastlog_buf));
	assert(!unlink(path));
	snprintf(path, sizeof(path), "%s/panic-1.log", dir);
	read_file_text(path, copy, sizeof(copy));
	assert(!strcmp(copy, "fault\n"));
	assert(!unlink(path));
	snprintf(path, sizeof(path), "%s/.boot", dir);
	assert(!unlink(path));
	snprintf(path, sizeof(path), "%s/.panic", dir);
	assert(!unlink(path));
	assert(!rmdir(dir));
	ramlog_prepare_boot((uintptr_t)h, 103);
	assert(h->boot_seq == 3 && h->panic_len == 0);
	h->boot_epoch++;
	lastlog_load_range(test_base, TAIL_RESERVE + 4096);
	assert(!last_boot_seq && !lastlog_len && !lastpanic_len);
	assert(hk_ramlog_next_seq(UINT32_MAX) == 1);
	ramlog_active_pa = 0;
	free(window);
}

static void
test_ramlog_bounds(void)
{
	uint64_t base = 0xc0000000ULL, total = 0x140000000ULL, managed = total - TAIL_RESERVE;
	uint64_t pa = 0x1ffb00000ULL;
	assert(hk_ramlog_range_valid(base, managed, total, pa, HK_RAMLOG_SIZE));
	assert(!hk_ramlog_range_valid(base, managed, total, pa - 4096, HK_RAMLOG_SIZE));
	assert(!hk_ramlog_range_valid(base, managed, total, pa, HK_RAMLOG_SIZE + 1));
	assert(!hk_ramlog_range_valid(base, total, total, pa, HK_RAMLOG_SIZE));
	assert(!hk_ramlog_range_valid(UINT64_MAX - managed, managed, total, UINT64_MAX, HK_RAMLOG_SIZE));
	assert(hk_ramlog_crc32("123456789", 9) == 0xcbf43926u);
	uint8_t *region = calloc(1, HK_RAMLOG_SIZE + 1);
	assert(region);
	struct hakios_ramlog_header *h = (void *)region;
	hk_ramlog_init(h, 1, 42);
	assert(hk_ramlog_header_valid(h));
	hk_ramlog_putc(h, 'x');
	h->boot_seq++;
	assert(!hk_ramlog_valid(h));
	h->boot_seq--;
	h->flags |= HK_RAMLOG_FLAG_WRAPPED;
	assert(!hk_ramlog_valid(h));
	h->flags = HK_RAMLOG_FLAG_ACTIVE;
	h->head_len = HK_RAMLOG_HEAD_SIZE;
	h->ring_pos = UINT32_MAX;
	hk_ramlog_putc(h, 'y');
	assert(!hk_ramlog_valid(h));
	h->ring_pos = 0;
	h->panic_len = HK_RAMLOG_PANIC_SIZE + 1;
	assert(!hk_ramlog_valid(h));
	memset(region + HK_RAMLOG_HEADER_SIZE, 'P', HK_RAMLOG_PANIC_SIZE);
	hk_ramlog_record_panic(h, (char *)region + HK_RAMLOG_HEADER_SIZE, UINT64_MAX);
	assert(hk_ramlog_valid(h) && h->panic_len == HK_RAMLOG_PANIC_SIZE);
	assert(region[HK_RAMLOG_SIZE - 1] == 'P' && !region[HK_RAMLOG_SIZE]);
	char buf[3] = { 'a', 'b', 'c' };
	assert(!hk_ramlog_extract_log(h, buf, 0) && buf[0] == 'a');
	assert(hk_ramlog_extract_panic(h, buf, 2) == 1 && !memcmp(buf, "P\0c", 3));
	free(region);
}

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

	snprintf(path, sizeof(path), "%s/boot.pending", dir);
	assert(!mkdir(path, 0700));
	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-E", 6, 3) < 0);
	assert(!rmdir(path));
	snprintf(path, sizeof(path), "%s/boot-1.log", dir);
	read_file_text(path, buf, sizeof(buf));
	assert(!strcmp(buf, "boot-D"));
	assert(!unlink(path));
	assert(hk_rotate_and_save(dir, "boot", ".last-boot-hash", "boot-D", 6, 3) == 1);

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
	test_boot_cycle();
	uint8_t *old_window = calloc(1, TAIL_RESERVE + 4096);
	assert(old_window);
	struct hakios_ramlog_header *old = (void *)(old_window + 4096 + HK_RAMLOG_SIZE - HK_RAMLOG_V1_SIZE);
	hk_ramlog_init(old, 41, 101);
	old->version = 1;
	old->header_crc = hk_ramlog_header_crc(old);
	old->head_len = 4;
	memcpy((char *)old + HK_RAMLOG_HEADER_SIZE, "old\n", 4);
	lastlog_load_range((uintptr_t)old_window, TAIL_RESERVE + 4096);
	assert(last_boot_seq == 41 && strstr(lastlog_buf, "old\n"));
	free(old_window);
	memset(lastlog_buf, 'x', HK_LIVE_LOG_SIZE);
	lastlog_buf[3] = 0;
	compose_logs(lastlog_buf, HK_LIVE_LOG_SIZE);
	assert(staged_len > HK_LIVE_LOG_SIZE);
	assert(!logdump_prepare(0, 100));
	assert(logdump_prepare(4096, 511) == 2u * 1024 * 1024);
	assert(logdump_length(logdump_buf, 2u * 1024 * 1024, 4096) == 2u * 1024 * 1024 - 25);
	assert(strstr(logdump_buf + HK_RAMLOG_HEAD_SIZE, "logdump partition capacity exceeded"));
	uint64_t bytes = logdump_prepare(4096, 1023);
	assert(bytes >= staged_len + 25 && bytes <= sizeof(out_buf));
	assert(logdump_length(logdump_buf, sizeof(logdump_buf), 4096) == staged_len);
	logdump_buf[0] ^= 1;
	assert(logdump_length(logdump_buf, sizeof(logdump_buf), 4096) < staged_len);
	assert(logdump_length("old\0log", 8, 512) == 3);
	test_ramlog_bounds();
	test_ramlog_basic_and_panic();
	test_ramlog_wrap();
	test_pram_extract();
	test_persist_rotation();
	puts("ramlog_test: ok");
	return 0;
}
