#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include "../darwin/userland/oslog.h"
#include "../drivers/board/oslog_queue.h"
#include "../arch/arm64/kernel/ramlog_layout.h"

static void
test_filter(void)
{
	struct hk_filter f = { 0 };
	FILE *out = tmpfile();
	assert(out);
	const char *lines[] = { "SpringBoard [EventDispatch] UIEvent\n", "symptomsd [error] fail\n",
	    "wifid [] [corewifi] AUTO-JOIN: Will run\n", "wifid [] [corewifi] AUTO-JOIN: Auto-join aborted\n" };
	for (unsigned i = 0; i < 10000; i++) {
		const char *s = lines[i % 4];
		hk_filter_bytes(&f, s, 3, 90, out);
		hk_filter_bytes(&f, s + 3, strlen(s) - 3, 90, out);
	}
	const char *fault = "SpringBoard [Fault] bad\n";
	for (int i = 0; i < 10; i++) hk_filter_bytes(&f, fault, strlen(fault), 91, out);
	assert(f.sent == 15 && f.count[0] == 6 && f.count[1] == 4 && f.count[2] == 3 && f.count[3] == 2);
	assert(hk_console_class("hakios-autojoin: attempt=1 accepted=1 error=0") == 1);
	assert(hk_console_class("wifid [corewifi] JOIN: result=0") == 1);
	assert(!hk_console_class("wifid [corewifi] BEGIN REQ [GET USER AUTO JOIN STATE]"));
	assert(!hk_console_class("SpringBoard [EventDispatch] UIEvent"));
	assert(hk_console_class("SpringBoard [FAULT] bad") == 4);
	hk_filter_bytes(&f, lines[1], strlen(lines[1]), 150, out);
	assert(f.sent == 16);
	fclose(out);
}

static void
test_archive(void)
{
	char dir[] = "hk-test-XXXXXX", path[128], bytes[100], chunk[20];
	assert(mkdtemp(dir));
	struct hk_archive a = { .fd = -1, .prefix = "oslog" };
	for (unsigned i = 0; i < sizeof(bytes); i++) bytes[i] = (char)i;
	hk_archive_append(&a, dir, 20, bytes, 7);
	close(a.fd);
	a.fd = -1;
	hk_archive_append(&a, dir, 20, bytes + 7, sizeof(bytes) - 7);
	assert(a.saved == 100 && !a.lost && a.fd == -1);
	for (int i = 1; i <= 4; i++) {
		snprintf(path, sizeof(path), "%s/oslog-%d.log", dir, i);
		int fd = open(path, O_RDONLY);
		assert(fd >= 0 && read(fd, chunk, 20) == 20);
		assert(!memcmp(chunk, bytes + 100 - 20 * i, 20));
		close(fd);
		assert(!unlink(path));
	}
	snprintf(path, sizeof(path), "%s/oslog-1.log", dir);
	assert(!symlink("missing", path));
	hk_archive_append(&a, dir, 20, bytes, 3);
	assert(a.lost == 3 && !unlink(path) && !rmdir(dir));
}

static void
test_rings(void)
{
	static struct hk_oslog_queue q;
	static char buf[sizeof(q.data)], log[HK_LIVE_LOG_SIZE];
	unsigned cap = sizeof(buf);
	hk_oslog_push(&q, buf, cap - 2);
	hk_oslog_push(&q, "abc", 3);
	assert(q.dropped == 3 && hk_oslog_pop(&q, buf, cap) == cap - 2);
	hk_oslog_push(&q, "a\0bc", 4);
	assert(hk_oslog_pop(&q, buf, cap) == 4 && !memcmp(buf, "a\0bc", 4));
	uint64_t cursor = HK_RAMLOG_HEAD_SIZE - 1, end = HK_RAMLOG_HEAD_SIZE + HK_LIVE_RING_SIZE + 2;
	memcpy(log + HK_RAMLOG_HEAD_SIZE - 1, "HxyAB", 5);
	memcpy(log + end - 4, "CD", 2);
	assert(hk_live_read(log, end, buf, 3, &cursor) == 3 && !memcmp(buf, "HAB", 3));
	cursor = end - 4;
	assert(hk_live_read(log, end, buf, 10, &cursor) == 4 && !memcmp(buf, "CDxy", 4));
	assert(!hk_live_read(log, end, buf, 10, &cursor));
}

int
main(void)
{
	test_filter();
	test_archive();
	test_rings();
	puts("oslog_test: ok");
	return 0;
}
