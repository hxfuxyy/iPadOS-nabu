#ifndef HAKIOS_BOOTLOG_PERSIST_H
#define HAKIOS_BOOTLOG_PERSIST_H

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef HK_VAR_LOG_DIR
#define HK_VAR_LOG_DIR     "/private/var/log/hakios"
#endif
#define HK_LOG_ROTATE_KEEP 10

static inline uint64_t
hk_fnv1a64(const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	uint64_t h = 14695981039346656037ULL;

	for (size_t i = 0; i < len; i++) {
		h ^= (uint64_t)p[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static inline int
hk_ensure_dir(const char *dir)
{
	char tmp[512];
	size_t n = strlen(dir);

	if (n == 0 || n >= sizeof(tmp)) {
		return -1;
	}
	memcpy(tmp, dir, n + 1);
	for (size_t i = 1; i < n; i++) {
		if (tmp[i] == '/') {
			tmp[i] = 0;
			if (mkdir(tmp, 0755) < 0 && errno != EEXIST) {
				return -1;
			}
			tmp[i] = '/';
		}
	}
	if (mkdir(tmp, 0755) < 0 && errno != EEXIST) {
		return -1;
	}
	return 0;
}

static inline int
hk_write_atomic(const char *path, const void *buf, size_t len)
{
	char pending[544];
	int written_path = snprintf(pending, sizeof(pending), "%s.XXXXXX", path);

	if (written_path <= 0 || (size_t)written_path >= sizeof(pending)) {
		return -1;
	}
	int fd = mkstemp(pending);
	if (fd < 0) {
		return -1;
	}
	const uint8_t *p = (const uint8_t *)buf;
	size_t done = 0;
	while (done < len) {
		ssize_t n = write(fd, p + done, len - done);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			close(fd);
			unlink(pending);
			return -1;
		}
		if (n == 0) {
			close(fd);
			unlink(pending);
			return -1;
		}
		done += (size_t)n;
	}
	if (fsync(fd) < 0) {
		close(fd);
		unlink(pending);
		return -1;
	}
	if (close(fd) < 0) {
		unlink(pending);
		return -1;
	}
	if (rename(pending, path) < 0) {
		unlink(pending);
		return -1;
	}
	return 0;
}

static inline int
hk_hash_matches(const char *marker_path, uint64_t hash, size_t len)
{
	char want[64], have[64];
	int wn = snprintf(want, sizeof(want), "%016" PRIx64 " %zu\n", hash, len);
	int fd = open(marker_path, O_RDONLY);

	if (fd < 0 || wn <= 0 || (size_t)wn >= sizeof(want)) {
		if (fd >= 0) {
			close(fd);
		}
		return 0;
	}
	ssize_t n = read(fd, have, sizeof(have) - 1);
	close(fd);
	if (n != wn) {
		return 0;
	}
	return memcmp(have, want, (size_t)wn) == 0;
}

static inline int
hk_hash_save(const char *marker_path, uint64_t hash, size_t len)
{
	char text[64];
	int n = snprintf(text, sizeof(text), "%016" PRIx64 " %zu\n", hash, len);

	if (n <= 0 || (size_t)n >= sizeof(text)) {
		return -1;
	}
	return hk_write_atomic(marker_path, text, (size_t)n);
}

static inline int
hk_rotate_and_save(const char *dir, const char *prefix, const char *marker_name, const void *buf, size_t len, int keep)
{
	char marker[512], src[512], dst[512], latest[512], staged[512];

	if (buf == NULL || len == 0 || keep < 1) {
		return 0;
	}
	int fn = snprintf(latest, sizeof(latest), "%s/%s-1.log", dir, prefix);
	int pn = snprintf(staged, sizeof(staged), "%s/%s.pending", dir, prefix);
	if (fn <= 0 || (size_t)fn >= sizeof(latest) || pn <= 0 || (size_t)pn >= sizeof(staged) ||
	    hk_ensure_dir(dir) < 0) {
		return -1;
	}
	uint64_t hash = hk_fnv1a64(buf, len);
	if (marker_name != NULL) {
		int mn = snprintf(marker, sizeof(marker), "%s/%s", dir, marker_name);
		if (mn <= 0 || (size_t)mn >= sizeof(marker)) {
			return -1;
		}
		struct stat st;
		if (hk_hash_matches(marker, hash, len) && !lstat(latest, &st) && S_ISREG(st.st_mode) &&
		    (uint64_t)st.st_size == len) {
			return 0;
		}
	}
	if (hk_write_atomic(staged, buf, len) < 0) {
		return -1;
	}
	for (int i = keep; i >= 2; i--) {
		int sn = snprintf(src, sizeof(src), "%s/%s-%d.log", dir, prefix, i - 1);
		int dn = snprintf(dst, sizeof(dst), "%s/%s-%d.log", dir, prefix, i);
		if (sn <= 0 || (size_t)sn >= sizeof(src) || dn <= 0 || (size_t)dn >= sizeof(dst) ||
		    (rename(src, dst) < 0 && errno != ENOENT)) {
			unlink(staged);
			return -1;
		}
	}
	if (rename(staged, latest) < 0) {
		unlink(staged);
		return -1;
	}
	if (marker_name != NULL) {
		hk_hash_save(marker, hash, len);
	}
	return 1;
}

static inline int
hk_save_current_log(const char *dir, const char *filename, const void *buf, size_t len)
{
	char path[512];

	if (buf == NULL || len == 0) {
		return 0;
	}
	if (hk_ensure_dir(dir) < 0) {
		return -1;
	}
	int n = snprintf(path, sizeof(path), "%s/%s", dir, filename);
	if (n <= 0 || (size_t)n >= sizeof(path)) {
		return -1;
	}
	return hk_write_atomic(path, buf, len);
}

#endif
