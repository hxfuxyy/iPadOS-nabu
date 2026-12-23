#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <mach-o/loader.h>
#include <mach-o/fat.h>

/* Public libarchive ABI; the iPhone SDK ships the library but not these headers. */
struct archive; struct archive_entry;
extern struct archive *archive_read_new(void);
extern int archive_read_support_format_zip(struct archive *);
extern int archive_read_support_filter_all(struct archive *);
extern int archive_read_open_filename(struct archive *, const char *, size_t);
extern int archive_read_next_header(struct archive *, struct archive_entry **);
extern const char *archive_entry_pathname(struct archive_entry *);
extern const char *archive_entry_symlink(struct archive_entry *);
extern const char *archive_entry_hardlink(struct archive_entry *);
extern unsigned short archive_entry_filetype(struct archive_entry *);
extern unsigned short archive_entry_perm(struct archive_entry *);
extern ssize_t archive_read_data(struct archive *, void *, size_t);
extern int archive_read_free(struct archive *);
extern int archive_errno(struct archive *);

@interface NSObject (MCM)
+ (id)containerWithIdentifier:(NSString *)identifier createIfNecessary:(BOOL)create
                     existed:(BOOL *)existed error:(NSError **)error;
- (NSURL *)url;
+ (id)applicationProxyForIdentifier:(NSString *)identifier;
- (NSURL *)bundleURL;
@end

static NSFileManager *fm;
static NSString *const bundles = @"/var/containers/Bundle/Application";
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    char line[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    fputs(line, stderr);
    int fd = open("/dev/console", O_WRONLY|O_NOCTTY|O_NONBLOCK);
    if (fd >= 0) { write(fd, line, strlen(line)); close(fd); }
}
static int run(NSArray<NSString *> *args, NSString *output, int timeoutSec)
{
    char *argv[args.count + 1];
    for (NSUInteger i = 0; i < args.count; i++) argv[i] = (char *)args[i].UTF8String;
    argv[args.count] = NULL;
    BOOL isUICache = [args[0].lastPathComponent isEqual:@"uicache"];
    char *env[] = {"PATH=/var/jb/usr/bin:/var/jb/bin:/usr/bin:/bin", "HOME=/var/root", "TMPDIR=/var/tmp",
                   isUICache ? "OS_ACTIVITY_DT_MODE=YES" : NULL,
                   "ACTIVITY_LOG_STDERR=1", "CFLOG_FORCE_STDERR=1", NULL};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    if (output) {
        posix_spawn_file_actions_addopen(&actions, 1, output.fileSystemRepresentation,
                                        O_WRONLY|O_CREAT|O_TRUNC, 0600);
        if (isUICache)
            posix_spawn_file_actions_adddup2(&actions, 1, 2);
    }
    pid_t pid; int status = 0;
    int err = posix_spawn(&pid, argv[0], &actions, NULL, argv, env);
    posix_spawn_file_actions_destroy(&actions);
    if (err) { NSLog(@"trollinstall: spawn %@: %d", args[0], err); return 127; }
    if (timeoutSec > 0) {
        struct timespec start, now;
        clock_gettime(CLOCK_MONOTONIC, &start);
        for (;;) {
            pid_t wp = waitpid(pid, &status, WNOHANG);
            if (wp == pid) break;
            if (wp < 0) { if (errno == EINTR) continue; return 127; }
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec - start.tv_sec >= timeoutSec) {
                say("trollinstall: %s timed out after %ds (pid %d)\n", argv[0], timeoutSec, (int)pid);
                kill(pid, SIGTERM);
                BOOL reaped = NO;
                for (int waited = 0; waited < 20; waited++) {
                    wp = waitpid(pid, &status, WNOHANG);
                    if (wp == pid || (wp < 0 && errno != EINTR)) { reaped = YES; break; }
                    usleep(100000);
                }
                if (!reaped) {
                    kill(pid, SIGKILL);
                    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
                }
                return 124;
            }
            usleep(100000);
        }
    } else {
        while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return 127;
    }
    if (WIFSIGNALED(status)) say("trollinstall: %s ended by signal %d\n", argv[0], WTERMSIG(status));
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}
static int cache(NSString *path, BOOL remove)
{
    NSString *uicache = access("/hakios/bin/uicache", X_OK) == 0 ?
        @"/hakios/bin/uicache" : @"/var/jb/usr/bin/uicache";
    NSString *output = [@"/var/tmp" stringByAppendingPathComponent:
        [@"trollinstall-uicache-" stringByAppendingString:NSUUID.UUID.UUIDString]];
    say("trollinstall: uicache %s %s\n", remove ? "-u" : "-p", path.UTF8String);
    int status = run(remove ? @[uicache, @"-u", path] : @[uicache, @"-p", path], output, remove ? 15 : 45);
    NSString *log = [NSString stringWithContentsOfFile:output encoding:NSUTF8StringEncoding error:nil];
    if (log.length || status != 0)
        NSLog(@"trollinstall: uicache %@ (exit %d): %@", remove ? @"unregister" : @"register", status, log ?: @"");
    [fm removeItemAtPath:output error:nil];
    BOOL reportedError = NO;
    for (NSString *line in [log componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        if ([line hasPrefix:@"Error: Unable to register "] || [line hasPrefix:@"Error: Unable to unregister "]) {
            reportedError = YES;
            break;
        }
    }
    if (status != 0 || reportedError) {
        say("trollinstall: uicache %s %s failed (exit %d)\n", remove ? "-u" : "-p", path.UTF8String, status);
        if (log.length) fprintf(stderr, "%s\n", log.UTF8String);
        return status ? status : 1;
    }
    return 0;
}
static BOOL inside(NSString *path, NSString *base)
{
    return [path.stringByStandardizingPath hasPrefix:[base.stringByStandardizingPath stringByAppendingString:@"/"]];
}
/* Do not let a root archive extractor create devices, hard links, or traverse symlinks.
 * Symlinks are delayed until all regular files have been written with O_NOFOLLOW|O_EXCL. */
static BOOL unpack(NSString *ipa, NSString *stage)
{
    stage = stage.stringByStandardizingPath;
    struct archive *a = archive_read_new(); struct archive_entry *e;
    if (!a) { NSLog(@"trollinstall: could not allocate an archive reader"); return NO; }
    archive_read_support_format_zip(a); archive_read_support_filter_all(a);
    int status = archive_read_open_filename(a, ipa.fileSystemRepresentation, 65536);
    if (status != 0) {
        NSLog(@"trollinstall: opening IPA failed (archive status %d, error %d)", status, archive_errno(a));
        archive_read_free(a);
        return NO;
    }
    BOOL ok = YES;
    NSMutableDictionary *links = [NSMutableDictionary dictionary];
    NSUInteger index = 0;
    int next = -1;
    while (ok && (next = archive_read_next_header(a, &e)) == 0) {
        index++;
        const char *entryName = archive_entry_pathname(e);
        NSString *name = entryName ? [NSString stringWithUTF8String:entryName] : nil;
        if (!name || name.isAbsolutePath || [name.pathComponents containsObject:@".."] ||
            archive_entry_hardlink(e)) {
            NSLog(@"trollinstall: rejected path or hard link at IPA entry %lu", (unsigned long)index);
            ok = NO;
            break;
        }
        unsigned type = archive_entry_filetype(e);
        NSString *path = [stage stringByAppendingPathComponent:name].stringByStandardizingPath;
        if (type == S_IFDIR && [path isEqualToString:stage]) continue;
        if (!inside(path, stage)) {
            NSLog(@"trollinstall: IPA entry %lu resolves outside the extraction directory", (unsigned long)index);
            ok = NO;
            break;
        }
        if (type == S_IFDIR) {
            ok = [fm createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:nil];
        } else if (type == S_IFLNK) {
            const char *link = archive_entry_symlink(e);
            NSString *target = link ? [NSString stringWithUTF8String:link] : nil;
            if (!target || target.isAbsolutePath ||
                !inside([path.stringByDeletingLastPathComponent stringByAppendingPathComponent:target], stage)) {
                NSLog(@"trollinstall: rejected symlink at IPA entry %lu", (unsigned long)index);
                ok = NO;
                break;
            }
            links[path] = target;
        } else if (type == S_IFREG) {
            ok = [fm createDirectoryAtPath:path.stringByDeletingLastPathComponent withIntermediateDirectories:YES
                               attributes:nil error:nil];
            int fd = ok ? open(path.fileSystemRepresentation, O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,
                               archive_entry_perm(e) & 0111 ? 0755 : 0644) : -1;
            if (fd < 0) {
                NSLog(@"trollinstall: could not create the file for IPA entry %lu (error %d)",
                      (unsigned long)index, errno);
                ok = NO;
                break;
            }
            char buf[65536]; ssize_t n;
            while ((n = archive_read_data(a, buf, sizeof(buf))) > 0) {
                ssize_t at = 0;
                while (at < n) { ssize_t w = write(fd, buf + at, n - at); if (w <= 0) { ok = NO; break; } at += w; }
                if (!ok) break;
            }
            if (n < 0) {
                NSLog(@"trollinstall: could not read data for IPA entry %lu (error %d)",
                      (unsigned long)index, archive_errno(a));
                ok = NO;
            }
            close(fd);
        } else ok = NO;
        if (!ok) NSLog(@"trollinstall: extraction stopped at IPA entry %lu (type %#o)",
                       (unsigned long)index, type);
    }
    if (ok && next != 1) NSLog(@"trollinstall: reading IPA header %lu failed (archive status %d, error %d)",
                               (unsigned long)(index + 1), next, archive_errno(a));
    ok = ok && next == 1;
    archive_read_free(a);
    for (NSString *path in links) {
        if (!ok) break;
        ok = [fm createDirectoryAtPath:path.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil]
            && symlink([links[path] fileSystemRepresentation], path.fileSystemRepresentation) == 0;
        if (!ok) NSLog(@"trollinstall: could not materialize an IPA symlink");
    }
    return ok;
}
enum BinaryState { BinaryClear, BinaryEncrypted, BinaryInvalid };

static enum BinaryState inspectSlice(NSData *data, uint64_t offset, uint64_t size)
{
    struct mach_header h;
    if (offset > data.length || size > data.length - offset || size < sizeof(h)) return BinaryInvalid;
    [data getBytes:&h range:NSMakeRange(offset, sizeof(h))];
    if (h.magic != MH_MAGIC && h.magic != MH_MAGIC_64) return BinaryInvalid;
    size_t headerSize = h.magic == MH_MAGIC_64 ? sizeof(struct mach_header_64) : sizeof(h);
    if (size < headerSize || h.sizeofcmds > size - headerSize) return BinaryInvalid;
    uint64_t at = offset + headerSize, end = at + h.sizeofcmds;
    BOOL encrypted = NO;
    for (uint32_t i = 0; i < h.ncmds; i++) {
        struct load_command c;
        if (end - at < sizeof(c)) return BinaryInvalid;
        [data getBytes:&c range:NSMakeRange(at, sizeof(c))];
        if (c.cmdsize < sizeof(c) || c.cmdsize > end - at) return BinaryInvalid;
        if (c.cmd == LC_ENCRYPTION_INFO || c.cmd == LC_ENCRYPTION_INFO_64) {
            struct encryption_info_command encryption;
            if (c.cmdsize < (c.cmd == LC_ENCRYPTION_INFO_64 ?
                            sizeof(struct encryption_info_command_64) : sizeof(encryption))) return BinaryInvalid;
            [data getBytes:&encryption range:NSMakeRange(at, sizeof(encryption))];
            encrypted |= encryption.cryptid != 0;
        }
        at += c.cmdsize;
    }
    if (at != end) return BinaryInvalid;
    return encrypted ? BinaryEncrypted : BinaryClear;
}

static enum BinaryState inspectBinary(NSString *path, uint32_t magic)
{
    NSData *data = [NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:nil];
    if (magic == MH_MAGIC || magic == MH_MAGIC_64) return inspectSlice(data, 0, data.length);
    struct fat_header header;
    if (data.length < sizeof(header)) return BinaryInvalid;
    [data getBytes:&header length:sizeof(header)];
    uint32_t count = __builtin_bswap32(header.nfat_arch);
    size_t stride = magic == FAT_CIGAM_64 ? sizeof(struct fat_arch_64) : sizeof(struct fat_arch);
    if (!count || count > (data.length - sizeof(header)) / stride) return BinaryInvalid;
    size_t tableEnd = sizeof(header) + count * stride;
    BOOL encrypted = NO;
    for (uint32_t i = 0; i < count; i++) {
        NSUInteger at = sizeof(header) + i * stride;
        uint64_t offset, size;
        if (magic == FAT_CIGAM_64) {
            struct fat_arch_64 arch;
            [data getBytes:&arch range:NSMakeRange(at, sizeof(arch))];
            offset = __builtin_bswap64(arch.offset);
            size = __builtin_bswap64(arch.size);
        } else {
            struct fat_arch arch;
            [data getBytes:&arch range:NSMakeRange(at, sizeof(arch))];
            offset = __builtin_bswap32(arch.offset);
            size = __builtin_bswap32(arch.size);
        }
        if (offset < tableEnd) return BinaryInvalid;
        enum BinaryState state = inspectSlice(data, offset, size);
        if (state == BinaryInvalid) return state;
        encrypted |= state == BinaryEncrypted;
    }
    return encrypted ? BinaryEncrypted : BinaryClear;
}

static NSString *resolveDylibPath(NSString *oldPath, NSString *app, NSString *binDir)
{
    NSString *ellekit = @"/var/jb/usr/lib/libellekit.dylib";
    BOOL haveEllekit = access(ellekit.fileSystemRepresentation, F_OK) == 0;
    if (haveEllekit &&
        ([oldPath isEqualToString:@"/Library/Frameworks/CydiaSubstrate.framework/CydiaSubstrate"] ||
         [oldPath isEqualToString:@"/usr/lib/libsubstrate.dylib"] ||
         [oldPath isEqualToString:@"/usr/lib/libhooker.dylib"] ||
         [oldPath isEqualToString:@"/usr/lib/libellekit.dylib"] ||
         [oldPath isEqualToString:@"/usr/lib/libblackjack.dylib"])) {
        return ellekit;
    }
    if ([oldPath hasPrefix:@"/Library/Frameworks/"] ||
        [oldPath hasPrefix:@"/usr/lib/TweakInject/"] ||
        [oldPath hasPrefix:@"/Library/MobileSubstrate/DynamicLibraries/"]) {
        NSString *rootless = [@"/var/jb" stringByAppendingString:oldPath];
        if (access(rootless.fileSystemRepresentation, F_OK) == 0) return rootless;
    }
    if (haveEllekit &&
        ([oldPath hasPrefix:@"@rpath/"] || [oldPath hasPrefix:@"@executable_path/"] || [oldPath hasPrefix:@"@loader_path/"])) {
        NSRange slash = [oldPath rangeOfString:@"/"];
        NSString *sub = slash.location != NSNotFound ? [oldPath substringFromIndex:slash.location + 1] : @"";
        BOOL isSubstrate = [sub hasSuffix:@"CydiaSubstrate.framework/CydiaSubstrate"] ||
                           [sub isEqualToString:@"libsubstrate.dylib"] || [sub hasSuffix:@"/libsubstrate.dylib"] ||
                           [sub isEqualToString:@"libhooker.dylib"] || [sub hasSuffix:@"/libhooker.dylib"] ||
                           [sub isEqualToString:@"libellekit.dylib"] || [sub hasSuffix:@"/libellekit.dylib"] ||
                           [sub isEqualToString:@"libblackjack.dylib"] || [sub hasSuffix:@"/libblackjack.dylib"];
        if (isSubstrate) {
            BOOL found = NO;
            if ([oldPath hasPrefix:@"@rpath/"]) {
                found = [fm fileExistsAtPath:[[app stringByAppendingPathComponent:@"Frameworks"] stringByAppendingPathComponent:sub]] ||
                        [fm fileExistsAtPath:[app stringByAppendingPathComponent:sub]] ||
                        [fm fileExistsAtPath:[binDir stringByAppendingPathComponent:sub]];
            } else if ([oldPath hasPrefix:@"@executable_path/"]) {
                found = [fm fileExistsAtPath:[app stringByAppendingPathComponent:sub]];
            } else {
                found = [fm fileExistsAtPath:[binDir stringByAppendingPathComponent:sub]];
            }
            if (!found) return ellekit;
        }
    }
    return nil;
}

static BOOL isZeroRange(const uint8_t *buf, uint64_t start, uint64_t len)
{
    for (uint64_t i = 0; i < len; i++) {
        if (buf[start + i] != 0) return NO;
    }
    return YES;
}

static BOOL patchSlice(NSMutableData *data, uint64_t offset, uint64_t size,
                       NSString *app, NSString *binDir, BOOL needFrameworksRpath)
{
    uint8_t *base = (uint8_t *)data.mutableBytes + offset;
    struct mach_header h;
    if (offset > data.length || size > data.length - offset || size < sizeof(h)) return NO;
    memcpy(&h, base, sizeof(h));
    BOOL is64 = (h.magic == MH_MAGIC_64);
    if (!is64 && h.magic != MH_MAGIC) return NO;
    uint32_t headerSize = is64 ? sizeof(struct mach_header_64) : sizeof(struct mach_header);
    uint32_t align = is64 ? 8 : 4;
    if (size < headerSize || h.sizeofcmds > size - headerSize) return NO;

    uint64_t minOffset = size;
    uint32_t at = headerSize, end = headerSize + h.sizeofcmds;
    BOOL hasFrameworksRpath = NO;
    for (uint32_t i = 0; i < h.ncmds; i++) {
        if (end - at < sizeof(struct load_command)) return NO;
        struct load_command c;
        memcpy(&c, base + at, sizeof(c));
        if (c.cmdsize < sizeof(c) || c.cmdsize > end - at) return NO;
        if (c.cmd == LC_SEGMENT_64 && c.cmdsize >= sizeof(struct segment_command_64)) {
            struct segment_command_64 seg;
            memcpy(&seg, base + at, sizeof(seg));
            if (seg.filesize > 0 && seg.fileoff > 0 && seg.fileoff < minOffset) minOffset = seg.fileoff;
            uint32_t secAt = at + sizeof(struct segment_command_64);
            for (uint32_t s = 0; s < seg.nsects && secAt + sizeof(struct section_64) <= at + c.cmdsize; s++, secAt += sizeof(struct section_64)) {
                struct section_64 sec;
                memcpy(&sec, base + secAt, sizeof(sec));
                uint32_t stype = sec.flags & SECTION_TYPE;
                if (sec.size > 0 && sec.offset > 0 &&
                    stype != S_ZEROFILL && stype != S_GB_ZEROFILL && stype != S_THREAD_LOCAL_ZEROFILL &&
                    sec.offset < minOffset) {
                    minOffset = sec.offset;
                }
            }
        } else if (c.cmd == LC_SEGMENT && c.cmdsize >= sizeof(struct segment_command)) {
            struct segment_command seg;
            memcpy(&seg, base + at, sizeof(seg));
            if (seg.filesize > 0 && seg.fileoff > 0 && seg.fileoff < minOffset) minOffset = seg.fileoff;
            uint32_t secAt = at + sizeof(struct segment_command);
            for (uint32_t s = 0; s < seg.nsects && secAt + sizeof(struct section) <= at + c.cmdsize; s++, secAt += sizeof(struct section)) {
                struct section sec;
                memcpy(&sec, base + secAt, sizeof(sec));
                uint32_t stype = sec.flags & SECTION_TYPE;
                if (sec.size > 0 && sec.offset > 0 &&
                    stype != S_ZEROFILL && stype != S_GB_ZEROFILL && stype != S_THREAD_LOCAL_ZEROFILL &&
                    sec.offset < minOffset) {
                    minOffset = sec.offset;
                }
            }
        } else if (c.cmd == LC_RPATH && c.cmdsize >= sizeof(struct rpath_command)) {
            struct rpath_command rc;
            memcpy(&rc, base + at, sizeof(rc));
            if (rc.path.offset >= sizeof(rc) && rc.path.offset < c.cmdsize) {
                const char *rp = (const char *)(base + at + rc.path.offset);
                size_t maxlen = c.cmdsize - rc.path.offset;
                if (strnlen(rp, maxlen) == strlen("@executable_path/Frameworks") &&
                    strncmp(rp, "@executable_path/Frameworks", maxlen) == 0) {
                    hasFrameworksRpath = YES;
                }
            }
        }
        at += c.cmdsize;
    }
    if (at != end || minOffset < headerSize) return NO;
    uint64_t maxCmdsSize = minOffset - headerSize;

    BOOL modified = NO;
    at = headerSize;
    for (uint32_t i = 0; i < h.ncmds; i++) {
        struct load_command c;
        memcpy(&c, base + at, sizeof(c));
        if ((c.cmd == LC_LOAD_DYLIB || c.cmd == LC_LOAD_WEAK_DYLIB ||
             c.cmd == LC_REEXPORT_DYLIB || c.cmd == LC_LAZY_LOAD_DYLIB) &&
            c.cmdsize >= sizeof(struct dylib_command)) {
            struct dylib_command dc;
            memcpy(&dc, base + at, sizeof(dc));
            if (dc.dylib.name.offset >= sizeof(dc) && dc.dylib.name.offset < c.cmdsize) {
                const char *raw = (const char *)(base + at + dc.dylib.name.offset);
                size_t maxLen = c.cmdsize - dc.dylib.name.offset;
                size_t curLen = strnlen(raw, maxLen);
                NSString *oldPath = [[NSString alloc] initWithBytes:raw length:curLen encoding:NSUTF8StringEncoding];
                NSString *newPath = oldPath ? resolveDylibPath(oldPath, app, binDir) : nil;
                if (newPath) {
                    const char *rep = newPath.UTF8String;
                    size_t repLen = strlen(rep) + 1;
                    uint32_t needed = (uint32_t)((dc.dylib.name.offset + repLen + align - 1) & ~(align - 1));
                    if (needed <= c.cmdsize) {
                        memset(base + at + dc.dylib.name.offset, 0, c.cmdsize - dc.dylib.name.offset);
                        memcpy(base + at + dc.dylib.name.offset, rep, repLen);
                        modified = YES;
                    } else {
                        uint32_t delta = needed - c.cmdsize;
                        if (h.sizeofcmds + delta <= maxCmdsSize &&
                            isZeroRange(base, headerSize + h.sizeofcmds, delta)) {
                            uint32_t tailStart = at + c.cmdsize;
                            uint32_t tailLen = (headerSize + h.sizeofcmds) - tailStart;
                            memmove(base + tailStart + delta, base + tailStart, tailLen);
                            c.cmdsize = needed;
                            dc.cmdsize = needed;
                            memcpy(base + at, &dc, sizeof(dc));
                            memset(base + at + dc.dylib.name.offset, 0, needed - dc.dylib.name.offset);
                            memcpy(base + at + dc.dylib.name.offset, rep, repLen);
                            h.sizeofcmds += delta;
                            modified = YES;
                        }
                    }
                }
            }
        }
        at += c.cmdsize;
    }

    if (needFrameworksRpath && !hasFrameworksRpath) {
        static const char rpathStr[] = "@executable_path/Frameworks";
        uint32_t cmdSize = (uint32_t)((sizeof(struct rpath_command) + sizeof(rpathStr) + align - 1) & ~(align - 1));
        if (h.sizeofcmds + cmdSize <= maxCmdsSize &&
            isZeroRange(base, headerSize + h.sizeofcmds, cmdSize)) {
            struct rpath_command rc = {
                .cmd = LC_RPATH,
                .cmdsize = cmdSize,
                .path = { .offset = sizeof(struct rpath_command) },
            };
            uint32_t pos = headerSize + h.sizeofcmds;
            memset(base + pos, 0, cmdSize);
            memcpy(base + pos, &rc, sizeof(rc));
            memcpy(base + pos + sizeof(rc), rpathStr, sizeof(rpathStr));
            h.ncmds += 1;
            h.sizeofcmds += cmdSize;
            modified = YES;
        }
    }

    if (modified) memcpy(base, &h, sizeof(h));
    return modified;
}

static BOOL patchBinary(NSString *path, uint32_t magic, NSString *app, BOOL mainExecutable)
{
    NSMutableData *data = [NSMutableData dataWithContentsOfFile:path];
    if (!data) return NO;
    NSString *binDir = path.stringByDeletingLastPathComponent;
    BOOL needFrameworksRpath = mainExecutable &&
        [fm fileExistsAtPath:[app stringByAppendingPathComponent:@"Frameworks"]];
    BOOL modified = NO;
    if (magic == MH_MAGIC || magic == MH_MAGIC_64) {
        modified = patchSlice(data, 0, data.length, app, binDir, needFrameworksRpath);
    } else {
        struct fat_header header;
        if (data.length < sizeof(header)) return NO;
        [data getBytes:&header length:sizeof(header)];
        uint32_t count = __builtin_bswap32(header.nfat_arch);
        size_t stride = magic == FAT_CIGAM_64 ? sizeof(struct fat_arch_64) : sizeof(struct fat_arch);
        if (!count || count > (data.length - sizeof(header)) / stride) return NO;
        for (uint32_t i = 0; i < count; i++) {
            NSUInteger at = sizeof(header) + i * stride;
            uint64_t offset, size;
            if (magic == FAT_CIGAM_64) {
                struct fat_arch_64 arch;
                [data getBytes:&arch range:NSMakeRange(at, sizeof(arch))];
                offset = __builtin_bswap64(arch.offset);
                size = __builtin_bswap64(arch.size);
            } else {
                struct fat_arch arch;
                [data getBytes:&arch range:NSMakeRange(at, sizeof(arch))];
                offset = __builtin_bswap32(arch.offset);
                size = __builtin_bswap32(arch.size);
            }
            if (patchSlice(data, offset, size, app, binDir, needFrameworksRpath)) modified = YES;
        }
    }
    if (modified && ![data writeToFile:path atomically:YES]) return NO;
    return modified;
}

/* The identity and keychain group securityd asks for, for an app or extension that came unsigned; nil: it has its own. */
static NSString *defaultEntitlements(NSString *path, NSString *app)
{
    NSString *bundle = path.stringByDeletingLastPathComponent, *kind = bundle.pathExtension;
    if (![kind isEqual:@"app"] && ![kind isEqual:@"appex"]) return nil;
    NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:[bundle stringByAppendingPathComponent:@"Info.plist"]];
    NSString *bid = info[@"CFBundleIdentifier"];
    NSString *appBid = [NSDictionary dictionaryWithContentsOfFile:[app stringByAppendingPathComponent:@"Info.plist"]][@"CFBundleIdentifier"];
    if (![path.lastPathComponent isEqual:info[@"CFBundleExecutable"]] || ![bid isKindOfClass:NSString.class] ||
        !bid.length || ![appBid isKindOfClass:NSString.class] || !appBid.length) return nil;
    NSString *plist = [app.stringByDeletingLastPathComponent.stringByDeletingLastPathComponent
                       stringByAppendingPathComponent:@"entitlements.plist"];
    NSMutableDictionary *all = [NSMutableDictionary dictionary];
    if (run(@[@"/var/jb/usr/bin/ldid", @"-e", path], plist, 60) == 0) {
        NSData *had = [NSData dataWithContentsOfFile:plist];
        if (had.length) {
            NSDictionary *own = [NSPropertyListSerialization propertyListWithData:had options:0 format:NULL error:nil];
            if (![own isKindOfClass:NSDictionary.class]) return nil;
            [all addEntriesFromDictionary:own];
        }
    }
    if (all[@"application-identifier"] || all[@"keychain-access-groups"]) return nil;
    all[@"application-identifier"] = [@"TROLLTROLL." stringByAppendingString:bid];
    if (!all[@"com.apple.developer.team-identifier"]) all[@"com.apple.developer.team-identifier"] = @"TROLLTROLL";
    all[@"keychain-access-groups"] = @[[@"TROLLTROLL." stringByAppendingString:appBid]];
    return [all writeToFile:plist atomically:YES] ? plist : nil;
}

static int signApp(NSString *app, NSString *exe)
{
    NSString *ldid = @"/var/jb/usr/bin/ldid";
    if (access(ldid.fileSystemRepresentation, X_OK)) {
        say("trollinstall: ldid unavailable (errno %d)\n", errno);
        return 173;
    }
    BOOL hasEncryptedCode = NO;
    unsigned signedCount = 0, patchedCount = 0, entitledCount = 0;
    for (NSString *rel in [fm enumeratorAtPath:app]) {
        @autoreleasepool {
            NSString *path = [app stringByAppendingPathComponent:rel];
            struct stat st;
            if (lstat(path.fileSystemRepresentation, &st) || !S_ISREG(st.st_mode)) continue;
            int fd = open(path.fileSystemRepresentation, O_RDONLY);
            if (fd < 0) {
                say("trollinstall: opening %s failed (errno %d)\n", rel.UTF8String, errno);
                return 1;
            }
            uint32_t magic = 0;
            ssize_t n;
            do { n = read(fd, &magic, sizeof(magic)); } while (n < 0 && errno == EINTR);
            int readError = errno;
            close(fd);
            if (n < 0) {
                say("trollinstall: reading %s failed (errno %d)\n", rel.UTF8String, readError);
                return 1;
            }
            BOOL mainExecutable = [rel isEqualToString:exe];
            if (n != (ssize_t)sizeof(magic) ||
                (magic != MH_MAGIC_64 && magic != MH_MAGIC && magic != FAT_CIGAM && magic != FAT_CIGAM_64)) {
                if (!mainExecutable) continue;
                say("trollinstall: unsupported main executable %s\n", rel.UTF8String);
                return 1;
            }
            enum BinaryState state = inspectBinary(path, magic);
            if (state == BinaryInvalid) {
                say("trollinstall: malformed or unsupported Mach-O %s\n", rel.UTF8String);
                return 1;
            }
            if (state == BinaryEncrypted) {
                say("trollinstall: encrypted %s executable %s\n",
                    mainExecutable ? "main" : "embedded", rel.UTF8String);
                if (mainExecutable) return 180;
                hasEncryptedCode = YES;
                continue;
            }
            if (patchBinary(path, magic, app, mainExecutable)) patchedCount++;
            NSString *entitlements = defaultEntitlements(path, app);
            int signedStatus = 1;
            if (entitlements) {
                signedStatus = run(@[ldid, @"-Cadhoc", [@"-S" stringByAppendingString:entitlements], path], nil, 60);
                if (!signedStatus) entitledCount++;
            }
            if (signedStatus)
                signedStatus = run(@[ldid, @"-Cadhoc", @"-S", @"-M", path], nil, 60);
            if (signedStatus)
                signedStatus = run(@[ldid, @"-Cadhoc", @"-S", path], nil, 60);
            if (signedStatus) {
                say("trollinstall: ldid signing failed for %s (exit %d)\n", rel.UTF8String, signedStatus);
                return 175;
            }
            signedCount++;
            if (chmod(path.fileSystemRepresentation, 0755)) {
                say("trollinstall: chmod %s failed (errno %d)\n", rel.UTF8String, errno);
                return 1;
            }
        }
    }
    say("trollinstall: signed %u Mach-O files (patched %u, given entitlements %u)\n", signedCount, patchedCount, entitledCount);
    return hasEncryptedCode ? 184 : 0;
}
static NSArray<NSString *> *installed(void)
{
    NSMutableArray *apps = [NSMutableArray array];
    for (NSString *uuid in [fm contentsOfDirectoryAtPath:bundles error:nil]) {
        NSString *dir = [bundles stringByAppendingPathComponent:uuid];
        if (![fm fileExistsAtPath:[dir stringByAppendingPathComponent:@"_TrollStore"]]) continue;
        for (NSString *name in [fm contentsOfDirectoryAtPath:dir error:nil])
            if ([name.pathExtension isEqual:@"app"]) [apps addObject:[dir stringByAppendingPathComponent:name]];
    }
    return apps;
}
static NSString *identifier(NSString *app)
{
    return [NSDictionary dictionaryWithContentsOfFile:[app stringByAppendingPathComponent:@"Info.plist"]][@"CFBundleIdentifier"];
}
static BOOL machO(NSString *path)
{
    uint32_t magic = 0;
    int fd = open(path.fileSystemRepresentation, O_RDONLY|O_CLOEXEC);
    if (fd < 0) return NO;
    BOOL ok = read(fd, &magic, sizeof(magic)) == sizeof(magic);
    close(fd);
    return ok && (magic == MH_MAGIC_64 || magic == MH_MAGIC || magic == FAT_CIGAM || magic == FAT_CIGAM_64);
}
static void openUp(NSString *dir, NSString *app, NSString *exe)
{
    chmod(dir.fileSystemRepresentation, 0755);
    chmod(app.fileSystemRepresentation, 0755);
    NSDirectoryEnumerator *walk = [fm enumeratorAtPath:app];
    for (NSString *rel in walk) {
        NSString *path = [app stringByAppendingPathComponent:rel];
        struct stat st;
        if (lstat(path.fileSystemRepresentation, &st)) continue;
        if (S_ISDIR(st.st_mode)) chmod(path.fileSystemRepresentation, 0755);
        else if (S_ISREG(st.st_mode)) chmod(path.fileSystemRepresentation, (st.st_mode & 0111) || machO(path) ? 0755 : 0644);
    }
    NSString *path = [app stringByAppendingPathComponent:exe];
    struct stat after;
    int changed = chmod(path.fileSystemRepresentation, 0755);
    int error = changed ? errno : 0;
    if (stat(path.fileSystemRepresentation, &after)) after.st_mode = 0;
    say("trollinstall: %s: chmod 0755 %s (errno %d), now %o owned by %u:%u, uid %u euid %u\n", exe.UTF8String,
        changed ? "failed" : "done", error, after.st_mode & 07777, after.st_uid, after.st_gid, getuid(), geteuid());
    for (NSString *at = path; at.length > 1; at = at.stringByDeletingLastPathComponent) {
        struct stat st;
        if (stat(at.fileSystemRepresentation, &st)) { say("trollinstall: %s: errno %d\n", at.fileSystemRepresentation, errno); continue; }
        if ((st.st_mode & 05) != 05) say("trollinstall: %s is %o owned by %u:%u\n", at.fileSystemRepresentation, st.st_mode & 07777, st.st_uid, st.st_gid);
    }
}
static int install(NSString *ipa)
{
    char temp[] = "/var/containers/Bundle/trollinstall.XXXXXX";
    [fm createDirectoryAtPath:@"/var/containers/Bundle" withIntermediateDirectories:YES attributes:nil error:nil];
    if (!mkdtemp(temp)) {
        say("trollinstall: mkdtemp %s failed (errno %d)\n", temp, errno);
        return 1;
    }
    NSString *stage = @(temp); int result = 1;
    @try {
        if (!unpack(ipa, stage)) { NSLog(@"trollinstall: invalid or unsafe IPA"); return 1; }
        NSString *payload = [stage stringByAppendingPathComponent:@"Payload"];
        NSMutableArray *apps = [NSMutableArray array];
        for (NSString *name in [fm contentsOfDirectoryAtPath:payload error:nil])
            if ([name.pathExtension isEqual:@"app"]) [apps addObject:[payload stringByAppendingPathComponent:name]];
        if (apps.count != 1) return 1;
        NSString *app = apps[0], *bid = identifier(app);
        NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:[app stringByAppendingPathComponent:@"Info.plist"]];
        NSString *exe = info[@"CFBundleExecutable"];
        if (![bid isKindOfClass:NSString.class] || !bid.length || ![exe isKindOfClass:NSString.class] ||
            !exe.length || ![exe.lastPathComponent isEqual:exe] ||
            ![fm fileExistsAtPath:[app stringByAppendingPathComponent:exe]]) return 176;
        for (NSString *name in [fm contentsOfDirectoryAtPath:@"/Applications" error:nil])
            if ([identifier([@"/Applications" stringByAppendingPathComponent:name]) isEqual:bid]) return 179;
        NSString *old = nil;
        for (NSString *path in installed()) if ([identifier(path) isEqual:bid]) { old = path; break; }
        struct stat appst, exest;
        if (lstat(app.fileSystemRepresentation, &appst) || !S_ISDIR(appst.st_mode) ||
            lstat([app stringByAppendingPathComponent:exe].fileSystemRepresentation, &exest) || !S_ISREG(exest.st_mode)) return 176;
        id proxy = [NSClassFromString(@"LSApplicationProxy") applicationProxyForIdentifier:bid];
        if (!old && [[proxy bundleURL] path]) return 171;
        int signing = signApp(app, exe);
        if (signing && signing != 184) return signing;
        BOOL existed = NO; NSError *error = nil;
        id container = [NSClassFromString(@"MCMAppContainer") containerWithIdentifier:bid createIfNecessary:YES
                                                                          existed:&existed error:&error];
        NSString *dir = old ? old.stringByDeletingLastPathComponent : [[container url] path];
        if ([dir hasPrefix:@"/private/var/"]) dir = [dir substringFromIndex:8];
        if (!dir || !inside(dir, bundles)) { NSLog(@"trollinstall: container: %@", error); return 171; }
        if (!old) for (NSString *name in [fm contentsOfDirectoryAtPath:dir error:nil])
            if ([name.pathExtension isEqual:@"app"]) return 171;
        if (chmod(app.fileSystemRepresentation, 0755)) return 178;
        NSString *dest = [dir stringByAppendingPathComponent:app.lastPathComponent];
        NSString *backup = [stage stringByAppendingPathComponent:@"previous.app"];
        if (old && ![fm moveItemAtPath:old toPath:backup error:&error]) return 178;
        if (![fm moveItemAtPath:app toPath:dest error:&error]) {
            if (old) [fm moveItemAtPath:backup toPath:old error:nil];
            return 178;
        }
        openUp(dir, dest, exe);
        NSString *marker = [dir stringByAppendingPathComponent:@"_TrollStore"];
        int markfd = open(marker.fileSystemRepresentation, O_WRONLY|O_CREAT|O_NOFOLLOW|O_CLOEXEC, 0644);
        BOOL marked = markfd >= 0;
        if (marked) close(markfd);
        else say("trollinstall: could not write %s (errno %d)\n", marker.fileSystemRepresentation, errno);
        if (!marked || cache(dest, NO)) {
            if (marked) cache(dest, YES);
            [fm removeItemAtPath:dest error:nil];
            if (old) { [fm moveItemAtPath:backup toPath:old error:nil]; cache(old, NO); }
            say("trollinstall: %s not installed (181), %s\n", bid.UTF8String, old ? "previous version restored" : "no previous version");
            return 181;
        }
        {
            NSString *main = [dest stringByAppendingPathComponent:exe];
            struct stat st;
            if (stat(main.fileSystemRepresentation, &st) == 0 && (st.st_mode & 0111) != 0111) {
                say("trollinstall: %s is %o after registration, set again\n", exe.UTF8String, st.st_mode & 07777);
                openUp(dir, dest, exe);
            }
            int fd = open(main.fileSystemRepresentation, O_RDONLY|O_CLOEXEC);
            if (fd >= 0) { fsync(fd); close(fd); }
        }
        say("trollinstall: installed %s at %s\n", bid.UTF8String, dest.fileSystemRepresentation);
        result = signing;
    } @finally { [fm removeItemAtPath:stage error:nil]; }
    return result;
}
static const char *installPath(int argc, char **argv)
{
    if (argc < 3) return NULL;
    int index = 2;
    if (index < argc - 1 && strcmp(argv[index], "force") == 0) index++;
    if (index < argc - 1 &&
        (strcmp(argv[index], "custom") == 0 || strcmp(argv[index], "installd") == 0)) index++;
    return index == argc - 1 && argv[index][0] != '\0' ? argv[index] : NULL;
}

static int installLdid(NSString *src, NSString *version)
{
    NSString *appDir = @"/Applications/TrollStore.app";
    NSString *dst = [appDir stringByAppendingPathComponent:@"ldid"];
    NSString *verPath = [appDir stringByAppendingPathComponent:@"ldid.version"];
    if (access("/var/jb/usr/bin/ldid", X_OK) == 0) {
        unlink(dst.fileSystemRepresentation);
        symlink("/var/jb/usr/bin/ldid", dst.fileSystemRepresentation);
    } else if (src.length && [fm fileExistsAtPath:src]) {
        unlink(dst.fileSystemRepresentation);
        if ([fm copyItemAtPath:src toPath:dst error:nil])
            chmod(dst.fileSystemRepresentation, 0755);
    }
    if (version.length) {
        if ([version writeToFile:verPath atomically:YES encoding:NSUTF8StringEncoding error:nil])
            chmod(verPath.fileSystemRepresentation, 0644);
    }
    if (src.length && ![src isEqualToString:@"/var/jb/usr/bin/ldid"] && ![src isEqualToString:dst])
        unlink(src.fileSystemRepresentation);
    say("trollinstall: install-ldid handled\n");
    return 0;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (setgid(0) || setuid(0) || getuid()) return 1;
        umask(022); fm = NSFileManager.defaultManager;
        if (argc < 2) return 1;
        NSString *cmd = @(argv[1]), *arg = argc > 2 ? @(argv[2]) : nil;
        if ([cmd isEqual:@"check-dev-mode"] || [cmd isEqual:@"arm-dev-mode"]) return 0;
        if ([cmd isEqual:@"install-ldid"])
            return installLdid(arg, argc > 3 ? @(argv[3]) : nil);
        dlopen("/System/Library/PrivateFrameworks/MobileContainerManager.framework/MobileContainerManager", RTLD_NOW);
        dlopen("/System/Library/Frameworks/MobileCoreServices.framework/MobileCoreServices", RTLD_NOW);
        int lock = open("/var/run/trollinstall.lock", O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC, 0600);
        if (lock < 0 || flock(lock, LOCK_EX)) return 1;
        if ([cmd isEqual:@"install"]) {
            const char *path = installPath(argc, argv);
            if (!path) { NSLog(@"trollinstall: invalid install arguments"); return 1; }
            return install(@(path));
        }
        if ([cmd isEqual:@"refresh"] || [cmd isEqual:@"refresh-all"]) {
            int ret = 0; for (NSString *path in installed()) ret |= cache(path, NO); return ret;
        }
        if ([cmd isEqual:@"uninstall"] || [cmd isEqual:@"uninstall-path"] || [cmd isEqual:@"modify-registration"]) {
            for (NSString *path in installed()) if ([identifier(path) isEqual:arg] || [path isEqual:arg]) {
                if ([cmd isEqual:@"modify-registration"]) return cache(path, NO);
                if (cache(path, YES)) return 1;
                return [fm removeItemAtPath:path.stringByDeletingLastPathComponent error:nil] ? 0 : 1;
            }
        }
        NSLog(@"trollinstall: unsupported command %@ (persistence helper and self-updates are image-managed)", cmd);
        return 1;
    }
}
