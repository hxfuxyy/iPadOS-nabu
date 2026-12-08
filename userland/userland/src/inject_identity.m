/* Display identity for iPadOS's AboutSettings bundle, loaded into Preferences only. */
#import <Foundation/Foundation.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern NSString *DeviceName(void);
extern CFTypeRef MGCopyAnswer(CFStringRef key, CFDictionaryRef options);
extern Boolean MGGetBoolAnswer(CFStringRef key);
extern void hakios_storage_init(void);
extern CFTypeRef hakios_copy_storage_answer(CFStringRef key) CF_RETURNS_RETAINED;

static BOOL is_nabu;
static NSString *about_serial;
static NSString *const product_name = @"Xiaomi Pad 5";
static NSString *const model_number = @"nabu";

static NSString *
copy_tree_string(io_registry_entry_t entry, CFStringRef key)
{
	CFTypeRef property = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
	if (!property) {
		return nil;
	}
	id value = CFBridgingRelease(property);
	if ([value isKindOfClass:[NSData class]]) {
		NSData *data = value;
		if (data.length && ((const UInt8 *)data.bytes)[data.length - 1] == 0) {
			return [[NSString alloc] initWithBytes:data.bytes length:data.length - 1 encoding:NSASCIIStringEncoding];
		}
	}
	return [value isKindOfClass:[NSString class]] ? value : nil;
}

__attribute__((constructor))
static void
load_identity(void)
{
	if (strcmp(getprogname(), "Preferences") != 0) {
		return;
	}
	@autoreleasepool {
		io_registry_entry_t chosen = IORegistryEntryFromPath(MACH_PORT_NULL, "IODeviceTree:/chosen");
		if (chosen) {
			is_nabu = [copy_tree_string(chosen, CFSTR("darwin-board")) isEqualToString:model_number];
			if (is_nabu) {
				about_serial = copy_tree_string(chosen, CFSTR("hakios,about-serial"));
				hakios_storage_init();
			}
			IOObjectRelease(chosen);
		}
	}
}

static NSString *
display_device_name(void)
{
	NSString *name = DeviceName();
	if (!is_nabu) {
		return name;
	}
	if (!name.length || [name isEqualToString:@"iPad"]) {
		return product_name;
	}
	return name;
}

static BOOL
is_about_settings(const void *caller)
{
	static const char suffix[] = "/AboutSettings.bundle/AboutSettings";
	Dl_info info;

	if (dladdr(caller, &info) == 0 || !info.dli_fname) {
		return NO;
	}
	size_t len = strlen(info.dli_fname);
	return len >= sizeof(suffix) - 1 && !strcmp(info.dli_fname + len - (sizeof(suffix) - 1), suffix);
}

static BOOL
is_rear_flash_key(CFStringRef key)
{
	return CFEqual(key, CFSTR("RearFacingCameraFlashCapability")) ||
	    CFEqual(key, CFSTR("camera-flash")) ||
	    CFEqual(key, CFSTR("rear-facing-camera-flash"));
}

static BOOL
has_hakios_torch(void)
{
	return access("/dev/hakios-torch", F_OK) == 0;
}

static CFTypeRef
display_answer(CFStringRef key, CFDictionaryRef options)
{
	if (key && is_rear_flash_key(key) && has_hakios_torch()) {
		return CFRetain(kCFBooleanTrue);
	}
	if (!is_nabu || !key) {
		return MGCopyAnswer(key, options);
	}
	CFTypeRef storage_answer = hakios_copy_storage_answer(key);
	if (storage_answer) {
		return storage_answer;
	}
	if (!is_about_settings(__builtin_extract_return_addr(__builtin_return_address(0)))) {
		return MGCopyAnswer(key, options);
	}
	if (CFEqual(key, CFSTR("ModelNumber")) || CFEqual(key, CFSTR("RegulatoryModelNumber"))) {
		return CFBridgingRetain(model_number);
	}
	if (CFEqual(key, CFSTR("RegionInfo"))) {
		return CFRetain(CFSTR(""));
	}
	if (CFEqual(key, CFSTR("SerialNumber"))) {
		return CFBridgingRetain(about_serial ?: @"");
	}
	CFTypeRef answer = MGCopyAnswer(key, options);
	if (CFEqual(key, CFSTR("ArtworkTraits")) && answer && CFGetTypeID(answer) == CFDictionaryGetTypeID()) {
		CFMutableDictionaryRef traits = CFDictionaryCreateMutableCopy(NULL, 0, answer);
		if (traits) {
			CFDictionarySetValue(traits, CFSTR("ArtworkDeviceProductDescription"), (__bridge CFStringRef)product_name);
			CFRelease(answer);
			return traits;
		}
	}
	return answer;
}

static Boolean
display_bool_answer(CFStringRef key)
{
	if (key && is_rear_flash_key(key) && has_hakios_torch()) {
		return true;
	}
	return MGGetBoolAnswer(key);
}

__attribute__((used, section("__DATA,__interpose")))
static const struct {
	const void *replacement, *original;
} interposed[] = {
	{ (const void *)display_device_name, (const void *)DeviceName },
	{ (const void *)display_answer, (const void *)MGCopyAnswer },
	{ (const void *)display_bool_answer, (const void *)MGGetBoolAnswer },
};
