#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <net/if.h>
#include <notify.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include "wifi_autojoin_policy.h"

@protocol AutoJoinInterface
- (void)activate;
- (void)invalidate;
- (BOOL)powerOn;
- (BOOL)userAutoJoinDisabled;
- (void)performAutoJoinWithParameters:(id)parameters reply:(void (^)(NSError *))reply;
@end

@protocol AutoJoinParameters
- (void)setTrigger:(long long)trigger;
@end

@protocol AutoJoinNetwork
- (NSString *)BSSID;
- (NSData *)SSID;
@end

@protocol SystemPath <NSObject>
+ (id)sharedSystemPathMonitor;
- (BOOL)isWiFiPrimary;
- (BOOL)isEthernetPrimary;
- (BOOL)isVPNActive;
@end

enum { ApplicationState = 31, PowerChanged = 1, ReadyChecks = 60, ReplySeconds = 15, MediaValid = 1, MediaActive = 2 };
static dispatch_queue_t queue, worker;
static dispatch_source_t events;
static unsigned generation, request_id;
static bool checking;
static id<AutoJoinInterface> active_wifi;
static bool (*unlocked)(void *);
static void (*set_associated_network)(id, SEL, id);
static Class scan_result_class;

static void
update_associated_network(id manager, SEL selector, id network)
{
	if ([network isKindOfClass:scan_result_class]) {
		id<AutoJoinNetwork> result = network;
		if (wifi_autojoin_empty_identity([result BSSID].UTF8String, [result SSID].length)) {
			static unsigned logged;
			if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 8) {
				fprintf(stderr, "hakios-autojoin: wifid cleared empty associated network\n");
			}
			network = nil;
		}
	}
	set_associated_network(manager, selector, network);
}

static void
watch_association(void)
{
	Class manager = NSClassFromString(@"CWFAutoJoinManager");
	scan_result_class = NSClassFromString(@"CWFScanResult");
	SEL selector = @selector(setAssociatedNetwork:);
	Method method = class_getInstanceMethod(manager, selector);
	if (method == NULL || ![scan_result_class instancesRespondToSelector:@selector(BSSID)] ||
	    ![scan_result_class instancesRespondToSelector:@selector(SSID)]) {
		fprintf(stderr, "hakios-autojoin: wifid association filter unavailable\n");
		return;
	}
	set_associated_network = (void (*)(id, SEL, id))method_getImplementation(method);
	method_setImplementation(method, (IMP)update_associated_network);
	fprintf(stderr, "hakios-autojoin: wifid association filter installed\n");
}

static bool
station_present(void)
{
	int present = 0;
	size_t size = sizeof(present);
	return sysctlbyname("kern.hakios.wifi_present", &present, &size, NULL, 0) == 0 && present &&
	       if_nametoindex("en0") != 0;
}

static bool
station_joined(void)
{
	struct ifmediareq media = { .ifm_name = "en0" };
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) {
		return false;
	}
	bool joined = ioctl(fd, SIOCGIFMEDIA, &media) == 0 &&
	    (media.ifm_status & (MediaValid | MediaActive)) == (MediaValid | MediaActive);
	close(fd);
	return joined;
}

static void
report_path(unsigned ticket, unsigned follow_up)
{
	if (ticket != generation || !station_joined()) {
		return;
	}
	Class<SystemPath> monitor = (Class<SystemPath>)NSClassFromString(@"NWSystemPathMonitor");
	id<SystemPath> path = [monitor respondsToSelector:@selector(sharedSystemPathMonitor)] ? [monitor sharedSystemPathMonitor] : nil;
	if ([path respondsToSelector:@selector(isWiFiPrimary)] && [path respondsToSelector:@selector(isEthernetPrimary)] &&
	    [path respondsToSelector:@selector(isVPNActive)]) {
		bool wifi = [path isWiFiPrimary];
		fprintf(stderr, "hakios-autojoin: default path wifi=%d ethernet=%d vpn=%d\n", wifi,
		    [path isEthernetPrimary], [path isVPNActive]);
		if (!wifi && follow_up < 2) {
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (8LL << follow_up) * NSEC_PER_SEC), queue, ^{
				report_path(ticket, follow_up + 1);
			});
		}
	}
}

static void request_join(unsigned attempt, unsigned ticket, const char *why);

static void
invalidate_wifi(id<AutoJoinInterface> wifi)
{
	@try {
		[wifi invalidate];
	} @catch (NSException *exception) {
		fprintf(stderr, "hakios-autojoin: CoreWiFi invalidate exception=%s\n", exception.name.UTF8String);
	}
}

static void
retry_join(unsigned attempt, unsigned ticket, const char *why)
{
	unsigned delay = wifi_autojoin_retry_delay(attempt);
	if (delay == 0) {
		fprintf(stderr, "hakios-autojoin: %s gave up after %u attempts\n", why, attempt);
		return;
	}
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)delay * NSEC_PER_SEC), queue, ^{
		request_join(attempt + 1, ticket, why);
	});
}

static void
retire_request(void)
{
	++request_id;
	id<AutoJoinInterface> wifi = active_wifi;
	active_wifi = nil;
	if (wifi != nil) {
		dispatch_async(worker, ^{ invalidate_wifi(wifi); });
	}
}

static void
finish_join(unsigned serial, unsigned attempt, unsigned ticket, const char *why, NSInteger error, bool timed_out)
{
	if (ticket != generation || serial != request_id || active_wifi == nil) {
		return;
	}
	retire_request();
	bool joined = station_joined();
	fprintf(stderr, "hakios-autojoin: %s attempt=%u accepted=%d error=%ld joined=%d\n", why, attempt,
	    !timed_out && error == 0, (long)error, joined);
	if (joined) {
		report_path(ticket, 0);
	} else {
		retry_join(attempt, ticket, why);
	}
}

static void
request_join(unsigned attempt, unsigned ticket, const char *why)
{
	if (ticket != generation || !station_present()) {
		return;
	}
	if (station_joined()) {
		fprintf(stderr, "hakios-autojoin: %s attempt=%u joined=1\n", why, attempt);
		report_path(ticket, 0);
		return;
	}
	if (checking) {
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), queue, ^{
			request_join(attempt, ticket, why);
		});
		return;
	}
	Class interface = NSClassFromString(@"CWFInterface");
	Class parameters = NSClassFromString(@"CWFAutoJoinParameters");
	if (![interface instancesRespondToSelector:@selector(activate)] ||
	    ![interface instancesRespondToSelector:@selector(invalidate)] ||
	    ![interface instancesRespondToSelector:@selector(powerOn)] ||
	    ![interface instancesRespondToSelector:@selector(userAutoJoinDisabled)] ||
	    ![interface instancesRespondToSelector:@selector(performAutoJoinWithParameters:reply:)] ||
	    ![parameters instancesRespondToSelector:@selector(setTrigger:)]) {
		fprintf(stderr, "hakios-autojoin: CoreWiFi unavailable\n");
		return;
	}
	checking = true;
	dispatch_async(worker, ^{
		id<AutoJoinInterface> wifi = nil;
		BOOL powered = NO, disabled = NO;
		bool preflight_failed = false;
		@try {
			wifi = [[interface alloc] init];
			[wifi activate];
			powered = [wifi powerOn];
			disabled = powered && [wifi userAutoJoinDisabled];
		} @catch (NSException *exception) {
			fprintf(stderr, "hakios-autojoin: CoreWiFi preflight exception=%s\n", exception.name.UTF8String);
			powered = NO;
			preflight_failed = true;
		}
		dispatch_async(queue, ^{
			checking = false;
			bool joined = ticket == generation && station_joined();
			if (ticket != generation || !powered || disabled || joined) {
				dispatch_async(worker, ^{ invalidate_wifi(wifi); });
				if (ticket == generation) {
					fprintf(stderr, "hakios-autojoin: %s attempt=%u power=%d disabled=%d joined=%d\n",
					    why, attempt, powered, disabled, joined);
					if (joined) {
						report_path(ticket, 0);
					} else if (!disabled && (preflight_failed || attempt < 3)) {
						retry_join(attempt, ticket, why);
					}
				}
				return;
			}
			active_wifi = wifi;
			unsigned serial = ++request_id;
			fprintf(stderr, "hakios-autojoin: %s attempt=%u requesting auto-join\n", why, attempt);
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ReplySeconds * NSEC_PER_SEC), queue, ^{
				finish_join(serial, attempt, ticket, why, ETIMEDOUT, true);
			});
			@try {
				id<AutoJoinParameters> params = [[parameters alloc] init];
				[params setTrigger:ApplicationState];
				[wifi performAutoJoinWithParameters:params reply:^(NSError *error) {
					dispatch_async(queue, ^{
						finish_join(serial, attempt, ticket, why, error.code, false);
					});
				}];
			} @catch (NSException *exception) {
				fprintf(stderr, "hakios-autojoin: CoreWiFi request exception=%s\n", exception.name.UTF8String);
				finish_join(serial, attempt, ticket, why, EIO, false);
			}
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
		if (!unlocked || unlocked(NULL)) {
			request_join(1, ticket, why);
		}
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
	retire_request();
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
	const char *program = getprogname();
	if (strcmp(program, "wifid") == 0) {
		watch_association();
		return;
	}
	if (strcmp(program, "SpringBoard") != 0) {
		return;
	}
	queue = dispatch_queue_create("com.hakios.wifi.autojoin", DISPATCH_QUEUE_SERIAL);
	worker = dispatch_queue_create("com.hakios.wifi.autojoin.request", DISPATCH_QUEUE_SERIAL);
	dispatch_async(queue, ^{
		dlopen("/System/Library/PrivateFrameworks/CoreWiFi.framework/CoreWiFi", RTLD_LAZY | RTLD_LOCAL);
		void *keybag = dlopen("/System/Library/PrivateFrameworks/MobileKeyBag.framework/MobileKeyBag", RTLD_LAZY | RTLD_LOCAL);
		unlocked = keybag ? dlsym(keybag, "MKBUserUnlockedSinceBoot") : NULL;
		int token;
		int manager_status = notify_register_dispatch("com.apple.wifi.manager.available", &token, queue, ^(int t) {
			(void)t;
			schedule_join("manager");
		});
		if (manager_status != NOTIFY_STATUS_OK) {
			fprintf(stderr, "hakios-autojoin: manager monitor error=%d\n", manager_status);
		}
		if (unlocked && !unlocked(NULL)) {
			int status = notify_register_dispatch("com.apple.mobile.keybagd.lock_status", &token, queue, ^(int t) {
				if (unlocked(NULL)) {
					notify_cancel(t);
					schedule_join("unlock");
				}
			});
			if (status != NOTIFY_STATUS_OK) {
				fprintf(stderr, "hakios-autojoin: unlock monitor error=%d\n", status);
				unlocked = NULL;
			}
		}
		watch_power();
		fprintf(stderr, "hakios-autojoin: loaded, station %s\n", station_present() ? "present" : "absent");
		schedule_join("start");
	});
}
