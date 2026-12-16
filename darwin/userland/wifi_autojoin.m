#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <notify.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <unistd.h>

@protocol AutoJoinInterface
- (void)activate;
- (void)invalidate;
- (BOOL)powerOn;
- (BOOL)userAutoJoinDisabled;
- (id)BSSID;
- (BOOL)performAutoJoinWithParameters:(id)parameters error:(NSError **)error;
@end

@protocol AutoJoinParameters
- (void)setTrigger:(long long)trigger;
@end

enum { ApplicationState = 31, PowerChanged = 1 };
static dispatch_queue_t queue;
static dispatch_source_t events;
static unsigned generation;
static bool (*unlocked)(void *);

static void
request_join(unsigned attempt)
{
	int present = 0;
	size_t size = sizeof(present);
	if (sysctlbyname("kern.hakios.wifi_present", &present, &size, NULL, 0) || !present) {
		return;
	}
	Class interface = NSClassFromString(@"CWFInterface");
	Class parameters = NSClassFromString(@"CWFAutoJoinParameters");
	if (![interface instancesRespondToSelector:@selector(activate)] ||
	    ![interface instancesRespondToSelector:@selector(invalidate)] ||
	    ![interface instancesRespondToSelector:@selector(powerOn)] ||
	    ![interface instancesRespondToSelector:@selector(BSSID)] ||
	    ![interface instancesRespondToSelector:@selector(performAutoJoinWithParameters:error:)] ||
	    ![interface instancesRespondToSelector:@selector(userAutoJoinDisabled)] ||
	    ![parameters instancesRespondToSelector:@selector(setTrigger:)]) {
		fprintf(stderr, "hakios-autojoin: CoreWiFi unavailable\n");
		return;
	}
	id<AutoJoinInterface> wifi = [[interface alloc] init];
	@try {
		[wifi activate];
		if (![wifi powerOn]) {
			fprintf(stderr, "hakios-autojoin: radio off or unavailable\n");
			return;
		}
		if ([wifi userAutoJoinDisabled] || [wifi BSSID]) {
			return;
		}
		id<AutoJoinParameters> params = [[parameters alloc] init];
		[params setTrigger:ApplicationState];
		NSError *error = nil;
		BOOL ok = [wifi performAutoJoinWithParameters:params error:&error];
		fprintf(stderr, "hakios-autojoin: attempt=%u accepted=%d error=%ld\n", attempt, ok, (long)error.code);
		if (!ok && attempt == 1) {
			unsigned ticket = generation;
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 6 * NSEC_PER_SEC), queue, ^{
				if (ticket == generation) {
					@autoreleasepool { request_join(2); }
				}
			});
		}
	} @catch (NSException *exception) {
		fprintf(stderr, "hakios-autojoin: %s\n", exception.name.UTF8String);
	} @finally {
		[wifi invalidate];
	}
}

static void
schedule_join(void)
{
	unsigned ticket = ++generation;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), queue, ^{
		if (ticket == generation) {
			@autoreleasepool { request_join(1); }
		}
	});
}

static void
watch_power(void)
{
	struct filter { uint32_t vendor, class_id, subclass; } filter = { 1, 6, 1 };
	int fd = socket(PF_SYSTEM, SOCK_RAW, 1);
	if (fd < 0 || ioctl(fd, _IOW('e', 2, struct filter), &filter) < 0) {
		fprintf(stderr, "hakios-autojoin: power monitor error=%d\n", errno);
		if (fd >= 0) {
			close(fd);
		}
		return;
	}
	events = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, fd, 0, queue);
	if (!events) {
		close(fd);
		return;
	}
	dispatch_source_set_event_handler(events, ^{
		struct {
			uint32_t size, vendor, class_id, subclass, sequence, code;
			char name[16];
		} event;
		while (recv(fd, &event, sizeof(event), MSG_DONTWAIT) == sizeof(event)) {
			if (event.code == PowerChanged && !memcmp(event.name, "en0", 4)) {
				schedule_join();
			}
		}
	});
	dispatch_resume(events);
}

__attribute__((constructor)) static void
autojoin_init(void)
{
	queue = dispatch_queue_create("com.hakios.wifi.autojoin", DISPATCH_QUEUE_SERIAL);
	dispatch_async(queue, ^{
		dlopen("/System/Library/PrivateFrameworks/CoreWiFi.framework/CoreWiFi", RTLD_LAZY | RTLD_LOCAL);
		void *keybag = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_LAZY | RTLD_LOCAL);
		unlocked = keybag ? dlsym(keybag, "MKBUserUnlockedSinceBoot") : NULL;
		int token;
		notify_register_dispatch("com.apple.wifi.manager.available", &token, queue, ^(int t) {
			schedule_join();
		});
		if (unlocked && !unlocked(NULL)) {
			notify_register_dispatch("com.apple.mobile.keybagd.lock_status", &token, queue, ^(int t) {
				if (unlocked(NULL)) {
					notify_cancel(t);
					schedule_join();
				}
			});
		}
		watch_power();
		schedule_join();
	});
}
