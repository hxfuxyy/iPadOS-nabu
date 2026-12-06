#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fts.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>

struct storage_space {
	int64_t system, data, free;
};

static bool
read_storage(struct storage_space *space)
{
	struct statfs system, data;
	if (statfs("/private/var", &data) != 0 || strcmp(data.f_mntonname, "/private/var") != 0 ||
	    (strcmp(data.f_fstypename, "hfs") != 0 && strcmp(data.f_fstypename, "ramfs") != 0) ||
	    statfs("/", &system) != 0 ||
	    data.f_bsize == 0 || system.f_bsize == 0 || data.f_blocks == 0 || system.f_blocks == 0) {
		return false;
	}
	uint64_t system_bytes, data_bytes;
	if (__builtin_mul_overflow(system.f_blocks, system.f_bsize, &system_bytes) ||
	    __builtin_mul_overflow(data.f_blocks, data.f_bsize, &data_bytes) ||
	    system_bytes > INT64_MAX || data_bytes > INT64_MAX - system_bytes) {
		return false;
	}
	uint64_t free_blocks = data.f_bavail < data.f_blocks ? data.f_bavail : data.f_blocks;
	*space = (struct storage_space){ system_bytes, data_bytes, free_blocks * data.f_bsize };
	return true;
}

static id (*original_space_init)(id __attribute__((ns_consumed)), SEL, int64_t, int64_t, int64_t)
    __attribute__((ns_returns_retained));
static int64_t (*original_device_size)(id, SEL);
static NSDictionary *(*original_resource_values)(NSURL *, SEL, NSArray *, NSError **);

/* SpaceAttribution's client interfaces used by StorageUI in 24B119. */
@protocol HakiosApplicationRecord <NSObject>
+ (id<NSFastEnumeration>)enumeratorWithOptions:(NSUInteger)options;
- (NSString *)bundleIdentifier;
- (NSURL *)URL;
- (NSURL *)dataContainerURL;
@end

@protocol HakiosAppSize <NSObject>
+ (id)sizeWithFixedSize:(uint64_t)fixed dataSize:(uint64_t)data;
+ (id)newWithFixedSize:(uint64_t)fixed andDataSize:(uint64_t)data;
- (void)setPhysicalSize:(uint64_t)size;
@end

@protocol HakiosAppSizes
- (void)setDiskCapacity:(uint64_t)capacity;
- (void)setDiskUsed:(uint64_t)used;
- (void)setAppData:(NSDictionary *)appData;
- (void)updateBundleIDs:(NSSet *)bundleIDs withAppSize:(id)size;
- (void)updateAppSet:(NSSet *)bundleIDs withAppSize:(id)size;
- (void)populateAppsData;
- (void)updateTimestamp;
@end

@protocol HakiosURLSize
- (instancetype)initWithSize:(uint64_t)size mayBePartOfCloneChain:(BOOL)cloned;
@end

@protocol HakiosURLSizes
- (void)addURL:(NSURL *)url withSizeInfo:(id)size;
@end

typedef void (^size_results_reply)(id, NSError *);
typedef void (^volume_size_reply)(uint64_t, uint64_t, NSError *);

static void (*original_app_sizes)(id, SEL, NSUInteger, size_results_reply);
static void (*original_stop_app_sizes)(id, SEL);
static void (*original_url_sizes)(id, SEL, NSArray *, size_results_reply);
static void (*original_stop_url_sizes)(id, SEL);
static void (*original_volume_size)(id, SEL, NSURL *, NSUInteger, volume_size_reply);
static Class<HakiosApplicationRecord> application_record;
static Class<HakiosAppSize> app_size_class;
static Class app_sizes_class;
static Class url_size_class;
static Class url_sizes_class;
static NSString *system_category;
static bool use_new_app_size;
static bool use_update_app_set;
static bool use_populate_apps_data;
static dispatch_queue_t sizing_queue;
static char sizing_request;

static uint64_t
allocated_size(const char *path)
{
	if (path == NULL) {
		return 0;
	}
	char *root = strdup(path);
	if (root == NULL) {
		return 0;
	}
	char *paths[] = { root, NULL };
	FTS *tree = fts_open(paths, FTS_PHYSICAL | FTS_XDEV | FTS_NOCHDIR, NULL);
	NSMutableSet<NSNumber *> *links = nil;
	uint64_t bytes = 0;
	dev_t root_device = 0;
	FTSENT *entry;
	while (tree != NULL && (entry = fts_read(tree)) != NULL) {
		if (entry->fts_info != FTS_D && entry->fts_info != FTS_F &&
		    entry->fts_info != FTS_SL && entry->fts_info != FTS_SLNONE) {
			continue;
		}
		const struct stat *st = entry->fts_statp;
		if (entry->fts_level == FTS_ROOTLEVEL) {
			root_device = st->st_dev;
		}
		if (st->st_blocks <= 0 || st->st_dev != root_device) {
			continue;
		}
		if (entry->fts_info != FTS_D && st->st_nlink > 1) {
			if (links == nil) {
				links = [NSMutableSet set];
			}
			NSNumber *inode = @(st->st_ino);
			if ([links containsObject:inode]) {
				continue;
			}
			[links addObject:inode];
		}
		uint64_t blocks = (uint64_t)st->st_blocks;
		if (blocks > (INT64_MAX - bytes) / 512) {
			bytes = INT64_MAX;
			break;
		}
		bytes += blocks * 512;
	}
	if (tree != NULL) {
		fts_close(tree);
	}
	free(root);
	return bytes;
}

static id<HakiosAppSize>
app_size(uint64_t fixed, uint64_t data)
{
	id<HakiosAppSize> size = use_new_app_size ?
	    [app_size_class newWithFixedSize:fixed andDataSize:data] :
	    [app_size_class sizeWithFixedSize:fixed dataSize:data];
	[size setPhysicalSize:fixed + data];
	return size;
}

static id
measure_app_sizes(id sizer, id request)
{
	struct storage_space space;
	if (!read_storage(&space)) {
		return nil;
	}
	id<NSFastEnumeration> records = [application_record enumeratorWithOptions:0];
	if (records == nil) {
		return nil;
	}
	id<HakiosAppSizes> result = [[app_sizes_class alloc] init];
	NSMutableDictionary *sizes = [NSMutableDictionary dictionary];
	uint64_t system = space.system;
	for (id<HakiosApplicationRecord> record in records) {
		@autoreleasepool {
			if (objc_getAssociatedObject(sizer, &sizing_request) != request) {
				return nil;
			}
			NSString *identifier = record.bundleIdentifier;
			if (!identifier.length || sizes[identifier] != nil) {
				continue;
			}
			NSURL *bundle = record.URL;
			NSURL *container = record.dataContainerURL;
			const char *bundle_path = bundle.fileSystemRepresentation;
			uint64_t fixed = allocated_size(bundle_path);
			uint64_t data = allocated_size(container.fileSystemRepresentation);
			struct statfs volume;
			if (bundle_path != NULL && statfs(bundle_path, &volume) == 0 &&
			    strcmp(volume.f_mntonname, "/") == 0) {
				system -= MIN(system, fixed);
			}
			sizes[identifier] = app_size(fixed, data);
		}
	}
	sizes[system_category] = app_size(system, 0);
	for (NSString *identifier in sizes) {
		if (use_update_app_set) {
			[result updateAppSet:[NSSet setWithObject:identifier] withAppSize:sizes[identifier]];
		} else {
			[result updateBundleIDs:[NSSet setWithObject:identifier] withAppSize:sizes[identifier]];
		}
	}
	if (use_populate_apps_data) {
		[result populateAppsData];
	} else {
		[result setAppData:sizes];
	}
	[result setDiskCapacity:space.system + space.data];
	[result setDiskUsed:space.system + space.data - space.free];
	[result updateTimestamp];
	fprintf(stderr, "hakios-storage: measured %lu application records\n", (unsigned long)(sizes.count - 1));
	return result;
}

static void
submit_size_request(id sizer, size_results_reply reply, id (^measure)(id, id))
{
	id request = [NSObject new];
	objc_setAssociatedObject(sizer, &sizing_request, request, OBJC_ASSOCIATION_RETAIN);
	__weak id weak_sizer = sizer;
	dispatch_async(sizing_queue, ^{
		id current = weak_sizer;
		if (current == nil || objc_getAssociatedObject(current, &sizing_request) != request) {
			return;
		}
		id result = measure(current, request);
		dispatch_async(dispatch_get_main_queue(), ^{
			id current = weak_sizer;
			if (current != nil && objc_getAssociatedObject(current, &sizing_request) == request) {
				NSError *error = result ? nil : [NSError errorWithDomain:NSPOSIXErrorDomain code:EIO userInfo:nil];
				reply(result, error);
			}
		});
	});
}

static void
data_app_sizes(id sizer, SEL selector, NSUInteger options, size_results_reply reply)
{
	struct storage_space space;
	if (reply == nil || !read_storage(&space)) {
		original_app_sizes(sizer, selector, options, reply);
		return;
	}
	submit_size_request(sizer, reply, ^id(id current, id request) {
		return measure_app_sizes(current, request);
	});
}

static void
data_stop_app_sizes(id sizer, SEL selector)
{
	objc_setAssociatedObject(sizer, &sizing_request, nil, OBJC_ASSOCIATION_RETAIN);
	original_stop_app_sizes(sizer, selector);
}

static void
data_url_sizes(id sizer, SEL selector, NSArray<NSURL *> *urls, size_results_reply reply)
{
	struct storage_space space;
	if (reply == nil || !read_storage(&space)) {
		original_url_sizes(sizer, selector, urls, reply);
		return;
	}
	NSArray *requested_urls = [urls copy];
	submit_size_request(sizer, reply, ^id(id current, id request) {
		id<HakiosURLSizes> result = [[url_sizes_class alloc] init];
		for (NSURL *url in requested_urls) {
			if (objc_getAssociatedObject(current, &sizing_request) != request) {
				return nil;
			}
			if (![url isKindOfClass:[NSURL class]] || !url.isFileURL) {
				continue;
			}
			uint64_t bytes = allocated_size(url.fileSystemRepresentation);
			id<HakiosURLSize> size = [url_size_class alloc];
			[result addURL:url withSizeInfo:[size initWithSize:bytes mayBePartOfCloneChain:NO]];
		}
		return result;
	});
}

static void
data_stop_url_sizes(id sizer, SEL selector)
{
	objc_setAssociatedObject(sizer, &sizing_request, nil, OBJC_ASSOCIATION_RETAIN);
	original_stop_url_sizes(sizer, selector);
}

static void
data_volume_size(id self, SEL selector, NSURL *url, NSUInteger options, volume_size_reply reply)
{
	struct storage_space space;
	if (reply == nil || !url.isFileURL || ![url.path isEqualToString:@"/"] || !read_storage(&space)) {
		original_volume_size(self, selector, url, options, reply);
		return;
	}
	uint64_t capacity = space.system + space.data;
	dispatch_async(dispatch_get_main_queue(), ^{
		reply(capacity - space.free, capacity, nil);
	});
}

static void
install_space_attribution(void)
{
	void *framework = dlopen("/System/Library/PrivateFrameworks/SpaceAttribution.framework/SpaceAttribution",
	    RTLD_LAZY | RTLD_LOCAL);
	if (framework == NULL) {
		return;
	}
	Method volume = class_getClassMethod(objc_getClass("SAVolumeSizer"),
	    sel_registerName("computeSizeOfVolumeAtURL:options:completionHandler:"));
	if (volume != NULL) {
		original_volume_size = (void *)method_getImplementation(volume);
		method_setImplementation(volume, (IMP)data_volume_size);
	}
	sizing_queue = dispatch_queue_create("com.hakios.storage-sizes", DISPATCH_QUEUE_SERIAL);
	Class url_sizer = objc_getClass("SAURLSizer");
	Method url_start = class_getInstanceMethod(url_sizer, sel_registerName("startObservingURLs:updateHandler:"));
	Method url_stop = class_getInstanceMethod(url_sizer, sel_registerName("stopObserving"));
	url_size_class = objc_getClass("SAURLSize");
	url_sizes_class = objc_getClass("SAURLSizerResults");
	if (url_start != NULL && url_stop != NULL &&
	    [url_size_class instancesRespondToSelector:@selector(initWithSize:mayBePartOfCloneChain:)] &&
	    [url_sizes_class instancesRespondToSelector:@selector(addURL:withSizeInfo:)]) {
		original_url_sizes = (void *)method_getImplementation(url_start);
		original_stop_url_sizes = (void *)method_getImplementation(url_stop);
		method_setImplementation(url_stop, (IMP)data_stop_url_sizes);
		method_setImplementation(url_start, (IMP)data_url_sizes);
	}
	Class sizer = objc_getClass("SAAppSizer");
	Method start = class_getInstanceMethod(sizer, sel_registerName("startObservingWithScanOptions:updateHandler:"));
	Method stop = class_getInstanceMethod(sizer, sel_registerName("stopObserving"));
	application_record = objc_getClass("LSApplicationRecord");
	app_size_class = objc_getClass("SAAppSize");
	app_sizes_class = objc_getClass("SAAppSizerResults");
	NSString *const *category = (NSString *const *)dlsym(framework, "SACategoryIdentifierSystem");
	bool has_size_ctor = [app_size_class respondsToSelector:@selector(sizeWithFixedSize:dataSize:)];
	use_new_app_size = !has_size_ctor &&
	    [app_size_class respondsToSelector:@selector(newWithFixedSize:andDataSize:)];
	bool has_update_ids = [app_sizes_class instancesRespondToSelector:@selector(updateBundleIDs:withAppSize:)];
	use_update_app_set = !has_update_ids &&
	    [app_sizes_class instancesRespondToSelector:@selector(updateAppSet:withAppSize:)];
	use_populate_apps_data = [app_sizes_class instancesRespondToSelector:@selector(populateAppsData)];
	if (start == NULL || stop == NULL ||
	    ![application_record respondsToSelector:@selector(enumeratorWithOptions:)] ||
	    (!has_size_ctor && !use_new_app_size) ||
	    (!has_update_ids && !use_update_app_set)) {
		fprintf(stderr, "hakios-storage: SpaceAttribution app sizing interfaces unavailable\n");
		return;
	}
	system_category = (category != NULL && *category != nil) ? *category : @"com.apple.fakeapp.System";
	original_app_sizes = (void *)method_getImplementation(start);
	original_stop_app_sizes = (void *)method_getImplementation(stop);
	method_setImplementation(stop, (IMP)data_stop_app_sizes);
	method_setImplementation(start, (IMP)data_app_sizes);
	fprintf(stderr, "hakios-storage: filesystem sizing enabled\n");
}

static id __attribute__((ns_returns_retained))
data_space_init(id self __attribute__((ns_consumed)), SEL selector, int64_t total, int64_t free, int64_t purgeable)
{
	struct storage_space space;
	if (read_storage(&space)) {
		return original_space_init(self, selector, space.system + space.data, space.free, 0);
	}
	return original_space_init(self, selector, total, free, purgeable);
}

static int64_t
data_device_size(id self, SEL selector)
{
	struct storage_space space;
	return read_storage(&space) ? space.system + space.data : original_device_size(self, selector);
}

static NSDictionary *
data_resource_values(NSURL *url, SEL selector, NSArray *keys, NSError **error)
{
	struct storage_space space;
	bool wants_capacity = [keys containsObject:NSURLVolumeTotalCapacityKey] ||
	    [keys containsObject:NSURLVolumeAvailableCapacityKey] ||
	    [keys containsObject:NSURLVolumeAvailableCapacityForImportantUsageKey] ||
	    [keys containsObject:NSURLVolumeAvailableCapacityForOpportunisticUsageKey];
	if (!wants_capacity || !url.isFileURL || ![url.path isEqualToString:@"/"] || !read_storage(&space)) {
		return original_resource_values(url, selector, keys, error);
	}
	NSDictionary *sizes = @{
		NSURLVolumeTotalCapacityKey: @(space.system + space.data),
		NSURLVolumeAvailableCapacityKey: @(space.free),
		NSURLVolumeAvailableCapacityForImportantUsageKey: @(space.free),
		NSURLVolumeAvailableCapacityForOpportunisticUsageKey: @(space.free),
	};
	NSMutableArray *other_keys = [keys mutableCopy];
	[other_keys removeObjectsInArray:sizes.allKeys];
	NSMutableDictionary *values = [NSMutableDictionary dictionary];
	if (other_keys.count) {
		NSDictionary *other = original_resource_values(url, selector, other_keys, error);
		if (!other) {
			return nil;
		}
		[values addEntriesFromDictionary:other];
	}
	for (NSString *key in keys) {
		if (sizes[key]) {
			values[key] = sizes[key];
		}
	}
	return values;
}

static uintptr_t
adrp_target(const uint32_t *pc, uint32_t insn)
{
	uint64_t imm = (((uint64_t)(insn >> 5) & 0x7ffffU) << 2) | ((insn >> 29) & 0x3U);
	int64_t delta = ((int64_t)(imm << 43)) >> 31;
	return (uintptr_t)(((int64_t)((uintptr_t)pc & ~(uintptr_t)0xfff)) + delta);
}

static void
seed_storage_ui_capacity(int64_t total)
{
	void *ui = dlopen("/System/Library/PrivateFrameworks/StorageUI.framework/StorageUI", RTLD_LAZY | RTLD_LOCAL);
	const uint32_t *function = ui ? ptrauth_strip(dlsym(ui, "STMGestaltTotalDiskCapacity"),
	    ptrauth_key_function_pointer) : NULL;
	if (function == NULL ||
	    (function[0] & 0x9f00001fU) != 0x90000008U ||
	    (function[1] & 0xffc003ffU) != 0xf9400108U ||
	    function[2] != 0xb100051fU ||
	    function[3] != 0x540000e1U ||
	    (function[4] & 0x9f00001fU) != 0x90000008U ||
	    (function[5] & 0xffc003ffU) != 0xf9400100U) {
		fprintf(stderr, "hakios-storage: StorageUI capacity cache layout unavailable\n");
		return;
	}
	uintptr_t once_addr = adrp_target(&function[0], function[0]) + (((function[1] >> 10) & 0xfffU) * 8U);
	uintptr_t cap_addr = adrp_target(&function[4], function[4]) + (((function[5] >> 10) & 0xfffU) * 8U);
	dispatch_once_t *once = (dispatch_once_t *)once_addr;
	CFNumberRef *capacity = (CFNumberRef *)cap_addr;
	dispatch_once(once, ^{
		*capacity = CFNumberCreate(NULL, kCFNumberSInt64Type, &total);
	});
}

/* StorageData's GetDeviceSpace asks getattrlist("/") for the volume size
 * and available space. Its model needs both actual mounts on Nabu. */
void
hakios_storage_init(void)
{
	struct storage_space space;
	if (!read_storage(&space)) {
		return;
	}
	Method resource_values = class_getInstanceMethod([NSURL class], @selector(resourceValuesForKeys:error:));
	if (resource_values != NULL) {
		original_resource_values = (void *)method_getImplementation(resource_values);
		method_setImplementation(resource_values, (IMP)data_resource_values);
	}
	seed_storage_ui_capacity(space.system + space.data);
	install_space_attribution();

	if (dlopen("/System/Library/PrivateFrameworks/StorageData.framework/StorageData", RTLD_LAZY | RTLD_LOCAL) == NULL) {
		fprintf(stderr, "hakios-storage: StorageData unavailable\n");
		return;
	}
	Method space_init = class_getInstanceMethod(objc_getClass("STStorageSpace"),
	    sel_registerName("initWithTotal:free:purgeable:"));
	Method device_size = class_getInstanceMethod(objc_getClass("STStorageDiskMonitor"), sel_registerName("deviceSize"));
	if (space_init == NULL || device_size == NULL) {
		fprintf(stderr, "hakios-storage: StorageData accounting methods unavailable\n");
		return;
	}
	original_space_init = (void *)method_getImplementation(space_init);
	original_device_size = (void *)method_getImplementation(device_size);
	method_setImplementation(space_init, (IMP)data_space_init);
	method_setImplementation(device_size, (IMP)data_device_size);
	fprintf(stderr, "hakios-storage: reporting %lld system + %lld data bytes, %lld bytes free\n",
	    (long long)space.system, (long long)space.data, (long long)space.free);
}

/* Settings also binds MobileGestalt for device capacity. StorageUI uses the
 * hash of DiskUsage and reads the plain TotalDiskCapacity dictionary field. */
CFTypeRef
hakios_copy_storage_answer(CFStringRef key)
{
	bool disk_usage = CFEqual(key, CFSTR("DiskUsage")) || CFEqual(key, CFSTR("uyejyEdaxNWSRQQwHmXz1A"));
	const CFStringRef keys[] = { CFSTR("TotalDiskCapacity"), CFSTR("TotalSystemCapacity"), CFSTR("TotalDataCapacity"),
		CFSTR("AmountDataAvailable"), CFSTR("TotalDataAvailable"), CFSTR("TotalSystemAvailable") };
	const CFStringRef hashes[] = { CFSTR("VGgUE8ENLhWPEjtVcwVzaA"), CFSTR("l4o5cnEilhg/c2HTRFvD5g"), NULL,
		CFSTR("3EclhP6O4G+YdCpQeJtCJw"), NULL, NULL };
	size_t count = sizeof(keys) / sizeof(keys[0]);
	size_t index = 0;
	for (; !disk_usage && index < count; index++) {
		if (CFEqual(key, keys[index]) || (hashes[index] && CFEqual(key, hashes[index]))) {
			break;
		}
	}
	struct storage_space space;
	if (index == count || !read_storage(&space)) {
		return NULL;
	}
	const int64_t bytes[] = { space.system + space.data, space.system, space.data, space.free, space.free, 0 };
	if (!disk_usage) {
		return CFNumberCreate(NULL, kCFNumberSInt64Type, &bytes[index]);
	}
	CFMutableDictionaryRef answer = CFDictionaryCreateMutable(NULL, count,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (answer == NULL) {
		return NULL;
	}
	for (size_t i = 0; i < count; i++) {
		CFNumberRef value = CFNumberCreate(NULL, kCFNumberSInt64Type, &bytes[i]);
		if (value == NULL) {
			CFRelease(answer);
			return NULL;
		}
		CFDictionarySetValue(answer, keys[i], value);
		CFRelease(value);
	}
	return answer;
}
