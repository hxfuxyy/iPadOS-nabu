#ifndef HAKIOS_OSLOG_H
#define HAKIOS_OSLOG_H

#include "bootlog_persist.h"
#include <strings.h>
#include <time.h>

#define HK_OSLOG_KEEP 4
#define HK_OSLOG_BYTES (8u << 20)

struct hk_filter {
	char line[2048];
	unsigned len, count[4], sent, started;
	time_t window;
};

static inline int
hk_contains(const char *s, const char *word)
{
	size_t n = strlen(word);
	for (; *s; s++)
		if (!strncasecmp(s, word, n)) return 1;
	return 0;
}

static inline int
hk_console_class(const char *line)
{
	if (!strncmp(line, "hakios-autojoin:", 16)) return 1;
	if (hk_contains(line, "[corewifi]")) {
		if (hk_contains(line, "join") && (hk_contains(line, "result") || hk_contains(line, "aborted") ||
		    hk_contains(line, "failed") || hk_contains(line, "complete") || hk_contains(line, "success") ||
		    hk_contains(line, "end req [join") || hk_contains(line, "did join"))) return 1;
		if (hk_contains(line, "auto-join:") || hk_contains(line, "auto join:")) return 2;
	}
	if (hk_contains(line, "[fault]") || hk_contains(line, " fault:") || hk_contains(line, " fatal ")) return 4;
	if (hk_contains(line, "[error]") || hk_contains(line, "<error>") ||
	    hk_contains(line, " error:") || hk_contains(line, "failed to ") ||
	    hk_contains(line, " error domain=") || hk_contains(line, "returned error") ||
	    hk_contains(line, "xpc_error=")) return 3;
	return 0;
}

static inline void
hk_filter_bytes(struct hk_filter *f, const char *data, size_t len, time_t now, FILE *out)
{
	static const unsigned limit[] = { 6, 4, 3, 2 };
	if (!f->started || now - f->window >= 60) {
		f->started = 1;
		memset(f->count, 0, sizeof(f->count));
		f->window = now;
	}
	for (size_t i = 0; i < len; i++) {
		unsigned char c = data[i];
		if (c != '\n') {
			if (f->len < sizeof(f->line) - 1) f->line[f->len++] = c < 32 ? ' ' : c;
			continue;
		}
		f->line[f->len] = 0;
		int k = hk_console_class(f->line);
		if (k && f->count[k - 1] < limit[k - 1]) {
			fprintf(out, "%.320s\n", f->line);
			f->count[k - 1]++;
			f->sent++;
		}
		f->len = 0;
	}
}

struct hk_archive {
	int fd;
	const char *prefix;
	size_t size;
	uint64_t saved, lost;
};

static inline int
hk_archive_open(struct hk_archive *a, const char *dir, size_t cap)
{
	char path[512], older[512];
	struct stat st;
	if (strlen(dir) > sizeof(path) - 32 || hk_ensure_dir(dir)) return -1;
	snprintf(path, sizeof(path), "%s/%s-1.log", dir, a->prefix);
	if (!lstat(path, &st)) {
		if (!S_ISREG(st.st_mode) || st.st_nlink != 1) return -1;
		if ((uint64_t)st.st_size >= cap) {
			for (int i = HK_OSLOG_KEEP; i > 1; i--) {
				snprintf(path, sizeof(path), "%s/%s-%d.log", dir, a->prefix, i - 1);
				snprintf(older, sizeof(older), "%s/%s-%d.log", dir, a->prefix, i);
				if (rename(path, older) && errno != ENOENT) return -1;
			}
		}
	} else if (errno != ENOENT) return -1;
	int fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_NONBLOCK, 0600);
	if (fd < 0) return -1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 || (uint64_t)st.st_size >= cap) {
		close(fd);
		return -1;
	}
	a->fd = fd;
	a->size = (size_t)st.st_size;
	return 0;
}

static inline void
hk_archive_append(struct hk_archive *a, const char *dir, size_t cap, const char *data, size_t len)
{
	while (len) {
		if (a->fd < 0 && hk_archive_open(a, dir, cap)) break;
		size_t room = cap - a->size;
		ssize_t n = write(a->fd, data, len < room ? len : room);
		if (n < 0 && errno == EINTR) continue;
		if (n > 0) {
			a->saved += n;
			a->size += n;
			data += n;
			len -= n;
		}
		if (n <= 0 || a->size == cap) {
			close(a->fd);
			a->fd = -1;
		}
		if (n <= 0) break;
	}
	a->lost += len;
}
#endif
