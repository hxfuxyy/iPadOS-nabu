#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <notify.h>
#include <net/if.h>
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

@protocol SystemPath <NSObject>
+ (id)sharedSystemPathMonitor;
- (BOOL)isWiFiPrimary;
- (BOOL)isEthernetPrimary;
- (BOOL)isVPNActive;
@end

enum { ApplicationState = 31, PowerChanged = 1, Attempts = 6, ReadyChecks = 60 };
static const unsigned retry_seconds[Attempts - 1] = { 2, 4, 10, 30, 90 };
static dispatch_queue_t queue, worker;
static dispatch_source_t events;
static unsigned generation;
static bool busy;
static bool (*unlocked)(void *);

static bool
station_present(void)
{
	int present = 0;
	size_t size = sizeof(present);
	return sysctlbyname("kern.hakios.wifi_present", &present, &size, NULL, 0) == 0 && present &&
	       if_nametoindex("en0") != 0;
}

static void
report_path(const char *why, unsigned attempt)
{
	Class monitor = NSClassFromString(@"NWSystemPathMonitor");
	if (![monitor respondsToSelector:@selector(sharedSystemPathMonitor)]) {
		return;
	}
	id<SystemPath> path = [(Class<SystemPath>)monitor sharedSystemPathMonitor];
	if ([path respondsToSelector:@selector(isWiFiPrimary)] && [path respondsToSelector:@selector(isEthernetPrimary)] &&
	    [path respondsToSelector:@selector(isVPNActive)]) {
		fprintf(stderr, "hakios-autojoin: %s attempt=%u default path wifi=%d ethernet=%d vpn=%d\n", why, attempt,
		    [path isWiFiPrimary], [path isEthernetPrimary], [path isVPNActive]);
	}
}

static bool
perform_join(unsigned attempt, const char *why)
{
	if (!station_present()) {
		return true;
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
		return true;
	}
	id<AutoJoinInterface> wifi = [[interface alloc] init];
	bool again = false;
	@try {
		[wifi activate];
		if (![wifi powerOn]) {
			fprintf(stderr, "hakios-autojoin: %s attempt=%u radio off\n", why, attempt);
			again = attempt < 3;
		} else if ([wifi userAutoJoinDisabled]) {
			fprintf(stderr, "hakios-autojoin: %s attempt=%u auto-join disabled by the user\n", why, attempt);
		} else if ([wifi BSSID]) {
			if (attempt != 1) {
				fprintf(stderr, "hakios-autojoin: %s attempt=%u associated\n", why, attempt);
			}
			report_path(why, attempt);
		} else {
			id<AutoJoinParameters> params = [[parameters alloc] init];
			[params setTrigger:ApplicationState];
			NSError *error = nil;
			fprintf(stderr, "hakios-autojoin: %s attempt=%u requesting auto-join first_unlock=%d\n", why, attempt,
			    unlocked ? (int)unlocked(NULL) : -1);
			BOOL ok = [wifi performAutoJoinWithParameters:params error:&error];
			bool joined = [wifi BSSID] != nil;
			fprintf(stderr, "hakios-autojoin: %s attempt=%u accepted=%d error=%ld joined=%d\n", why, attempt, ok,
			    (long)error.code, joined);
			again = !joined;
			if (joined) {
				report_path(why, attempt);
			}
		}
	} @catch (NSException *exception) {
		fprintf(stderr, "hakios-autojoin: %s\n", exception.name.UTF8String);
		again = true;
	} @finally {
		[wifi invalidate];
	}
	return again;
}

static void
request_join(unsigned attempt, unsigned ticket, const char *why)
{
	if (ticket != generation) {
		return;
	}
	if (busy) {
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), queue, ^{
			request_join(attempt, ticket, why);
		});
		return;
	}
	busy = true;
	dispatch_async(worker, ^{
		bool again;
		@autoreleasepool { again = perform_join(attempt, why); }
		dispatch_async(queue, ^{
			busy = false;
			if (!again || ticket != generation) {
				return;
			}
			if (attempt >= Attempts) {
				fprintf(stderr, "hakios-autojoin: %s gave up after %u attempts\n", why, attempt);
				return;
			}
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)retry_seconds[attempt - 1] * NSEC_PER_SEC), queue, ^{
				request_join(attempt + 1, ticket, why);
			});
		});
	});
}

static void
wait_for_station(unsigned ticket, const char *why, unsigned checks)
{
	if (ticket != generation) {
		return;
	}
	if (station_present()) {
		fprintf(stderr, "hakios-autojoin: %s station ready after %u checks\n", why, checks);
		request_join(1, ticket, why);
		return;
	}
	if (checks >= ReadyChecks) {
		fprintf(stderr, "hakios-autojoin: %s station unavailable\n", why);
		return;
	}
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), queue, ^{
		wait_for_station(ticket, why, checks + 1);
	});
}

static void
schedule_join(const char *why)
{
	unsigned ticket = ++generation;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), queue, ^{
		wait_for_station(ticket, why, 1);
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
				schedule_join("power");
			}
		}
	});
	dispatch_resume(events);
}

__attribute__((constructor)) static void
autojoin_init(void)
{
	queue = dispatch_queue_create("com.hakios.wifi.autojoin", DISPATCH_QUEUE_SERIAL);
	worker = dispatch_queue_create("com.hakios.wifi.autojoin.request", DISPATCH_QUEUE_SERIAL);
	dispatch_async(queue, ^{
		dlopen("/System/Library/PrivateFrameworks/CoreWiFi.framework/CoreWiFi", RTLD_LAZY | RTLD_LOCAL);
		void *keybag = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_LAZY | RTLD_LOCAL);
		unlocked = keybag ? dlsym(keybag, "MKBUserUnlockedSinceBoot") : NULL;
		int token;
		notify_register_dispatch("com.apple.wifi.manager.available", &token, queue, ^(int t) {
			schedule_join("manager");
		});
		if (unlocked && !unlocked(NULL)) {
			notify_register_dispatch("com.apple.mobile.keybagd.lock_status", &token, queue, ^(int t) {
				if (unlocked(NULL)) {
					notify_cancel(t);
					schedule_join("unlock");
				}
			});
		}
		watch_power();
		fprintf(stderr, "hakios-autojoin: loaded, station %s\n", station_present() ? "present" : "absent");
		schedule_join("start");
	});
}
