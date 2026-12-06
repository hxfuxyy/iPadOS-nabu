#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

typedef void __attribute__((swiftcall)) copy_boot_node_fn(
    void **node __attribute__((swift_indirect_result)));

extern int __cxa_guard_acquire(uint64_t *);
extern void __cxa_guard_release(uint64_t *);
extern void objc_release(id);

static id (*original_shared_node)(id, SEL, id, id);
static id (*original_storage_urls)(id, SEL);
static bool (*original_transient_urls)(id, SEL);
static id (*original_fpd_volume_init)(id, SEL, const struct statfs *, unsigned int, id);
static uintptr_t desktop_base;
static dispatch_once_t boot_once;
static dispatch_once_t local_url_once;
static CFArrayRef local_storage_urls;
static _Thread_local bool use_local_storage_urls;
static bool have_boot_node;

static void
log_msg(const char *fmt, ...)
{
	char line[256];
	va_list args;
	va_start(args, fmt);
	int n = vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	if (n <= 0) {
		return;
	}
	size_t len = (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	(void)write(fd >= 0 ? fd : STDERR_FILENO, line, len);
	if (fd >= 0) {
		close(fd);
	}
}

static void
seed_boot_url(uintptr_t base)
{
	uint64_t *url_guard = (uint64_t *)(base + 0x1b4ebab0);
	CFURLRef *boot_url = (CFURLRef *)(base + 0x199ada60);

	CFURLRef root = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)"/", 1, true);
	if (root != NULL && __cxa_guard_acquire(url_guard)) {
		*boot_url = root;
		__cxa_guard_release(url_guard);
	} else if (root != NULL) {
		CFRelease(root);
	}
}

static void
prepare_boot_node(void *context)
{
	uintptr_t base = (uintptr_t)context;
	copy_boot_node_fn *copy_boot_node = ptrauth_sign_unauthenticated((copy_boot_node_fn *)(base + 0x94f8),
	    ptrauth_key_function_pointer, 0);
	void *node = NULL;
	copy_boot_node(&node);
	have_boot_node = node != NULL;
	objc_release(node);
	log_msg("hakios-files: DesktopServices boot node %s\n", have_boot_node ? "ready" : "unavailable");
}

static bool
is_local_storage_domain(id domain)
{
	if (domain == nil) {
		return false;
	}
	bool (*supports)(id, SEL, SEL) = (bool (*)(id, SEL, SEL))objc_msgSend;
	bool (*get_bool)(id, SEL) = (bool (*)(id, SEL))objc_msgSend;
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	SEL responds = sel_registerName("respondsToSelector:");
	SEL is_local_sel = sel_registerName("isLocalStorageDomain");
	SEL provider_id_sel = sel_registerName("providerID");
	SEL identifier_sel = sel_registerName("identifier");
	if (supports(domain, responds, is_local_sel) && get_bool(domain, is_local_sel)) {
		return true;
	}
	if (supports(domain, responds, provider_id_sel)) {
		CFStringRef pid = (CFStringRef)get(domain, provider_id_sel);
		if (pid != NULL && CFGetTypeID(pid) == CFStringGetTypeID() &&
		    CFEqual(pid, CFSTR("com.apple.FileProvider.LocalStorage"))) {
			return true;
		}
	}
	if (supports(domain, responds, identifier_sel)) {
		CFStringRef ident = (CFStringRef)get(domain, identifier_sel);
		if (ident != NULL && CFGetTypeID(ident) == CFStringGetTypeID() &&
		    (CFEqual(ident, CFSTR("com.apple.FileProvider.LocalStorage")) ||
		    CFStringHasPrefix(ident, CFSTR("com.apple.FileProvider.LocalStorage:")))) {
			return true;
		}
	}
	return false;
}

static bool
first_url_accessible(id urls)
{
	if (urls == nil || CFGetTypeID((CFTypeRef)urls) != CFArrayGetTypeID() ||
	    CFArrayGetCount((CFArrayRef)urls) == 0) {
		return false;
	}
	CFURLRef url = (CFURLRef)CFArrayGetValueAtIndex((CFArrayRef)urls, 0);
	if (url == NULL || CFGetTypeID(url) != CFURLGetTypeID()) {
		return false;
	}
	char path[1024];
	return CFURLGetFileSystemRepresentation(url, true, (UInt8 *)path, sizeof(path)) &&
	    access(path, R_OK | X_OK) == 0;
}

static id
provider_storage_urls(id self, SEL selector)
{
	id urls = original_storage_urls(self, selector);
	if (local_storage_urls != NULL && (use_local_storage_urls || is_local_storage_domain(self))) {
		if (use_local_storage_urls || !first_url_accessible(urls)) {
			return (id)local_storage_urls;
		}
	}
	return urls;
}

static bool
provider_transient_urls(id self, SEL selector)
{
	if (local_storage_urls != NULL && is_local_storage_domain(self)) {
		return false;
	}
	return original_transient_urls(self, selector);
}

static void
prepare_local_url(void *context)
{
	(void)context;
	static const char path[] = "/private/var/mobile/Documents";
	struct stat st;
	struct statfs volume;
	if (lstat(path, &st) != 0 && errno == ENOENT) {
		(void)mkdir(path, 0755);
	}
	if (lstat(path, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 501 ||
	    statfs(path, &volume) != 0 || strcmp(volume.f_mntonname, "/private/var") != 0) {
		log_msg("hakios-files: local Documents folder unavailable (errno %d)\n", errno);
		return;
	}
	Class domain_cls = objc_getClass("FPProviderDomain");
	if (domain_cls == Nil) {
		if (dlopen("/System/Library/Frameworks/FileProvider.framework/FileProvider",
		    RTLD_LAZY | RTLD_LOCAL) != NULL) {
			domain_cls = objc_getClass("FPProviderDomain");
		}
	}
	Method storage_urls = domain_cls != Nil ?
	    class_getInstanceMethod(domain_cls, sel_registerName("storageURLs")) : NULL;
	if (storage_urls == NULL) {
		log_msg("hakios-files: FPProviderDomain storageURLs unavailable\n");
		return;
	}
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, sizeof(path) - 1, true);
	if (url == NULL) {
		return;
	}
	const void *values[] = { url };
	local_storage_urls = CFArrayCreate(NULL, values, 1, &kCFTypeArrayCallBacks);
	CFRelease(url);
	if (local_storage_urls == NULL) {
		return;
	}
	original_storage_urls = (id (*)(id, SEL))method_getImplementation(storage_urls);
	method_setImplementation(storage_urls, (IMP)provider_storage_urls);
	Method transient_urls = class_getInstanceMethod(domain_cls,
	    sel_registerName("storageURLsAreInTransientState"));
	if (transient_urls != NULL) {
		original_transient_urls = (bool (*)(id, SEL))method_getImplementation(transient_urls);
		method_setImplementation(transient_urls, (IMP)provider_transient_urls);
	}
	log_msg("hakios-files: using local Documents folder\n");
}

static id
local_storage_node(id self, SEL selector, id display_name, id domain)
{
	if (desktop_base != 0) {
		dispatch_once_f(&boot_once, (void *)desktop_base, prepare_boot_node);
	}
	if (!have_boot_node) {
		return nil;
	}
	id node = original_shared_node(self, selector, display_name, domain);
	if (node == nil) {
		dispatch_once_f(&local_url_once, (void *)desktop_base, prepare_local_url);
		if (local_storage_urls != NULL) {
			use_local_storage_urls = true;
			node = original_shared_node(self, selector, display_name, domain);
			use_local_storage_urls = false;
		}
	}
	return node;
}

static uintptr_t
desktop_services_base(IMP shared_node)
{
	const void *impl = ptrauth_strip(shared_node, ptrauth_key_function_pointer);
	Dl_info info;
	if (!dladdr(impl, &info) || (uintptr_t)impl - (uintptr_t)info.dli_fbase != 0x43e3c) {
		return 0;
	}
	uintptr_t base = (uintptr_t)info.dli_fbase;
	const uint32_t node_code[] = { 0xaa0803f3, 0xd00da708, 0xf945d108, 0xb100051f };
	const uint32_t url_code[] = {
		0xf00da728, 0x912ac108, 0x38bfc108, 0x360001e8, 0xb00ccd48, 0xf9453100, 0xf9000260,
	};
	if (memcmp((const void *)(base + 0x950c), node_code, sizeof(node_code)) != 0 ||
	    memcmp((const void *)(base + 0x4dc4), url_code, sizeof(url_code)) != 0) {
		return 0;
	}
	return base;
}

static id
fpd_volume_init(id self, SEL selector, const struct statfs *sfs, unsigned int role, id volume_manager)
{
	if (sfs != NULL && strcmp(sfs->f_mntonname, "/private/var") == 0 &&
	    (strcmp(sfs->f_fstypename, "hfs") == 0 || strcmp(sfs->f_fstypename, "ramfs") == 0)) {
		struct statfs patched = *sfs;
		strlcpy(patched.f_fstypename, "apfs", sizeof(patched.f_fstypename));
		patched.f_flags |= MNT_LOCAL;
		patched.f_flags &= ~(uint32_t)(MNT_RDONLY | MNT_QUARANTINE);
		return original_fpd_volume_init(self, selector, &patched, role, volume_manager);
	}
	return original_fpd_volume_init(self, selector, sfs, role, volume_manager);
}

static void
install_fpd_volume_hook(void)
{
	Class volume_cls = objc_getClass("FPDVolume");
	if (volume_cls == Nil) {
		if (dlopen("/System/Library/PrivateFrameworks/FileProviderDaemon.framework/FileProviderDaemon",
		    RTLD_LAZY | RTLD_LOCAL) != NULL) {
			volume_cls = objc_getClass("FPDVolume");
		}
	}
	Method init_m = volume_cls != Nil ?
	    class_getInstanceMethod(volume_cls, sel_registerName("initWithStatFS:knownRole:volumeManager:")) : NULL;
	if (init_m == NULL) {
		log_msg("hakios-files: FPDVolume initWithStatFS unavailable\n");
		return;
	}
	original_fpd_volume_init = (id (*)(id, SEL, const struct statfs *, unsigned int, id))method_getImplementation(init_m);
	method_setImplementation(init_m, (IMP)fpd_volume_init);
	log_msg("hakios-files: enabled FPDVolume fallback for /private/var\n");
}

__attribute__((constructor))
static void
files_init(void)
{
	struct statfs volume;
	if (statfs("/private/var", &volume) != 0 || strcmp(volume.f_mntonname, "/private/var") != 0 ||
	    (strcmp(volume.f_fstypename, "ramfs") != 0 && strcmp(volume.f_fstypename, "hfs") != 0)) {
		return;
	}
	const char *prog = getprogname();
	if (prog != NULL && strcmp(prog, "fileproviderd") == 0) {
		install_fpd_volume_hook();
		return;
	}
	dispatch_once_f(&local_url_once, NULL, prepare_local_url);

	Class local_storage = objc_getClass("FILocalStorageNode");
	if (local_storage == Nil) {
		if (dlopen("/System/Library/PrivateFrameworks/DesktopServicesPriv.framework/DesktopServicesPriv",
		    RTLD_LAZY | RTLD_LOCAL) != NULL) {
			local_storage = objc_getClass("FILocalStorageNode");
		}
	}
	Method shared_node = class_getClassMethod(local_storage,
	    sel_registerName("sharedInstanceWithDisplayName:domain:"));
	if (shared_node == NULL) {
		log_msg("hakios-files: DesktopServices local storage method unavailable\n");
		return;
	}
	IMP original = method_getImplementation(shared_node);
	desktop_base = desktop_services_base(original);
	original_shared_node = (void *)original;
	if (desktop_base == 0) {
		log_msg("hakios-files: DesktopServices boot node layout unavailable\n");
		return;
	}
	seed_boot_url(desktop_base);
	method_setImplementation(shared_node, (IMP)local_storage_node);
}
