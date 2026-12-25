/*
 * Espresso (Apple's neural networks) picks Metal's MPSNeuralNetwork, which aborts the app here: Photos closed at
 * every video. Its own setting puts all of them on the processor. Part of libhakios-sb.dylib.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

static void
set_engine(void *context __attribute__((unused)))
{
	const CFStringRef key = CFSTR("espresso.force_engine");
	const int wanted = 0;
	const char *line = "hakios: SpringBoard: neural networks run on the processor\n";
	CFTypeRef old = CFPreferencesCopyValue(key, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &wanted);

	if (old == NULL || !CFEqual(old, number)) {
		CFPreferencesSetValue(key, number, kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
		if (!CFPreferencesSynchronize(kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost)) {
			line = "hakios: SpringBoard: the engine of the neural networks could not be set: Photos may close at a video\n";
		}
	}
	if (old != NULL) {
		CFRelease(old);
	}
	CFRelease(number);

	int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK);
	if (fd >= 0) {
		write(fd, line, strlen(line));
		close(fd);
	}
}

__attribute__((constructor)) static void
networks_start(void)
{
	/* Foundation is not up yet in a constructor */
	dispatch_async_f(dispatch_get_main_queue(), NULL, set_engine);
}
