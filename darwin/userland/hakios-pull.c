/* USB exporter; --daemon polls root-only kern.hakios.pull. --archive writes framing
 * to stdout for host tests. No symlinks, devices, sockets or FIFOs are exported.
 * Empty directories and metadata are intentionally omitted. Failure publishes ERROR. */
#define _DEFAULT_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/types.h>
#include <sys/sysctl.h>
#endif
#include "../../include/board/pull.h"
#include "bootlog_persist.h"

static uint32_t total, request_id;
static int archive;
static int send_packet(uint32_t op, const void *data, uint32_t length)
{
#ifdef __APPLE__
    unsigned char packet[sizeof(struct hk_pull_packet) + HK_PULL_CHUNK];
    struct hk_pull_packet p = {request_id, op, total, length};
    memcpy(packet, &p, sizeof(p));
    if (length) memcpy(packet + sizeof(p), data, length);
    return sysctlbyname("kern.hakios.pull", NULL, NULL, packet, sizeof(p) + length);
#else
    (void)op; (void)data; (void)length;
    errno = ENOTSUP;
    return -1;
#endif
}
static int emit(const void *data, uint32_t length)
{
    if (!hk_pull_room(total, length)) { errno = EFBIG; return -1; }
    if (archive) {
        if (fwrite(data, 1, length, stdout) != length) return -1;
    } else if (send_packet(HK_PULL_DATA, data, length)) return -1;
    total += length;
    return 0;
}
static int header(const char *path, uint64_t size)
{
    unsigned char h[12];
    size_t n = strlen(path);
    if (n >= HK_PULL_PATH) { errno = ENAMETOOLONG; return -1; }
    for (unsigned i = 0; i < 4; i++) h[i] = (unsigned char)(n >> (i * 8));
    for (unsigned i = 0; i < 8; i++) h[4+i] = (unsigned char)(size >> (i * 8));
    return emit(h, sizeof(h)) || emit(path, (uint32_t)n) ? -1 : 0;
}
static int walk(int parent, const char *name, const char *path, unsigned depth)
{
    struct stat st;
    int fd, result = -1;
    if (depth > 64) { errno = ELOOP; return -1; }
    if (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) return -1;
    if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) return 0;
    fd = openat(parent, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    if (fstat(fd, &st)) goto out;
    if (S_ISDIR(st.st_mode)) {
        DIR *dir = fdopendir(fd);
        struct dirent *ent;
        if (!dir) goto out;
        result = 0;
        for (;;) {
            char child[HK_PULL_PATH];
            errno = 0;
            ent = readdir(dir);
            if (!ent) { if (errno) result = -1; break; }
            if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
            int n = snprintf(child, sizeof(child), "%s%s%s", path, *path ? "/" : "", ent->d_name);
            if (n < 0 || (size_t)n >= sizeof(child)) { errno = ENAMETOOLONG; result = -1; break; }
            if (walk(fd, ent->d_name, child, depth + 1)) { result = -1; break; }
        }
        int saved = errno;
        closedir(dir);
        errno = saved;
        return result;
    }
    if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > HK_PULL_MAX) { errno = EFBIG; goto out; }
    if (header(path, (uint64_t)st.st_size)) goto out;
    uint64_t left = (uint64_t)st.st_size;
    unsigned char data[HK_PULL_CHUNK];
    while (left) {
        size_t n = left > sizeof(data) ? sizeof(data) : (size_t)left;
        ssize_t got = read(fd, data, n);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) { if (!got) errno = EIO; goto out; }
        if (emit(data, (uint32_t)got)) goto out;
        left -= (uint64_t)got;
    }
    struct stat after;
    if (fstat(fd, &after)) goto out;
    int growing_log = parent == AT_FDCWD && after.st_size > st.st_size &&
        (!strcmp(name, HK_VAR_LOG_DIR "/oslog-1.log") || !strcmp(name, HK_VAR_LOG_DIR "/console-1.log"));
    if (!growing_log && (after.st_size != st.st_size || after.st_mtime != st.st_mtime)) { errno = EAGAIN; goto out; }
    result = 0;
out: {
    int saved = errno;
    close(fd);
    errno = saved;
    return result;
}}
static int pack(int count, char **paths)
{
    total = 0;
    if (!archive && send_packet(HK_PULL_BEGIN, NULL, 0)) return -1;
    if (emit("HKPULL1\n", 8)) goto fail;
    for (int i = 0; i < count; i++) {
        char *canonical = realpath(paths[i], NULL);
        struct stat st;
        if (!canonical) goto fail;
        const char *base = strrchr(canonical, '/') + 1;
        if (stat(canonical, &st)) { free(canonical); goto fail; }
        const char *prefix = count == 1 && S_ISDIR(st.st_mode) ? "" : base;
        int r = walk(AT_FDCWD, canonical, prefix, 0);
        free(canonical);
        if (r) goto fail;
    }
    if (header("", 0)) goto fail;
    if (archive) return fflush(stdout);
    return send_packet(HK_PULL_END, NULL, 0);
fail: {
    int saved = errno;
    if (!archive) (void)send_packet(HK_PULL_ABORT, NULL, 0);
    errno = saved;
    return -1;
}}
static int get_request(struct hk_pull_request *r)
{
#ifdef __APPLE__
    size_t n = sizeof(*r);
    if (sysctlbyname("kern.hakios.pull", r, &n, NULL, 0)) return -1;
    if (n != sizeof(*r) || r->path[HK_PULL_PATH-1]) { errno = EINVAL; return -1; }
    return 0;
#else
    (void)r;
    errno = ENOTSUP;
    return -1;
#endif
}
int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--daemon")) {
        for (;;) {
            struct hk_pull_request r;
            if (get_request(&r)) {
                if (errno == ENXIO || errno == ENOENT || errno == ENOTSUP) return 0;
                if (errno != EBUSY) perror("hakios-pull: request");
            } else if (r.path[0]) {
                request_id = r.id;
                char *path = r.path;
                if (pack(1, &path)) perror("hakios-pull");
            }
            sleep(1);
        }
    }
    if (argc > 1 && !strcmp(argv[1], "--archive")) { archive = 1; argc--; argv++; }
    if (argc < 2) { fprintf(stderr, "usage: hakios-pull [--archive] PATH... | --daemon\n"); return 2; }
    if (!archive) {
        struct hk_pull_request r;
        if (get_request(&r)) { perror("hakios-pull: requires pull=1"); return 1; }
        request_id = r.id;
    }
    if (pack(argc - 1, argv + 1)) { perror("hakios-pull"); return 1; }
    return 0;
}
