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
static bool (*original_domain_read_only)(id, SEL);
static bool (*original_domain_needs_auth)(id, SEL);
static id (*original_local_fp_item)(id, SEL);
static id (*original_ds_fp_item)(id, SEL);
static bool (*original_fp_item_can_perform)(id, SEL, id);
static unsigned int (*original_node_perms)(id, SEL, unsigned int, id *);
static void (*original_create_folder_main)(id, SEL);
static void (*original_create_folder_finish)(id, SEL, id, id);
static id (*original_fpd_volume_init)(id, SEL, const struct statfs *, unsigned int, id);
static unsigned int (*original_fpd_volume_role)(id, SEL, const struct statfs *);
static bool (*original_fpd_low_disk_space)(id, SEL);
static uintptr_t desktop_base;
static dispatch_once_t boot_once;
static dispatch_once_t local_url_once;
static CFArrayRef local_storage_urls;
static CFStringRef local_provider_domain_id;
static CFStringRef fp_action_import_here;
static char active_local_root[1024] = "/private/var/mobile/Documents";
static bool logged_local_root;
static bool logged_fp_item;
static _Thread_local bool use_local_storage_urls;
static _Thread_local bool in_fp_item;
static _Thread_local bool in_node_perms;
static bool have_boot_node;
static bool var_on_ramfs;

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

static void
record_local_domain_id(id domain)
{
	if (local_provider_domain_id != NULL || domain == nil) {
		return;
	}
	bool (*supports)(id, SEL, SEL) = (bool (*)(id, SEL, SEL))objc_msgSend;
	id (*get)(id, SEL) = (id (*)(id, SEL))objc_msgSend;
	SEL identifier_sel = sel_registerName("identifier");
	if (!supports(domain, sel_registerName("respondsToSelector:"), identifier_sel)) {
		return;
	}
	CFStringRef ident = (CFStringRef)get(domain, identifier_sel);
	if (ident != NULL && CFGetTypeID(ident) == CFStringGetTypeID() && CFStringGetLength(ident) > 0) {
		local_provider_domain_id = CFStringCreateCopy(NULL, ident);
	}
}

static bool
is_local_docs_path(const char *path)
{
	if (path == NULL) {
		return false;
	}
	return strcmp(path, "/private/var/mobile/Documents") == 0 ||
	    strncmp(path, "/private/var/mobile/Documents/", 30) == 0 ||
	    strcmp(path, "/var/mobile/Documents") == 0 ||
	    strncmp(path, "/var/mobile/Documents/", 22) == 0;
}

static bool
is_local_mobile_path(const char *path)
{
	if (path == NULL) {
		return false;
	}
	return strncmp(path, "/private/var/mobile/", 20) == 0 ||
	    strncmp(path, "/var/mobile/", 12) == 0;
}

static bool
url_to_path(id url_obj, char *buf, size_t size)
{
	if (url_obj == nil || CFGetTypeID((CFTypeRef)url_obj) != CFURLGetTypeID()) {
		return false;
	}
	return CFURLGetFileSystemRepresentation((CFURLRef)url_obj, true, (UInt8 *)buf, (CFIndex)size);
}

static bool
is_local_storage_path(const char *path)
{
	if (path == NULL) {
		return false;
	}
	if (is_local_docs_path(path)) {
		return true;
	}
	size_t rlen = strlen(active_local_root);
	if (rlen > 0 && strncmp(path, active_local_root, rlen) == 0 &&
	    (path[rlen] == '\0' || path[rlen] == '/')) {
		return true;
	}
	return false;
}

static bool
is_local_provider_id_str(CFStringRef ident)
{
	if (ident == NULL || CFGetTypeID(ident) != CFStringGetTypeID()) {
		return false;
	}
	return CFEqual(ident, CFSTR("com.apple.FileProvider.LocalStorage")) ||
	    CFStringHasPrefix(ident, CFSTR("com.apple.FileProvider.LocalStorage:"));
}

static bool
resolve_fp_item_path(id item, char *buf, size_t size)
{
	if (item == nil) {
		return false;
	}
	id url = ((id (*)(id, SEL))objc_msgSend)(item, sel_registerName("fileURL"));
	if (url_to_path(url, buf, size)) {
		return true;
	}
	CFStringRef domain_id = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(
	    item, sel_registerName("providerDomainID"));
	if (!is_local_provider_id_str(domain_id)) {
		return false;
	}
	CFStringRef item_id = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(
	    item, sel_registerName("itemIdentifier"));
	if (item_id == NULL || CFGetTypeID(item_id) != CFStringGetTypeID()) {
		return false;
	}
	if (CFEqual(item_id, CFSTR("NSFileProviderRootContainerItemIdentifier"))) {
		strlcpy(buf, active_local_root, size);
		return true;
	}
	char id_buf[1024];
	if (CFStringGetCString(item_id, id_buf, sizeof(id_buf), kCFStringEncodingUTF8) && id_buf[0] == '/') {
		strlcpy(buf, id_buf, size);
		return true;
	}
	return false;
}

static id
make_local_fp_item(const char *path)
{
	Class item_cls = objc_getClass("FPItem");
	if (item_cls == Nil) {
		if (dlopen("/System/Library/Frameworks/FileProvider.framework/FileProvider",
		    RTLD_LAZY | RTLD_LOCAL) != NULL) {
			item_cls = objc_getClass("FPItem");
		}
	}
	if (item_cls == Nil) {
		return nil;
	}
	size_t len = strlen(path);
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)len, true);
	if (url == NULL) {
		return nil;
	}
	bool is_root = strcmp(path, "/private/var/mobile/Documents") == 0 ||
	    strcmp(path, "/var/mobile/Documents") == 0 ||
	    strcmp(path, active_local_root) == 0;
	CFStringRef domain_id = local_provider_domain_id != NULL ?
	    local_provider_domain_id : CFSTR("com.apple.FileProvider.LocalStorage");
	CFStringRef item_id = is_root ?
	    CFRetain(CFSTR("NSFileProviderRootContainerItemIdentifier")) :
	    CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
	CFStringRef parent_id = NULL;
	const char *slash = strrchr(path, '/');
	const char *base = (slash != NULL && slash[1] != '\0') ? slash + 1 : "Documents";
	if (is_root || slash == NULL || slash == path) {
		parent_id = CFRetain(CFSTR("NSFileProviderRootContainerItemIdentifier"));
	} else {
		char parent_buf[1024];
		size_t plen = (size_t)(slash - path);
		if (plen >= sizeof(parent_buf)) {
			plen = sizeof(parent_buf) - 1;
		}
		memcpy(parent_buf, path, plen);
		parent_buf[plen] = '\0';
		if (strcmp(parent_buf, "/private/var/mobile/Documents") == 0 ||
		    strcmp(parent_buf, "/var/mobile/Documents") == 0 ||
		    strcmp(parent_buf, active_local_root) == 0) {
			parent_id = CFRetain(CFSTR("NSFileProviderRootContainerItemIdentifier"));
		} else {
			parent_id = CFStringCreateWithCString(NULL, parent_buf, kCFStringEncodingUTF8);
		}
	}
	CFStringRef filename = CFStringCreateWithCString(NULL, base, kCFStringEncodingUTF8);
	id item = nil;
	if (item_id != NULL && parent_id != NULL && filename != NULL) {
		id alloc = ((id (*)(id, SEL))objc_msgSend)((id)item_cls, sel_registerName("alloc"));
		item = ((id (*)(id, SEL, id, id, id, id, bool))objc_msgSend)(
		    alloc,
		    sel_registerName("initWithProviderDomainID:itemIdentifier:parentItemIdentifier:filename:isDirectory:"),
		    (id)domain_id, (id)item_id, (id)parent_id, (id)filename, true);
		if (item != nil) {
			((void (*)(id, SEL, id))objc_msgSend)(item, sel_registerName("setFileURL:"), (id)url);
			((void (*)(id, SEL, uint64_t))objc_msgSend)(item, sel_registerName("setCapabilities:"), 0x3fULL);
		}
	}
	if (filename != NULL) {
		CFRelease(filename);
	}
	if (parent_id != NULL) {
		CFRelease(parent_id);
	}
	if (item_id != NULL) {
		CFRelease(item_id);
	}
	CFRelease(url);
	return item;
}

static id
provider_storage_urls(id self, SEL selector)
{
	id urls = original_storage_urls(self, selector);
	bool is_local = is_local_storage_domain(self);
	if (is_local) {
		record_local_domain_id(self);
	}
	id chosen = urls;
	if (local_storage_urls != NULL && (use_local_storage_urls || is_local)) {
		if (use_local_storage_urls || !first_url_accessible(urls)) {
			chosen = (id)local_storage_urls;
			strlcpy(active_local_root, "/private/var/mobile/Documents", sizeof(active_local_root));
		} else if (urls != nil && CFGetTypeID((CFTypeRef)urls) == CFArrayGetTypeID() &&
		    CFArrayGetCount((CFArrayRef)urls) > 0) {
			char p[1024];
			id u0 = (id)CFArrayGetValueAtIndex((CFArrayRef)urls, 0);
			if (url_to_path(u0, p, sizeof(p))) {
				strlcpy(active_local_root, p, sizeof(active_local_root));
			}
		}
		if (!logged_local_root) {
			logged_local_root = true;
			char dbuf[128] = "(none)";
			if (local_provider_domain_id != NULL) {
				CFStringGetCString(local_provider_domain_id, dbuf, sizeof(dbuf), kCFStringEncodingUTF8);
			}
			log_msg("hakios-files: local root %s (domain %s)\n", active_local_root, dbuf);
		}
	}
	return chosen;
}

static bool
provider_transient_urls(id self, SEL selector)
{
	if (local_storage_urls != NULL && is_local_storage_domain(self)) {
		return false;
	}
	return original_transient_urls(self, selector);
}

static bool
provider_read_only(id self, SEL selector)
{
	if (local_storage_urls != NULL && is_local_storage_domain(self)) {
		return false;
	}
	return original_domain_read_only(self, selector);
}

static bool
provider_needs_auth(id self, SEL selector)
{
	if (local_storage_urls != NULL && is_local_storage_domain(self)) {
		return false;
	}
	return original_domain_needs_auth(self, selector);
}

static id
fallback_fp_item_for_node(id self)
{
	if (in_fp_item || self == nil) {
		return nil;
	}
	in_fp_item = true;
	id url = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("fileURL"));
	in_fp_item = false;
	char path[1024];
	if (!url_to_path(url, path, sizeof(path)) || !is_local_storage_path(path)) {
		return nil;
	}
	struct stat st;
	if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
		return nil;
	}
	id item = make_local_fp_item(path);
	if (item == nil) {
		return nil;
	}
	return ((id (*)(id, SEL))objc_msgSend)(item, sel_registerName("autorelease"));
}

static void
ensure_local_item_writable(id node, id item)
{
	if (item == nil) {
		return;
	}
	id url = ((id (*)(id, SEL))objc_msgSend)(item, sel_registerName("fileURL"));
	if (url == nil && node != nil && !in_fp_item) {
		in_fp_item = true;
		id node_url = ((id (*)(id, SEL))objc_msgSend)(node, sel_registerName("fileURL"));
		in_fp_item = false;
		if (node_url != nil) {
			((void (*)(id, SEL, id))objc_msgSend)(item, sel_registerName("setFileURL:"), node_url);
		}
	}
	uint64_t caps = ((uint64_t (*)(id, SEL))objc_msgSend)(item, sel_registerName("capabilities"));
	if ((caps & 0x2ULL) == 0) {
		((void (*)(id, SEL, uint64_t))objc_msgSend)(item, sel_registerName("setCapabilities:"), caps | 0x3fULL);
	}
}

static id
local_node_fp_item(id self, SEL selector)
{
	id item = original_local_fp_item(self, selector);
	if (!logged_fp_item) {
		logged_fp_item = true;
		id url = item != nil ? ((id (*)(id, SEL))objc_msgSend)(item, sel_registerName("fileURL")) : nil;
		log_msg("hakios-files: local_node_fp_item orig=%d fileURL=%d\n", item != nil ? 1 : 0, url != nil ? 1 : 0);
	}
	if (item != nil) {
		ensure_local_item_writable(self, item);
		return item;
	}
	return fallback_fp_item_for_node(self);
}

static id
ds_node_fp_item(id self, SEL selector)
{
	id item = original_ds_fp_item(self, selector);
	if (item != nil) {
		ensure_local_item_writable(self, item);
		return item;
	}
	return fallback_fp_item_for_node(self);
}

static bool
fp_item_can_perform(id self, SEL selector, id action)
{
	bool ok = original_fp_item_can_perform(self, selector, action);
	if (ok || self == nil || action == nil) {
		return ok;
	}
	if (fp_action_import_here != NULL && CFGetTypeID((CFTypeRef)action) == CFStringGetTypeID() &&
	    CFEqual((CFStringRef)action, fp_action_import_here)) {
		CFStringRef domain_id = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(
		    self, sel_registerName("providerDomainID"));
		bool is_folder = ((bool (*)(id, SEL))objc_msgSend)(self, sel_registerName("isFolder"));
		if (is_folder && is_local_provider_id_str(domain_id)) {
			return true;
		}
	}
	return false;
}

static unsigned int
ds_node_permissions(id self, SEL selector, unsigned int requested, id *error)
{
	unsigned int perms = original_node_perms(self, selector, requested, error);
	if (in_node_perms || (perms & requested) == requested) {
		return perms;
	}
	in_node_perms = true;
	id url = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("fileURL"));
	in_node_perms = false;
	char path[1024];
	if (url_to_path(url, path, sizeof(path)) && is_local_storage_path(path) &&
	    access(path, W_OK | X_OK) == 0) {
		if (error != NULL) {
			*error = nil;
		}
		return requested;
	}
	return perms;
}

static id
create_local_folder_for_op(id op, bool require_local_root)
{
	Class op_cls = objc_getClass("FPCreateFolderOperation");
	if (op == nil || op_cls == Nil) {
		return nil;
	}
	Ivar parent_ivar = class_getInstanceVariable(op_cls, "_parentItem");
	Ivar name_ivar = class_getInstanceVariable(op_cls, "_folderFilename");
	Ivar bounce_ivar = class_getInstanceVariable(op_cls, "_shouldBounceOnCollision");
	if (parent_ivar == NULL || name_ivar == NULL) {
		return nil;
	}
	id parent_item = object_getIvar(op, parent_ivar);
	id folder_name_obj = object_getIvar(op, name_ivar);
	bool bounce = bounce_ivar != NULL ?
	    (*(const uint8_t *)((const char *)op + ivar_getOffset(bounce_ivar)) != 0) : true;
	if (parent_item == nil || folder_name_obj == nil ||
	    CFGetTypeID((CFTypeRef)folder_name_obj) != CFStringGetTypeID()) {
		return nil;
	}
	char parent_path[1024];
	if (!resolve_fp_item_path(parent_item, parent_path, sizeof(parent_path))) {
		log_msg("hakios-files: createFolder could not resolve parent path\n");
		return nil;
	}
	if (require_local_root ? !is_local_storage_path(parent_path) : !is_local_mobile_path(parent_path)) {
		return nil;
	}
	if (access(parent_path, W_OK | X_OK) != 0) {
		log_msg("hakios-files: parent not writable %s (errno %d)\n", parent_path, errno);
		return nil;
	}
	char name_buf[256];
	if (!CFStringGetCString((CFStringRef)folder_name_obj, name_buf, sizeof(name_buf), kCFStringEncodingUTF8) ||
	    name_buf[0] == '\0' || strchr(name_buf, '/') != NULL) {
		return nil;
	}
	char child_path[1024];
	int n = snprintf(child_path, sizeof(child_path), "%s/%s", parent_path, name_buf);
	if (n <= 0 || (size_t)n >= sizeof(child_path)) {
		return nil;
	}
	if (mkdir(child_path, 0755) != 0) {
		if (errno != EEXIST || !bounce) {
			log_msg("hakios-files: mkdir %s failed (errno %d)\n", child_path, errno);
			return nil;
		}
		bool created = false;
		for (unsigned int i = 2; i < 1000; i++) {
			n = snprintf(child_path, sizeof(child_path), "%s/%s %u", parent_path, name_buf, i);
			if (n <= 0 || (size_t)n >= sizeof(child_path)) {
				return nil;
			}
			if (mkdir(child_path, 0755) == 0) {
				created = true;
				break;
			}
			if (errno != EEXIST) {
				log_msg("hakios-files: mkdir %s failed (errno %d)\n", child_path, errno);
				return nil;
			}
		}
		if (!created) {
			return nil;
		}
	}
	log_msg("hakios-files: created folder %s\n", child_path);
	return make_local_fp_item(child_path);
}

static void
create_folder_action_main(id self, SEL selector)
{
	id created = create_local_folder_for_op(self, true);
	if (created != nil) {
		((void (*)(id, SEL, id, id))objc_msgSend)(self, sel_registerName("finishWithResult:error:"),
		    created, nil);
		objc_release(created);
		return;
	}
	original_create_folder_main(self, selector);
}

static void
create_folder_finish(id self, SEL selector, id result, id error)
{
	if (result == nil && error != nil) {
		id created = create_local_folder_for_op(self, false);
		if (created != nil) {
			original_create_folder_finish(self, selector, created, nil);
			objc_release(created);
			return;
		}
		log_msg("hakios-files: createFolder failed\n");
	}
	original_create_folder_finish(self, selector, result, error);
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
	static const char downloads_path[] = "/private/var/mobile/Documents/Downloads";
	if (lstat(downloads_path, &st) != 0 && errno == ENOENT) {
		(void)mkdir(downloads_path, 0755);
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
	Method read_only = class_getInstanceMethod(domain_cls, sel_registerName("isReadOnly"));
	if (read_only != NULL) {
		original_domain_read_only = (bool (*)(id, SEL))method_getImplementation(read_only);
		method_setImplementation(read_only, (IMP)provider_read_only);
	}
	Method needs_auth = class_getInstanceMethod(domain_cls, sel_registerName("needsAuthentication"));
	if (needs_auth != NULL) {
		original_domain_needs_auth = (bool (*)(id, SEL))method_getImplementation(needs_auth);
		method_setImplementation(needs_auth, (IMP)provider_needs_auth);
	}
	Class create_cls = objc_getClass("FPCreateFolderOperation");
	if (create_cls != Nil) {
		Method action_main = class_getInstanceMethod(create_cls, sel_registerName("actionMain"));
		if (action_main != NULL) {
			original_create_folder_main = (void (*)(id, SEL))method_getImplementation(action_main);
			method_setImplementation(action_main, (IMP)create_folder_action_main);
		}
		Method finish_m = class_getInstanceMethod(create_cls, sel_registerName("finishWithResult:error:"));
		if (finish_m != NULL) {
			original_create_folder_finish = (void (*)(id, SEL, id, id))method_getImplementation(finish_m);
			method_setImplementation(finish_m, (IMP)create_folder_finish);
		}
	}
	CFStringRef *import_sym = (CFStringRef *)dlsym(RTLD_DEFAULT, "FPActionImportHere");
	if (import_sym != NULL && *import_sym != NULL) {
		fp_action_import_here = *import_sym;
	}
	Class item_cls = objc_getClass("FPItem");
	if (item_cls != Nil) {
		Method can_perform = class_getInstanceMethod(item_cls, sel_registerName("canPerform:"));
		if (can_perform == NULL) {
			(void)dlopen("/System/Library/PrivateFrameworks/DocumentManagerCore.framework/DocumentManagerCore",
			    RTLD_LAZY | RTLD_LOCAL);
			can_perform = class_getInstanceMethod(item_cls, sel_registerName("canPerform:"));
		}
		if (can_perform != NULL) {
			original_fp_item_can_perform = (bool (*)(id, SEL, id))method_getImplementation(can_perform);
			method_setImplementation(can_perform, (IMP)fp_item_can_perform);
		}
	}
	log_msg("hakios-files: using local Documents folder\n");
}

static id
local_storage_node(id self, SEL selector, id display_name, id domain)
{
	if (is_local_storage_domain(domain)) {
		record_local_domain_id(domain);
	}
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
	id vol = nil;
	bool patched_var = sfs != NULL && strcmp(sfs->f_mntonname, "/private/var") == 0 &&
	    (strcmp(sfs->f_fstypename, "hfs") == 0 || strcmp(sfs->f_fstypename, "ramfs") == 0);
	if (patched_var) {
		struct statfs patched = *sfs;
		strlcpy(patched.f_fstypename, "apfs", sizeof(patched.f_fstypename));
		patched.f_flags |= MNT_LOCAL;
		patched.f_flags &= ~(uint32_t)(MNT_RDONLY | MNT_QUARANTINE);
		vol = original_fpd_volume_init(self, selector, &patched, role, volume_manager);
	} else {
		vol = original_fpd_volume_init(self, selector, sfs, role, volume_manager);
	}
	if (patched_var && vol != nil) {
		id uuid = ((id (*)(id, SEL))objc_msgSend)(vol, sel_registerName("uuid"));
		if (uuid == nil) {
			Class uuid_cls = objc_getClass("NSUUID");
			Ivar uuid_ivar = class_getInstanceVariable(object_getClass(vol), "_uuid");
			if (uuid_cls != Nil && uuid_ivar != NULL) {
				id alloc = ((id (*)(id, SEL))objc_msgSend)((id)uuid_cls, sel_registerName("alloc"));
				id fallback = ((id (*)(id, SEL, id))objc_msgSend)(
				    alloc, sel_registerName("initWithUUIDString:"),
				    (id)CFSTR("00000000-0000-0000-0000-000000000001"));
				if (fallback != nil) {
					object_setIvar(vol, uuid_ivar, fallback);
				}
			}
		}
	}
	return vol;
}

static unsigned int
fpd_volume_role(id self, SEL selector, const struct statfs *sfs)
{
	if (sfs != NULL && strcmp(sfs->f_mntonname, "/private/var") == 0 &&
	    (strcmp(sfs->f_fstypename, "hfs") == 0 || strcmp(sfs->f_fstypename, "ramfs") == 0)) {
		return 1;
	}
	return original_fpd_volume_role(self, selector, sfs);
}

static bool
fpd_volume_low_disk_space(id self, SEL selector)
{
	if (var_on_ramfs && self != nil) {
		CFStringRef root = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("root"));
		if (root != NULL && CFGetTypeID(root) == CFStringGetTypeID() &&
		    CFEqual(root, CFSTR("/private/var"))) {
			return false;
		}
	}
	return original_fpd_low_disk_space(self, selector);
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
	Method role_m = class_getClassMethod(volume_cls, sel_registerName("volumeRoleForStatFS:"));
	if (role_m != NULL) {
		original_fpd_volume_role = (unsigned int (*)(id, SEL, const struct statfs *))method_getImplementation(role_m);
		method_setImplementation(role_m, (IMP)fpd_volume_role);
	}
	Method low_m = class_getInstanceMethod(volume_cls, sel_registerName("isInLowDiskSpaceState"));
	if (low_m != NULL) {
		original_fpd_low_disk_space = (bool (*)(id, SEL))method_getImplementation(low_m);
		method_setImplementation(low_m, (IMP)fpd_volume_low_disk_space);
	}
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
	var_on_ramfs = strcmp(volume.f_fstypename, "ramfs") == 0;
	const char *prog = getprogname();
	if (prog != NULL && strcmp(prog, "fileproviderd") == 0) {
		install_fpd_volume_hook();
		return;
	}
	dispatch_once_f(&local_url_once, NULL, prepare_local_url);
	if (prog != NULL && strcmp(prog, "com.apple.DocumentManagerCore.Downloads") == 0) {
		return;
	}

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
	Method local_fp_item = class_getInstanceMethod(local_storage, sel_registerName("fpItem"));
	if (local_fp_item != NULL) {
		original_local_fp_item = (id (*)(id, SEL))method_getImplementation(local_fp_item);
		method_setImplementation(local_fp_item, (IMP)local_node_fp_item);
	}
	Class ds_node = objc_getClass("FIDSNode");
	if (ds_node != Nil) {
		Method ds_fp_item = class_getInstanceMethod(ds_node, sel_registerName("fpItem"));
		if (ds_fp_item != NULL) {
			original_ds_fp_item = (id (*)(id, SEL))method_getImplementation(ds_fp_item);
			method_setImplementation(ds_fp_item, (IMP)ds_node_fp_item);
		}
		Method perms_m = class_getInstanceMethod(ds_node, sel_registerName("nodePermissions:error:"));
		if (perms_m != NULL) {
			original_node_perms = (unsigned int (*)(id, SEL, unsigned int, id *))method_getImplementation(perms_m);
			method_setImplementation(perms_m, (IMP)ds_node_permissions);
		}
	}
}
