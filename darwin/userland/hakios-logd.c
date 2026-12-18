#include "oslog.h"
#include <sys/sysctl.h>

int
main(void)
{
	static char buf[65536];
	struct hk_filter filter = { 0 };
	struct hk_archive archive = { .fd = -1, .prefix = "oslog" };
	struct hk_archive console = { .fd = -1, .prefix = "console" };
	int logfd = open("/dev/hakios-console", O_RDONLY | O_NONBLOCK);
	int fd = open("/dev/hakios-oslog", O_RDONLY | O_NONBLOCK);
	if (fd < 0 || logfd < 0) {
		perror("hakios-logd: open");
		return 1;
	}
	fprintf(stderr, "hakios-logd: online console=15/min oslog=4x8MiB\n");
	time_t report = 0;
	for (;;) {
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		if (!report) report = ts.tv_sec + 60;
		ssize_t n = read(fd, buf, sizeof(buf));
		if (n < 0 && errno != EINTR && errno != EAGAIN) return 1;
		if (n > 0) {
			hk_archive_append(&archive, HK_VAR_LOG_DIR, HK_OSLOG_BYTES, buf, (size_t)n);
			hk_filter_bytes(&filter, buf, (size_t)n, ts.tv_sec, stderr);
		}
		ssize_t m = read(logfd, buf, sizeof(buf));
		if (m < 0 && errno != EINTR && errno != EAGAIN) return 1;
		if (m > 0) hk_archive_append(&console, HK_VAR_LOG_DIR, HK_OSLOG_BYTES, buf, (size_t)m);
		if (ts.tv_sec >= report) {
			uint64_t dropped = 0, console_dropped = 0;
			size_t size = sizeof(dropped);
			if (sysctlbyname("kern.hakios.oslog_dropped", &dropped, &size, NULL, 0)) dropped = UINT64_MAX;
			size = sizeof(console_dropped);
			if (sysctlbyname("kern.hakios.console_dropped", &console_dropped, &size, NULL, 0)) console_dropped = UINT64_MAX;
			fprintf(stderr, "hakios-logd: saved=%" PRIu64 " console_bytes=%" PRIu64 " console=%u queue_lost=%" PRIu64 " console_lost=%" PRIu64 " disk_lost=%" PRIu64 "\n",
			    archive.saved, console.saved, filter.sent, dropped, console_dropped, archive.lost + console.lost);
			report = ts.tv_sec + 60;
		}
		if (n < (ssize_t)sizeof(buf) && m < (ssize_t)sizeof(buf)) usleep(250000);
	}
}
