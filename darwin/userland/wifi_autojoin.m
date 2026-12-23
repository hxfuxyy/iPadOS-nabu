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

enum { ApplicationState = 31, PowerChanged = 1, ReadyChecks = 60, ReplySeconds = 60, MediaValid = 1, MediaActive = 2 };
static dispatch_queue_t queue, worker;
static dispatch_source_t events;
static unsigned generation, request_id;
static bool checking;
static id<AutoJoinInterface> active_wifi;
static bool (*unlocked)(void *);
static void (*set_associated_network)(id, SEL, id);
static BOOL (*allow_auto_join)(id, SEL, long long, NSError *__autoreleasing *, unsigned long long *);
static BOOL (*allow_auto_join18)(id, SEL, long long, NSError *__autoreleasing *);
static Class scan_result_class;
static enum wifi_link_state station_link_state(void);

static id
associated_network(id network)
{
	if (network == nil) {
		return nil;
	}
	if (station_link_state() == WifiLinkDown) {
		return nil;
	}
	if ([network isKindOfClass:scan_result_class]) {
		id<AutoJoinNetwork> result = network;
		if (wifi_autojoin_empty_identity([result BSSID].UTF8String, [result SSID].length)) {
			return nil;
		}
	}
	return network;
}

static void
report_filtered(Class cls, SEL selector, unsigned *logged)
{
	if (__atomic_fetch_add(logged, 1, __ATOMIC_RELAXED) < 2) {
		fprintf(stderr, "hakios-autojoin: wifid cleared false association in %s.%s\n",
		    class_getName(cls), sel_getName(selector));
	}
}

static void
update_associated_network(id manager, SEL selector, id network)
{
	id filtered = associated_network(network);
	if (network != nil && filtered == nil) {
		static unsigned logged;
		report_filtered([manager class], selector, &logged);
	}
	set_associated_network(manager, selector, filtered);
}

static BOOL
allow_disconnected_auto_join(id manager, SEL selector, long long trigger, NSError *__autoreleasing *error,
    unsigned long long *reason)
{
	NSError *__autoreleasing rejection = nil;
	unsigned long long denied = 0;
	BOOL allowed = allow_auto_join(manager, selector, trigger, &rejection, &denied);
	if (!allowed && wifi_autojoin_false_association(station_link_state(), rejection.code, denied)) {
		static unsigned logged;
		if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 4) {
			fprintf(stderr, "hakios-autojoin: wifid cleared AlreadyAssoc rejection with en0 link down\n");
		}
		if (error != NULL) {
			*error = nil;
		}
		if (reason != NULL) {
			*reason = 0;
		}
		return YES;
	}
	if (error != NULL && rejection != nil) {
		*error = rejection;
	}
	if (reason != NULL) {
		*reason = denied;
	}
	return allowed;
}

static BOOL
allow_disconnected_auto_join18(id manager, SEL selector, long long trigger, NSError *__autoreleasing *error)
{
	NSError *__autoreleasing rejection = nil;
	BOOL allowed = allow_auto_join18(manager, selector, trigger, &rejection);
	if (!allowed && wifi_autojoin_false_association(station_link_state(), rejection.code, WifiAutoJoinAlreadyAssociated)) {
		static unsigned logged;
		if (__atomic_fetch_add(&logged, 1, __ATOMIC_RELAXED) < 4) {
			fprintf(stderr, "hakios-autojoin: wifid cleared AlreadyAssoc rejection with en0 link down\n");
		}
		if (error != NULL) {
			*error = nil;
		}
		return YES;
	}
	if (error != NULL && rejection != nil) {
		*error = rejection;
	}
	return allowed;
}

static void
watch_network_getter(Class cls, SEL selector)
{
	Method method = class_getInstanceMethod(cls, selector);
	char type[8];
	if (method == NULL || method_getNumberOfArguments(method) != 2) {
		return;
	}
	method_getReturnType(method, type, sizeof(type));
	if (type[0] != '@') {
		return;
	}
	id (*original)(id, SEL) = (void *)method_getImplementation(method);
	__block unsigned logged = 0;
	IMP replacement = imp_implementationWithBlock(^id(id object) {
		id network = original(object, selector);
		id filtered = associated_network(network);
		if (network != nil && filtered == nil) {
			report_filtered(cls, selector, &logged);
		}
		return filtered;
	});
	class_replaceMethod(cls, selector, replacement, method_getTypeEncoding(method));
	fprintf(stderr, "hakios-autojoin: wifid watching %s.%s\n", class_getName(cls), sel_getName(selector));
}

static void
watch_associated_flag(Class cls, SEL selector)
{
	Method method = class_getInstanceMethod(cls, selector);
	char type[8];
	if (method == NULL || method_getNumberOfArguments(method) != 2) {
		return;
	}
	method_getReturnType(method, type, sizeof(type));
	if (type[0] != @encode(BOOL)[0]) {
		return;
	}
	BOOL (*original)(id, SEL) = (void *)method_getImplementation(method);
	__block unsigned logged = 0;
	IMP replacement = imp_implementationWithBlock(^BOOL(id object) {
		BOOL associated = original(object, selector);
		if (associated && station_link_state() == WifiLinkDown) {
			report_filtered(cls, selector, &logged);
			return NO;
		}
		return associated;
	});
	class_replaceMethod(cls, selector, replacement, method_getTypeEncoding(method));
	fprintf(stderr, "hakios-autojoin: wifid watching %s.%s\n", class_getName(cls), sel_getName(selector));
}

static void
watch_association(void)
{
	Class manager = NSClassFromString(@"CWFAutoJoinManager");
	Class interface = NSClassFromString(@"CWFInterface");
	scan_result_class = NSClassFromString(@"CWFScanResult");
	if (![scan_result_class instancesRespondToSelector:@selector(BSSID)] ||
	    ![scan_result_class instancesRespondToSelector:@selector(SSID)]) {
		scan_result_class = Nil;
	}
	SEL selector = @selector(setAssociatedNetwork:);
	Method method = class_getInstanceMethod(manager, selector);
	if (method != NULL) {
		set_associated_network = (void (*)(id, SEL, id))method_getImplementation(method);
		class_replaceMethod(manager, selector, (IMP)update_associated_network, method_getTypeEncoding(method));
		fprintf(stderr, "hakios-autojoin: wifid association filter installed\n");
	} else {
		fprintf(stderr, "hakios-autojoin: wifid association setter unavailable\n");
	}
	SEL allow_selector = NSSelectorFromString(@"__calloutToAllowAutoJoinWithTrigger:error:reason:");
	Method allow_method = class_getInstanceMethod(manager, allow_selector);
	if (allow_method != NULL && strcmp(method_getTypeEncoding(allow_method), "B40@0:8q16^@24^Q32") == 0) {
		allow_auto_join = (void *)method_getImplementation(allow_method);
		class_replaceMethod(manager, allow_selector, (IMP)allow_disconnected_auto_join,
		    method_getTypeEncoding(allow_method));
		fprintf(stderr, "hakios-autojoin: wifid watching %s.%s\n", class_getName(manager), sel_getName(allow_selector));
	} else {
		allow_selector = NSSelectorFromString(@"__calloutToAllowAutoJoinWithTrigger:error:");
		allow_method = class_getInstanceMethod(manager, allow_selector);
		if (allow_method != NULL && strcmp(method_getTypeEncoding(allow_method), "B32@0:8q16^@24") == 0) {
			allow_auto_join18 = (void *)method_getImplementation(allow_method);
			class_replaceMethod(manager, allow_selector, (IMP)allow_disconnected_auto_join18,
			    method_getTypeEncoding(allow_method));
			fprintf(stderr, "hakios-autojoin: wifid watching %s.%s\n", class_getName(manager), sel_getName(allow_selector));
		} else {
			fprintf(stderr, "hakios-autojoin: wifid allow auto-join callout unavailable\n");
		}
	}
	watch_network_getter(manager, @selector(associatedNetwork));
	watch_associated_flag(manager, @selector(isAssociated));
	watch_associated_flag(manager, @selector(associated));
	watch_network_getter(interface, @selector(currentNetwork));
	watch_network_getter(interface, @selector(associatedNetwork));
	watch_network_getter(interface, @selector(SSID));
	watch_network_getter(interface, @selector(BSSID));
	watch_associated_flag(interface, @selector(isAssociated));
	watch_associated_flag(interface, @selector(associated));
}

static bool
station_present(void)
{
	int present = 0;
	size_t size = sizeof(present);
	return sysctlbyname("kern.hakios.wifi_present", &present, &size, NULL, 0) == 0 && present &&
	       if_nametoindex("en0") != 0;
}

static enum wifi_link_state
station_link_state(void)
{
	int up;
	size_t size = sizeof(up);
	if (sysctlbyname("kern.hakios.wifi_link_up", &up, &size, NULL, 0) == 0 && size == sizeof(up)) {
		return wifi_autojoin_link_state(true, up != 0);
	}
	struct ifmediareq media = { .ifm_name = "en0" };
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) {
		return WifiLinkUnknown;
	}
	bool valid = ioctl(fd, SIOCGIFMEDIA, &media) == 0 && (media.ifm_status & MediaValid) != 0;
	close(fd);
	return wifi_autojoin_link_state(valid, (media.ifm_status & MediaActive) != 0);
}

static bool
station_joined(void)
{
	return station_link_state() == WifiLinkUp;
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
	fprintf(stderr, "hakios-autojoin: %s attempt=%u accepted=%d error=%ld joined=%d timeout=%d\n", why, attempt,
	    !timed_out && error == 0, (long)error, joined, timed_out);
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
