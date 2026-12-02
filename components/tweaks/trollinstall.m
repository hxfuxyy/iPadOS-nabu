#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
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
static int run(NSArray<NSString *> *args, NSString *output)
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
    if (output) {
        posix_spawn_file_actions_addopen(&actions, 1, output.fileSystemRepresentation,
                                        O_WRONLY|O_CREAT|O_TRUNC, 0600);
        if (isUICache)
            posix_spawn_file_actions_adddup2(&actions, 1, 2);
    }
    pid_t pid; int status;
    int err = posix_spawn(&pid, argv[0], &actions, NULL, argv, env);
    posix_spawn_file_actions_destroy(&actions);
    if (err) { NSLog(@"trollinstall: spawn %@: %d", args[0], err); return 127; }
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return 127;
    if (WIFSIGNALED(status)) say("trollinstall: %s ended by signal %d\n", argv[0], WTERMSIG(status));
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}
static int cache(NSString *path, BOOL remove)
{
    NSString *uicache = access("/hakios/bin/uicache", X_OK) == 0 ?
        @"/hakios/bin/uicache" : @"/var/jb/usr/bin/uicache";
    NSString *output = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    int status = run(remove ? @[uicache, @"-u", path] : @[uicache, @"-p", path], output);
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
    // Normalize the existing staging directory before appending paths that do not exist yet.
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
    ok = ok && next == 1; /* ARCHIVE_EOF */
    archive_read_free(a);
    for (NSString *path in links) {
        if (!ok) break;
        ok = [fm createDirectoryAtPath:path.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil]
            && symlink([links[path] fileSystemRepresentation], path.fileSystemRepresentation) == 0;
        if (!ok) NSLog(@"trollinstall: could not materialize an IPA symlink");
    }
    return ok;
}
/* Encrypted App Store executables cannot run after extraction/re-signing. */
static BOOL encryptedSlice(NSData *data, uint64_t offset)
{
    if (offset > data.length || data.length - offset < sizeof(struct mach_header_64)) return YES;
    struct mach_header_64 h; [data getBytes:&h range:NSMakeRange(offset, sizeof(h))];
    if (h.magic != MH_MAGIC_64 || h.sizeofcmds > data.length - offset - sizeof(h)) return YES;
    uint64_t at = offset + sizeof(h), end = at + h.sizeofcmds;
    for (uint32_t i = 0; i < h.ncmds; i++) {
        struct load_command c;
        if (at > end || end - at < sizeof(c)) return YES;
        [data getBytes:&c range:NSMakeRange(at, sizeof(c))];
        if (c.cmdsize < sizeof(c) || c.cmdsize > end - at) return YES;
        if (c.cmd == LC_ENCRYPTION_INFO || c.cmd == LC_ENCRYPTION_INFO_64) {
            uint32_t cryptid;
            if (c.cmdsize < 20) return YES;
            [data getBytes:&cryptid range:NSMakeRange(at + 16, 4)];
            if (cryptid) return YES;
        }
        at += c.cmdsize;
    }
    return NO;
}
static BOOL encryptedBinary(NSString *path)
{
    NSData *data = [NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:nil];
    if (data.length < 8) return YES;
    uint32_t magic, count;
    [data getBytes:&magic length:4];
    if (magic == MH_MAGIC_64) return encryptedSlice(data, 0);
    if (magic != FAT_CIGAM && magic != FAT_CIGAM_64) return YES;
    [data getBytes:&count range:NSMakeRange(4, 4)]; count = __builtin_bswap32(count);
    size_t stride = magic == FAT_CIGAM_64 ? 32 : 20;
    if (count > (data.length - 8) / stride) return YES;
    for (uint32_t i = 0; i < count; i++) {
        uint64_t offset;
        if (magic == FAT_CIGAM_64) {
            [data getBytes:&offset range:NSMakeRange(8 + i * stride + 8, 8)]; offset = __builtin_bswap64(offset);
        } else {
            uint32_t small;
            [data getBytes:&small range:NSMakeRange(8 + i * stride + 8, 4)]; offset = __builtin_bswap32(small);
        }
        if (encryptedSlice(data, offset)) return YES;
    }
    return NO;
}
static BOOL signApp(NSString *app, NSString *stage)
{
    /* ldid -e keeps arbitrary entitlements; -Cadhoc makes launchd see a platform binary.
     * Never apply a fake certificate or contact amfid. Sign every embedded executable too. */
    for (NSString *rel in [fm enumeratorAtPath:app]) {
        NSString *path = [app stringByAppendingPathComponent:rel];
        struct stat st;
        if (lstat(path.fileSystemRepresentation, &st) || !S_ISREG(st.st_mode)) continue;
        int fd = open(path.fileSystemRepresentation, O_RDONLY); uint32_t magic = 0;
        if (fd < 0) return NO;
        ssize_t n = read(fd, &magic, 4); close(fd);
        if (n != 4 || (magic != 0xfeedfacf && magic != 0xcffaedfe && magic != 0xbebafeca && magic != 0xbfbafeca)) continue;
        if (encryptedBinary(path)) { NSLog(@"trollinstall: encrypted or unsupported Mach-O: %@", rel); return NO; }
        NSString *ent = [stage stringByAppendingPathComponent:@"entitlements.plist"];
        int extracted = run(@[@"/var/jb/usr/bin/ldid", @"-e", path], ent);
        NSData *data = [NSData dataWithContentsOfFile:ent];
        if (extracted && data.length) return NO;
        if (run(@[@"/var/jb/usr/bin/ldid", @"-Cadhoc", data.length ? [@"-S" stringByAppendingString:ent] : @"-S", path], nil)) return NO;
        if (chmod(path.fileSystemRepresentation, 0755)) return NO;
    }
    return YES;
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
static int install(NSString *ipa)
{
    char temp[] = "/var/tmp/trollinstall.XXXXXX";
    if (!mkdtemp(temp)) return 1;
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
        if (!signApp(app, stage)) return 175;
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
        say("trollinstall: installed %s at %s\n", bid.UTF8String, dest.fileSystemRepresentation); result = 0;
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

int main(int argc, char **argv)
{
    @autoreleasepool {
        if (setgid(0) || setuid(0) || getuid()) return 1;
        umask(022); fm = NSFileManager.defaultManager;
        dlopen("/System/Library/PrivateFrameworks/MobileContainerManager.framework/MobileContainerManager", RTLD_NOW);
        dlopen("/System/Library/Frameworks/MobileCoreServices.framework/MobileCoreServices", RTLD_NOW);
        int lock = open("/var/run/trollinstall.lock", O_CREAT|O_RDWR|O_NOFOLLOW, 0600);
        if (lock < 0 || flock(lock, LOCK_EX)) return 1;
        if (argc < 2) return 1;
        NSString *cmd = @(argv[1]), *arg = argc > 2 ? @(argv[2]) : nil;
        if ([cmd isEqual:@"install"]) {
            const char *path = installPath(argc, argv);
            if (!path) { NSLog(@"trollinstall: invalid install arguments"); return 1; }
            return install(@(path));
        }
        if ([cmd isEqual:@"check-dev-mode"]) return 0;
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
