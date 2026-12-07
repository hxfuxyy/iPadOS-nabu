#include <CoreFoundation/CoreFoundation.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char apple_hal_dir[] = "/Library/Apple/Audio/Plug-Ins/HAL";
static const char hakios_hal_dir[] = "/hakios/lib/HAL";
static const char system_bt_plugin[] = "/System/Library/Audio/Plug-Ins/HAL/BTAudioHALPlugin.driver/BTAudioHALPlugin";
static const char hakios_bt_plugin[] = "/hakios/lib/HAL/BTAudioHALPlugin.driver/BTAudioHALPlugin";

static bool
should_redirect_bt_hal(void)
{
	return access(system_bt_plugin, F_OK) != 0 && access(hakios_bt_plugin, F_OK) == 0;
}

static void
log_redirect_once(void)
{
	static bool logged;

	if (!__atomic_exchange_n(&logged, true, __ATOMIC_RELAXED)) {
		fprintf(stderr, "hakios: audio: redirecting %s -> %s for BTAudioHALPlugin\n",
		    apple_hal_dir, hakios_hal_dir);
	}
}

static CFURLRef
bt_hal_url_with_path(CFAllocatorRef allocator, CFStringRef filePath, CFURLPathStyle pathStyle, Boolean isDirectory)
{
	if (filePath != NULL && pathStyle == kCFURLPOSIXPathStyle && isDirectory &&
	    CFEqual(filePath, CFSTR("/Library/Apple/Audio/Plug-Ins/HAL")) && should_redirect_bt_hal()) {
		log_redirect_once();
		return CFURLCreateWithFileSystemPath(allocator, CFSTR("/hakios/lib/HAL"), pathStyle, isDirectory);
	}
	return CFURLCreateWithFileSystemPath(allocator, filePath, pathStyle, isDirectory);
}

static CFURLRef
bt_hal_url_from_fsrep(CFAllocatorRef allocator, const UInt8 *buffer, CFIndex bufLen, Boolean isDirectory)
{
	if (buffer != NULL && isDirectory && bufLen == (CFIndex)(sizeof(apple_hal_dir) - 1) &&
	    memcmp(buffer, apple_hal_dir, sizeof(apple_hal_dir) - 1) == 0 && should_redirect_bt_hal()) {
		log_redirect_once();
		return CFURLCreateFromFileSystemRepresentation(allocator, (const UInt8 *)hakios_hal_dir,
		    (CFIndex)(sizeof(hakios_hal_dir) - 1), isDirectory);
	}
	return CFURLCreateFromFileSystemRepresentation(allocator, buffer, bufLen, isDirectory);
}

__attribute__((used, section("__DATA,__interpose")))
static const struct {
	const void *replacement;
	const void *original;
} audio_bt_interposers[] = {
	{ (const void *)bt_hal_url_with_path, (const void *)CFURLCreateWithFileSystemPath },
	{ (const void *)bt_hal_url_from_fsrep, (const void *)CFURLCreateFromFileSystemRepresentation },
};
