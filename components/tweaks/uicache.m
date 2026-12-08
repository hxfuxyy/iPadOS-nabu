#import <Foundation/Foundation.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <libkern/OSByteOrder.h>
#include <mach/mach.h>
#include <mach/thread_status.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void
log_con(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	FILE *con = fopen("/dev/console", "w");
	if (con) {
		fputs(buf, con);
		fclose(con);
	}
}

static void
log_err(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	fputs(buf, stderr);
	FILE *con = fopen("/dev/console", "w");
	if (con) {
		fputs(buf, con);
		fclose(con);
	}
}

static unsigned char gForceBundleType = 0;
static unsigned char (*gOrigBundleType)(id, SEL) = NULL;

static unsigned char
hook_bundleType(id self, SEL _cmd)
{
	unsigned char t = gOrigBundleType ? gOrigBundleType(self, _cmd) : 4;
	if (gForceBundleType != 0 && t == 4) {
		return gForceBundleType;
	}
	return t;
}

static void
install_bundle_type_hook(void)
{
	static BOOL installed = NO;
	if (installed) return;
	installed = YES;
	Class cls = NSClassFromString(@"MIBundle");
	if (!cls) cls = NSClassFromString(@"MIExecutableBundle");
	if (!cls) return;
	Method m = class_getInstanceMethod(cls, sel_registerName("bundleType"));
	if (!m) return;
	gOrigBundleType = (unsigned char (*)(id, SEL))method_getImplementation(m);
	method_setImplementation(m, (IMP)hook_bundleType);
}

static BOOL gForceSecuredSystemContent = NO;
static BOOL (*gOrigIsSecuredSystemContent)(id, SEL) = NULL;

static BOOL
hook_isSecuredSystemContent(id self, SEL _cmd)
{
	if (gForceSecuredSystemContent) {
		return YES;
	}
	return gOrigIsSecuredSystemContent ? gOrigIsSecuredSystemContent(self, _cmd) : NO;
}

static void
install_secured_system_content_hook(void)
{
	static BOOL installed = NO;
	if (installed) return;
	installed = YES;
	Class cls = NSClassFromString(@"FSNode");
	if (!cls) return;
	Method m = class_getInstanceMethod(cls, sel_registerName("isSecuredSystemContent"));
	if (!m) return;
	gOrigIsSecuredSystemContent = (BOOL (*)(id, SEL))method_getImplementation(m);
	method_setImplementation(m, (IMP)hook_isSecuredSystemContent);
}

static id (*gOrigValidateSignature)(id, SEL, id, id, NSError **) = NULL;
static CFStringRef gValidateSignatureOnlyKey = NULL;

static id
hook_validateSignature(id self, SEL _cmd, id url, id options, NSError **err)
{
	NSMutableDictionary *opts = [options isKindOfClass:[NSDictionary class]] ?
	    [(NSDictionary *)options mutableCopy] : [NSMutableDictionary dictionary];
	opts[(__bridge NSString *)gValidateSignatureOnlyKey] = @YES;
	return gOrigValidateSignature(self, _cmd, url, opts, err);
}

static void
install_signature_only_hook(void)
{
	void *mis = dlopen("/usr/lib/libmis.dylib", RTLD_NOW);
	CFStringRef *key = mis ? (CFStringRef *)dlsym(mis, "kMISValidationOptionValidateSignatureOnly") : NULL;
	Class cls = NSClassFromString(@"MICodeSigningVerifier");
	Method m = cls ? class_getClassMethod(cls,
	    sel_registerName("_validateSignatureAndCopyInfoForURL:withOptions:error:")) : NULL;
	if (!key || !*key || !m) {
		log_con("uicache: full code signature validation (no MICodeSigningVerifier hook)\n");
		return;
	}
	gValidateSignatureOnlyKey = *key;
	gOrigValidateSignature = (id (*)(id, SEL, id, id, NSError **))method_getImplementation(m);
	method_setImplementation(m, (IMP)hook_validateSignature);
}

static void
load_frameworks(void)
{
	dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_NOW);
	dlopen("/System/Library/PrivateFrameworks/InstalledContentLibrary.framework/InstalledContentLibrary", RTLD_NOW);
	install_bundle_type_hook();
	install_secured_system_content_hook();
	install_signature_only_hook();
}

static id
default_workspace(void)
{
	Class cls = NSClassFromString(@"LSApplicationWorkspace");
	if (!cls) return nil;
	return ((id (*)(Class, SEL))objc_msgSend)(cls, sel_registerName("defaultWorkspace"));
}

static id
make_request_context(void)
{
	Class cls = NSClassFromString(@"LSOperationRequestContext");
	if (!cls) return nil;
	id ctx = [[cls alloc] init];
	SEL setUID = sel_registerName("setTargetUserID:");
	if ([ctx respondsToSelector:setUID]) {
		((void (*)(id, SEL, id))objc_msgSend)(ctx, setUID, @(501));
	}
	return ctx;
}

static void
log_symbol(const char *label, unsigned index, uint64_t pc)
{
	Dl_info info = { 0 };
	if (!dladdr((const void *)(uintptr_t)pc, &info)) {
		log_con("uicache: %s #%u 0x%llx\n", label, index, (unsigned long long)pc);
	} else if (info.dli_sname) {
		log_con("uicache: %s #%u %s+0x%llx\n", label, index, info.dli_sname,
		    (unsigned long long)(pc - (uint64_t)(uintptr_t)info.dli_saddr));
	} else {
		const char *image = info.dli_fname ? (strrchr(info.dli_fname, '/') ?: info.dli_fname) : "?";
		log_con("uicache: %s #%u %s+0x%llx\n", label, index, image,
		    (unsigned long long)(pc - (uint64_t)(uintptr_t)info.dli_fbase));
	}
}

static void
log_stuck_thread(const char *label, thread_t thread)
{
	if (thread == MACH_PORT_NULL || thread_suspend(thread) != KERN_SUCCESS) return;
	const uint64_t mask = 0x0000000fffffffffULL;
	uint64_t pcs[40];
	unsigned depth = 0;
	arm_thread_state64_t state;
	mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
	if (thread_get_state(thread, ARM_THREAD_STATE64, (thread_state_t)&state, &count) == KERN_SUCCESS) {
		pcs[depth++] = arm_thread_state64_get_pc(state) & mask;
		pcs[depth++] = arm_thread_state64_get_lr(state) & mask;
		uint64_t fp = arm_thread_state64_get_fp(state);
		while (depth < sizeof(pcs) / sizeof(pcs[0]) && fp && !(fp & 7)) {
			uint64_t frame[2];
			vm_size_t got = 0;
			if (vm_read_overwrite(mach_task_self(), (vm_address_t)fp, sizeof(frame),
			    (vm_address_t)frame, &got) != KERN_SUCCESS || got != sizeof(frame) || !frame[1]) break;
			pcs[depth++] = frame[1] & mask;
			if (frame[0] <= fp) break;
			fp = frame[0];
		}
	}
	thread_resume(thread);
	for (unsigned i = 0; i < depth; i++) log_symbol(label, i, pcs[i]);
}

static id
run_with_timeout(int64_t timeoutSec, const char *label, NSError **outErr, id (^work)(NSError **err))
{
	dispatch_semaphore_t done = dispatch_semaphore_create(0);
	__block id res = nil;
	__block NSError *localErr = nil;
	__block thread_t worker = MACH_PORT_NULL;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		worker = pthread_mach_thread_np(pthread_self());
		NSError *e = nil;
		@try {
			res = work(&e);
		} @catch (NSException *ex) {
			e = [NSError errorWithDomain:@"uicache" code:1 userInfo:@{
				NSLocalizedDescriptionKey: ex.reason ?: ex.name ?: @"exception"
			}];
		}
		localErr = e;
		dispatch_semaphore_signal(done);
	});
	if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, timeoutSec * NSEC_PER_SEC)) != 0) {
		log_con("uicache: %s timed out after %llds\n", label, (long long)timeoutSec);
		log_stuck_thread(label, worker);
		if (outErr) {
			*outErr = [NSError errorWithDomain:@"uicache" code:ETIMEDOUT userInfo:@{
				NSLocalizedDescriptionKey: [NSString stringWithFormat:@"%s timed out", label]
			}];
		}
		return nil;
	}
	if (outErr) *outErr = localErr;
	return res;
}

static NSSet<NSString *> *
primary_personas(void)
{
	Class umCls = NSClassFromString(@"MIUserManagement");
	if (!umCls) return nil;
	SEL sharedSel = sel_registerName("sharedInstance");
	if (![umCls respondsToSelector:sharedSel]) return nil;

	return run_with_timeout(5, "primary_personas", NULL, ^id(NSError **err) {
		id um = ((id (*)(Class, SEL))objc_msgSend)(umCls, sharedSel);
		if (!um) return nil;

		NSString *p = nil;
		SEL priErrSel = sel_registerName("primaryPersonaUniqueStringWithError:");
		SEL priSel = sel_registerName("primaryPersonaUniqueString");
		if ([um respondsToSelector:priErrSel]) {
			p = ((id (*)(id, SEL, NSError **))objc_msgSend)(um, priErrSel, err);
		} else if ([um respondsToSelector:priSel]) {
			p = ((id (*)(id, SEL))objc_msgSend)(um, priSel);
		}
		if (!p) {
			if (err) *err = nil;
			SEL sysErrSel = sel_registerName("systemPersonaUniqueStringWithError:");
			SEL sysSel = sel_registerName("systemPersonaUniqueString");
			if ([um respondsToSelector:sysErrSel]) {
				p = ((id (*)(id, SEL, NSError **))objc_msgSend)(um, sysErrSel, err);
			} else if ([um respondsToSelector:sysSel]) {
				p = ((id (*)(id, SEL))objc_msgSend)(um, sysSel);
			}
		}
		if (p && [p isKindOfClass:[NSString class]] && p.length > 0) {
			return [NSSet setWithObject:p];
		}
		return nil;
	});
}

static NSString *
bundle_id_at(NSString *path)
{
	NSString *plistPath = [path stringByAppendingPathComponent:@"Info.plist"];
	NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:plistPath];
	id bid = info[@"CFBundleIdentifier"];
	return [bid isKindOfClass:[NSString class]] ? (NSString *)bid : nil;
}

static NSString *const jb_apps_dir = @"/var/jb/Applications";

static BOOL
is_jb_app(NSString *path)
{
	return [path.pathExtension isEqualToString:@"app"] &&
	    [path.stringByDeletingLastPathComponent isEqualToString:
	    jb_apps_dir.stringByResolvingSymlinksInPath];
}

static NSString *
main_executable_at(NSString *path)
{
	NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:
	    [path stringByAppendingPathComponent:@"Info.plist"]];
	NSString *name = info[@"CFBundleExecutable"];
	if (![name isKindOfClass:[NSString class]] || !name.length ||
	    [name containsString:@"/"] || [name isEqualToString:@"."] ||
	    [name isEqualToString:@".."]) return nil;
	return [path stringByAppendingPathComponent:name];
}

static int
executable_mode(NSString *path)
{
	struct stat st;
	if (!path || lstat(path.fileSystemRepresentation, &st) || !S_ISREG(st.st_mode)) return -1;
	return st.st_mode & 07777;
}

static NSString *
mode_description(int mode)
{
	return mode < 0 ? @"missing" : [NSString stringWithFormat:@"%04o", (unsigned)mode];
}

static BOOL
is_thin_macho(uint32_t magic)
{
	return magic == MH_MAGIC || magic == MH_CIGAM ||
	    magic == MH_MAGIC_64 || magic == MH_CIGAM_64;
}

static int
is_macho(int fd)
{
	uint32_t magic;
	ssize_t size = pread(fd, &magic, sizeof(magic), 0);
	if (size != sizeof(magic)) return size < 0 ? -1 : 0;
	if (is_thin_macho(magic)) return 1;

	BOOL swapped = magic == FAT_CIGAM || magic == FAT_CIGAM_64;
	BOOL wide = magic == FAT_MAGIC_64 || magic == FAT_CIGAM_64;
	if (!swapped && magic != FAT_MAGIC && magic != FAT_MAGIC_64) return 0;

	uint64_t offset;
	if (wide) {
		struct fat_arch_64 arch;
		size = pread(fd, &arch, sizeof(arch), sizeof(struct fat_header));
		if (size != sizeof(arch)) return size < 0 ? -1 : 0;
		offset = swapped ? OSSwapInt64(arch.offset) : arch.offset;
	} else {
		struct fat_arch arch;
		size = pread(fd, &arch, sizeof(arch), sizeof(struct fat_header));
		if (size != sizeof(arch)) return size < 0 ? -1 : 0;
		offset = swapped ? OSSwapInt32(arch.offset) : arch.offset;
	}
	if (offset < sizeof(struct fat_header) || offset > INT64_MAX) return 0;
	size = pread(fd, &magic, sizeof(magic), (off_t)offset);
	if (size != sizeof(magic)) return size < 0 ? -1 : 0;
	return is_thin_macho(magic);
}

static BOOL
repair_macho_mode(int parent, const char *name, NSString *path, unsigned *repaired)
{
	int fd = openat(parent, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) return NO;

	struct stat st;
	BOOL ok = fstat(fd, &st) == 0;
	if (ok && S_ISREG(st.st_mode) && (st.st_mode & 0111) != 0111) {
		int macho = is_macho(fd);
		ok = macho >= 0;
		if (macho > 0) {
			mode_t old = st.st_mode & 07777;
			if (st.st_nlink != 1 || (old & (S_ISUID | S_ISGID))) {
				errno = st.st_nlink != 1 ? EMLINK : EPERM;
				ok = NO;
			} else {
				ok = fchmod(fd, old | 0111) == 0 && fsync(fd) == 0 && fstat(fd, &st) == 0;
				if (ok && (st.st_mode & 0111) != 0111) {
					errno = EIO;
					ok = NO;
				}
			}
			if (ok) {
				++*repaired;
				log_con("uicache: restored execute bits %04o -> %04o for %s\n",
				    old, st.st_mode & 07777, path.fileSystemRepresentation);
			}
		}
	}
	int saved = errno;
	close(fd);
	errno = saved;
	return ok;
}

static BOOL
repair_macho_tree(int parent, const char *name, NSString *path, unsigned *repaired)
{
	int fd = openat(parent, name, O_RDONLY | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC);
	DIR *dir = fd < 0 ? NULL : fdopendir(fd);
	if (!dir) {
		int saved = errno;
		if (fd >= 0) close(fd);
		log_err("uicache: cannot scan %s (%s)\n", path.fileSystemRepresentation, strerror(saved));
		return NO;
	}

	BOOL ok = YES;
	for (;;) {
		errno = 0;
		struct dirent *entry = readdir(dir);
		if (!entry) {
			if (errno) {
				log_err("uicache: cannot read %s (%s)\n", path.fileSystemRepresentation, strerror(errno));
				ok = NO;
			}
			break;
		}
		const char *child = entry->d_name;
		if (!strcmp(child, ".") || !strcmp(child, "..")) continue;

		struct stat st;
		int status = fstatat(fd, child, &st, AT_SYMLINK_NOFOLLOW);
		int saved = errno;
		if (status == 0 && !S_ISDIR(st.st_mode) &&
		    (!S_ISREG(st.st_mode) || (st.st_mode & 0111) == 0111)) continue;
		NSString *component = [[NSFileManager defaultManager]
		    stringWithFileSystemRepresentation:child length:entry->d_namlen];
		NSString *childPath = [path stringByAppendingPathComponent:component];
		if (status == 0 && S_ISDIR(st.st_mode)) {
			if (!repair_macho_tree(fd, child, childPath, repaired)) ok = NO;
		} else if (status != 0 || !repair_macho_mode(fd, child, childPath, repaired)) {
			log_err("uicache: cannot verify execute bits for %s (%s)\n",
			    childPath.fileSystemRepresentation, strerror(status != 0 ? saved : errno));
			ok = NO;
		}
	}
	closedir(dir);
	return ok;
}

static BOOL
is_containerized_path(NSString *path)
{
	NSString *resolved = [path stringByStandardizingPath];
	return [resolved hasPrefix:@"/private/var/containers/Bundle/Application/"] ||
	    [resolved hasPrefix:@"/var/containers/Bundle/Application/"];
}

static NSArray *
normalize_records(id raw, NSString *bid)
{
	NSMutableArray *all = [NSMutableArray array];
	if ([raw isKindOfClass:[NSArray class]]) {
		[all addObjectsFromArray:(NSArray *)raw];
	} else if ([raw isKindOfClass:[NSSet class]]) {
		[all addObjectsFromArray:[(NSSet *)raw allObjects]];
	} else if ([raw isKindOfClass:[NSDictionary class]]) {
		[all addObjectsFromArray:[(NSDictionary *)raw allValues]];
	} else if (raw != nil) {
		[all addObject:raw];
	}
	if (all.count <= 1) return all;

	NSUInteger appIdx = NSNotFound;
	SEL bidSel = sel_registerName("bundleIdentifier");
	for (NSUInteger i = 0; i < all.count; i++) {
		id rec = all[i];
		if (bid && [rec respondsToSelector:bidSel]) {
			NSString *rbid = ((id (*)(id, SEL))objc_msgSend)(rec, bidSel);
			if ([rbid isEqualToString:bid]) {
				appIdx = i;
				break;
			}
		}
	}
	if (appIdx != NSNotFound && appIdx != 0) {
		id mainRec = all[appIdx];
		[all removeObjectAtIndex:appIdx];
		[all insertObject:mainRec atIndex:0];
	}
	return all;
}

static NSArray *
gather_records(NSString *path, BOOL containerized, NSSet<NSString *> *personas, NSError **outErr)
{
	Class gathererCls = NSClassFromString(@"MILaunchServicesDatabaseGatherer");
	if (!gathererCls) {
		log_err("uicache: MILaunchServicesDatabaseGatherer class not found\n");
		return nil;
	}
	SEL fetchPluralSel = sel_registerName("fetchInfoForBundle:forPersonas:inContainer:withError:");
	SEL fetchSingleSel = sel_registerName("fetchInfoForBundle:forPersona:inContainer:withError:");
	BOOL usePlural = [gathererCls respondsToSelector:fetchPluralSel];
	SEL fetchSel = usePlural ? fetchPluralSel : fetchSingleSel;
	SEL entrySel = sel_registerName("entryForBundle:inContainer:forPersonas:withError:");
	BOOL hasFetch = [gathererCls respondsToSelector:fetchSel];
	BOOL hasEntry = [gathererCls respondsToSelector:entrySel];
	if (!hasFetch && !hasEntry) {
		log_err("uicache: MILaunchServicesDatabaseGatherer missing gather selectors\n");
		return nil;
	}
	id personaArg = usePlural ? (id)personas : (id)[personas anyObject];

	NSString *bid = bundle_id_at(path);
	id bundle = nil;
	id container = nil;
	NSError *err = nil;

	if (containerized) {
		Class ctrCls = NSClassFromString(@"MIBundleContainer");
		SEL ctrSel = sel_registerName("appBundleContainerForIdentifier:inDomain:withError:");
		if (bid && ctrCls && [ctrCls respondsToSelector:ctrSel]) {
			log_con("uicache: step container %s\n", bid.UTF8String);
			container = run_with_timeout(5, "container lookup", &err, ^id(NSError **e) {
				return ((id (*)(Class, SEL, id, NSUInteger, NSError **))objc_msgSend)(
				    ctrCls, ctrSel, bid, 2, e);
			});
			if (container) {
				bundle = ((id (*)(id, SEL))objc_msgSend)(container, sel_registerName("bundle"));
			}
		}
	}
	if (!bundle) {
		Class bndCls = NSClassFromString(@"MIExecutableBundle");
		if (!bndCls) {
			log_err("uicache: MIExecutableBundle class not found\n");
			return nil;
		}
		NSURL *url = [NSURL fileURLWithPath:path isDirectory:YES];
		err = nil;
		typedef id (*alloc_fn)(Class, SEL) __attribute__((ns_returns_retained));
		typedef id (*init_url_fn)(__attribute__((ns_consumed)) id, SEL, id, NSError * __autoreleasing *) __attribute__((ns_returns_retained));
		id rawAlloc = ((alloc_fn)objc_msgSend)(bndCls, sel_registerName("alloc"));
		bundle = ((init_url_fn)objc_msgSend)(rawAlloc, sel_registerName("initWithBundleURL:error:"), url, &err);
	}
	if (!bundle) {
		if (outErr) *outErr = err;
		return nil;
	}
	id raw = nil;
	if (containerized) {
		if (hasFetch) {
			log_con("uicache: step gather-full %s\n", bid ? bid.UTF8String : path.UTF8String);
			err = nil;
			raw = run_with_timeout(10, "fetchInfoForBundle", &err, ^id(NSError **e) {
				return ((id (*)(Class, SEL, id, id, id, NSError **))objc_msgSend)(
				    gathererCls, fetchSel, bundle, personaArg, container, e);
			});
		}
		BOOL fetchTimedOut = err && [err.domain isEqualToString:@"uicache"] && err.code == ETIMEDOUT;
		if (!raw && hasEntry && !fetchTimedOut) {
			log_con("uicache: step gather-app %s (%s)\n",
			    bid ? bid.UTF8String : path.UTF8String,
			    err ? err.localizedDescription.UTF8String : "fallback");
			NSError *err2 = nil;
			raw = run_with_timeout(10, "entryForBundle", &err2, ^id(NSError **e) {
				return ((id (*)(Class, SEL, id, id, id, NSError **))objc_msgSend)(
				    gathererCls, entrySel, bundle, container, personas, e);
			});
			if (raw) err = nil;
			else if (err2) err = err2;
		}
	} else {
		static const unsigned char types[3] = { 3, 8, 2 };
		for (int ti = 0; ti < 3 && !raw; ti++) {
			err = nil;
			unsigned char forceType = types[ti];
			if (hasFetch) {
				raw = run_with_timeout(10, "fetchInfoForBundle", &err, ^id(NSError **e) {
					gForceBundleType = forceType;
					id r = ((id (*)(Class, SEL, id, id, id, NSError **))objc_msgSend)(
					    gathererCls, fetchSel, bundle, personaArg, container, e);
					gForceBundleType = 0;
					return r;
				});
			}
			if (!raw && err && [err.domain isEqualToString:@"uicache"] && err.code == ETIMEDOUT) {
				break;
			}
			if (!raw && !hasFetch) {
				log_con("uicache: step gather-app %s (entry)\n", bid ? bid.UTF8String : path.UTF8String);
				NSError *err2 = nil;
				raw = run_with_timeout(10, "entryForBundle", &err2, ^id(NSError **e) {
					gForceBundleType = forceType;
					id r = ((id (*)(Class, SEL, id, id, id, NSError **))objc_msgSend)(
					    gathererCls, entrySel, bundle, container, personas, e);
					gForceBundleType = 0;
					return r;
				});
				if (raw) err = nil;
				else if (err2) err = err2;
			}
		}
	}
	if (!raw && outErr) *outErr = err;
	if (!raw) return nil;
	return normalize_records(raw, bid);
}

static BOOL
fulfill_registration(id promise, NSError **err)
{
	SEL fulfill = sel_registerName("fulfillReturningError:");
	if (![promise respondsToSelector:fulfill]) return NO;
	dispatch_semaphore_t done = dispatch_semaphore_create(0);
	__block id res = nil;
	__block NSError *localErr = nil;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		NSError *e = nil;
		@try {
			res = ((id (*)(id, SEL, NSError **))objc_msgSend)(promise, fulfill, &e);
		} @catch (NSException *ex) {
			e = [NSError errorWithDomain:@"uicache" code:1 userInfo:@{
				NSLocalizedDescriptionKey: ex.reason ?: ex.name ?: @"exception"
			}];
		}
		localErr = e;
		dispatch_semaphore_signal(done);
	});
	if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 15LL * NSEC_PER_SEC)) != 0) {
		if (err) {
			*err = [NSError errorWithDomain:@"uicache" code:ETIMEDOUT userInfo:@{
				NSLocalizedDescriptionKey: @"lsd registration timed out"
			}];
		}
		return NO;
	}
	if (err) *err = localErr;
	return res != nil;
}

static NSNumber *
app_state_flag(id proxy, SEL selector)
{
	if ([proxy respondsToSelector:selector]) {
		return @(((BOOL (*)(id, SEL))objc_msgSend)(proxy, selector));
	}
	SEL appState = sel_registerName("appState");
	id state = [proxy respondsToSelector:appState] ? ((id (*)(id, SEL))objc_msgSend)(proxy, appState) : nil;
	return [state respondsToSelector:selector] ? @(((BOOL (*)(id, SEL))objc_msgSend)(state, selector)) : nil;
}

static void
log_icon_record(id proxy, NSString *bid)
{
	SEL recordSel = sel_registerName("correspondingApplicationRecord");
	id record = [proxy respondsToSelector:recordSel] ?
	    ((id (*)(id, SEL))objc_msgSend)(proxy, recordSel) : nil;
	if (!record) {
		log_con("uicache: LSApplicationRecord %s unavailable\n", bid.UTF8String);
		return;
	}

	log_con("uicache: LSApplicationRecord %s bundle=%s\n", bid.UTF8String,
	    [[proxy valueForKey:@"bundleURL"] description].UTF8String ?: "unknown");
	for (NSString *key in @[@"applicationState", @"compatibilityState", @"isLaunchProhibited",
	    @"isLaunchDisabled", @"deviceFamilies", @"requiredDeviceCapabilities", @"minimumSystemVersion",
	    @"appTags", @"iconDictionary"]) {
		id value = [record respondsToSelector:NSSelectorFromString(key)] ? [record valueForKey:key] : nil;
		NSString *description = [[value description] stringByReplacingOccurrencesOfString:@"\n" withString:@" "];
		log_con("uicache: LSApplicationRecord %s %s=%s\n", bid.UTF8String,
		    key.UTF8String, description.UTF8String ?: "unknown");
	}
}

static id
registered_app_proxy(NSString *bid, NSString *path, BOOL logState)
{
	Class proxyClass = NSClassFromString(@"LSApplicationProxy");
	SEL lookup = sel_registerName("applicationProxyForIdentifier:placeholder:");
	if (![proxyClass respondsToSelector:lookup]) return nil;
	id proxy = ((id (*)(Class, SEL, id, BOOL))objc_msgSend)(proxyClass, lookup, bid, NO);
	if (!proxy) proxy = ((id (*)(Class, SEL, id, BOOL))objc_msgSend)(proxyClass, lookup, bid, YES);
	NSURL *url = ((id (*)(id, SEL))objc_msgSend)(proxy, sel_registerName("bundleURL"));
	NSString *executable = ((id (*)(id, SEL))objc_msgSend)(proxy, sel_registerName("canonicalExecutablePath"));
	NSNumber *installed = app_state_flag(proxy, sel_registerName("isInstalled"));
	NSNumber *placeholder = app_state_flag(proxy, sel_registerName("isPlaceholder"));
	if (logState) {
		SEL tagsSel = sel_registerName("appTags");
		id tags = [proxy respondsToSelector:tagsSel] ?
		    ((id (*)(id, SEL))objc_msgSend)(proxy, tagsSel) : nil;
		NSString *tagText = [[tags description] stringByReplacingOccurrencesOfString:@"\n" withString:@" "];
		log_con("uicache: LaunchServices %s installed=%s placeholder=%s bundle=%s executable=%s appTags=%s\n",
		    bid.UTF8String, installed.stringValue.UTF8String ?: "unknown",
		    placeholder.stringValue.UTF8String ?: "unknown", url.path.UTF8String ?: "none",
		    executable.UTF8String ?: "none", tagText.UTF8String ?: "none");
		if ([bid isEqualToString:@"ws.hbang.Terminal"]) {
			@try {
				NSString *sileo = @"org.coolstar.SileoStore";
				log_icon_record(proxy, bid);
				log_icon_record(((id (*)(Class, SEL, id, BOOL))objc_msgSend)(
				    proxyClass, lookup, sileo, NO), sileo);
			} @catch (NSException *ex) {
				log_con("uicache: LSApplicationRecord diagnostics failed: %s\n", ex.reason.UTF8String);
			}
		}
	}

	struct stat requested, registered;
	if ((installed && !installed.boolValue) || placeholder.boolValue) {
		if (logState) log_err("uicache: %s has no installed non-placeholder record\n", bid.UTF8String);
		return nil;
	}
	if (!url.isFileURL || (logState && !executable.length) ||
	    stat(path.fileSystemRepresentation, &requested) ||
	    stat(url.fileSystemRepresentation, &registered) ||
	    requested.st_dev != registered.st_dev || requested.st_ino != registered.st_ino) {
		if (logState) log_err("uicache: LaunchServices has no matching app with an executable for %s\n",
		    path.fileSystemRepresentation);
		return nil;
	}
	return proxy;
}

static void
invalidate_app_icon(id ws, NSString *bid)
{
	SEL invalidate = sel_registerName("invalidateIconCache:");
	if (![ws respondsToSelector:invalidate] ||
	    !((BOOL (*)(id, SEL, id))objc_msgSend)(ws, invalidate, bid)) {
		log_err("uicache: icon cache invalidation failed for %s\n", bid.UTF8String);
	}
}

static void
notify_springboard(void)
{
	uint32_t status = notify_post("com.hakios.uicache.rootless-apps-changed");
	if (status != NOTIFY_STATUS_OK) {
		log_err("uicache: SpringBoard notification failed (%u)\n", status);
	}
}

static BOOL
repair_jb_app(NSString *path, NSString *mainExecutable, int *finalMode, unsigned *repaired)
{
	NSString *root = path.stringByDeletingLastPathComponent;
	int parent = open(root.fileSystemRepresentation, O_RDONLY | O_NOFOLLOW | O_DIRECTORY | O_CLOEXEC);
	BOOL ok = NO;
	if (parent >= 0) {
		ok = repair_macho_tree(parent, path.lastPathComponent.fileSystemRepresentation, path, repaired);
		close(parent);
	} else {
		log_err("uicache: cannot open %s (%s)\n", root.fileSystemRepresentation, strerror(errno));
	}
	*finalMode = executable_mode(mainExecutable);
	if (*finalMode < 0 || (*finalMode & 0111) != 0111) {
		log_err("uicache: main executable is missing or lacks execute bits in %s\n",
		    path.fileSystemRepresentation);
		return NO;
	}
	return ok;
}

static BOOL
repair_registered_jb_apps(void)
{
	NSError *err = nil;
	NSArray<NSString *> *entries = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:jb_apps_dir error:&err];
	if (!entries) {
		log_err("uicache: cannot list %s (%s)\n", jb_apps_dir.fileSystemRepresentation,
		    err.localizedDescription.UTF8String ?: "unknown error");
		return NO;
	}
	id ws = default_workspace();
	BOOL ok = YES;
	BOOL ready = NO;
	for (NSString *name in entries) {
		if (![name hasSuffix:@".app"]) continue;
		NSString *path = [[jb_apps_dir stringByAppendingPathComponent:name] stringByResolvingSymlinksInPath];
		if (!is_jb_app(path)) continue;
		NSString *bid = bundle_id_at(path);
		if (!bid.length || !registered_app_proxy(bid, path, NO)) continue;

		int finalMode;
		unsigned repaired = 0;
		if (!repair_jb_app(path, main_executable_at(path), &finalMode, &repaired)) {
			ok = NO;
		} else {
			if (repaired) invalidate_app_icon(ws, bid);
			ready = YES;
		}
	}
	if (ready) notify_springboard();
	return ok;
}

static BOOL
register_path(NSString *path)
{
	NSString *resolved = [path stringByResolvingSymlinksInPath];
	BOOL isDir = NO;
	if (![[NSFileManager defaultManager] fileExistsAtPath:resolved isDirectory:&isDir] || !isDir) {
		log_err("Error: Unable to register %s (not a directory)\n", path.UTF8String);
		return NO;
	}

	NSString *bid = bundle_id_at(resolved);
	if (!bid.length) {
		log_err("Error: Unable to register %s (missing bundle identifier)\n", path.UTF8String);
		return NO;
	}
	BOOL containerized = is_containerized_path(resolved);
	BOOL jbApp = is_jb_app(resolved);
	NSString *mainExecutable = jbApp ? main_executable_at(resolved) : nil;
	int beforeMode = executable_mode(mainExecutable);
	log_con("uicache: step personas %s\n", bid.UTF8String);
	NSSet<NSString *> *personas = primary_personas();
	NSArray<NSString *> *persArray = personas ? [personas allObjects] : @[];
	log_con("uicache: step gather %s (personas=%lu containerized=%d)\n",
	    bid.UTF8String, (unsigned long)persArray.count, containerized);
	NSError *err = nil;
	NSArray *records = gather_records(resolved, containerized, personas, &err);
	if (!records || records.count == 0) {
		log_err("Error: Unable to register %s (gather failed: %s)\n",
		    path.UTF8String, err ? err.description.UTF8String : "nil");
		return NO;
	}

	log_con("uicache: step register %s (%lu records)\n",
	    bid.UTF8String, (unsigned long)records.count);
	id ws = default_workspace();
	id ctx = make_request_context();
	NSUUID *opUUID = [NSUUID UUID];
	id appRecord = records[0];
	NSArray *extRecords = records.count > 1 ?
	    [records subarrayWithRange:NSMakeRange(1, records.count - 1)] : @[];

	SEL ctrRegSel = sel_registerName(
	    "registerContainerizedApplicationWithInstallationRecord:extensionInstallationRecords:"
	    "personaUniqueStrings:operationUUID:requestContext:saveObserver:registrationError:");
	SEL biRegSel = sel_registerName(
	    "registerBuiltinApplicationWithInstallationRecord:extensionInstallationRecords:"
	    "personaUniqueStrings:operationUUID:requestContext:saveObserver:registrationError:");

	BOOL ok = NO;
	err = nil;
	if (containerized && [ws respondsToSelector:ctrRegSel]) {
		log_con("uicache: registering %s (%lu extensions)\n",
		    bid.UTF8String, (unsigned long)extRecords.count);
		@try {
			id promise = ((id (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
			    ws, ctrRegSel, appRecord, extRecords, persArray, opUUID, ctx, nil, &err);
			ok = fulfill_registration(promise, &err);
		} @catch (NSException *ex) {
			log_err("uicache: ctrReg threw %s: %s\n",
			    ex.name.UTF8String, ex.reason ? ex.reason.UTF8String : "");
			ok = NO;
		}
		if (!ok && extRecords.count > 0) {
			log_con("uicache: %s failed with %lu extensions (%s), retrying app-only\n",
			    bid.UTF8String, (unsigned long)extRecords.count,
			    err ? err.description.UTF8String : "timeout");
			NSError *err2 = nil;
			@try {
				id promise = ((id (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
				    ws, ctrRegSel, appRecord, @[], persArray, [NSUUID UUID], ctx, nil, &err2);
				ok = fulfill_registration(promise, &err2);
			} @catch (NSException *ex) {
				log_err("uicache: ctrReg app-only threw %s: %s\n",
				    ex.name.UTF8String, ex.reason ? ex.reason.UTF8String : "");
				ok = NO;
			}
			if (ok) err = nil;
			else if (err2) err = err2;
		}
	} else if ([ws respondsToSelector:biRegSel]) {
		SEL setAppType = sel_registerName("setApplicationType:");
		if ([appRecord respondsToSelector:setAppType]) {
			((void (*)(id, SEL, NSUInteger))objc_msgSend)(appRecord, setAppType, 1);
		}
		gForceSecuredSystemContent = YES;
		@try {
			ok = ((BOOL (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
			    ws, biRegSel, appRecord, extRecords, persArray, opUUID, ctx, nil, &err);
		} @catch (NSException *ex) {
			log_err("uicache: biReg threw %s: %s\n",
			    ex.name.UTF8String, ex.reason ? ex.reason.UTF8String : "");
			ok = NO;
		} @finally {
			gForceSecuredSystemContent = NO;
		}
		if (!ok && [ws respondsToSelector:ctrRegSel]) {
			if ([appRecord respondsToSelector:setAppType]) {
				((void (*)(id, SEL, NSUInteger))objc_msgSend)(appRecord, setAppType, 4);
			}
			NSError *err2 = nil;
			@try {
				id promise = ((id (*)(id, SEL, id, id, id, id, id, id, NSError **))objc_msgSend)(
				    ws, ctrRegSel, appRecord, extRecords, persArray, [NSUUID UUID], ctx, nil, &err2);
				ok = fulfill_registration(promise, &err2);
			} @catch (NSException *ex) {
				log_err("uicache: ctrFallback threw %s: %s\n",
				    ex.name.UTF8String, ex.reason ? ex.reason.UTF8String : "");
				ok = NO;
			}
			if (ok) {
				err = nil;
			} else if (err2) {
				log_con("uicache: record=%s err2=%s\n",
				    [appRecord description].UTF8String, err2.description.UTF8String);
			}
		}
	}

	if (!ok) {
		log_err("Error: Unable to register %s (%s)\n",
		    path.UTF8String, err ? err.description.UTF8String : "unknown error");
		return NO;
	}

	BOOL modesOK = YES;
	if (jbApp) {
		int registeredMode = executable_mode(mainExecutable);
		unsigned repaired = 0;
		int finalMode;
		modesOK = repair_jb_app(resolved, mainExecutable, &finalMode, &repaired);
		log_con("uicache: %s main executable mode before=%s registered=%s final=%s\n",
		    bid.UTF8String, mode_description(beforeMode).UTF8String,
		    mode_description(registeredMode).UTF8String, mode_description(finalMode).UTF8String);
	}
	if (!containerized) {
		if (!registered_app_proxy(bid, resolved, YES) || !modesOK) return NO;
		invalidate_app_icon(ws, bid);
		notify_springboard();
	} else {
		invalidate_app_icon(ws, bid);
		notify_springboard();
	}
	log_con("uicache: registered %s\n", path.UTF8String);
	return YES;
}

static BOOL
unregister_path(NSString *path)
{
	NSString *resolved = [path stringByResolvingSymlinksInPath];
	BOOL containerized = is_containerized_path(resolved);
	id ws = default_workspace();
	id ctx = make_request_context();
	NSUUID *opUUID = [NSUUID UUID];
	NSError *err = nil;
	BOOL ok = NO;

	SEL ctrUnregSel = sel_registerName(
	    "unregisterContainerizedApplicationWithBundleIdentifier:operationUUID:"
	    "unregistrationOperation:precondition:requestContext:saveObserver:unregistrationError:");
	SEL biUnregSel = sel_registerName(
	    "unregisterBuiltinApplicationAtURL:operationUUID:requestContext:saveObserver:error:");

	if (containerized && [ws respondsToSelector:ctrUnregSel]) {
		NSString *bid = bundle_id_at(resolved);
		if (bid) {
			ok = ((BOOL (*)(id, SEL, id, id, NSUInteger, id, id, id, NSError **))objc_msgSend)(
			    ws, ctrUnregSel, bid, opUUID, 0, nil, ctx, nil, &err);
		}
	} else if ([ws respondsToSelector:biUnregSel]) {
		NSURL *url = [NSURL fileURLWithPath:resolved isDirectory:YES];
		gForceSecuredSystemContent = YES;
		@try {
			ok = ((BOOL (*)(id, SEL, id, id, id, id, NSError **))objc_msgSend)(
			    ws, biUnregSel, url, opUUID, ctx, nil, &err);
		} @finally {
			gForceSecuredSystemContent = NO;
		}
	}

	if (!ok) {
		log_err("Error: Unable to unregister %s (%s)\n",
		    path.UTF8String, err ? err.description.UTF8String : "unknown error");
	}
	return ok;
}

static int
list_apps(void)
{
	id ws = default_workspace();
	NSArray *apps = ((id (*)(id, SEL))objc_msgSend)(ws, sel_registerName("allInstalledApplications"));
	for (id proxy in apps) {
		NSString *bid = ((id (*)(id, SEL))objc_msgSend)(proxy, sel_registerName("applicationIdentifier"));
		NSURL *url = ((id (*)(id, SEL))objc_msgSend)(proxy, sel_registerName("bundleURL"));
		if (bid && url.path) {
			printf("%s : %s\n", bid.UTF8String, url.path.UTF8String);
		}
	}
	return 0;
}

static BOOL
register_dir(NSString *dir)
{
	NSArray<NSString *> *entries = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:nil];
	BOOL allOk = YES;
	for (NSString *name in entries) {
		if (![name hasSuffix:@".app"]) continue;
		if (!register_path([dir stringByAppendingPathComponent:name])) {
			allOk = NO;
		}
	}
	return allOk;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		enum { optRepairRegistered = 256 };
		static const struct option opts[] = {
			{ "all",          no_argument,       NULL, 'a' },
			{ "path",         required_argument, NULL, 'p' },
			{ "unregister",   required_argument, NULL, 'u' },
			{ "list",         no_argument,       NULL, 'l' },
			{ "force",        no_argument,       NULL, 'f' },
			{ "force-system", no_argument,       NULL, 's' },
			{ "respring",     no_argument,       NULL, 'r' },
			{ "verbose",      no_argument,       NULL, 'v' },
			{ "repair-registered", no_argument,  NULL, optRepairRegistered },
			{ "help",         no_argument,       NULL, 'h' },
			{ NULL, 0, NULL, 0 },
		};

		BOOL doAll = NO, doList = NO, doRepair = NO;
		NSMutableArray<NSString *> *regPaths = [NSMutableArray array];
		NSMutableArray<NSString *> *unregPaths = [NSMutableArray array];
		int ch;
		while ((ch = getopt_long(argc, argv, "ap:u:lfsrvh", opts, NULL)) != -1) {
			switch (ch) {
			case 'a': doAll = YES; break;
			case 'p': [regPaths addObject:[NSString stringWithUTF8String:optarg]]; break;
			case 'u': [unregPaths addObject:[NSString stringWithUTF8String:optarg]]; break;
			case optRepairRegistered: doRepair = YES; break;
			case 'l': doList = YES; break;
			case 'f':
			case 's':
			case 'r':
			case 'v': break;
			case 'h':
				printf("Usage: uicache [-a] [-p path] [-u path] [-l] [--repair-registered]\n");
				return 0;
			default:
				return 1;
			}
		}

		load_frameworks();

		if (doList) {
			return list_apps();
		}

		BOOL ok = YES;
		for (NSString *p in unregPaths) {
			if (!unregister_path(p)) ok = NO;
		}
		for (NSString *p in regPaths) {
			if (!register_path(p)) ok = NO;
		}
		if (doAll) {
			if (!register_dir(jb_apps_dir)) ok = NO;
		}
		if (doRepair && !repair_registered_jb_apps()) ok = NO;
		return ok ? 0 : 1;
	}
}
