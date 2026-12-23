/*
 * Find the tweaks named by adjacent TweakInject/Substrate plists. The tweak
 * supplies its own ElleKit dependency when it links to libsubstrate/libhooker.
 * The iPadOS 27 injection rules select SpringBoard and eligible app bundles.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach-o/utils.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * Search both the ElleKit tweak directory and the old Substrate one: the latter can be a real
 * directory when a package was unpacked on the host.
 */
static const char *const tweak_dirs[] = {
	"/var/jb/usr/lib/TweakInject",
	"/var/jb/Library/MobileSubstrate/DynamicLibraries",
};
static const char springboard_path[] = "/System/Library/CoreServices/SpringBoard.app/SpringBoard";

static const char *
trollstore_spawn_path(const char *path)
{
	static const char suffix[] = "/TrollStore.app/trollstorehelper";
	static const char helper[] = "/hakios/bin/trollinstall";
	const char *name = getprogname();

	if (name == NULL || strcmp(name, "TrollStore") != 0 || path == NULL) {
		return path;
	}
	size_t len = strlen(path);
	size_t suffix_len = sizeof(suffix) - 1;
	if (len < suffix_len || strcmp(path + len - suffix_len, suffix) != 0) {
		return path;
	}
	int saved_errno = errno;
	bool exists = access(helper, F_OK) == 0;
	errno = saved_errno;
	return exists ? helper : path;
}

static int
trollstore_posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	return posix_spawn(pid, trollstore_spawn_path(path), actions, attr, argv, envp);
}

static int
trollstore_posix_spawnp(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions,
    const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	return posix_spawnp(pid, trollstore_spawn_path(path), actions, attr, argv, envp);
}

#define INTERPOSE(new, old) \
	__attribute__((used, section("__DATA,__interpose"))) \
	static const struct { const void *replacement, *original; } pair_##new = { \
		(const void *)new, (const void *)old \
	}

INTERPOSE(trollstore_posix_spawn, posix_spawn);
INTERPOSE(trollstore_posix_spawnp, posix_spawnp);

static void
say(const char *format, ...)
{
	char line[512];
	va_list args;
	int n, fd;

	va_start(args, format);
	n = vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	if (n <= 0) {
		return;
	}
	fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	(void)write(fd >= 0 ? fd : STDERR_FILENO, line,
	    (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
	if (fd >= 0) {
		close(fd);
	}
}

/* A stock or installed app, with the executable directly inside its bundle. */
static bool
eligible_path(const char *path)
{
	static const char *const stock_roots[] = {
		"/Applications/", "/private/var/staged_system_apps/", "/var/staged_system_apps/",
	};
	static const char *const installed_roots[] = {
		"/private/var/containers/Bundle/Application/", "/var/containers/Bundle/Application/",
	};
	const char *app = NULL;

	if (strcmp(path, springboard_path) == 0) {
		return true;
	}
	for (unsigned i = 0; i < sizeof(stock_roots) / sizeof(stock_roots[0]); i++) {
		size_t len = strlen(stock_roots[i]);
		if (strncmp(path, stock_roots[i], len) == 0) {
			app = path + len;
			break;
		}
	}
	for (unsigned i = 0; app == NULL && i < sizeof(installed_roots) / sizeof(installed_roots[0]); i++) {
		size_t len = strlen(installed_roots[i]);
		if (strncmp(path, installed_roots[i], len) == 0) {
			const char *container = strchr(path + len, '/');
			if (container != NULL && container - (path + len) == 36) {
				app = container + 1;
			}
		}
	}
	const char *slash = app != NULL ? strchr(app, '/') : NULL;
	return slash != NULL && slash - app > 4 && strncmp(slash - 4, ".app", 4) == 0 &&
	    slash[1] != '\0' && strchr(slash + 1, '/') == NULL;
}

static bool
eligible_bundle(CFBundleRef bundle, const char *name)
{
	CFDictionaryRef info = bundle != NULL ? CFBundleGetInfoDictionary(bundle) : NULL;
	if (info == NULL) {
		return false;
	}
	CFTypeRef executable = CFDictionaryGetValue(info, CFSTR("CFBundleExecutable"));
	CFTypeRef type = CFDictionaryGetValue(info, CFSTR("CFBundlePackageType"));
	CFTypeRef tags = CFDictionaryGetValue(info, CFSTR("SBAppTags"));
	CFTypeRef background = CFDictionaryGetValue(info, CFSTR("LSBackgroundOnly"));
	CFTypeRef agent = CFDictionaryGetValue(info, CFSTR("LSUIElement"));
	char main_name[PATH_MAX];

	return executable != NULL && CFGetTypeID(executable) == CFStringGetTypeID() &&
	    CFStringGetCString(executable, main_name, sizeof(main_name), kCFStringEncodingUTF8) &&
	    strcmp(name, main_name) == 0 && type != NULL && CFEqual(type, CFSTR("APPL")) &&
	    (tags == NULL || (CFGetTypeID(tags) == CFArrayGetTypeID() &&
	    !CFArrayContainsValue(tags, CFRangeMake(0, CFArrayGetCount(tags)), CFSTR("hidden")))) &&
	    (background == NULL || CFEqual(background, kCFBooleanFalse)) &&
	    (agent == NULL || CFEqual(agent, kCFBooleanFalse)) &&
	    !CFDictionaryContainsKey(info, CFSTR("NSExtension")) &&
	    !CFDictionaryContainsKey(info, CFSTR("XPCService"));
}

static bool
bundle_matches(CFArrayRef array, CFBundleRef bundle)
{
	CFStringRef identifier = bundle != NULL ? CFBundleGetIdentifier(bundle) : NULL;
	return identifier != NULL && CFArrayContainsValue(array, CFRangeMake(0, CFArrayGetCount(array)), identifier);
}

/* Does this array of strings hold `want`? */
static bool
array_has(CFArrayRef array, const char *want)
{
	CFIndex count = array != NULL ? CFArrayGetCount(array) : 0;

	for (CFIndex i = 0; i < count; i++) {
		CFStringRef string = CFArrayGetValueAtIndex(array, i);
		char text[256];

		if (CFGetTypeID(string) == CFStringGetTypeID() &&
		    CFStringGetCString(string, text, sizeof(text), kCFStringEncodingUTF8) && strcmp(text, want) == 0) {
			return true;
		}
	}
	return false;
}

static bool
array_has_class(CFArrayRef array)
{
	CFIndex count = array != NULL ? CFArrayGetCount(array) : 0;

	for (CFIndex i = 0; i < count; i++) {
		CFStringRef string = CFArrayGetValueAtIndex(array, i);
		char text[256];

		if (CFGetTypeID(string) == CFStringGetTypeID() &&
		    CFStringGetCString(string, text, sizeof(text), kCFStringEncodingUTF8) && objc_getClass(text) != NULL) {
			return true;
		}
	}
	return false;
}

static bool
array_has_bundle(CFArrayRef array, CFBundleRef main_bundle)
{
	if (bundle_matches(array, main_bundle)) {
		return true;
	}
	for (CFIndex i = 0, count = CFArrayGetCount(array); i < count; i++) {
		CFTypeRef identifier = CFArrayGetValueAtIndex(array, i);
		if (CFGetTypeID(identifier) == CFStringGetTypeID()) {
			CFBundleRef bundle = CFBundleGetBundleWithIdentifier(identifier);
			if (bundle != NULL && CFBundleIsExecutableLoaded(bundle)) {
				return true;
			}
		}
	}
	for (uint32_t i = 0, count = _dyld_image_count(); i < count; i++) {
		const char *path = _dyld_get_image_name(i);
		const char *framework = path != NULL ? strstr(path, ".framework/") : NULL;
		if (framework == NULL) {
			continue;
		}
		CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path,
		    (CFIndex)(framework - path + sizeof(".framework") - 1), true);
		CFBundleRef bundle = url != NULL ? CFBundleCreate(NULL, url) : NULL;
		bool match = bundle_matches(array, bundle);

		if (bundle != NULL) {
			CFRelease(bundle);
		}
		if (url != NULL) {
			CFRelease(url);
		}
		if (match) {
			return true;
		}
	}
	return false;
}

/* Evaluate the optional lower bound and exclusive upper bound before any target match. */
static bool
version_matches(CFArrayRef bounds)
{
	CFIndex count = CFArrayGetCount(bounds);
	double values[2];

	if (count < 1 || count > 2) {
		return false;
	}
	for (CFIndex i = 0; i < count; i++) {
		CFTypeRef n = CFArrayGetValueAtIndex(bounds, i);
		if (CFGetTypeID(n) != CFNumberGetTypeID() || !CFNumberGetValue(n, kCFNumberDoubleType, &values[i])) {
			return false;
		}
	}
	return kCFCoreFoundationVersionNumber >= values[0] &&
	    (count == 1 || kCFCoreFoundationVersionNumber < values[1]);
}

/* Whether the list at `path` names this program. */
static bool
wanted_here(const char *path, const char *name, CFBundleRef bundle)
{
	CFTypeRef plist, filter, mode;
	bool wanted = false;
	struct stat st;
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		say("hakios: tweaks: cannot read %s: %s\n", path, strerror(errno));
		return false;
	}
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size >= 65536) {
		close(fd);
		return false;
	}
	CFMutableDataRef contents = CFDataCreateMutable(NULL, (CFIndex)st.st_size);
	if (contents == NULL) {
		close(fd);
		return false;
	}
	CFDataSetLength(contents, (CFIndex)st.st_size);
	UInt8 *buffer = CFDataGetMutableBytePtr(contents);
	size_t total = 0;

	while (total < (size_t)st.st_size) {
		ssize_t n = read(fd, buffer + total, (size_t)st.st_size - total);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n <= 0) {
			break;
		}
		total += (size_t)n;
	}
	close(fd);
	if (total != (size_t)st.st_size) {
		CFRelease(contents);
		return false;
	}
	plist = CFPropertyListCreateWithData(NULL, contents, kCFPropertyListImmutable, NULL, NULL);
	CFRelease(contents);
	if (plist == NULL || CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
		if (plist != NULL) {
			CFRelease(plist);
		}
		say("hakios: tweaks: %s is not a property list\n", path);
		return false;
	}
	filter = CFDictionaryGetValue(plist, CFSTR("Filter"));
	if (filter == NULL || CFGetTypeID(filter) != CFDictionaryGetTypeID()) {
		goto done;
	}
	CFArrayRef targets[] = {
		CFDictionaryGetValue(filter, CFSTR("Bundles")),
		CFDictionaryGetValue(filter, CFSTR("Executables")),
		CFDictionaryGetValue(filter, CFSTR("Classes")),
		CFDictionaryGetValue(filter, CFSTR("CoreFoundationVersion")),
	};
	for (unsigned i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
		if (targets[i] != NULL && CFGetTypeID(targets[i]) != CFArrayGetTypeID()) {
			goto done;
		}
		if (i < 3 && targets[i] != NULL) {
			CFIndex count = CFArrayGetCount(targets[i]);
			if (count == 0) {
				goto done;
			}
			for (CFIndex j = 0; j < count; j++) {
				if (CFGetTypeID(CFArrayGetValueAtIndex(targets[i], j)) != CFStringGetTypeID()) {
					goto done;
				}
			}
		}
	}
	if (targets[3] != NULL && !version_matches(targets[3])) {
		goto done;
	}
	mode = CFDictionaryGetValue(filter, CFSTR("Mode"));
	bool any = mode != NULL && CFEqual(mode, CFSTR("Any"));
	if (mode != NULL && !any && !CFEqual(mode, CFSTR("All"))) {
		goto done;
	}
	bool has_target = targets[0] != NULL || targets[1] != NULL || targets[2] != NULL;
	if (any) {
		wanted = (targets[1] != NULL && array_has(targets[1], name)) ||
		    (targets[2] != NULL && array_has_class(targets[2])) ||
		    (targets[0] != NULL && array_has_bundle(targets[0], bundle));
	} else {
		wanted = has_target && (targets[1] == NULL || array_has(targets[1], name)) &&
		    (targets[2] == NULL || array_has_class(targets[2])) &&
		    (targets[0] == NULL || array_has_bundle(targets[0], bundle));
	}
done:
	CFRelease(plist);
	return wanted;
}

/* Use the slice dyld would load, and let XNU validate and register its signature. */
static bool
signed_slice(int fd)
{
	__block bool signed_code = false;

	if (__builtin_available(iOS 16.0, macOS 13.0, *)) {
		int status = macho_best_slice_in_fd(fd, ^(const struct mach_header *slice, uint64_t offset, size_t size) {
			if (size < sizeof(struct mach_header_64) || slice->magic != MH_MAGIC_64 ||
			    slice->filetype != MH_DYLIB || slice->sizeofcmds > size - sizeof(struct mach_header_64)) {
				return;
			}
			const uint8_t *command = (const uint8_t *)slice + sizeof(struct mach_header_64);
			size_t remaining = slice->sizeofcmds;

			for (uint32_t i = 0; i < slice->ncmds && remaining >= sizeof(struct load_command); i++) {
				struct load_command header;
				memcpy(&header, command, sizeof(header));
				if (header.cmdsize < sizeof(header) || header.cmdsize > remaining) {
					return;
				}
				if (header.cmd == LC_CODE_SIGNATURE && header.cmdsize == sizeof(struct linkedit_data_command)) {
					struct linkedit_data_command signature;
					memcpy(&signature, command, sizeof(signature));
					if (signature.datasize != 0 && signature.dataoff <= size &&
					    signature.datasize <= size - signature.dataoff) {
						fsignatures_t attachment = {
							.fs_file_start = (off_t)offset,
							.fs_blob_start = (void *)(uintptr_t)signature.dataoff,
							.fs_blob_size = signature.datasize,
						};
						signed_code = fcntl(fd, F_ADDFILESIGS_RETURN, &attachment) == 0 &&
						    attachment.fs_file_start >= (off_t)signature.dataoff;
					}
					return;
				}
				command += header.cmdsize;
				remaining -= header.cmdsize;
			}
		});
		return status == 0 && signed_code;
	}
	return false;
}

static void *
open_tweak(const char *path)
{
	struct stat st, current;
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		say("hakios: tweaks: skipping %s: %s\n", path, strerror(errno));
		return NULL;
	}
	void *handle = NULL;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || !signed_slice(fd)) {
		say("hakios: tweaks: skipping %s: no usable signed dylib\n", path);
	} else if (stat(path, &current) != 0 || st.st_dev != current.st_dev || st.st_ino != current.st_ino) {
		say("hakios: tweaks: skipping %s: file changed during validation\n", path);
	} else {
		handle = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
		if (handle == NULL) {
			const char *reason = dlerror();
			say("hakios: tweaks: skipping %s: %s\n", path, reason != NULL ? reason : "dlopen failed");
		}
	}
	close(fd);
	return handle;
}

static bool
names_apps(const char *path)
{
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
	bool apps = true;
	CFReadStreamRef stream = url != NULL ? CFReadStreamCreateWithFile(NULL, url) : NULL;
	CFTypeRef list = NULL;
	if (stream != NULL && CFReadStreamOpen(stream)) {
		list = CFPropertyListCreateWithStream(NULL, stream, 0, kCFPropertyListImmutable, NULL, NULL);
		CFReadStreamClose(stream);
	}
	CFTypeRef filter = list != NULL && CFGetTypeID(list) == CFDictionaryGetTypeID() ?
	    CFDictionaryGetValue(list, CFSTR("Filter")) : NULL;
	if (filter != NULL && CFGetTypeID(filter) == CFDictionaryGetTypeID() &&
	    CFDictionaryGetValue(filter, CFSTR("Executables")) == NULL && CFDictionaryGetValue(filter, CFSTR("Classes")) == NULL) {
		CFTypeRef bundles = CFDictionaryGetValue(filter, CFSTR("Bundles"));
		if (bundles != NULL && CFGetTypeID(bundles) == CFArrayGetTypeID()) {
			apps = false;
			for (CFIndex i = 0; i < CFArrayGetCount(bundles); i++) {
				CFTypeRef name = CFArrayGetValueAtIndex(bundles, i);
				if (!CFEqual(name, CFSTR("com.apple.springboard")) && !CFEqual(name, CFSTR("com.apple.Preferences"))) {
					apps = true;
				}
			}
		}
	}
	if (list != NULL) {
		CFRelease(list);
	}
	if (stream != NULL) {
		CFRelease(stream);
	}
	if (url != NULL) {
		CFRelease(url);
	}
	return apps;
}

static void
mark_app_tweaks(bool any)
{
	static const char marker[] = "/private/var/mobile/Library/Caches/com.hakios.app-tweaks";

	if (any) {
		int fd = open(marker, O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
		if (fd >= 0) {
			close(fd);
		}
	} else {
		(void)unlink(marker);
	}
	say("hakios: tweaks: installed apps %s\n", any ? "get the loader" : "are left alone, no tweak is for them");
}

static void
load_the_tweaks(const char *path)
{
	struct stat first = {0};
	bool have_first = false;
	unsigned scanned = 0, candidates = 0, matched = 0, loaded = 0;
	bool for_apps = false;
	const char *name = strrchr(path, '/') + 1;
	const bool springboard = strcmp(path, springboard_path) == 0;
	CFBundleRef bundle = CFBundleGetMainBundle();
	if (!springboard && !eligible_bundle(bundle, name)) {
		say("hakios: tweaks: %s is not an eligible app bundle\n", name);
		return;
	}
	for (unsigned d = 0; d < sizeof(tweak_dirs) / sizeof(tweak_dirs[0]); d++) {
		const char *where = tweak_dirs[d];
		struct dirent *entry;
		DIR *dir = opendir(where);
		if (dir == NULL) {
			if (errno != ENOENT) {
				say("hakios: tweaks: %s cannot scan %s: %s\n", name, where, strerror(errno));
			}
			continue;
		}
		struct stat current;
		if (fstat(dirfd(dir), &current) == 0) {
			if (have_first && first.st_dev == current.st_dev && first.st_ino == current.st_ino) {
				closedir(dir);
				continue;
			}
			first = current;
			have_first = true;
		}
		scanned++;
		while ((entry = readdir(dir)) != NULL) {
			char plist[1024], dylib[1024];
			size_t length = strlen(entry->d_name);

			if (length < 7 || strcmp(entry->d_name + length - 6, ".plist") != 0) {
				continue;
			}
			candidates++;
			snprintf(plist, sizeof(plist), "%s/%s", where, entry->d_name);
			snprintf(dylib, sizeof(dylib), "%s/%.*s.dylib", where, (int)(length - 6), entry->d_name);
			for_apps = for_apps || (springboard && names_apps(plist));
			if (!wanted_here(plist, name, bundle)) {
				continue;
			}
			matched++;
			if (open_tweak(dylib) != NULL) {
				loaded++;
				say("hakios: tweaks: loaded %.*s into %s\n", (int)(length - 6), entry->d_name, name);
			}
		}
		closedir(dir);
	}
	say("hakios: tweaks: %s scanned %u directories, %u plists, %u matched, %u loaded\n",
	    name, scanned, candidates, matched, loaded);
	if (springboard) {
		mark_app_tweaks(for_apps);
	}
}

static bool
rootless_app_url(CFURLRef url, const char *root)
{
	char path[PATH_MAX], resolved[PATH_MAX];
	if (!root || !root[0] || !url ||
	    !CFURLGetFileSystemRepresentation(url, true, (UInt8 *)path, sizeof(path)) ||
	    !realpath(path, resolved)) {
		return false;
	}
	char *name = strrchr(resolved, '/');
	if (!name || strlen(name) <= 5 || strcmp(name + strlen(name) - 4, ".app")) {
		return false;
	}
	*name = '\0';
	return strcmp(resolved, root) == 0;
}

static const struct {
	const char *path;
	const char *bid;
} bundled_jb_apps[] = {
	{ "/Applications/Sileo.app", "org.coolstar.SileoStore" },
	{ "/Applications/TrollStore.app", "com.opa334.TrollStore" },
};

static bool
bundled_jb_app_url(CFURLRef url)
{
	char path[PATH_MAX], resolved[PATH_MAX], target[PATH_MAX];
	if (!url || !CFURLGetFileSystemRepresentation(url, true, (UInt8 *)path, sizeof(path)) ||
	    !realpath(path, resolved)) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(bundled_jb_apps) / sizeof(bundled_jb_apps[0]); i++) {
		if (realpath(bundled_jb_apps[i].path, target) && strcmp(resolved, target) == 0) {
			return true;
		}
	}
	return false;
}

static bool
hidden_tag_in_array(CFTypeRef tags)
{
	return tags && CFGetTypeID(tags) == CFArrayGetTypeID() &&
	    CFArrayContainsValue(tags, CFRangeMake(0, CFArrayGetCount(tags)), CFSTR("hidden"));
}

static void (*original_load_application_proxy)(id, SEL, id);

static void
load_application_proxy(id info, SEL cmd, id proxy)
{
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	bool (*flag)(id, SEL) = (bool (*)(id, SEL))objc_msgSend;
	bool (*supports)(id, SEL, SEL) = (bool (*)(id, SEL, SEL))objc_msgSend;
	void (*override_tags)(id, SEL, id) = (void (*)(id, SEL, id))objc_msgSend;
	SEL responds = sel_registerName("respondsToSelector:");
	SEL override_sel = sel_registerName("_overrideTags:");
	CFStringRef type = (CFStringRef)get(proxy, sel_registerName("applicationType"));
	bool restore_tags = false;
	CFArrayRef clean_tags = NULL;
	if (type && (CFEqual(type, CFSTR("Hidden")) || CFEqual(type, CFSTR("System"))) &&
	    flag(proxy, sel_registerName("isInstalled")) &&
	    !flag(proxy, sel_registerName("isPlaceholder"))) {
		CFURLRef url = (CFURLRef)get(proxy, sel_registerName("bundleURL"));
		char root[PATH_MAX] = "";
		(void)realpath("/var/jb/Applications", root);
		if (rootless_app_url(url, root) || bundled_jb_app_url(url)) {
			SEL app_tags = sel_registerName("appTags");
			SEL app_record = sel_registerName("correspondingApplicationRecord");
			CFArrayRef tags = NULL;
			if (supports(proxy, responds, app_tags)) {
				tags = (CFArrayRef)get(proxy, app_tags);
			} else if (supports(proxy, responds, app_record)) {
				id record = get(proxy, app_record);
				if (record && supports(record, responds, app_tags)) {
					tags = (CFArrayRef)get(record, app_tags);
				}
			}
			CFDictionaryRef plist = CFBundleCopyInfoDictionaryForURL(url);
			if (plist && (!tags || CFGetTypeID(tags) == CFArrayGetTypeID()) &&
			    !hidden_tag_in_array(CFDictionaryGetValue(plist, CFSTR("SBAppTags"))) &&
			    !hidden_tag_in_array(tags)) {
				restore_tags = true;
				if (tags && CFArrayGetCount(tags)) {
					clean_tags = (CFArrayRef)CFRetain(tags);
				}
				override_tags(info, override_sel, (id)clean_tags);
			}
			if (plist) CFRelease(plist);
		}
	}
	original_load_application_proxy(info, cmd, proxy);
	if (restore_tags) {
		override_tags(info, override_sel, (id)clean_tags);
		if (clean_tags) CFRelease(clean_tags);
	}
}

static void
install_rootless_visibility_hook(void)
{
	Class info = objc_getClass("SBApplicationInfo");
	SEL load = sel_registerName("_loadFromProxy:");
	Method method = info ? class_getInstanceMethod(info, load) : NULL;
	if (!method || !class_getInstanceMethod(info, sel_registerName("_overrideTags:"))) {
		say("hakios: tweaks: rootless app visibility hook unavailable\n");
		return;
	}
	original_load_application_proxy = (void (*)(id, SEL, id))method_getImplementation(method);
	class_replaceMethod(info, load, (IMP)load_application_proxy, method_getTypeEncoding(method));
}

static bool
array_has_bundle_id(CFArrayRef array, CFStringRef bid, SEL bundle_id)
{
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	for (CFIndex i = 0, count = CFArrayGetCount(array); i < count; i++) {
		id item = (id)CFArrayGetValueAtIndex(array, i);
		CFTypeRef item_bid = (CFTypeRef)get(item, bundle_id);
		if (item_bid && CFEqual(item_bid, bid)) {
			return true;
		}
	}
	return false;
}

static void
refresh_rootless_apps(void *retry)
{
	char root[PATH_MAX] = "";
	(void)realpath("/var/jb/Applications", root);

	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	id (*lookup)(id, SEL, id) = (id (*)(id, SEL, id))objc_msgSend;
	id (*proxy_for_id)(id, SEL, id, bool) = (id (*)(id, SEL, id, bool))objc_msgSend;
	bool (*flag)(id, SEL) = (bool (*)(id, SEL))objc_msgSend;
	SEL responds = sel_registerName("respondsToSelector:");
	bool (*supports)(id, SEL, SEL) = (bool (*)(id, SEL, SEL))objc_msgSend;
	Class controller_class = objc_getClass("SBApplicationController");
	Class workspace_class = objc_getClass("LSApplicationWorkspace");
	SEL shared = sel_registerName("sharedInstanceIfExists");
	SEL workspace_default = sel_registerName("defaultWorkspace");
	if (!supports((id)controller_class, responds, shared) ||
	    !supports((id)workspace_class, responds, workspace_default)) {
		say("hakios: tweaks: rootless app refresh unavailable\n");
		return;
	}

	id controller = get((id)controller_class, shared);
	id workspace = get((id)workspace_class, workspace_default);
	SEL app_library = sel_registerName("_appLibrary");
	SEL known_app = sel_registerName("applicationWithBundleIdentifier:");
	SEL installed_apps = sel_registerName("allInstalledApplications");
	if (!controller) {
		static int attempts;
		if (!retry) attempts = 0;
		if (attempts < 3) {
			attempts++;
			dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC),
			    dispatch_get_main_queue(), &attempts, refresh_rootless_apps);
		} else {
			say("hakios: tweaks: SBApplicationController still unavailable\n");
		}
		return;
	}
	if (!supports(controller, responds, app_library) ||
	    !supports(controller, responds, known_app) ||
	    !supports(workspace, responds, installed_apps)) {
		say("hakios: tweaks: rootless app refresh unavailable\n");
		return;
	}

	id library = get(controller, app_library);
	SEL did_install = sel_registerName("applicationsDidInstall:");
	if (!supports(library, responds, did_install)) {
		say("hakios: tweaks: rootless app install callback unavailable\n");
		return;
	}
	CFArrayRef apps = (CFArrayRef)get(workspace, installed_apps);
	CFIndex app_count = apps ? CFArrayGetCount(apps) : 0;
	CFStringRef newterm_id = CFSTR("ws.hbang.Terminal");
	Class proxy_class = objc_getClass("LSApplicationProxy");
	SEL proxy_for_identifier = sel_registerName("applicationProxyForIdentifier:placeholder:");
	SEL proxy_for_url = sel_registerName("applicationProxyForBundleURL:");
	SEL register_app = sel_registerName("registerApplication:");
	id newterm = supports((id)proxy_class, responds, proxy_for_identifier) ?
	    proxy_for_id((id)proxy_class, proxy_for_identifier, (id)newterm_id, false) : nil;
	if (!newterm && access("/var/jb/Applications/NewTerm.app", F_OK) == 0) {
		say("hakios: tweaks: SpringBoard cannot look up ws.hbang.Terminal\n");
	}

	Class icon_controller_class = objc_getClass("SBIconController");
	id icon_controller = supports((id)icon_controller_class, responds, shared) ?
	    get((id)icon_controller_class, shared) : nil;
	SEL icon_model = sel_registerName("iconModel");
	SEL model_sel = sel_registerName("model");
	SEL icon_manager = sel_registerName("iconManager");
	id model = supports(icon_controller, responds, icon_model) ? get(icon_controller, icon_model) : nil;
	if (!model && supports(icon_controller, responds, model_sel)) {
		model = get(icon_controller, model_sel);
	}
	if (!model && supports(icon_controller, responds, icon_manager)) {
		id manager = get(icon_controller, icon_manager);
		if (manager && supports(manager, responds, icon_model)) {
			model = get(manager, icon_model);
		}
	}
	SEL app_icon = sel_registerName("applicationIconForBundleIdentifier:");
	bool can_check_icon = supports(model, responds, app_icon);

	SEL bundle_url = sel_registerName("bundleURL");
	SEL bundle_id = sel_registerName("bundleIdentifier");
	SEL placeholder = sel_registerName("isPlaceholder");
	SEL installed = sel_registerName("isInstalled");
	SEL executable_path = sel_registerName("canonicalExecutablePath");
	SEL app_record = sel_registerName("correspondingApplicationRecord");
	SEL prohibited = sel_registerName("isLaunchProhibited");
	SEL restricted = sel_registerName("isRestricted");
	SEL library_info = sel_registerName("applicationInfoForBundleIdentifier:");
	SEL hidden_tag = sel_registerName("hasHiddenTag");
	SEL info_sel = sel_registerName("info");
	SEL icon_visible = sel_registerName("isIconVisibleForBundleIdentifier:");
	SEL application_type = sel_registerName("applicationType");
	bool (*flag_for_id)(id, SEL, id) = (bool (*)(id, SEL, id))objc_msgSend;
	bool can_check_visible = supports(icon_controller, responds, icon_visible);
	CFMutableArrayRef ready = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	if (!ready) return;
	bool checked_newterm = false;
	for (CFIndex i = 0; i <= app_count; i++) {
		id app = i == app_count ? newterm : (id)CFArrayGetValueAtIndex(apps, i);
		id bid = get(app, bundle_id);
		if (!bid) continue;
		bool is_newterm = CFEqual((CFTypeRef)bid, newterm_id);
		if (is_newterm && checked_newterm) continue;

		CFURLRef url = (CFURLRef)get(app, bundle_url);
		if (!rootless_app_url(url, root) && !bundled_jb_app_url(url)) continue;

		id controller_app = lookup(controller, known_app, bid);
		bool have_icon = can_check_icon && lookup(model, app_icon, bid) != nil;
		bool app_hidden = supports(controller_app, responds, hidden_tag) && flag(controller_app, hidden_tag);
		if (!app_hidden && supports(controller_app, responds, info_sel)) {
			id app_info = get(controller_app, info_sel);
			app_hidden = supports(app_info, responds, hidden_tag) && flag(app_info, hidden_tag);
		}
		bool is_visible = !can_check_visible || flag_for_id(icon_controller, icon_visible, bid);
		bool app_installed = flag(app, installed);
		bool app_placeholder = flag(app, placeholder);
		if (is_newterm) {
			checked_newterm = true;
			id record = supports(app, responds, app_record) ? get(app, app_record) : nil;
			int launch_prohibited = supports(record, responds, prohibited) ? flag(record, prohibited) : -1;
			int app_restricted = supports(app, responds, restricted) ? flag(app, restricted) : -1;
			id info = supports(library, responds, library_info) ? lookup(library, library_info, bid) : nil;
			CFStringRef type = supports(app, responds, application_type) ?
			    (CFStringRef)get(app, application_type) : NULL;
			say("hakios: tweaks: SpringBoard ws.hbang.Terminal lookup=%s installed=%d placeholder=%d prohibited=%d restricted=%d frontboard=%d application=%d icon=%d hiddenTag=%d visible=%d lsHiddenType=%d\n",
			    i == app_count ? "identifier" : "workspace", app_installed, app_placeholder,
			    launch_prohibited, app_restricted, info != nil, controller_app != nil,
			    can_check_icon ? (int)have_icon : -1,
			    supports(controller_app, responds, hidden_tag) ? flag(controller_app, hidden_tag) : -1,
			    can_check_visible ? (int)is_visible : -1,
			    type ? (int)CFEqual(type, CFSTR("Hidden")) : -1);
			if (launch_prohibited != 0 || app_restricted != 0) continue;
		}
		if (!app_installed || app_placeholder) continue;
		if (controller_app && (!can_check_icon || have_icon) && !app_hidden && is_visible) continue;

		CFStringRef executable = (CFStringRef)get(app, executable_path);
		char path[PATH_MAX];
		struct stat st;
		if (!executable || !CFStringGetFileSystemRepresentation(executable, path, sizeof(path)) ||
		    stat(path, &st) != 0 || !S_ISREG(st.st_mode) || (st.st_mode & 0111) != 0111) {
			if (is_newterm) say("hakios: tweaks: SpringBoard cannot read executable mode for ws.hbang.Terminal\n");
			continue;
		}
		if (!array_has_bundle_id(ready, (CFStringRef)bid, bundle_id)) {
			CFArrayAppendValue(ready, app);
		}
	}

	bool retry_needed = !can_check_icon;
	for (unsigned k = 0; k < sizeof(bundled_jb_apps) / sizeof(bundled_jb_apps[0]); k++) {
		if (access(bundled_jb_apps[k].path, F_OK) != 0) continue;
		CFStringRef bid = CFStringCreateWithCString(NULL, bundled_jb_apps[k].bid, kCFStringEncodingUTF8);
		if (!bid) continue;
		id controller_app = lookup(controller, known_app, (id)bid);
		bool have_icon = can_check_icon && lookup(model, app_icon, (id)bid) != nil;
		int app_hidden = -1;
		if (supports(controller_app, responds, hidden_tag)) {
			app_hidden = flag(controller_app, hidden_tag) ? 1 : 0;
		} else if (supports(controller_app, responds, info_sel)) {
			id app_info = get(controller_app, info_sel);
			if (supports(app_info, responds, hidden_tag)) {
				app_hidden = flag(app_info, hidden_tag) ? 1 : 0;
			}
		}
		bool is_visible = !can_check_visible || flag_for_id(icon_controller, icon_visible, (id)bid);
		id app = supports((id)proxy_class, responds, proxy_for_identifier) ?
		    proxy_for_id((id)proxy_class, proxy_for_identifier, (id)bid, false) : nil;
		bool app_installed = app && flag(app, installed);
		bool app_placeholder = app && flag(app, placeholder);
		int registered = -1;
		if (!app_installed || app_placeholder) {
			CFURLRef app_url = CFURLCreateFromFileSystemRepresentation(NULL,
			    (const UInt8 *)bundled_jb_apps[k].path, (CFIndex)strlen(bundled_jb_apps[k].path), true);
			if (app_url) {
				if (supports(workspace, responds, register_app)) {
					registered = flag_for_id(workspace, register_app, (id)app_url) ? 1 : 0;
				}
				if (supports((id)proxy_class, responds, proxy_for_identifier)) {
					app = proxy_for_id((id)proxy_class, proxy_for_identifier, (id)bid, false);
				}
				if ((!app || !flag(app, installed)) && supports((id)proxy_class, responds, proxy_for_url)) {
					app = lookup((id)proxy_class, proxy_for_url, (id)app_url);
				}
				CFRelease(app_url);
			}
			app_installed = app && flag(app, installed);
			app_placeholder = app && flag(app, placeholder);
		}
		CFStringRef type = supports(app, responds, application_type) ?
		    (CFStringRef)get(app, application_type) : NULL;
		say("hakios: tweaks: SpringBoard %s register=%d installed=%d placeholder=%d application=%d icon=%d hiddenTag=%d visible=%d lsHiddenType=%d\n",
		    bundled_jb_apps[k].bid, registered, app_installed, app_placeholder,
		    controller_app != nil, can_check_icon ? (int)have_icon : -1, app_hidden,
		    can_check_visible ? (int)is_visible : -1,
		    type ? (int)CFEqual(type, CFSTR("Hidden")) : -1);
		if (controller_app && (!can_check_icon || have_icon) && app_hidden != 1 && is_visible) {
			CFRelease(bid);
			continue;
		}
		if (app_installed && !app_placeholder) {
			if (!array_has_bundle_id(ready, bid, bundle_id)) {
				CFArrayAppendValue(ready, app);
			}
		} else {
			retry_needed = true;
		}
		CFRelease(bid);
	}

	CFIndex count = CFArrayGetCount(ready);
	if (count) {
		((void (*)(id, SEL, id))objc_msgSend)(library, did_install, (id)ready);
		say("hakios: tweaks: notified SpringBoard of %ld rootless app(s)\n", (long)count);
	}
	CFRelease(ready);
	if (retry_needed && !retry) {
		static int delayed_icon;
		dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 4 * NSEC_PER_SEC),
		    dispatch_get_main_queue(), &delayed_icon, refresh_rootless_apps);
	}
}

struct kb_size {
	double width;
	double height;
};

static void (*orig_set_keyboard_size)(id, SEL, struct kb_size);

static void
hakios_set_keyboard_size(id self, SEL cmd, struct kb_size size)
{
	if (size.height == 0.0) {
		size.height = -1.0;
	}
	orig_set_keyboard_size(self, cmd, size);
}

static void
install_keyboard_size_hook(void)
{
	if (orig_set_keyboard_size != NULL) {
		return;
	}
	Class cls = objc_getClass("UIKBDerivedKeyboard");
	if (cls == Nil) {
		return;
	}
	Method m = class_getInstanceMethod(cls, sel_registerName("setKeyboardSize:"));
	if (m == NULL) {
		return;
	}
	orig_set_keyboard_size = (void (*)(id, SEL, struct kb_size))method_setImplementation(m,
	    (IMP)hakios_set_keyboard_size);
}

static void
load_after_startup(void *unused)
{
	(void)unused;
	char path[PATH_MAX];
	uint32_t size = sizeof(path);
	struct stat st;

	install_keyboard_size_hook();
	if (_NSGetExecutablePath(path, &size) != 0 || !eligible_path(path) ||
	    stat(path, &st) != 0 || (st.st_mode & (S_ISUID | S_ISGID)) != 0) {
		return;
	}
	if (strcmp(path, springboard_path) == 0) {
		static int token;
		uint32_t status = notify_register_dispatch("com.hakios.uicache.rootless-apps-changed",
		    &token, dispatch_get_main_queue(), ^(int notification) {
			    (void)notification;
			    refresh_rootless_apps(NULL);
		    });
		if (status != NOTIFY_STATUS_OK) {
			say("hakios: tweaks: SpringBoard app notification registration failed (%u)\n", status);
		}
		dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC),
		    dispatch_get_main_queue(), NULL, refresh_rootless_apps);
	}
	load_the_tweaks(path);
}

static void __attribute__((constructor))
hakios_tweaks_init(void)
{
	char path[PATH_MAX];
	uint32_t size = sizeof(path);
	install_keyboard_size_hook();
	if (_NSGetExecutablePath(path, &size) == 0 && strcmp(path, springboard_path) == 0) {
		install_rootless_visibility_hook();
	}
	dispatch_async_f(dispatch_get_main_queue(), NULL, load_after_startup);
}
