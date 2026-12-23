#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <os/log.h>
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
#include <time.h>
#include <unistd.h>

typedef void __attribute__((swiftcall)) copy_boot_node_fn(
    void **node __attribute__((swift_indirect_result)));

extern int __cxa_guard_acquire(uint64_t *);
extern void __cxa_guard_release(uint64_t *);
extern void objc_release(id);
extern id objc_autorelease(id);
extern id objc_retain(id);

struct text_range {
	uint64_t location;
	uint64_t length;
};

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
static void (*original_rename_main)(id, SEL);
static void (*original_rename_finish)(id, SEL, id, id);
static id (*original_rename_init_name)(id, SEL, id, id);
static id (*original_rename_init_display)(id, SEL, id, id);
static id (*original_rename_init_file)(id, SEL, id, id);
static void (*original_rename_op_main)(id, SEL);
static bool (*original_node_can_perform)(id, SEL, id);
static id (*original_eligible_policy)(id, SEL, id, uint64_t);
static id (*original_eligible_domain)(id, SEL, id, id);
static void (*original_schedule_action)(id, SEL, id);
static void (*original_spi_rename_async)(id, SEL, id, id, id);
static id (*original_spi_rename_sync)(id, SEL, id, id, id *);
static void (*original_node_fetch_fp_item)(id, SEL, void (^)(id, id));
static void (*original_fetch_item_for_url)(id, SEL, id, void (^)(id, id));
static id (*original_item_for_url)(id, SEL, id, id *);
static bool (*original_is_cloud_item)(id, SEL);
static void (*original_fetch_url_for_item)(id, SEL, id, void (^)(id, id));
static void (*original_fetch_url_creating)(id, SEL, id, bool, void (^)(id, id));
static void (*original_rename_text_end)(id, SEL);
static void (*original_rename_overlay_tap)(id, SEL);
static bool (*original_validate_file_name)(id, SEL, id, id *);
static bool mirror_os_log;
static bool is_files_app;
static void (*original_rename_text_moved)(id, SEL);
static void (*original_ui_action_perform)(id, SEL, id, id);
static void (*original_ui_action_perform_target)(id, SEL, id);
static int ui_action_depth;
static bool rename_handler_fired;
static id (*original_browser_action_unresolved)(id, SEL, id, id, id);
static id (*original_browser_action_resolved)(id, SEL, id, id, id);
static id (*original_browser_action_availability)(id, SEL, id, id, int64_t, id);
static CFStringRef browser_rename_identifier;
static char prompt_path[1024];
static unsigned int prompt_generation;
static bool inline_began;
static bool (*original_rename_text_should_change)(id, SEL, id, struct text_range, id);
static char rename_candidate[1024];
static time_t rename_candidate_time;
static id rename_text_view;
static char rename_old_text[256];
static char inline_old_path[1024];
static char inline_new_path[1024];
static bool inline_op_seen;
static unsigned int inline_generation;
static uint64_t diag_seen[256];
static char rename_item_assoc_key;
static char rename_name_assoc_key;
static id (*original_fpd_volume_init)(id, SEL, const struct statfs *, unsigned int, id);
static unsigned int (*original_fpd_volume_role)(id, SEL, const struct statfs *);
static bool (*original_fpd_low_disk_space)(id, SEL);
static uintptr_t desktop_base;
static dispatch_once_t boot_once;
static dispatch_once_t local_url_once;
static CFArrayRef local_storage_urls;
static CFStringRef local_provider_domain_id;
static CFStringRef fp_action_import_here;
static CFStringRef fp_action_rename;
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
	char line[512];
	va_list args;
	va_start(args, fmt);
	int n = vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	if (n <= 0) {
		return;
	}
	size_t len;
	if (n < (int)sizeof(line)) {
		len = (size_t)n;
	} else {
		len = sizeof(line) - 1;
		line[len - 1] = '\n';
	}
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	(void)write(fd >= 0 ? fd : STDERR_FILENO, line, len);
	if (fd >= 0) {
		close(fd);
	}
}

static bool
diag_first(const char *tag, const char *path, uint64_t value)
{
	uint64_t h = 1469598103934665603ULL;
	for (const char *p = tag; p != NULL && *p != '\0'; p++) {
		h = (h ^ (uint8_t)*p) * 1099511628211ULL;
	}
	for (const char *p = path; p != NULL && *p != '\0'; p++) {
		h = (h ^ (uint8_t)*p) * 1099511628211ULL;
	}
	h = (h ^ value) * 1099511628211ULL;
	if (h == 0) {
		h = 1;
	}
	uint64_t *slot = &diag_seen[h % (sizeof(diag_seen) / sizeof(diag_seen[0]))];
	if (__atomic_load_n(slot, __ATOMIC_RELAXED) == h) {
		return false;
	}
	__atomic_store_n(slot, h, __ATOMIC_RELAXED);
	return true;
}

static const char *
cf_cstr(id obj, char *buf, size_t size)
{
	if (obj == nil || CFGetTypeID((CFTypeRef)obj) != CFStringGetTypeID() ||
	    !CFStringGetCString((CFStringRef)obj, buf, (CFIndex)size, kCFStringEncodingUTF8)) {
		strlcpy(buf, "(nil)", size);
	}
	return buf;
}

static void
note_rename_candidate(const char *path)
{
	strlcpy(rename_candidate, path, sizeof(rename_candidate));
	rename_candidate_time = time(NULL);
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

static const char *
strip_private_prefix(const char *path)
{
	if (path != NULL && strncmp(path, "/private/var/", 13) == 0) {
		return path + 8;
	}
	return path;
}

static bool
paths_equal_local(const char *a, const char *b)
{
	if (a == NULL || b == NULL) {
		return false;
	}
	return strcmp(strip_private_prefix(a), strip_private_prefix(b)) == 0;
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
	const char *np = strip_private_prefix(path);
	const char *nr = strip_private_prefix(active_local_root);
	size_t rlen = strlen(nr);
	if (rlen > 0 && strncmp(np, nr, rlen) == 0 &&
	    (np[rlen] == '\0' || np[rlen] == '/')) {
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
	CFStringRef parent_id = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(
	    item, sel_registerName("parentItemIdentifier"));
	CFStringRef name = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(item, sel_registerName("filename"));
	if (parent_id == NULL || CFGetTypeID(parent_id) != CFStringGetTypeID() ||
	    name == NULL || CFGetTypeID(name) != CFStringGetTypeID()) {
		return false;
	}
	char parent_buf[1024];
	if (CFEqual(parent_id, CFSTR("NSFileProviderRootContainerItemIdentifier"))) {
		strlcpy(parent_buf, active_local_root, sizeof(parent_buf));
	} else if (!CFStringGetCString(parent_id, parent_buf, sizeof(parent_buf), kCFStringEncodingUTF8) ||
	    parent_buf[0] != '/') {
		return false;
	}
	char name_buf[256];
	if (!CFStringGetCString(name, name_buf, sizeof(name_buf), kCFStringEncodingUTF8) ||
	    name_buf[0] == '\0' || strchr(name_buf, '/') != NULL) {
		return false;
	}
	char joined[1024];
	struct stat st;
	int n = snprintf(joined, sizeof(joined), "%s/%s", parent_buf, name_buf);
	if (n <= 0 || (size_t)n >= sizeof(joined) || lstat(joined, &st) != 0) {
		return false;
	}
	strlcpy(buf, joined, size);
	return true;
}

static bool
is_local_root_path(const char *path)
{
	return paths_equal_local(path, active_local_root) ||
	    paths_equal_local(path, "/private/var/mobile/Documents");
}

static bool
path_is_readonly_mount(const char *path)
{
	struct statfs sfs;
	return path != NULL && statfs(path, &sfs) == 0 && (sfs.f_flags & MNT_RDONLY) != 0;
}

static id
make_local_fp_item(const char *path, bool is_dir, off_t file_size)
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
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)len, is_dir);
	if (url == NULL) {
		return nil;
	}
	bool is_root = is_dir && (paths_equal_local(path, "/private/var/mobile/Documents") ||
	    paths_equal_local(path, active_local_root));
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
		if (paths_equal_local(parent_buf, "/private/var/mobile/Documents") ||
		    paths_equal_local(parent_buf, active_local_root)) {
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
		    (id)domain_id, (id)item_id, (id)parent_id, (id)filename, is_dir);
		if (item != nil) {
			((void (*)(id, SEL, id))objc_msgSend)(item, sel_registerName("setFileURL:"), (id)url);
			((void (*)(id, SEL, uint64_t))objc_msgSend)(item, sel_registerName("setCapabilities:"),
			    path_is_readonly_mount(path) ? 0x1ULL : 0x3fULL);
			if (!is_dir && is_files_app) {
				const char *ext = strrchr(base, '.');
				CFStringRef uti = CFSTR("public.data");
				if (ext != NULL) {
					if (strcasecmp(ext, ".ipa") == 0) {
						uti = CFSTR("com.apple.itunes.ipa");
					} else if (strcasecmp(ext, ".zip") == 0) {
						uti = CFSTR("public.zip-archive");
					} else if (strcasecmp(ext, ".deb") == 0) {
						uti = CFSTR("org.debian.deb-archive");
					} else if (strcasecmp(ext, ".png") == 0) {
						uti = CFSTR("public.png");
					} else if (strcasecmp(ext, ".jpg") == 0 || strcasecmp(ext, ".jpeg") == 0) {
						uti = CFSTR("public.jpeg");
					} else if (strcasecmp(ext, ".pdf") == 0) {
						uti = CFSTR("com.adobe.pdf");
					} else if (strcasecmp(ext, ".mp4") == 0) {
						uti = CFSTR("public.mpeg-4");
					} else if (strcasecmp(ext, ".txt") == 0) {
						uti = CFSTR("public.plain-text");
					}
				}
				bool (*supports)(id, SEL, SEL) = (bool (*)(id, SEL, SEL))objc_msgSend;
				SEL responds = sel_registerName("respondsToSelector:");
				SEL set_ct = sel_registerName("setContentType:");
				if (supports(item, responds, set_ct)) {
					Class ut_cls = objc_getClass("UTType");
					id ut = nil;
					if (ut_cls != Nil) {
						if (ext != NULL && ext[1] != '\0') {
							CFStringRef ext_cf = CFStringCreateWithCString(
							    NULL, ext + 1, kCFStringEncodingUTF8);
							if (ext_cf != NULL) {
								ut = ((id (*)(id, SEL, id))objc_msgSend)(
								    (id)ut_cls, sel_registerName("typeWithFilenameExtension:"),
								    (id)ext_cf);
								CFRelease(ext_cf);
							}
						}
						if (ut == nil) {
							ut = ((id (*)(id, SEL, id))objc_msgSend)(
							    (id)ut_cls, sel_registerName("typeWithIdentifier:"),
							    (id)uti);
						}
					}
					if (ut != nil) {
						((void (*)(id, SEL, id))objc_msgSend)(item, set_ct, ut);
					}
				}
				SEL set_ti = sel_registerName("setTypeIdentifier:");
				if (supports(item, responds, set_ti)) {
					((void (*)(id, SEL, id))objc_msgSend)(item, set_ti, (id)uti);
				}
			}
			if (!is_dir) {
				if (file_size >= 0) {
					int64_t sz = (int64_t)file_size;
					CFNumberRef num = CFNumberCreate(NULL, kCFNumberSInt64Type, &sz);
					if (num != NULL) {
						((void (*)(id, SEL, id))objc_msgSend)(item, sel_registerName("setDocumentSize:"), (id)num);
						CFRelease(num);
					}
				}
				((void (*)(id, SEL, bool))objc_msgSend)(item, sel_registerName("setDownloaded:"), true);
			}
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
	if (stat(path, &st) != 0 || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) {
		return nil;
	}
	id item = make_local_fp_item(path, S_ISDIR(st.st_mode), st.st_size);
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
			url = node_url;
		}
	}
	char path[1024];
	if (url_to_path(url, path, sizeof(path)) && path_is_readonly_mount(path)) {
		return;
	}
	uint64_t caps = ((uint64_t (*)(id, SEL))objc_msgSend)(item, sel_registerName("capabilities"));
	if (is_files_app ? (caps & 0x3fULL) != 0x3fULL : (caps & 0x2ULL) == 0) {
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
	if (self == nil || action == nil ||
	    CFGetTypeID((CFTypeRef)action) != CFStringGetTypeID()) {
		return ok;
	}
	bool is_import = fp_action_import_here != NULL &&
	    CFEqual((CFStringRef)action, fp_action_import_here);
	bool is_rename = is_files_app && fp_action_rename != NULL &&
	    CFEqual((CFStringRef)action, fp_action_rename);
	if (!is_import && !is_rename) {
		return ok;
	}
	CFStringRef domain_id = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(
	    self, sel_registerName("providerDomainID"));
	if (!is_local_provider_id_str(domain_id)) {
		return ok;
	}
	char path[1024];
	bool have_path = resolve_fp_item_path(self, path, sizeof(path));
	bool ret = ok;
	if (!ok) {
		ret = true;
		if (is_import && !((bool (*)(id, SEL))objc_msgSend)(self, sel_registerName("isFolder"))) {
			ret = false;
		} else if (have_path && path_is_readonly_mount(path)) {
			ret = false;
		} else if (is_rename && have_path && is_local_root_path(path)) {
			ret = false;
		}
	}
	if (is_rename && ret && have_path) {
		note_rename_candidate(path);
	}
	if (is_rename && diag_first("fpcan", have_path ? path : "(unresolved)", (ok ? 1U : 0U) | (ret ? 2U : 0U))) {
		log_msg("hakios-files: FPItem canPerform Rename %s orig=%d ret=%d\n",
		    have_path ? path : "(unresolved)", ok ? 1 : 0, ret ? 1 : 0);
	}
	return ret;
}

static bool
local_path_writable(const char *path)
{
	struct stat st;
	if (path == NULL || lstat(path, &st) != 0) {
		return false;
	}
	if (S_ISDIR(st.st_mode)) {
		return access(path, W_OK | X_OK) == 0;
	}
	if (access(path, W_OK) == 0) {
		return true;
	}
	const char *slash = strrchr(path, '/');
	if (slash != NULL && slash > path) {
		char parent[1024];
		size_t plen = (size_t)(slash - path);
		if (plen < sizeof(parent)) {
			memcpy(parent, path, plen);
			parent[plen] = '\0';
			return access(parent, W_OK | X_OK) == 0;
		}
	}
	return false;
}

static unsigned int
ds_node_permissions(id self, SEL selector, unsigned int requested, id *error)
{
	unsigned int perms = original_node_perms(self, selector, requested, error);
	if (in_node_perms) {
		return perms;
	}
	if (!is_files_app) {
		if ((perms & requested) == requested) {
			return perms;
		}
		in_node_perms = true;
		id node_url = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("fileURL"));
		in_node_perms = false;
		char node_path[1024];
		if (url_to_path(node_url, node_path, sizeof(node_path)) && is_local_storage_path(node_path) &&
		    access(node_path, W_OK | X_OK) == 0) {
			if (error != NULL) {
				*error = nil;
			}
			return requested;
		}
		return perms;
	}
	in_node_perms = true;
	id url = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("fileURL"));
	in_node_perms = false;
	char path[1024];
	if (!url_to_path(url, path, sizeof(path)) || !is_local_storage_path(path)) {
		return perms;
	}
	unsigned int result = perms;
	if ((perms & requested) != requested && local_path_writable(path)) {
		unsigned int grant = requested;
		if (strstr(path, "/.Trash/") == NULL) {
			grant &= ~0x800000U;
		}
		if (is_local_root_path(path)) {
			grant &= ~(0x1U | 0x2U | 0x200000U | 0x400000U);
		}
		if (grant != 0) {
			if (error != NULL) {
				*error = nil;
			}
			result = perms | grant;
		}
	}
	if (diag_first("perms", path, ((uint64_t)requested << 32) | result)) {
		log_msg("hakios-files: nodePermissions %s req=0x%x orig=0x%x ret=0x%x rename=%d\n",
		    path, requested, perms, result, (requested & 0x1U) != 0 ? (int)(result & 0x1U) : -1);
	}
	return result;
}

static bool
node_can_perform(id self, SEL selector, id action)
{
	bool ok = original_node_can_perform(self, selector, action);
	if (self == nil || action == nil || fp_action_rename == NULL ||
	    CFGetTypeID((CFTypeRef)action) != CFStringGetTypeID() ||
	    !CFEqual((CFStringRef)action, fp_action_rename)) {
		return ok;
	}
	id url = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("fileURL"));
	char path[1024];
	if (!url_to_path(url, path, sizeof(path)) || !is_local_storage_path(path)) {
		return ok;
	}
	bool ret = ok;
	if (!ok && !path_is_readonly_mount(path) && !is_local_root_path(path) && local_path_writable(path)) {
		ret = true;
	}
	if (ret) {
		note_rename_candidate(path);
	}
	if (diag_first("nodecan", path, (ok ? 1U : 0U) | (ret ? 2U : 0U))) {
		log_msg("hakios-files: FINode canPerform Rename %s orig=%d ret=%d\n", path, ok ? 1 : 0, ret ? 1 : 0);
	}
	return ret;
}

static bool
local_item_renamable(id item, char *path, size_t size)
{
	if (item == nil || !((bool (*)(id, SEL, SEL))objc_msgSend)(item, sel_registerName("respondsToSelector:"),
	    sel_registerName("providerDomainID"))) {
		return false;
	}
	CFStringRef domain_id = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(
	    item, sel_registerName("providerDomainID"));
	return is_local_provider_id_str(domain_id) && resolve_fp_item_path(item, path, size) &&
	    is_local_storage_path(path) && !path_is_readonly_mount(path) && !is_local_root_path(path) &&
	    local_path_writable(path);
}

static id
eligible_add_rename(id actions, id items)
{
	if (fp_action_rename == NULL || items == nil || CFGetTypeID((CFTypeRef)items) != CFArrayGetTypeID() ||
	    CFArrayGetCount((CFArrayRef)items) != 1) {
		return actions;
	}
	id item = (id)CFArrayGetValueAtIndex((CFArrayRef)items, 0);
	char path[1024];
	if (!local_item_renamable(item, path, sizeof(path))) {
		return actions;
	}
	bool had = actions != nil && ((bool (*)(id, SEL, id))objc_msgSend)(
	    actions, sel_registerName("containsObject:"), (id)fp_action_rename);
	note_rename_candidate(path);
	if (diag_first("eligible", path, had ? 1U : 0U)) {
		log_msg("hakios-files: eligibleActions %s rename=%d added=%d\n", path, had ? 1 : 0, had ? 0 : 1);
	}
	if (had) {
		return actions;
	}
	id set = nil;
	if (actions != nil) {
		set = ((id (*)(id, SEL))objc_msgSend)(actions, sel_registerName("mutableCopy"));
	} else {
		Class set_cls = objc_getClass("NSMutableSet");
		if (set_cls != Nil) {
			set = ((id (*)(id, SEL))objc_msgSend)(
			    ((id (*)(id, SEL))objc_msgSend)((id)set_cls, sel_registerName("alloc")), sel_registerName("init"));
		}
	}
	if (set == nil) {
		return actions;
	}
	((void (*)(id, SEL, id))objc_msgSend)(set, sel_registerName("addObject:"), (id)fp_action_rename);
	return ((id (*)(id, SEL))objc_msgSend)(set, sel_registerName("autorelease"));
}

static id
eligible_actions_policy(id self, SEL selector, id items, uint64_t policy)
{
	return eligible_add_rename(original_eligible_policy(self, selector, items, policy), items);
}

static id
eligible_actions_domain(id self, SEL selector, id items, id domain)
{
	return eligible_add_rename(original_eligible_domain(self, selector, items, domain), items);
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
	return make_local_fp_item(child_path, true, 0);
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

static id
rename_init_common(id (*orig)(id, SEL, id, id), id self, SEL selector, id item, id name)
{
	id op = orig(self, selector, item, name);
	char path[1024];
	char name_buf[256];
	if (!resolve_fp_item_path(item, path, sizeof(path))) {
		strlcpy(path, "(unresolved)", sizeof(path));
	}
	log_msg("hakios-files: rename op %s %s item=%s name=%s\n", op != nil ? object_getClassName(op) : "(nil)",
	    sel_getName(selector), path, cf_cstr(name, name_buf, sizeof(name_buf)));
	if (inline_old_path[0] != '\0' && paths_equal_local(path, inline_old_path)) {
		inline_op_seen = true;
	}
	if (op != nil) {
		if (item != nil) {
			objc_setAssociatedObject(op, &rename_item_assoc_key, item, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		}
		if (name != nil) {
			objc_setAssociatedObject(op, &rename_name_assoc_key, name, OBJC_ASSOCIATION_COPY_NONATOMIC);
		}
	}
	return op;
}

static id
rename_init_name(id self, SEL selector, id item, id name)
{
	return rename_init_common(original_rename_init_name, self, selector, item, name);
}

static id
rename_init_display(id self, SEL selector, id item, id name)
{
	return rename_init_common(original_rename_init_display, self, selector, item, name);
}

static id
rename_init_file(id self, SEL selector, id item, id name)
{
	return rename_init_common(original_rename_init_file, self, selector, item, name);
}

static id
rename_local_item_for_op(id op, bool require_local_root)
{
	Class op_cls = objc_getClass("FPRenameOperation");
	if (op == nil || op_cls == Nil) {
		return nil;
	}
	id src_item = nil;
	id new_name_obj = nil;
	Ivar item_ivar = class_getInstanceVariable(op_cls, "_item");
	if (item_ivar != NULL) {
		src_item = object_getIvar(op, item_ivar);
	}
	Ivar name_ivar = class_getInstanceVariable(op_cls, "_newName");
	if (name_ivar == NULL) {
		name_ivar = class_getInstanceVariable(op_cls, "_newFileName");
	}
	if (name_ivar == NULL) {
		name_ivar = class_getInstanceVariable(op_cls, "_newDisplayName");
	}
	if (name_ivar != NULL) {
		new_name_obj = object_getIvar(op, name_ivar);
	}
	if (src_item == nil) {
		src_item = objc_getAssociatedObject(op, &rename_item_assoc_key);
	}
	if (new_name_obj == nil) {
		new_name_obj = objc_getAssociatedObject(op, &rename_name_assoc_key);
	}
	if (src_item == nil || new_name_obj == nil ||
	    CFGetTypeID((CFTypeRef)new_name_obj) != CFStringGetTypeID()) {
		log_msg("hakios-files: local rename skipped (item %d, name %d)\n", src_item != nil ? 1 : 0,
		    new_name_obj != nil ? 1 : 0);
		return nil;
	}
	char old_path[1024];
	if (!resolve_fp_item_path(src_item, old_path, sizeof(old_path))) {
		log_msg("hakios-files: local rename skipped (item path unresolved)\n");
		return nil;
	}
	if (require_local_root ? !is_local_storage_path(old_path) : !is_local_mobile_path(old_path)) {
		log_msg("hakios-files: local rename skipped (%s not local)\n", old_path);
		return nil;
	}
	char new_name[256];
	if (!CFStringGetCString((CFStringRef)new_name_obj, new_name, sizeof(new_name), kCFStringEncodingUTF8) ||
	    new_name[0] == '\0' || strchr(new_name, '/') != NULL) {
		log_msg("hakios-files: local rename skipped (bad name for %s)\n", old_path);
		return nil;
	}
	const char *slash = strrchr(old_path, '/');
	if (slash == NULL || slash == old_path) {
		return nil;
	}
	char new_path[1024];
	int n = snprintf(new_path, sizeof(new_path), "%.*s/%s", (int)(slash - old_path), old_path, new_name);
	if (n <= 0 || (size_t)n >= sizeof(new_path)) {
		return nil;
	}
	if (strcmp(old_path, new_path) != 0) {
		struct stat old_st;
		struct stat new_st;
		if (lstat(old_path, &old_st) != 0) {
			log_msg("hakios-files: local rename %s missing (errno %d)\n", old_path, errno);
			return nil;
		}
		if (lstat(new_path, &new_st) == 0 &&
		    (old_st.st_ino != new_st.st_ino || old_st.st_dev != new_st.st_dev)) {
			log_msg("hakios-files: local rename %s -> %s target exists\n", old_path, new_path);
			return nil;
		}
		if (rename(old_path, new_path) != 0) {
			log_msg("hakios-files: rename %s -> %s failed (errno %d)\n", old_path, new_path, errno);
			return nil;
		}
	}
	struct stat st;
	if (stat(new_path, &st) != 0) {
		return nil;
	}
	log_msg("hakios-files: local rename %s -> %s\n", old_path, new_path);
	return make_local_fp_item(new_path, S_ISDIR(st.st_mode), st.st_size);
}

static void
rename_op_main(id self, SEL selector)
{
	log_msg("hakios-files: rename op main %s\n", object_getClassName(self));
	id renamed = rename_local_item_for_op(self, true);
	if (renamed != nil) {
		((void (*)(id, SEL, id, id))objc_msgSend)(self, sel_registerName("finishWithResult:error:"),
		    renamed, nil);
		objc_release(renamed);
		return;
	}
	original_rename_op_main(self, selector);
}

static void
rename_action_main(id self, SEL selector)
{
	log_msg("hakios-files: rename op actionMain %s\n", object_getClassName(self));
	id renamed = rename_local_item_for_op(self, true);
	if (renamed != nil) {
		((void (*)(id, SEL, id, id))objc_msgSend)(self, sel_registerName("finishWithResult:error:"),
		    renamed, nil);
		objc_release(renamed);
		return;
	}
	original_rename_main(self, selector);
}

static void
rename_finish(id self, SEL selector, id result, id error)
{
	char dom[64] = "(none)";
	long long code = 0;
	if (error != nil) {
		cf_cstr(((id (*)(id, SEL))objc_msgSend)(error, sel_registerName("domain")), dom, sizeof(dom));
		code = (long long)((int64_t (*)(id, SEL))objc_msgSend)(error, sel_registerName("code"));
	}
	log_msg("hakios-files: rename op finish result=%d err=%s:%lld\n", result != nil ? 1 : 0, dom, code);
	if (result == nil && error != nil) {
		id renamed = rename_local_item_for_op(self, false);
		if (renamed != nil) {
			original_rename_finish(self, selector, renamed, nil);
			objc_release(renamed);
			return;
		}
		log_msg("hakios-files: rename failed\n");
	}
	original_rename_finish(self, selector, result, error);
}

static void
schedule_action(id self, SEL selector, id action)
{
	Class rename_cls = objc_getClass("FPRenameOperation");
	if (action != nil && rename_cls != Nil &&
	    ((bool (*)(id, SEL, Class))objc_msgSend)(action, sel_registerName("isKindOfClass:"), rename_cls)) {
		log_msg("hakios-files: scheduleAction %s\n", object_getClassName(action));
	}
	original_schedule_action(self, selector, action);
}

static void
log_spi_rename(const char *kind, id url, id name)
{
	char path[1024];
	char name_buf[256];
	if (!url_to_path(url, path, sizeof(path))) {
		strlcpy(path, "(nil)", sizeof(path));
	}
	log_msg("hakios-files: DOCRenameSupport %s %s name=%s\n", kind, path, cf_cstr(name, name_buf, sizeof(name_buf)));
}

static void
spi_rename_async(id self, SEL selector, id url, id name, id completion)
{
	log_spi_rename("async", url, name);
	original_spi_rename_async(self, selector, url, name, completion);
}

static id
spi_rename_sync(id self, SEL selector, id url, id name, id *error)
{
	log_spi_rename("sync", url, name);
	return original_spi_rename_sync(self, selector, url, name, error);
}

static void
error_parts(id error, char *dom, size_t size, long long *code)
{
	strlcpy(dom, "(none)", size);
	*code = 0;
	if (error != nil) {
		cf_cstr(((id (*)(id, SEL))objc_msgSend)(error, sel_registerName("domain")), dom, size);
		*code = (long long)((int64_t (*)(id, SEL))objc_msgSend)(error, sel_registerName("code"));
	}
}

static id
local_file_item_for_path(const char *path)
{
	struct stat st;
	if (path == NULL || !is_local_storage_path(path) || stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return nil;
	}
	return make_local_fp_item(path, false, st.st_size);
}

static void (^wrap_item_completion(const char *tag, const char *path, bool substitute,
    void (^completion)(id, id)))(id, id)
{
	char *saved = strdup(path);
	if (saved == NULL) {
		return Block_copy(completion);
	}
	return Block_copy(^(id item, id error) {
		id made = nil;
		if (item == nil && substitute) {
			made = local_file_item_for_path(saved);
		}
		char dom[64];
		long long code;
		error_parts(error, dom, sizeof(dom), &code);
		if (diag_first(tag, saved, (item != nil ? 1U : 0U) | (made != nil ? 2U : 0U) | ((uint64_t)code << 2))) {
			log_msg("hakios-files: %s %s item=%d err=%s:%lld local=%d\n", tag, saved, item != nil ? 1 : 0,
			    dom, code, made != nil ? 1 : 0);
		}
		completion(made != nil ? made : item, made != nil ? nil : error);
		if (made != nil) {
			objc_release(made);
		}
		free(saved);
	});
}

static void
node_fetch_fp_item(id self, SEL selector, void (^completion)(id, id))
{
	id url = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("fileURL"));
	char path[1024];
	if (completion == NULL || !url_to_path(url, path, sizeof(path)) || !is_local_storage_path(path)) {
		original_node_fetch_fp_item(self, selector, completion);
		return;
	}
	void (^wrapped)(id, id) = wrap_item_completion("FINode fetchFPItem", path, true, completion);
	original_node_fetch_fp_item(self, selector, wrapped);
	Block_release(wrapped);
}

static void
fetch_item_for_url(id self, SEL selector, id url, void (^completion)(id, id))
{
	char path[1024];
	if (completion == NULL || !url_to_path(url, path, sizeof(path)) || !is_local_storage_path(path)) {
		original_fetch_item_for_url(self, selector, url, completion);
		return;
	}
	void (^wrapped)(id, id) = wrap_item_completion("fetchItemForURL", path, true, completion);
	original_fetch_item_for_url(self, selector, url, wrapped);
	Block_release(wrapped);
}

/* A local file has its address already: the file provider daemon, which knows no such item, is not to be asked for it. */
static bool
answer_local_item_url(id item, void (^completion)(id, id))
{
	char path[1024];
	struct stat st;
	if (completion == NULL || !resolve_fp_item_path(item, path, sizeof(path)) || !is_local_storage_path(path) ||
	    stat(path, &st) != 0) {
		return false;
	}
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path),
	    S_ISDIR(st.st_mode));
	if (url == NULL) {
		return false;
	}
	if (diag_first("urlForItem", path, 0)) {
		log_msg("hakios-files: url of item %s answered here\n", path);
	}
	void (^reply)(id, id) = Block_copy(completion);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		reply((id)url, nil);
		CFRelease(url);
		Block_release(reply);
	});
	return true;
}

static void
fetch_url_for_item(id self, SEL selector, id item, void (^completion)(id, id))
{
	if (!answer_local_item_url(item, completion)) {
		original_fetch_url_for_item(self, selector, item, completion);
	}
}

static void
fetch_url_creating_placeholder(id self, SEL selector, id item, bool create, void (^completion)(id, id))
{
	if (!answer_local_item_url(item, completion)) {
		original_fetch_url_creating(self, selector, item, create, completion);
	}
}

/* iPadOS 18 takes every item that is downloaded for a cloud one, and a local file is */
static bool
fp_item_is_cloud(id self, SEL selector)
{
	CFStringRef domain = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("providerDomainID"));

	return !is_local_provider_id_str(domain) && original_is_cloud_item(self, selector);
}

static void
install_item_url_hooks(void)
{
	Class item = objc_getClass("FPItem");
	Method cloud = item != Nil ? class_getInstanceMethod(item, sel_registerName("isCloudItem")) : NULL;
	if (cloud != NULL) {
		original_is_cloud_item = (bool (*)(id, SEL))method_getImplementation(cloud);
		method_setImplementation(cloud, (IMP)fp_item_is_cloud);
	}
	Class manager = objc_getClass("FPItemManager");
	if (manager == Nil) {
		return;
	}
	Method m = class_getInstanceMethod(manager, sel_registerName("fetchURLForItem:completionHandler:"));
	if (m != NULL) {
		original_fetch_url_for_item = (void (*)(id, SEL, id, void (^)(id, id)))method_getImplementation(m);
		method_setImplementation(m, (IMP)fetch_url_for_item);
	}
	m = class_getInstanceMethod(manager, sel_registerName("fetchURLForItem:creatingPlaceholderIfMissing:completionHandler:"));
	if (m != NULL) {
		original_fetch_url_creating = (void (*)(id, SEL, id, bool, void (^)(id, id)))method_getImplementation(m);
		method_setImplementation(m, (IMP)fetch_url_creating_placeholder);
	}
}

static id
item_for_url(id self, SEL selector, id url, id *error)
{
	id item = original_item_for_url(self, selector, url, error);
	char path[1024];
	if (item != nil || !url_to_path(url, path, sizeof(path)) || !is_local_storage_path(path)) {
		return item;
	}
	char dom[64];
	long long code;
	error_parts(error != NULL ? *error : nil, dom, sizeof(dom), &code);
	id made = local_file_item_for_path(path);
	if (diag_first("itemForURL", path, (uint64_t)code | (made != nil ? 1ULL << 62 : 0))) {
		log_msg("hakios-files: itemForURL %s item=0 err=%s:%lld local=%d\n", path, dom, code, made != nil ? 1 : 0);
	}
	if (made == nil) {
		return nil;
	}
	if (error != NULL) {
		*error = nil;
	}
	return objc_autorelease(made);
}

static void
inline_fallback_check(void *context)
{
	if ((unsigned int)(uintptr_t)context != inline_generation || inline_old_path[0] == '\0') {
		return;
	}
	struct stat old_st;
	struct stat new_st;
	if (inline_op_seen) {
		log_msg("hakios-files: inline rename handled by Files for %s\n", inline_old_path);
	} else if (lstat(inline_old_path, &old_st) != 0) {
		log_msg("hakios-files: inline rename %s already gone\n", inline_old_path);
	} else if (lstat(inline_new_path, &new_st) == 0) {
		log_msg("hakios-files: inline rename fallback %s target exists\n", inline_new_path);
	} else if (rename(inline_old_path, inline_new_path) != 0) {
		log_msg("hakios-files: inline rename fallback %s -> %s failed (errno %d)\n", inline_old_path,
		    inline_new_path, errno);
	} else {
		log_msg("hakios-files: inline rename fallback %s -> %s\n", inline_old_path, inline_new_path);
	}
	inline_old_path[0] = '\0';
	inline_new_path[0] = '\0';
}

static void
inline_rename_commit(id text_view, const char *how)
{
	if (text_view == nil) {
		log_msg("hakios-files: inline rename %s without text view\n", how);
		return;
	}
	char new_text[256];
	cf_cstr(((id (*)(id, SEL))objc_msgSend)(text_view, sel_registerName("text")), new_text, sizeof(new_text));
	if (rename_candidate[0] == '\0' || time(NULL) - rename_candidate_time > 600) {
		log_msg("hakios-files: inline rename %s text=%s: no recent Rename candidate\n", how, new_text);
		return;
	}
	const char *slash = strrchr(rename_candidate, '/');
	if (slash == NULL || slash == rename_candidate) {
		return;
	}
	const char *base = slash + 1;
	const char *dot = strrchr(base, '.');
	size_t stem_len = dot != NULL && dot > base ? (size_t)(dot - base) : strlen(base);
	bool full = strcmp(rename_old_text, base) == 0;
	bool stem = !full && strlen(rename_old_text) == stem_len && strncmp(rename_old_text, base, stem_len) == 0;
	if (!full && !stem) {
		log_msg("hakios-files: inline rename %s old=%s does not match candidate %s\n", how, rename_old_text,
		    rename_candidate);
		return;
	}
	if (new_text[0] == '\0' || new_text[0] == '.' || strchr(new_text, '/') != NULL ||
	    strcmp(new_text, rename_old_text) == 0) {
		log_msg("hakios-files: inline rename %s unchanged or invalid name %s\n", how, new_text);
		return;
	}
	const char *new_dot = strrchr(new_text, '.');
	if (full && strcmp(new_dot != NULL && new_dot > new_text ? new_dot : "",
	    dot != NULL && dot > base ? dot : "") != 0) {
		log_msg("hakios-files: inline rename %s extension change %s -> %s left to Files\n", how, base, new_text);
		return;
	}
	char new_path[1024];
	int n = snprintf(new_path, sizeof(new_path), "%.*s/%s%s", (int)(slash - rename_candidate), rename_candidate,
	    new_text, stem && dot != NULL && dot > base ? dot : "");
	if (n <= 0 || (size_t)n >= sizeof(new_path)) {
		return;
	}
	strlcpy(inline_old_path, rename_candidate, sizeof(inline_old_path));
	strlcpy(inline_new_path, new_path, sizeof(inline_new_path));
	inline_op_seen = false;
	inline_generation++;
	log_msg("hakios-files: inline rename %s %s -> %s\n", how, inline_old_path, inline_new_path);
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(),
	    (void *)(uintptr_t)inline_generation, inline_fallback_check);
}

static void
capture_old_text(void *context)
{
	id text_view = (id)context;
	if (text_view == rename_text_view) {
		cf_cstr(((id (*)(id, SEL))objc_msgSend)(text_view, sel_registerName("text")), rename_old_text,
		    sizeof(rename_old_text));
		log_msg("hakios-files: inline rename began old=%s candidate=%s\n", rename_old_text,
		    rename_candidate[0] != '\0' ? rename_candidate : "(none)");
	}
	objc_release(text_view);
}

static void
rename_text_moved(id self, SEL selector)
{
	original_rename_text_moved(self, selector);
	id superview = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("superview"));
	if (superview != nil) {
		if (rename_text_view != self) {
			if (rename_text_view != nil) {
				objc_release(rename_text_view);
			}
			rename_text_view = objc_retain(self);
			inline_began = true;
			rename_old_text[0] = '\0';
			dispatch_async_f(dispatch_get_main_queue(), objc_retain(self), capture_old_text);
		}
	} else if (rename_text_view == self) {
		objc_release(rename_text_view);
		rename_text_view = nil;
	}
}

static bool
rename_text_should_change(id self, SEL selector, id text_view, struct text_range range, id text)
{
	if (text != nil && CFGetTypeID((CFTypeRef)text) == CFStringGetTypeID() &&
	    CFEqual((CFStringRef)text, CFSTR("\n"))) {
		inline_rename_commit(self, "return");
	}
	return original_rename_text_should_change(self, selector, text_view, range, text);
}

static void
rename_text_end(id self, SEL selector)
{
	log_msg("hakios-files: rename text view endEditing\n");
	original_rename_text_end(self, selector);
}

static bool
validate_file_name(id self, SEL selector, id name, id *error)
{
	bool ok = original_validate_file_name(self, selector, name, error);
	char name_buf[256];
	char dom[64];
	long long code;
	error_parts(ok || error == NULL ? nil : *error, dom, sizeof(dom), &code);
	log_msg("hakios-files: validateFileName %s ok=%d err=%s:%lld\n", cf_cstr(name, name_buf, sizeof(name_buf)),
	    ok ? 1 : 0, dom, code);
	return ok;
}

static void
rename_overlay_tap(id self, SEL selector)
{
	log_msg("hakios-files: rename overlay tapped\n");
	inline_rename_commit(rename_text_view, "overlay");
	original_rename_overlay_tap(self, selector);
}

static size_t
put_text(char *out, size_t size, size_t at, const char *text)
{
	while (text != NULL && *text != '\0' && at + 1 < size) {
		out[at++] = *text++;
	}
	out[at] = '\0';
	return at;
}

static void
format_os_log(const char *fmt, const uint8_t *buf, uint32_t size, char *out, size_t out_size)
{
	size_t at = 0;
	uint32_t pos = 2;
	unsigned count = buf != NULL && size >= 2 ? buf[1] : 0;
	unsigned used = 0;
	out[0] = '\0';
	for (const char *p = fmt; *p != '\0' && at + 1 < out_size; p++) {
		if (*p != '%') {
			out[at++] = *p;
			out[at] = '\0';
			continue;
		}
		p++;
		if (*p == '%') {
			at = put_text(out, out_size, at, "%");
			continue;
		}
		if (*p == '{') {
			while (*p != '\0' && *p != '}') {
				p++;
			}
			if (*p == '\0') {
				break;
			}
			p++;
		}
		while (*p != '\0' && strchr("-+ #0123456789.*lhqzjtL", *p) != NULL) {
			if (*p == '*' && used < count && pos + 2 <= size) {
				pos += 2 + buf[pos + 1];
				used++;
			}
			p++;
		}
		if (*p == '\0') {
			break;
		}
		const uint8_t *data = NULL;
		uint8_t len = 0;
		if (used < count && pos + 2 <= size) {
			len = buf[pos + 1];
			if (pos + 2 + len <= size) {
				data = buf + pos + 2;
			}
			pos += 2 + len;
			used++;
		}
		char tmp[256];
		tmp[0] = '\0';
		if (data == NULL) {
			strlcpy(tmp, "<?>", sizeof(tmp));
		} else if (*p == 's' && len == 8) {
			const char *s;
			memcpy(&s, data, sizeof(s));
			strlcpy(tmp, s != NULL ? s : "(null)", sizeof(tmp));
		} else if (*p == '@' && len == 8) {
			CFTypeRef obj;
			memcpy(&obj, data, sizeof(obj));
			CFStringRef desc = obj != NULL ? CFCopyDescription(obj) : NULL;
			if (desc == NULL || !CFStringGetCString(desc, tmp, sizeof(tmp), kCFStringEncodingUTF8)) {
				strlcpy(tmp, obj != NULL ? "<obj>" : "(null)", sizeof(tmp));
			}
			if (desc != NULL) {
				CFRelease(desc);
			}
		} else if (strchr("eEfgG", *p) != NULL && len == 8) {
			double d;
			memcpy(&d, data, sizeof(d));
			snprintf(tmp, sizeof(tmp), "%g", d);
		} else if (len == 1 || len == 2 || len == 4 || len == 8) {
			int64_t v = 0;
			if (len == 1) {
				v = (int8_t)data[0];
			} else if (len == 2) {
				int16_t x;
				memcpy(&x, data, sizeof(x));
				v = x;
			} else if (len == 4) {
				int32_t x;
				memcpy(&x, data, sizeof(x));
				v = x;
			} else {
				memcpy(&v, data, sizeof(v));
			}
			snprintf(tmp, sizeof(tmp), strchr("xXp", *p) != NULL ? "0x%llx" : "%lld", (long long)v);
		} else {
			snprintf(tmp, sizeof(tmp), "<%c:%u>", *p, len);
		}
		at = put_text(out, out_size, at, tmp);
	}
}

static bool
hook_os_log_type_enabled(os_log_t log, os_log_type_t type)
{
	if (mirror_os_log) {
		return true;
	}
	return os_log_type_enabled(log, type);
}

static void
hook_os_log_impl(void *dso, os_log_t log, os_log_type_t type, const char *format, uint8_t *buf, uint32_t size)
{
	if (!mirror_os_log) {
		_os_log_impl(dso, log, type, format, buf, size);
		return;
	}
	if (format != NULL && strstr(format, "ename") != NULL) {
		char line[400];
		format_os_log(format, buf, size, line, sizeof(line));
		log_msg("hakios-files: oslog[%d] %s\n", (int)type, line);
	}
	if (os_log_type_enabled(log, type)) {
		_os_log_impl(dso, log, type, format, buf, size);
	}
}

extern char *sandbox_extension_issue_file(const char *, const char *, uint32_t);

static char *
hook_sandbox_extension_issue_file(const char *ext_class, const char *path, uint32_t flags)
{
	char *token = sandbox_extension_issue_file(ext_class, path, flags);
	int err = errno;
	if (!is_files_app && diag_first("sbx", path, token != NULL)) {
		log_msg("hakios-files: picker sandbox_extension_issue_file %s %s flags=0x%x -> %s errno=%d\n",
		    ext_class != NULL ? ext_class : "(null)", path != NULL ? path : "(null)", flags,
		    token != NULL ? "ok" : "fail", token != NULL ? 0 : err);
	}
	errno = err;
	return token;
}

__attribute__((used, section("__DATA,__interpose")))
static const struct {
	const void *replacement;
	const void *original;
} files_interposers[] = {
	{ (const void *)hook_os_log_type_enabled, (const void *)os_log_type_enabled },
	{ (const void *)hook_os_log_impl, (const void *)_os_log_impl },
	{ (const void *)hook_sandbox_extension_issue_file, (const void *)sandbox_extension_issue_file },
};

static void
install_rename_diag_hooks(void)
{
	Class action_cls = objc_getClass("FPActionOperation");
	Class rename_cls = objc_getClass("FPRenameOperation");
	SEL main_sel = sel_registerName("main");
	Method super_main = action_cls != Nil ? class_getInstanceMethod(action_cls, main_sel) : NULL;
	if (rename_cls != Nil && super_main != NULL) {
		IMP super_imp = method_getImplementation(super_main);
		IMP prev = class_replaceMethod(rename_cls, main_sel, (IMP)rename_op_main,
		    method_getTypeEncoding(super_main));
		original_rename_op_main = (void (*)(id, SEL))(prev != NULL ? prev : super_imp);
	}
	Class manager_cls = objc_getClass("FPItemManager");
	if (manager_cls != Nil) {
		Method m = class_getInstanceMethod(manager_cls, sel_registerName("scheduleAction:"));
		if (m != NULL) {
			original_schedule_action = (void (*)(id, SEL, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)schedule_action);
		}
		m = class_getInstanceMethod(manager_cls, sel_registerName("eligibleActionsForItems:domainCachePolicy:"));
		if (m != NULL) {
			original_eligible_policy = (id (*)(id, SEL, id, uint64_t))method_getImplementation(m);
			method_setImplementation(m, (IMP)eligible_actions_policy);
		}
		m = class_getInstanceMethod(manager_cls, sel_registerName("eligibleActionsForItems:providerDomain:"));
		if (m != NULL) {
			original_eligible_domain = (id (*)(id, SEL, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)eligible_actions_domain);
		}
		m = class_getInstanceMethod(manager_cls, sel_registerName("fetchItemForURL:completionHandler:"));
		if (m != NULL) {
			original_fetch_item_for_url = (void (*)(id, SEL, id, void (^)(id, id)))method_getImplementation(m);
			method_setImplementation(m, (IMP)fetch_item_for_url);
		}
		m = class_getInstanceMethod(manager_cls, sel_registerName("itemForURL:error:"));
		if (m != NULL) {
			original_item_for_url = (id (*)(id, SEL, id, id *))method_getImplementation(m);
			method_setImplementation(m, (IMP)item_for_url);
		}
	}
	Class node_cls = objc_getClass("FINode");
	if (node_cls == Nil &&
	    dlopen("/System/Library/PrivateFrameworks/DesktopServicesPriv.framework/DesktopServicesPriv",
	    RTLD_LAZY | RTLD_LOCAL) != NULL) {
		node_cls = objc_getClass("FINode");
	}
	if (node_cls != Nil) {
		Method m = class_getInstanceMethod(node_cls, sel_registerName("canPerform:"));
		if (m != NULL) {
			original_node_can_perform = (bool (*)(id, SEL, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)node_can_perform);
		}
		m = class_getInstanceMethod(node_cls, sel_registerName("fetchFPItem:"));
		if (m != NULL) {
			original_node_fetch_fp_item = (void (*)(id, SEL, void (^)(id, id)))method_getImplementation(m);
			method_setImplementation(m, (IMP)node_fetch_fp_item);
		}
	}

	Class support_cls = objc_getClass("DOCRenameSupport");
	if (support_cls != Nil) {
		Method m = class_getClassMethod(support_cls,
		    sel_registerName("_spi_renameDocumentAtURL:proposedName:completionHandler:"));
		if (m != NULL) {
			original_spi_rename_async = (void (*)(id, SEL, id, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)spi_rename_async);
		}
		m = class_getClassMethod(support_cls, sel_registerName("_spi_renameDocumentAtURL:proposedName:error:"));
		if (m != NULL) {
			original_spi_rename_sync = (id (*)(id, SEL, id, id, id *))method_getImplementation(m);
			method_setImplementation(m, (IMP)spi_rename_sync);
		}
	}
	log_msg("hakios-files: rename hooks main=%d schedule=%d eligible=%d/%d nodeCan=%d spi=%d/%d action=%d "
	    "nodeFetch=%d urlFetch=%d/%d oslog=%d\n",
	    original_rename_op_main != NULL ? 1 : 0, original_schedule_action != NULL ? 1 : 0,
	    original_eligible_policy != NULL ? 1 : 0, original_eligible_domain != NULL ? 1 : 0,
	    original_node_can_perform != NULL ? 1 : 0, original_spi_rename_async != NULL ? 1 : 0,
	    original_spi_rename_sync != NULL ? 1 : 0, fp_action_rename != NULL ? 1 : 0,
	    original_node_fetch_fp_item != NULL ? 1 : 0, original_fetch_item_for_url != NULL ? 1 : 0,
	    original_item_for_url != NULL ? 1 : 0, mirror_os_log ? 1 : 0);
}

static id
top_view_controller(void)
{
	Class app_cls = objc_getClass("UIApplication");
	id app = app_cls != Nil ?
	    ((id (*)(id, SEL))objc_msgSend)((id)app_cls, sel_registerName("sharedApplication")) : nil;
	id windows = app != nil ? ((id (*)(id, SEL))objc_msgSend)(app, sel_registerName("windows")) : nil;
	id key = nil;
	if (windows != nil && CFGetTypeID((CFTypeRef)windows) == CFArrayGetTypeID()) {
		for (CFIndex i = 0; i < CFArrayGetCount((CFArrayRef)windows); i++) {
			id w = (id)CFArrayGetValueAtIndex((CFArrayRef)windows, i);
			if (((bool (*)(id, SEL))objc_msgSend)(w, sel_registerName("isKeyWindow"))) {
				key = w;
				break;
			}
		}
		if (key == nil && CFArrayGetCount((CFArrayRef)windows) > 0) {
			key = (id)CFArrayGetValueAtIndex((CFArrayRef)windows, 0);
		}
	}
	id vc = key != nil ? ((id (*)(id, SEL))objc_msgSend)(key, sel_registerName("rootViewController")) : nil;
	for (int i = 0; vc != nil && i < 16; i++) {
		id next = ((id (*)(id, SEL))objc_msgSend)(vc, sel_registerName("presentedViewController"));
		if (next == nil || ((bool (*)(id, SEL))objc_msgSend)(next, sel_registerName("isBeingDismissed"))) {
			break;
		}
		vc = next;
	}
	return vc;
}

static void
refresh_parent_node(const char *path)
{
	const char *slash = strrchr(path, '/');
	Class node_cls = objc_getClass("FINode");
	if (slash == NULL || slash == path || node_cls == Nil) {
		return;
	}
	CFURLRef dir = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path,
	    (CFIndex)(slash - path), true);
	if (dir == NULL) {
		return;
	}
	id node = ((id (*)(id, SEL, id))objc_msgSend)((id)node_cls, sel_registerName("fiNodeFromURL:"), (id)dir);
	SEL sync = sel_registerName("synchronizeWithOptions:async:");
	bool can = node != nil &&
	    ((bool (*)(id, SEL, SEL))objc_msgSend)(node, sel_registerName("respondsToSelector:"), sync);
	if (can) {
		((void (*)(id, SEL, unsigned int, bool))objc_msgSend)(node, sync, 0, true);
	}
	log_msg("hakios-files: rename prompt refreshed parent node=%d sync=%d\n", node != nil ? 1 : 0, can ? 1 : 0);
	CFRelease(dir);
}

static void
prompt_rename_apply(const char *old_path, id text)
{
	char new_name[256];
	cf_cstr(text, new_name, sizeof(new_name));
	const char *slash = strrchr(old_path, '/');
	if (slash == NULL || strcmp(new_name, slash + 1) == 0) {
		log_msg("hakios-files: rename prompt unchanged %s\n", old_path);
		return;
	}
	if (new_name[0] == '\0' || new_name[0] == '.' || strchr(new_name, '/') != NULL) {
		log_msg("hakios-files: rename prompt invalid name %s\n", new_name);
		return;
	}
	char new_path[1024];
	int n = snprintf(new_path, sizeof(new_path), "%.*s/%s", (int)(slash - old_path), old_path, new_name);
	struct stat st;
	if (n <= 0 || (size_t)n >= sizeof(new_path)) {
		return;
	}
	if (lstat(new_path, &st) == 0) {
		log_msg("hakios-files: rename prompt %s target exists\n", new_path);
		return;
	}
	if (rename(old_path, new_path) != 0) {
		log_msg("hakios-files: rename prompt %s -> %s failed (errno %d)\n", old_path, new_path, errno);
		return;
	}
	log_msg("hakios-files: rename prompt %s -> %s\n", old_path, new_path);
	refresh_parent_node(new_path);
}

static void
present_rename_prompt(void *context)
{
	if ((unsigned int)(uintptr_t)context != prompt_generation || prompt_path[0] == '\0') {
		return;
	}
	if (inline_began) {
		log_msg("hakios-files: rename prompt skipped, inline rename started for %s\n", prompt_path);
		return;
	}
	struct stat st;
	if (lstat(prompt_path, &st) != 0 || !is_local_storage_path(prompt_path) || is_local_root_path(prompt_path)) {
		log_msg("hakios-files: rename prompt %s unavailable (errno %d)\n", prompt_path, errno);
		return;
	}
	Class alert_cls = objc_getClass("UIAlertController");
	Class action_cls = objc_getClass("UIAlertAction");
	id vc = top_view_controller();
	if (alert_cls == Nil || action_cls == Nil || vc == nil) {
		log_msg("hakios-files: rename prompt has no view controller\n");
		return;
	}
	const char *base = strrchr(prompt_path, '/') + 1;
	CFStringRef name = CFStringCreateWithCString(NULL, base, kCFStringEncodingUTF8);
	char *saved = strdup(prompt_path);
	if (name == NULL || saved == NULL) {
		if (name != NULL) {
			CFRelease(name);
		}
		free(saved);
		return;
	}
	id alert = ((id (*)(id, SEL, id, id, int64_t))objc_msgSend)((id)alert_cls,
	    sel_registerName("alertControllerWithTitle:message:preferredStyle:"), (id)CFSTR("Rename"), nil, 1);
	((void (*)(id, SEL, void (^)(id)))objc_msgSend)(alert,
	    sel_registerName("addTextFieldWithConfigurationHandler:"), ^(id field) {
		((void (*)(id, SEL, id))objc_msgSend)(field, sel_registerName("setText:"), (id)name);
		((void (*)(id, SEL, int64_t))objc_msgSend)(field, sel_registerName("setClearButtonMode:"), 3);
		CFRelease(name);
	});
	id cancel = ((id (*)(id, SEL, id, int64_t, void (^)(id)))objc_msgSend)((id)action_cls,
	    sel_registerName("actionWithTitle:style:handler:"), (id)CFSTR("Cancel"), 1, ^(id action) {
		(void)action;
		log_msg("hakios-files: rename prompt cancelled for %s\n", saved);
	});
	id ok = ((id (*)(id, SEL, id, int64_t, void (^)(id)))objc_msgSend)((id)action_cls,
	    sel_registerName("actionWithTitle:style:handler:"), (id)CFSTR("Rename"), 0, ^(id action) {
		(void)action;
		id fields = ((id (*)(id, SEL))objc_msgSend)(alert, sel_registerName("textFields"));
		id field = fields != nil ?
		    ((id (*)(id, SEL))objc_msgSend)(fields, sel_registerName("firstObject")) : nil;
		id text = field != nil ? ((id (*)(id, SEL))objc_msgSend)(field, sel_registerName("text")) : nil;
		prompt_rename_apply(saved, text);
	});
	((void (*)(id, SEL, id))objc_msgSend)(alert, sel_registerName("addAction:"), cancel);
	((void (*)(id, SEL, id))objc_msgSend)(alert, sel_registerName("addAction:"), ok);
	((void (*)(id, SEL, id))objc_msgSend)(alert, sel_registerName("setPreferredAction:"), ok);
	((void (*)(id, SEL, id, bool, id))objc_msgSend)(vc,
	    sel_registerName("presentViewController:animated:completion:"), alert, true, nil);
	log_msg("hakios-files: rename prompt shown for %s from %s\n", prompt_path, object_getClassName(vc));
}

static bool
item_local_path(id item, char *path, size_t size)
{
	if (item == nil) {
		return false;
	}
	if (CFGetTypeID((CFTypeRef)item) == CFURLGetTypeID()) {
		return url_to_path(item, path, size);
	}
	SEL url_sel = sel_registerName("fileURL");
	if (((bool (*)(id, SEL, SEL))objc_msgSend)(item, sel_registerName("respondsToSelector:"), url_sel) &&
	    url_to_path(((id (*)(id, SEL))objc_msgSend)(item, url_sel), path, size)) {
		return true;
	}
	if (((bool (*)(id, SEL, SEL))objc_msgSend)(item, sel_registerName("respondsToSelector:"),
	    sel_registerName("itemIdentifier"))) {
		return resolve_fp_item_path(item, path, size);
	}
	return false;
}

static void
rename_triggered(const char *how, id items)
{
	char path[1024] = "";
	if (items != nil && CFGetTypeID((CFTypeRef)items) == CFArrayGetTypeID() &&
	    CFArrayGetCount((CFArrayRef)items) > 0) {
		id item = (id)CFArrayGetValueAtIndex((CFArrayRef)items, 0);
		if (!item_local_path(item, path, sizeof(path))) {
			path[0] = '\0';
			log_msg("hakios-files: rename %s item %s has no local path\n", how, object_getClassName(item));
		}
	}
	if (path[0] == '\0' && rename_candidate[0] != '\0' && time(NULL) - rename_candidate_time < 600) {
		strlcpy(path, rename_candidate, sizeof(path));
	}
	log_msg("hakios-files: rename %s triggered path=%s\n", how, path[0] != '\0' ? path : "(none)");
	if (path[0] == '\0' || !is_local_storage_path(path)) {
		return;
	}
	strlcpy(prompt_path, path, sizeof(prompt_path));
	inline_began = false;
	prompt_generation++;
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 1500 * NSEC_PER_MSEC), dispatch_get_main_queue(),
	    (void *)(uintptr_t)prompt_generation, present_rename_prompt);
}

static bool
is_rename_action_id(id ident)
{
	if (ident == nil || CFGetTypeID((CFTypeRef)ident) != CFStringGetTypeID()) {
		return false;
	}
	if (browser_rename_identifier != NULL && CFEqual((CFStringRef)ident, browser_rename_identifier)) {
		return true;
	}
	return CFStringFind((CFStringRef)ident, CFSTR("Rename"), kCFCompareCaseInsensitive).location != kCFNotFound;
}

static bool
ui_action_enter(id self)
{
	if (ui_action_depth++ != 0) {
		return false;
	}
	id ident = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("identifier"));
	char ident_buf[128];
	char title_buf[128];
	cf_cstr(ident, ident_buf, sizeof(ident_buf));
	cf_cstr(((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("title")), title_buf, sizeof(title_buf));
	log_msg("hakios-files: UIAction perform id=%s title=%s\n", ident_buf, title_buf);
	rename_handler_fired = false;
	return is_rename_action_id(ident);
}

static void
ui_action_leave(bool is_rename)
{
	if (--ui_action_depth == 0 && is_rename && !rename_handler_fired) {
		rename_triggered("UIAction", nil);
	}
}

static void
ui_action_perform(id self, SEL selector, id sender, id target)
{
	bool is_rename = ui_action_enter(self);
	original_ui_action_perform(self, selector, sender, target);
	ui_action_leave(is_rename);
}

static void
ui_action_perform_target(id self, SEL selector, id target)
{
	bool is_rename = ui_action_enter(self);
	original_ui_action_perform_target(self, selector, target);
	ui_action_leave(is_rename);
}

static id
wrap_browser_handler(id ident, id handler)
{
	if (handler == nil || !is_rename_action_id(ident)) {
		return handler;
	}
	const char *(*block_sig)(void *) = (const char *(*)(void *))dlsym(RTLD_DEFAULT, "_Block_signature");
	const char *sig = block_sig != NULL ? block_sig((void *)handler) : NULL;
	log_msg("hakios-files: rename browser action created signature=%s\n", sig != NULL ? sig : "(none)");
	if (sig == NULL || strncmp(sig, "v16@?0@", 7) != 0) {
		return handler;
	}
	void (^orig)(id) = (void (^)(id))handler;
	void (^wrapped)(id) = ^(id items) {
		log_msg("hakios-files: rename browser action handler items=%ld\n",
		    items != nil && CFGetTypeID((CFTypeRef)items) == CFArrayGetTypeID() ?
		    (long)CFArrayGetCount((CFArrayRef)items) : -1L);
		rename_handler_fired = true;
		rename_triggered("action", items);
		orig(items);
	};
	return (id)Block_copy(wrapped);
}

static void
release_wrapped_handler(id wrapped, id handler)
{
	if (wrapped != handler) {
		Block_release((const void *)wrapped);
	}
}

static id
browser_action_unresolved(id self, SEL selector, id ident, id title, id handler)
{
	id wrapped = wrap_browser_handler(ident, handler);
	id ret = original_browser_action_unresolved(self, selector, ident, title, wrapped);
	release_wrapped_handler(wrapped, handler);
	return ret;
}

static id
browser_action_resolved(id self, SEL selector, id ident, id title, id handler)
{
	id wrapped = wrap_browser_handler(ident, handler);
	id ret = original_browser_action_resolved(self, selector, ident, title, wrapped);
	release_wrapped_handler(wrapped, handler);
	return ret;
}

static id
browser_action_availability(id self, SEL selector, id ident, id title, int64_t availability, id handler)
{
	id wrapped = wrap_browser_handler(ident, handler);
	id ret = original_browser_action_availability(self, selector, ident, title, availability, wrapped);
	release_wrapped_handler(wrapped, handler);
	return ret;
}

static void
install_files_ui_hooks(void *context)
{
	(void)context;
	CFStringRef *rename_ident = (CFStringRef *)dlsym(RTLD_DEFAULT, "UIDocumentBrowserActionIdentifierRename");
	if (rename_ident != NULL && *rename_ident != NULL) {
		browser_rename_identifier = *rename_ident;
	}
	Class ui_action_cls = objc_getClass("UIAction");
	Method perform = ui_action_cls != Nil ?
	    class_getInstanceMethod(ui_action_cls, sel_registerName("performWithSender:target:")) : NULL;
	if (perform != NULL) {
		original_ui_action_perform = (void (*)(id, SEL, id, id))method_getImplementation(perform);
		method_setImplementation(perform, (IMP)ui_action_perform);
	}
	Method perform_target = ui_action_cls != Nil ?
	    class_getInstanceMethod(ui_action_cls, sel_registerName("_performWithTarget:")) : NULL;
	if (perform_target != NULL) {
		original_ui_action_perform_target = (void (*)(id, SEL, id))method_getImplementation(perform_target);
		method_setImplementation(perform_target, (IMP)ui_action_perform_target);
	}
	Class browser_cls = objc_getClass("UIDocumentBrowserAction");
	if (browser_cls != Nil) {
		Method m = class_getInstanceMethod(browser_cls,
		    sel_registerName("initWithIdentifier:localizedTitle:unresolvedHandler:"));
		if (m != NULL) {
			original_browser_action_unresolved = (id (*)(id, SEL, id, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)browser_action_unresolved);
		}
		m = class_getInstanceMethod(browser_cls,
		    sel_registerName("initWithIdentifier:localizedTitle:resolvedHandler:"));
		if (m != NULL) {
			original_browser_action_resolved = (id (*)(id, SEL, id, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)browser_action_resolved);
		}
		m = class_getInstanceMethod(browser_cls,
		    sel_registerName("initWithIdentifier:localizedTitle:availability:handler:"));
		if (m != NULL) {
			original_browser_action_availability =
			    (id (*)(id, SEL, id, id, int64_t, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)browser_action_availability);
		}
	}
	log_msg("hakios-files: rename action hooks uiaction=%d/%d browser=%d/%d/%d ident=%d\n",
	    original_ui_action_perform != NULL ? 1 : 0, original_ui_action_perform_target != NULL ? 1 : 0,
	    original_browser_action_unresolved != NULL ? 1 : 0,
	    original_browser_action_resolved != NULL ? 1 : 0, original_browser_action_availability != NULL ? 1 : 0,
	    browser_rename_identifier != NULL ? 1 : 0);
	Class text_cls = objc_getClass("_TtC5Files21DOCItemRenameTextView");
	Method text_end = text_cls != Nil ? class_getInstanceMethod(text_cls, sel_registerName("endEdtingCell")) : NULL;
	if (text_end != NULL) {
		original_rename_text_end = (void (*)(id, SEL))method_getImplementation(text_end);
		method_setImplementation(text_end, (IMP)rename_text_end);
	}
	Method text_moved = text_cls != Nil ? class_getInstanceMethod(text_cls, sel_registerName("didMoveToSuperview")) : NULL;
	if (text_moved != NULL) {
		original_rename_text_moved = (void (*)(id, SEL))method_getImplementation(text_moved);
		method_setImplementation(text_moved, (IMP)rename_text_moved);
	}
	Method should_change = text_cls != Nil ? class_getInstanceMethod(text_cls,
	    sel_registerName("textView:shouldChangeTextInRange:replacementText:")) : NULL;
	if (should_change != NULL) {
		original_rename_text_should_change =
		    (bool (*)(id, SEL, id, struct text_range, id))method_getImplementation(should_change);
		method_setImplementation(should_change, (IMP)rename_text_should_change);
	}
	Class inline_cls = objc_getClass("_TtC5Files25DOCInlineRenameController");
	Method overlay_tap = inline_cls != Nil ? class_getInstanceMethod(inline_cls, sel_registerName("didTapOverlay")) : NULL;
	if (overlay_tap != NULL) {
		original_rename_overlay_tap = (void (*)(id, SEL))method_getImplementation(overlay_tap);
		method_setImplementation(overlay_tap, (IMP)rename_overlay_tap);
	}
	Class renaming_cls = objc_getClass("DOCFileRenamingSupport");
	Method validate = renaming_cls != Nil ?
	    class_getClassMethod(renaming_cls, sel_registerName("_validateFileName:error:")) : NULL;
	if (validate != NULL) {
		original_validate_file_name = (bool (*)(id, SEL, id, id *))method_getImplementation(validate);
		method_setImplementation(validate, (IMP)validate_file_name);
	}
	log_msg("hakios-files: Files rename UI hooks textEnd=%d moved=%d return=%d overlay=%d validate=%d\n",
	    original_rename_text_end != NULL ? 1 : 0, original_rename_text_moved != NULL ? 1 : 0,
	    original_rename_text_should_change != NULL ? 1 : 0, original_rename_overlay_tap != NULL ? 1 : 0,
	    original_validate_file_name != NULL ? 1 : 0);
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
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), true);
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
	Class rename_cls = is_files_app ? objc_getClass("FPRenameOperation") : Nil;
	if (rename_cls != Nil) {
		Method m = class_getInstanceMethod(rename_cls, sel_registerName("initWithItem:newName:"));
		if (m != NULL) {
			original_rename_init_name = (id (*)(id, SEL, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)rename_init_name);
		}
		m = class_getInstanceMethod(rename_cls, sel_registerName("initWithItem:newDisplayName:"));
		if (m != NULL) {
			original_rename_init_display = (id (*)(id, SEL, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)rename_init_display);
		}
		m = class_getInstanceMethod(rename_cls, sel_registerName("initWithItem:newFileName:"));
		if (m != NULL) {
			original_rename_init_file = (id (*)(id, SEL, id, id))method_getImplementation(m);
			method_setImplementation(m, (IMP)rename_init_file);
		}
		Method action_main = class_getInstanceMethod(rename_cls, sel_registerName("actionMain"));
		if (action_main != NULL) {
			original_rename_main = (void (*)(id, SEL))method_getImplementation(action_main);
			method_setImplementation(action_main, (IMP)rename_action_main);
		}
		Method finish_m = class_getInstanceMethod(rename_cls, sel_registerName("finishWithResult:error:"));
		if (finish_m != NULL) {
			original_rename_finish = (void (*)(id, SEL, id, id))method_getImplementation(finish_m);
			method_setImplementation(finish_m, (IMP)rename_finish);
		}
	}
	CFStringRef *import_sym = (CFStringRef *)dlsym(RTLD_DEFAULT, "FPActionImportHere");
	if (import_sym != NULL && *import_sym != NULL) {
		fp_action_import_here = *import_sym;
	}
	CFStringRef *rename_sym = (CFStringRef *)dlsym(RTLD_DEFAULT, "FPActionRename");
	if (rename_sym != NULL && *rename_sym != NULL) {
		fp_action_rename = *rename_sym;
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
	if (is_files_app) {
		install_rename_diag_hooks();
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

/*
 * What a picker hands an app is a bookmark string of the daemon's, which the app gives back for the file's URL. The
 * daemon has no domain for the local storage here and makes a string of no provider, domain or item ("fp:/...///") for
 * a file in it, which leads nowhere. Such a string, or none, is replaced with a key to the path, kept here: given to a
 * program that can read the file, good for the app it was asked for. (A string not of "fp:" never reaches the daemon.)
 */
#define LOCAL_BOOKMARK          "fp:/hakios-local/"
#define LOCAL_BOOKMARKS_MOST    1024
static void (*original_extend_bookmark)(id, SEL, id, id, void (^)(id, id));
static void (*original_resolve_bookmark)(id, SEL, id, bool, bool, void (^)(id, id, id));
static pthread_mutex_t local_bookmark_lock = PTHREAD_MUTEX_INITIALIZER;
static CFMutableDictionaryRef local_bookmarks;

static id
connection_of(id servicer)
{
	return ((id (*)(id, SEL))objc_msgSend)(servicer, sel_registerName("connection"));
}

static CFStringRef
make_local_bookmark(id url, id consumer)
{
	CFUUIDRef uuid = CFUUIDCreate(NULL);
	CFStringRef text = CFUUIDCreateString(NULL, uuid);
	CFStringRef key = CFStringCreateWithFormat(NULL, NULL, CFSTR(LOCAL_BOOKMARK "%@"), text);
	const void *values[2] = { url, consumer != nil ? (const void *)consumer : kCFNull };
	CFArrayRef entry = CFArrayCreate(NULL, values, 2, &kCFTypeArrayCallBacks);

	pthread_mutex_lock(&local_bookmark_lock);
	if (local_bookmarks == NULL) {
		local_bookmarks = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	}
	if (CFDictionaryGetCount(local_bookmarks) >= LOCAL_BOOKMARKS_MOST) {
		CFDictionaryRemoveAllValues(local_bookmarks);
	}
	CFDictionarySetValue(local_bookmarks, key, entry);
	pthread_mutex_unlock(&local_bookmark_lock);
	CFRelease(entry);
	CFRelease(text);
	CFRelease(uuid);
	return key;
}

static void
fpd_extend_bookmark(id self, SEL selector, id url, id consumer, void (^completion)(id, id))
{
	char path[1024];
	struct stat st;
	bool readable = url_to_path(url, path, sizeof(path)) && stat(path, &st) == 0 &&
	    ((bool (*)(id, SEL, id, int))objc_msgSend)(connection_of(self),
	    sel_registerName("fp_hasSandboxAccessToFile:logLevel:"), url, 1);
	if (!readable || completion == NULL) {
		original_extend_bookmark(self, selector, url, consumer, completion);
		return;
	}
	void (^wrapped)(id, id) = ^(id bookmark, id error) {
		if (bookmark != nil && !CFStringHasSuffix((CFStringRef)bookmark, CFSTR("///"))) {
			completion(bookmark, error);
			return;
		}
		CFStringRef key = make_local_bookmark(url, consumer);
		completion((id)key, nil);
		CFRelease(key);
	};
	original_extend_bookmark(self, selector, url, consumer, wrapped);
}

static void
fpd_resolve_bookmark(id self, SEL selector, id bookmark, bool create, bool ignore, void (^completion)(id, id, id))
{
	if (completion == NULL || bookmark == nil || CFGetTypeID((CFTypeRef)bookmark) != CFStringGetTypeID() ||
	    !CFStringHasPrefix((CFStringRef)bookmark, CFSTR(LOCAL_BOOKMARK))) {
		original_resolve_bookmark(self, selector, bookmark, create, ignore, completion);
		return;
	}
	pthread_mutex_lock(&local_bookmark_lock);
	CFArrayRef entry = local_bookmarks != NULL ? CFDictionaryGetValue(local_bookmarks, (const void *)bookmark) : NULL;
	if (entry != NULL) {
		CFRetain(entry);
	}
	pthread_mutex_unlock(&local_bookmark_lock);
	id wrapper = nil, error = nil;
	if (entry != NULL) {
		CFTypeRef consumer = CFArrayGetValueAtIndex(entry, 1);
		id caller = ((id (*)(id, SEL))objc_msgSend)(connection_of(self), sel_registerName("fp_bundleIdentifier"));
		if (consumer == kCFNull || (caller != nil && CFEqual(consumer, (CFTypeRef)caller))) {
			wrapper = ((id (*)(id, SEL, id, bool, id *))objc_msgSend)((id)objc_getClass("FPSandboxingURLWrapper"),
			    sel_registerName("wrapperWithURL:readonly:error:"), (id)CFArrayGetValueAtIndex(entry, 0), false, &error);
		}
		CFRelease(entry);
	}
	log_msg("hakios-files: a local bookmark %s\n", wrapper != nil ? "resolved" : "refused");
	if (wrapper == nil) {
		original_resolve_bookmark(self, selector, bookmark, create, ignore, completion);
		return;
	}
	completion(wrapper, nil, nil);
}

static void
install_fpd_bookmark_hooks(void)
{
	Class servicer = objc_getClass("FPDXPCServicer");
	Method extend = servicer != Nil ? class_getInstanceMethod(servicer,
	    sel_registerName("extendBookmarkForFileURL:toConsumerID:completionHandler:")) : NULL;
	Method resolve = servicer != Nil ? class_getInstanceMethod(servicer, sel_registerName(
	    "documentURLFromBookmarkableString:creatingPlaceholderIfMissing:ignoreAlternateContentsURL:completionHandler:")) : NULL;
	if (extend == NULL || resolve == NULL) {
		log_msg("hakios-files: FPDXPCServicer bookmark methods unavailable\n");
		return;
	}
	original_extend_bookmark = (void (*)(id, SEL, id, id, void (^)(id, id)))method_getImplementation(extend);
	original_resolve_bookmark = (void (*)(id, SEL, id, bool, bool, void (^)(id, id, id)))method_getImplementation(resolve);
	method_setImplementation(extend, (IMP)fpd_extend_bookmark);
	method_setImplementation(resolve, (IMP)fpd_resolve_bookmark);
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

static bool
ensure_local_downloads_dirs(const char *dir)
{
	struct stat st;
	if (lstat("/private/var/mobile/Documents", &st) != 0 && errno == ENOENT) {
		(void)mkdir("/private/var/mobile/Documents", 0755);
	}
	if (lstat(dir, &st) != 0 && errno == ENOENT) {
		(void)mkdir(dir, 0755);
	}
	return lstat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

static id
make_downloads_error(id dl_obj, int64_t code, CFStringRef desc)
{
	if (dl_obj != nil && desc != NULL &&
	    ((bool (*)(id, SEL, SEL))objc_msgSend)(dl_obj, sel_registerName("respondsToSelector:"),
	    sel_registerName("createErrorForCode:description:"))) {
		id err = ((id (*)(id, SEL, int64_t, id))objc_msgSend)(
		    dl_obj, sel_registerName("createErrorForCode:description:"), code, (id)desc);
		if (err != nil) {
			return err;
		}
	}
	Class err_cls = objc_getClass("NSError");
	if (err_cls == Nil) {
		return nil;
	}
	return ((id (*)(id, SEL, id, int64_t, id))objc_msgSend)(
	    (id)err_cls, sel_registerName("errorWithDomain:code:userInfo:"),
	    (id)CFSTR("NSCocoaErrorDomain"), 256, nil);
}

static bool
choose_dest_path(const char *dir, const char *filename, const char *allow_existing,
    char *out, size_t out_size)
{
	if (dir == NULL || filename == NULL || filename[0] == '\0' || strchr(filename, '/') != NULL) {
		return false;
	}
	int n = snprintf(out, out_size, "%s/%s", dir, filename);
	if (n <= 0 || (size_t)n >= out_size) {
		return false;
	}
	struct stat st;
	if (lstat(out, &st) != 0 || (allow_existing != NULL && strcmp(out, allow_existing) == 0)) {
		return true;
	}
	size_t flen = strlen(filename);
	const char *ext = NULL;
	static const char dl_suffix[] = ".download";
	size_t dl_len = sizeof(dl_suffix) - 1;
	if (flen > dl_len && strcmp(filename + flen - dl_len, dl_suffix) == 0) {
		const char *base_end = filename + flen - dl_len;
		const char *dot = NULL;
		for (const char *p = base_end; p > filename; p--) {
			if (p[-1] == '.') {
				dot = p - 1;
				break;
			}
		}
		ext = (dot != NULL && dot > filename) ? dot : base_end;
	} else {
		const char *dot = strrchr(filename, '.');
		ext = (dot != NULL && dot > filename) ? dot : (filename + flen);
	}
	size_t stem_len = (size_t)(ext - filename);
	for (unsigned int i = 2; i < 1000; i++) {
		n = snprintf(out, out_size, "%s/%.*s %u%s", dir, (int)stem_len, filename, i, ext);
		if (n <= 0 || (size_t)n >= out_size) {
			return false;
		}
		if (lstat(out, &st) != 0) {
			return true;
		}
	}
	return false;
}

static id
dl_wrap_url(id self, id url, id *err_out)
{
	id err = nil;
	id wrapper = ((id (*)(id, SEL, id, bool, id *))objc_msgSend)(
	    self, sel_registerName("sandboxingURLWrapperForURL:readonly:error:"), url, false, &err);
	if (wrapper == nil) {
		Class wrap_cls = objc_getClass("FPSandboxingURLWrapper");
		if (wrap_cls != Nil) {
			err = nil;
			wrapper = ((id (*)(id, SEL, id, bool, id *))objc_msgSend)(
			    (id)wrap_cls, sel_registerName("wrapperWithURL:readonly:error:"), url, false, &err);
		}
	}
	if (err_out != NULL) {
		*err_out = err;
	}
	return wrapper;
}

static void
log_dl_error(const char *op, const char *src_path, const char *dst_path, id err)
{
	char dom[64] = "(none)";
	int64_t code = 0;
	if (err != nil) {
		CFStringRef d = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(err, sel_registerName("domain"));
		if (d != NULL && CFGetTypeID(d) == CFStringGetTypeID()) {
			CFStringGetCString(d, dom, sizeof(dom), kCFStringEncodingUTF8);
		}
		code = ((int64_t (*)(id, SEL))objc_msgSend)(err, sel_registerName("code"));
	}
	log_msg("hakios-files: downloads %s failed (%s -> %s) err=%s:%lld errno=%d\n",
	    op, src_path, dst_path, dom, (long long)code, errno);
}

static bool
dl_copy_file_posix(const char *src_path, const char *dst_path)
{
	struct stat st;
	if (lstat(src_path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return false;
	}
	int in_fd = open(src_path, O_RDONLY);
	if (in_fd < 0) {
		return false;
	}
	int out_fd = open(dst_path, O_WRONLY | O_CREAT | O_EXCL, 0644);
	if (out_fd < 0) {
		close(in_fd);
		return false;
	}
	uint8_t buf[65536];
	bool ok = true;
	for (;;) {
		ssize_t rd = read(in_fd, buf, sizeof(buf));
		if (rd == 0) {
			break;
		}
		if (rd < 0) {
			if (errno == EINTR) {
				continue;
			}
			ok = false;
			break;
		}
		ssize_t off = 0;
		while (off < rd) {
			ssize_t wr = write(out_fd, buf + off, (size_t)(rd - off));
			if (wr < 0) {
				if (errno == EINTR) {
					continue;
				}
				ok = false;
				break;
			}
			off += wr;
		}
		if (!ok) {
			break;
		}
	}
	int saved = errno;
	close(in_fd);
	if (close(out_fd) != 0) {
		ok = false;
	}
	if (!ok) {
		unlink(dst_path);
		errno = saved;
	}
	return ok;
}

static bool
dl_transfer_item(id fm, id src_url, const char *src_path, id dst_url, const char *dst_path, id *err_out)
{
	id err = nil;
	if (fm != nil) {
		if (((bool (*)(id, SEL, id, id, id *))objc_msgSend)(
		    fm, sel_registerName("moveItemAtURL:toURL:error:"), src_url, dst_url, &err)) {
			if (err_out != NULL) {
				*err_out = nil;
			}
			return true;
		}
		err = nil;
		if (((bool (*)(id, SEL, id, id, id *))objc_msgSend)(
		    fm, sel_registerName("copyItemAtURL:toURL:error:"), src_url, dst_url, &err)) {
			(void)((bool (*)(id, SEL, id, id *))objc_msgSend)(
			    fm, sel_registerName("removeItemAtURL:error:"), src_url, NULL);
			if (err_out != NULL) {
				*err_out = nil;
			}
			return true;
		}
	}
	if (strcmp(src_path, dst_path) != 0) {
		(void)unlink(dst_path);
		if (dl_copy_file_posix(src_path, dst_path)) {
			(void)unlink(src_path);
			if (err_out != NULL) {
				*err_out = nil;
			}
			return true;
		}
	}
	if (err_out != NULL) {
		*err_out = err;
	}
	return false;
}

static void
dl_import_to_directory(id self, id src_wrapper, const char *dest_dir, void (^completion)(id, id))
{
	if (completion == NULL) {
		return;
	}
	id src_url = src_wrapper != nil ?
	    ((id (*)(id, SEL))objc_msgSend)(src_wrapper, sel_registerName("url")) : nil;
	if (src_url == nil) {
		completion(nil, make_downloads_error(self, -1000, CFSTR("Invalid URL wrapper")));
		return;
	}
	bool scoped = ((bool (*)(id, SEL))objc_msgSend)(src_url, sel_registerName("startAccessingSecurityScopedResource"));
	char src_path[1024];
	char dest_path[1024];
	id wrapper = nil;
	id err = nil;

	if (!ensure_local_downloads_dirs(dest_dir) || !url_to_path(src_url, src_path, sizeof(src_path))) {
		err = make_downloads_error(self, -1000, CFSTR("Downloads directory unavailable"));
		goto done;
	}
	const char *slash = strrchr(src_path, '/');
	const char *filename = (slash != NULL && slash[1] != '\0') ? slash + 1 : src_path;
	if (!choose_dest_path(dest_dir, filename, NULL, dest_path, sizeof(dest_path))) {
		err = make_downloads_error(self, -1000, CFSTR("Could not choose download destination"));
		goto done;
	}
	struct stat st;
	bool is_dir = lstat(src_path, &st) == 0 && S_ISDIR(st.st_mode);
	CFURLRef dest_url = CFURLCreateFromFileSystemRepresentation(
	    NULL, (const UInt8 *)dest_path, (CFIndex)strlen(dest_path), is_dir);
	if (dest_url == NULL) {
		err = make_downloads_error(self, -1000, CFSTR("Could not create destination URL"));
		goto done;
	}
	Class fm_cls = objc_getClass("NSFileManager");
	id fm = fm_cls != Nil ? ((id (*)(id, SEL))objc_msgSend)((id)fm_cls, sel_registerName("defaultManager")) : nil;
	bool moved = dl_transfer_item(fm, src_url, src_path, (id)dest_url, dest_path, &err);
	if (!moved) {
		log_dl_error("import", src_path, dest_path, err);
		CFRelease(dest_url);
		goto done;
	}
	log_msg("hakios-files: downloads imported %s -> %s\n", src_path, dest_path);
	wrapper = dl_wrap_url(self, (id)dest_url, &err);
	CFRelease(dest_url);

done:
	if (scoped) {
		((void (*)(id, SEL))objc_msgSend)(src_url, sel_registerName("stopAccessingSecurityScopedResource"));
	}
	if (wrapper == nil && err == nil) {
		err = make_downloads_error(self, -1000, CFSTR("Download import failed"));
	}
	completion(wrapper, wrapper != nil ? nil : err);
}

static bool
appgroup_matches_id(const char *group_dir, CFStringRef expected_id)
{
	char plist_path[1024];
	int n = snprintf(plist_path, sizeof(plist_path),
	    "%s/.com.apple.mobile_container_manager.metadata.plist", group_dir);
	if (n <= 0 || (size_t)n >= sizeof(plist_path)) {
		return false;
	}
	int fd = open(plist_path, O_RDONLY);
	if (fd < 0) {
		return false;
	}
	struct stat st;
	if (fstat(fd, &st) != 0 || st.st_size <= 0 || st.st_size > 65536) {
		close(fd);
		return false;
	}
	UInt8 *buf = (UInt8 *)malloc((size_t)st.st_size);
	if (buf == NULL) {
		close(fd);
		return false;
	}
	ssize_t rd = read(fd, buf, (size_t)st.st_size);
	close(fd);
	if (rd != (ssize_t)st.st_size) {
		free(buf);
		return false;
	}
	bool matched = false;
	CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, buf, rd, kCFAllocatorNull);
	if (data != NULL) {
		CFPropertyListRef plist = CFPropertyListCreateWithData(
		    NULL, data, kCFPropertyListImmutable, NULL, NULL);
		if (plist != NULL) {
			if (CFGetTypeID(plist) == CFDictionaryGetTypeID()) {
				CFTypeRef ident = CFDictionaryGetValue(
				    (CFDictionaryRef)plist, CFSTR("MCMMetadataIdentifier"));
				if (ident != NULL && CFGetTypeID(ident) == CFStringGetTypeID() &&
				    CFEqual(ident, expected_id)) {
					matched = true;
				}
			}
			CFRelease(plist);
		}
		CFRelease(data);
	}
	free(buf);
	return matched;
}

static void
resolve_downloads_dir(char *out, size_t out_size, bool sub_downloads)
{
	const char *base = "/private/var/mobile/Documents";
	char found[1024];

	Class domain_cls = objc_getClass("FPProviderDomain");
	if (domain_cls != Nil &&
	    ((bool (*)(id, SEL, SEL))objc_msgSend)((id)domain_cls, sel_registerName("respondsToSelector:"),
	    sel_registerName("providerDomainWithID:error:"))) {
		id dom_err = nil;
		id domain = ((id (*)(id, SEL, id, id *))objc_msgSend)(
		    (id)domain_cls, sel_registerName("providerDomainWithID:error:"),
		    (id)CFSTR("com.apple.FileProvider.LocalStorage"), &dom_err);
		if (domain != nil) {
			id urls = original_storage_urls != NULL ?
			    original_storage_urls(domain, sel_registerName("storageURLs")) :
			    ((id (*)(id, SEL))objc_msgSend)(domain, sel_registerName("storageURLs"));
			if (urls != nil && CFGetTypeID((CFTypeRef)urls) == CFArrayGetTypeID() &&
			    CFArrayGetCount((CFArrayRef)urls) > 0) {
				id u0 = (id)CFArrayGetValueAtIndex((CFArrayRef)urls, 0);
				char fp[1024];
				struct stat st;
				if (url_to_path(u0, fp, sizeof(fp)) &&
				    lstat(fp, &st) == 0 && S_ISDIR(st.st_mode) &&
				    access(fp, W_OK | X_OK) == 0) {
					strlcpy(found, fp, sizeof(found));
					base = found;
				}
			}
		}
	}
	if (base != found) {
		Class fm_cls = objc_getClass("NSFileManager");
		id fm = fm_cls != Nil ? ((id (*)(id, SEL))objc_msgSend)((id)fm_cls, sel_registerName("defaultManager")) : nil;
		if (fm != nil) {
			id grp_url = ((id (*)(id, SEL, id))objc_msgSend)(
			    fm, sel_registerName("containerURLForSecurityApplicationGroupIdentifier:"),
			    (id)CFSTR("group.com.apple.FileProvider.LocalStorage"));
			if (grp_url != nil && url_to_path(grp_url, found, sizeof(found))) {
				char fp[1024];
				struct stat st;
				if (snprintf(fp, sizeof(fp), "%s/File Provider Storage", found) < (int)sizeof(fp) &&
				    lstat(fp, &st) == 0 && S_ISDIR(st.st_mode) &&
				    access(fp, W_OK | X_OK) == 0) {
					strlcpy(found, fp, sizeof(found));
					base = found;
				}
			}
		}
	}
	if (base != found) {
		DIR *d = opendir("/private/var/mobile/Containers/Shared/AppGroup");
		if (d != NULL) {
			struct dirent *ent;
			time_t best_mtime = 0;
			bool have_best = false;
			while ((ent = readdir(d)) != NULL) {
				if (ent->d_name[0] == '.') {
					continue;
				}
				char group_dir[1024];
				char fp[1024];
				struct stat st;
				if (snprintf(group_dir, sizeof(group_dir),
				    "/private/var/mobile/Containers/Shared/AppGroup/%s",
				    ent->d_name) >= (int)sizeof(group_dir)) {
					continue;
				}
				if (snprintf(fp, sizeof(fp), "%s/File Provider Storage", group_dir) >= (int)sizeof(fp) ||
				    lstat(fp, &st) != 0 || !S_ISDIR(st.st_mode) ||
				    access(fp, W_OK | X_OK) != 0) {
					continue;
				}
				if (!appgroup_matches_id(group_dir, CFSTR("group.com.apple.FileProvider.LocalStorage"))) {
					continue;
				}
				if (!have_best || st.st_mtime > best_mtime) {
					strlcpy(found, fp, sizeof(found));
					best_mtime = st.st_mtime;
					have_best = true;
				}
			}
			closedir(d);
			if (have_best) {
				base = found;
			}
		}
	}
	if (sub_downloads) {
		snprintf(out, out_size, "%s/Downloads", base);
	} else {
		strlcpy(out, base, out_size);
	}
}

static void
dl_import_placeholder(id self, SEL selector, id placeholder_wrapper, void (^completion)(id, id))
{
	char dir[1024];
	(void)selector;
	resolve_downloads_dir(dir, sizeof(dir), true);
	dl_import_to_directory(self, placeholder_wrapper, dir, completion);
}

static void
dl_import_to_downloads(id self, SEL selector, id src_wrapper, void (^completion)(id, id))
{
	char dir[1024];
	(void)selector;
	resolve_downloads_dir(dir, sizeof(dir), true);
	dl_import_to_directory(self, src_wrapper, dir, completion);
}

static void
dl_import_to_documents(id self, SEL selector, id src_wrapper, void (^completion)(id, id))
{
	char dir[1024];
	(void)selector;
	resolve_downloads_dir(dir, sizeof(dir), false);
	dl_import_to_directory(self, src_wrapper, dir, completion);
}

static void
dl_replace_placeholder(id self, SEL selector, id placeholder_wrapper, id final_wrapper,
    void (^completion)(id, id))
{
	(void)selector;
	if (completion == NULL) {
		return;
	}
	id placeholder_url = placeholder_wrapper != nil ?
	    ((id (*)(id, SEL))objc_msgSend)(placeholder_wrapper, sel_registerName("url")) : nil;
	id final_url = final_wrapper != nil ?
	    ((id (*)(id, SEL))objc_msgSend)(final_wrapper, sel_registerName("url")) : nil;
	if (placeholder_url == nil || final_url == nil) {
		completion(nil, make_downloads_error(self, -1000, CFSTR("Invalid URL wrapper")));
		return;
	}
	bool p_scoped = ((bool (*)(id, SEL))objc_msgSend)(
	    placeholder_url, sel_registerName("startAccessingSecurityScopedResource"));
	bool f_scoped = ((bool (*)(id, SEL))objc_msgSend)(
	    final_url, sel_registerName("startAccessingSecurityScopedResource"));
	char placeholder_path[1024];
	char final_path[1024];
	char dest_dir[1024];
	char dest_path[1024];
	id wrapper = nil;
	id err = nil;

	if (!url_to_path(placeholder_url, placeholder_path, sizeof(placeholder_path)) ||
	    !url_to_path(final_url, final_path, sizeof(final_path))) {
		err = make_downloads_error(self, -1000, CFSTR("Could not resolve download paths"));
		goto done;
	}
	if (strcmp(placeholder_path, final_path) == 0) {
		wrapper = dl_wrap_url(self, final_url, &err);
		goto done;
	}
	const char *p_slash = strrchr(placeholder_path, '/');
	if (p_slash != NULL && p_slash > placeholder_path) {
		size_t dlen = (size_t)(p_slash - placeholder_path);
		if (dlen >= sizeof(dest_dir)) {
			dlen = sizeof(dest_dir) - 1;
		}
		memcpy(dest_dir, placeholder_path, dlen);
		dest_dir[dlen] = '\0';
	} else {
		resolve_downloads_dir(dest_dir, sizeof(dest_dir), true);
	}
	if (!ensure_local_downloads_dirs(dest_dir)) {
		err = make_downloads_error(self, -1000, CFSTR("Downloads directory unavailable"));
		goto done;
	}
	const char *f_slash = strrchr(final_path, '/');
	const char *filename = (f_slash != NULL && f_slash[1] != '\0') ? f_slash + 1 : final_path;
	struct stat st;
	if (lstat(final_path, &st) != 0 && errno == ENOENT) {
		char existing_path[1024];
		struct stat est;
		int en = snprintf(existing_path, sizeof(existing_path), "%s/%s", dest_dir, filename);
		if (en > 0 && (size_t)en < sizeof(existing_path) && lstat(existing_path, &est) == 0) {
			CFURLRef existing_url = CFURLCreateFromFileSystemRepresentation(
			    NULL, (const UInt8 *)existing_path, (CFIndex)en, S_ISDIR(est.st_mode));
			if (existing_url != NULL) {
				wrapper = dl_wrap_url(self, (id)existing_url, &err);
				CFRelease(existing_url);
				goto done;
			}
		}
	}
	if (!choose_dest_path(dest_dir, filename, placeholder_path, dest_path, sizeof(dest_path))) {
		err = make_downloads_error(self, -1000, CFSTR("Could not choose final destination"));
		goto done;
	}
	bool is_dir = lstat(final_path, &st) == 0 && S_ISDIR(st.st_mode);
	CFURLRef dest_url = CFURLCreateFromFileSystemRepresentation(
	    NULL, (const UInt8 *)dest_path, (CFIndex)strlen(dest_path), is_dir);
	if (dest_url == NULL) {
		err = make_downloads_error(self, -1000, CFSTR("Could not create destination URL"));
		goto done;
	}
	Class fm_cls = objc_getClass("NSFileManager");
	id fm = fm_cls != Nil ? ((id (*)(id, SEL))objc_msgSend)((id)fm_cls, sel_registerName("defaultManager")) : nil;
	id target_url = (id)dest_url;
	bool ok = false;
	if (strcmp(dest_path, placeholder_path) == 0) {
		if (fm != nil) {
			id resulting = nil;
			ok = ((bool (*)(id, SEL, id, id, id, uint64_t, id *, id *))objc_msgSend)(
			    fm, sel_registerName("replaceItemAtURL:withItemAtURL:backupItemName:options:resultingItemURL:error:"),
			    placeholder_url, final_url, nil, 0, &resulting, &err);
			if (ok && resulting != nil) {
				target_url = resulting;
			}
		}
		if (!ok) {
			if (fm != nil) {
				(void)((bool (*)(id, SEL, id, id *))objc_msgSend)(
				    fm, sel_registerName("removeItemAtURL:error:"), placeholder_url, NULL);
			}
			ok = dl_transfer_item(fm, final_url, final_path, (id)dest_url, dest_path, &err);
		}
	} else {
		ok = dl_transfer_item(fm, final_url, final_path, (id)dest_url, dest_path, &err);
		if (ok && fm != nil) {
			(void)((bool (*)(id, SEL, id, id *))objc_msgSend)(
			    fm, sel_registerName("removeItemAtURL:error:"), placeholder_url, NULL);
		}
	}
	if (!ok) {
		log_dl_error("replace", final_path, dest_path, err);
		CFRelease(dest_url);
		goto done;
	}
	log_msg("hakios-files: downloads replaced %s -> %s\n", final_path, dest_path);
	wrapper = dl_wrap_url(self, target_url, &err);
	CFRelease(dest_url);

done:
	if (f_scoped) {
		((void (*)(id, SEL))objc_msgSend)(final_url, sel_registerName("stopAccessingSecurityScopedResource"));
	}
	if (p_scoped) {
		((void (*)(id, SEL))objc_msgSend)(placeholder_url, sel_registerName("stopAccessingSecurityScopedResource"));
	}
	if (wrapper == nil && err == nil) {
		err = make_downloads_error(self, -1000, CFSTR("Download replace failed"));
	}
	completion(wrapper, wrapper != nil ? nil : err);
}

static void
install_downloads_hooks(void)
{
	Class dl_cls = objc_getClass("DLDocumentDownloads");
	if (dl_cls == Nil) {
		log_msg("hakios-files: DLDocumentDownloads unavailable\n");
		return;
	}
	Method m_placeholder = class_getInstanceMethod(
	    dl_cls, sel_registerName("importPlaceholderAtURLToDownloadsDirectory:completionHandler:"));
	if (m_placeholder != NULL) {
		method_setImplementation(m_placeholder, (IMP)dl_import_placeholder);
	}
	Method m_replace = class_getInstanceMethod(
	    dl_cls, sel_registerName("replacePlaceholder:withFinalFileURL:completionHandler:"));
	if (m_replace != NULL) {
		method_setImplementation(m_replace, (IMP)dl_replace_placeholder);
	}
	Method m_downloads = class_getInstanceMethod(
	    dl_cls, sel_registerName("importItemAtURLToDownloads:completionHandler:"));
	if (m_downloads != NULL) {
		method_setImplementation(m_downloads, (IMP)dl_import_to_downloads);
	}
	Method m_documents = class_getInstanceMethod(
	    dl_cls, sel_registerName("importItemAtURLToDocuments:completionHandler:"));
	if (m_documents != NULL) {
		method_setImplementation(m_documents, (IMP)dl_import_to_documents);
	}
	log_msg("hakios-files: enabled local Downloads hooks\n");
}

__attribute__((constructor))
static void
files_init(void)
{
	struct statfs volume;
	if (statfs("/private/var", &volume) != 0 || strcmp(volume.f_mntonname, "/private/var") != 0 ||
	    strcmp(volume.f_fstypename, "hfs") != 0) {
		return;
	}
	var_on_ramfs = strcmp(volume.f_fstypename, "ramfs") == 0;
	const char *prog = getprogname();
	is_files_app = prog != NULL && strcmp(prog, "Files") == 0;
	mirror_os_log = is_files_app;
	if (mirror_os_log) {
		dispatch_async_f(dispatch_get_main_queue(), NULL, install_files_ui_hooks);
	}
	if (prog != NULL && strcmp(prog, "fileproviderd") == 0) {
		install_fpd_volume_hook();
		install_fpd_bookmark_hooks();
		return;
	}
	dispatch_once_f(&local_url_once, NULL, prepare_local_url);
	if (prog != NULL && strcmp(prog, "com.apple.DocumentManagerCore.Downloads") == 0) {
		install_downloads_hooks();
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
	install_item_url_hooks();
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
