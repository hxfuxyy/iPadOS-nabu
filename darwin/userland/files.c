#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>

/* Darwin's C++ ABI returns TNodePtr through x8. The Swift indirect-result
 * convention gives the same register and leaves ownership with the caller. */
typedef void __attribute__((swiftcall)) copy_boot_node_fn(
    void **node __attribute__((swift_indirect_result)));

extern int __cxa_guard_acquire(uint64_t *);
extern void __cxa_guard_release(uint64_t *);
extern void objc_release(id);

static id (*original_shared_node)(id, SEL, id);
static uintptr_t desktop_base;
static dispatch_once_t boot_once;
static dispatch_once_t local_url_once;
static bool have_boot_node;
static bool hfs_data;

static void
seed_boot_url(uintptr_t base)
{
	uint64_t *url_guard = (uint64_t *)(base + 0x609b5858);
	CFURLRef *boot_url = (CFURLRef *)(base + 0x609b56a0);

	/* BootURL normally caches a CFURL file reference made from "/".
	 * The boot mount has a fixed path. Initialize its URL with that path
	 * so DesktopServices can resolve it without file-reference conversion. */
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
	copy_boot_node_fn *copy_boot_node = ptrauth_sign_unauthenticated((copy_boot_node_fn *)(base + 0x40b8),
	    ptrauth_key_function_pointer, 0);
	void *node = NULL;
	copy_boot_node(&node);
	have_boot_node = node != NULL;
	/* TNodePtr holds a retained FINode. */
	objc_release(node);
	fprintf(stderr, "hakios-files: DesktopServices boot node %s\n", have_boot_node ? "ready" : "unavailable");
}

static void
prepare_local_url(void *context)
{
	uintptr_t base = (uintptr_t)context;
	const uint32_t lock_and_load[] = {
		0xb03047e0, 0x91198000, 0x95a635ba, 0xd03047f5, 0xf943d6a8, 0xb5000628,
	};
	if (memcmp((const void *)(base + 0xb7870), lock_and_load, sizeof(lock_and_load)) != 0) {
		return;
	}

	/* Let the native helper try its group container and provider domain.
	 * Its unsuccessful lookup leaves the cache empty. */
	Class cls = objc_getClass("FILocalStorageNode");
	SEL selector = sel_registerName("localStorageFolderURL");
	if (class_getClassMethod(cls, selector) == NULL ||
	    ((id (*)(id, SEL))objc_msgSend)((id)cls, selector) != nil) {
		return;
	}

	static const char path[] = "/private/var/mobile/Documents";
	struct stat st;
	struct statfs volume;
	if (lstat(path, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 501 ||
	    statfs(path, &volume) != 0 || strcmp(volume.f_mntonname, "/private/var") != 0) {
		return;
	}
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, sizeof(path) - 1, true);
	if (url == NULL) {
		return;
	}
	/* LocalStorageURL's std::mutex wraps pthread_mutex_t at this address. */
	pthread_mutex_t *lock = (pthread_mutex_t *)(base + 0x609b4660);
	CFURLRef *cached_url = (CFURLRef *)(base + 0x609b57a8);
	if (pthread_mutex_lock(lock) == 0) {
		if (*cached_url == NULL) {
			*cached_url = url;
			url = NULL;
		}
		pthread_mutex_unlock(lock);
	}
	if (url != NULL) {
		CFRelease(url);
	} else {
		fprintf(stderr, "hakios-files: using local Documents folder\n");
	}
}

static id
local_storage_node(id self, SEL selector, id domain)
{
	if (desktop_base != 0) {
		dispatch_once_f(&boot_once, (void *)desktop_base, prepare_boot_node);
	}
	/* GetNodeFromPath dereferences the boot TNode before checking for nil. */
	if (!have_boot_node) {
		return nil;
	}
	id node = original_shared_node(self, selector, domain);
	if (node == nil && hfs_data) {
		dispatch_once_f(&local_url_once, (void *)desktop_base, prepare_local_url);
		node = original_shared_node(self, selector, domain);
	}
	return node;
}

/* Locate the two private routines and the BootURL cache in the inspected
 * iPadOS 24B119 DesktopServices image. The instruction checks include
 * the ADRP/LDR pairs that locate the guard and the cached CFURL. */
static uintptr_t
desktop_services_base(IMP shared_node)
{
	const void *impl = ptrauth_strip(shared_node, ptrauth_key_function_pointer);
	Dl_info info;
	if (!dladdr(impl, &info) || (uintptr_t)impl - (uintptr_t)info.dli_fbase != 0x35f8c) {
		return 0;
	}
	uintptr_t base = (uintptr_t)info.dli_fbase;
	const uint32_t node_code[] = { 0xaa0803f3, 0xb0304d88, 0xf9432508, 0xb100051f };
	const uint32_t url_code[] = {
		0x90304d88, 0x91216108, 0x38bfc108, 0x360001e8, 0x90304d88, 0xf9435100, 0xf9000260,
	};
	if (memcmp((const void *)(base + 0x40cc), node_code, sizeof(node_code)) != 0 ||
	    memcmp((const void *)(base + 0x568c), url_code, sizeof(url_code)) != 0) {
		return 0;
	}
	return base;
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
	hfs_data = strcmp(volume.f_fstypename, "hfs") == 0;

	Class local_storage = objc_getClass("FILocalStorageNode");
	if (local_storage == Nil) {
		/* Keep the framework loaded for the lifetime of the replacement. */
		if (dlopen("/System/Library/PrivateFrameworks/DesktopServicesPriv.framework/DesktopServicesPriv",
		    RTLD_LAZY | RTLD_LOCAL) != NULL) {
			local_storage = objc_getClass("FILocalStorageNode");
		}
	}
	Method shared_node = class_getClassMethod(local_storage, sel_registerName("sharedNodeWithDomain:"));
	if (shared_node == NULL) {
		fprintf(stderr, "hakios-files: DesktopServices local storage method unavailable\n");
		return;
	}
	IMP original = method_getImplementation(shared_node);
	desktop_base = desktop_services_base(original);
	original_shared_node = (void *)original;
	if (desktop_base != 0) {
		/* DesktopServices may initialize BootNode before Files requests its
		 * local storage node. Publish the path during library initialization. */
		seed_boot_url(desktop_base);
	} else {
		fprintf(stderr, "hakios-files: DesktopServices boot node layout unavailable\n");
	}
	method_setImplementation(shared_node, (IMP)local_storage_node);
}
