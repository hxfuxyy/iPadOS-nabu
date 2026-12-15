#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>

#include "../../include/board/ap.h"
#include "hotspot_dhcp.h"

#define HOTSPOT_CONF_PATH "/private/var/mobile/Library/Preferences/com.hakios.hotspot.conf"
#define HOTSPOT_NOTIFY_NAME "com.hakios.hotspot.changed"

static BOOL
station_absent(void)
{
	int present;
	size_t size = sizeof(present);
	return sysctlbyname("kern.hakios.wifi_present", &present, &size, NULL, 0) == 0 &&
	       size == sizeof(present) && present == 0;
}

static BOOL (*original_allow)(id, SEL, NSInteger);
typedef id (*proxy_method)(id, SEL, void (^)(NSError *));
static proxy_method original_sync_proxy, original_async_proxy;
static id (*original_shared_client)(id, SEL);
static id (*original_client_init)(id, SEL, CFRunLoopRef);

static BOOL
allow_request(id self, SEL selector, NSInteger type)
{
	return !station_absent() && original_allow(self, selector, type);
}

static id
unavailable_proxy(void (^error_handler)(NSError *))
{
	if (error_handler) {
		error_handler([NSError errorWithDomain:NSPOSIXErrorDomain code:ENXIO userInfo:nil]);
	}
	return nil;
}

static id
sync_proxy(id self, SEL selector, void (^error_handler)(NSError *))
{
	return station_absent() ? unavailable_proxy(error_handler) : original_sync_proxy(self, selector, error_handler);
}

static id
async_proxy(id self, SEL selector, void (^error_handler)(NSError *))
{
	return station_absent() ? unavailable_proxy(error_handler) : original_async_proxy(self, selector, error_handler);
}

static id
shared_client(id self, SEL selector)
{
	return station_absent() ? nil : original_shared_client(self, selector);
}

static id
client_init(id self, SEL selector, CFRunLoopRef run_loop)
{
	if (station_absent()) {
		[self release];
		return nil;
	}
	return original_client_init(self, selector, run_loop);
}

__attribute__((constructor))
static void
wifi_settings_init(void)
{
	if (dlopen("/System/Library/PrivateFrameworks/WiFiKit.framework/WiFiKit", RTLD_LAZY | RTLD_LOCAL) == NULL) {
		fprintf(stderr, "hakios-wifi-settings: WiFiKit unavailable\n");
		return;
	}
	Class client = objc_getClass("CWFXPCClient");
	Method allow = class_getInstanceMethod(client, sel_registerName("allowRequestType:"));
	Method sync = class_getInstanceMethod(client, sel_registerName("synchronousRemoteObjectProxyWithErrorHandler:"));
	Method async = class_getInstanceMethod(client, sel_registerName("remoteObjectProxyWithErrorHandler:"));
	Class legacy = objc_getClass("WFClient");
	Method shared = class_getClassMethod(legacy, sel_registerName("sharedInstance"));
	Method init = class_getInstanceMethod(legacy, sel_registerName("initWithCallbackRunLoop:"));
	if (!allow || !sync || !async || !shared || !init) {
		fprintf(stderr, "hakios-wifi-settings: Wi-Fi client methods unavailable\n");
		return;
	}

	original_allow = (void *)method_getImplementation(allow);
	original_sync_proxy = (proxy_method)method_getImplementation(sync);
	original_async_proxy = (proxy_method)method_getImplementation(async);
	original_shared_client = (void *)method_getImplementation(shared);
	original_client_init = (void *)method_getImplementation(init);
	method_setImplementation(allow, (IMP)allow_request);
	method_setImplementation(sync, (IMP)sync_proxy);
	method_setImplementation(async, (IMP)async_proxy);
	method_setImplementation(shared, (IMP)shared_client);
	method_setImplementation(init, (IMP)client_init);
	if (station_absent()) {
		fprintf(stderr, "hakios-wifi-settings: no Wi-Fi station, client requests return locally\n");
	}
}

static bool
hotspot_sysctl_available(struct hakios_ap_status *st)
{
	size_t len = sizeof(*st);
	return sysctlbyname("kern.hakios.hotspot_state", st, &len, NULL, 0) == 0 && len == sizeof(*st);
}

static void
hotspot_ui_load_conf(struct hotspot_conf *cfg)
{
	hotspot_conf_defaults(cfg);
	FILE *f = fopen(HOTSPOT_CONF_PATH, "r");
	if (f == NULL) {
		return;
	}
	char buf[1024];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	hotspot_conf_parse(cfg, buf);
}

static void
hotspot_ui_save_conf(const struct hotspot_conf *cfg)
{
	FILE *f = fopen(HOTSPOT_CONF_PATH, "w");
	if (f == NULL) {
		return;
	}
	fprintf(f, "enabled=%u\nssid=%s\npassword=%s\nchannel=%u\n",
	    cfg->enabled ? 1u : 0u, cfg->ssid, cfg->password, cfg->channel);
	fclose(f);
	chmod(HOTSPOT_CONF_PATH, 0666);
	notify_post(HOTSPOT_NOTIFY_NAME);
}

static Class hotspot_ctrl_class;
static id (*orig_root_specifiers)(id, SEL);

static id
hotspot_get_enabled(id self, SEL _cmd, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	return @(cfg.enabled);
}

static void
hotspot_set_enabled(id self, SEL _cmd, id value, id spec)
{
	(void)_cmd;
	(void)spec;
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	cfg.enabled = [value boolValue];
	hotspot_ui_save_conf(&cfg);
	if ([self respondsToSelector:sel_registerName("reloadSpecifiers")]) {
		((void (*)(id, SEL))objc_msgSend)(self, sel_registerName("reloadSpecifiers"));
	}
}

static id
hotspot_get_ssid(id self, SEL _cmd, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	return [NSString stringWithUTF8String:cfg.ssid];
}

static void
hotspot_set_ssid(id self, SEL _cmd, id value, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	if (![value isKindOfClass:[NSString class]]) {
		return;
	}
	const char *s = [value UTF8String];
	if (s == NULL || s[0] == '\0' || strlen(s) > 32) {
		return;
	}
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	strlcpy(cfg.ssid, s, sizeof(cfg.ssid));
	hotspot_ui_save_conf(&cfg);
}

static id
hotspot_get_pass(id self, SEL _cmd, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	return [NSString stringWithUTF8String:cfg.password];
}

static void
hotspot_set_pass(id self, SEL _cmd, id value, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	if (![value isKindOfClass:[NSString class]]) {
		return;
	}
	const char *s = [value UTF8String];
	if (s == NULL || strlen(s) < 8 || strlen(s) > 63) {
		return;
	}
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	strlcpy(cfg.password, s, sizeof(cfg.password));
	hotspot_ui_save_conf(&cfg);
}

static id
hotspot_get_clients(id self, SEL _cmd, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	struct hakios_ap_status st;
	if (!hotspot_sysctl_available(&st) || !st.active) {
		return @"Off";
	}
	return [NSString stringWithFormat:@"%u", st.client_count];
}

static id
hotspot_ctrl_specifiers(id self, SEL _cmd)
{
	(void)_cmd;
	Class spec_cls = objc_getClass("PSSpecifier");
	if (spec_cls == Nil) {
		return [NSMutableArray array];
	}
	NSMutableArray *list = [NSMutableArray array];
	struct hakios_ap_status st;
	bool active = hotspot_sysctl_available(&st) && st.active;

	id group = ((id (*)(id, SEL, id))objc_msgSend)(spec_cls, sel_registerName("groupSpecifierWithName:"),
	    @"Personal Hotspot");
	if (group) {
		NSString *footer = active
		    ? [NSString stringWithFormat:@"Broadcasting on channel %u (172.20.10.1). WPA2-PSK.", st.channel]
		    : @"Allow other devices to join this iPad's Wi-Fi hotspot using WPA2-PSK.";
		((void (*)(id, SEL, id, id))objc_msgSend)(group, sel_registerName("setProperty:forKey:"),
		    footer, @"footerText");
		[list addObject:group];
	}

	SEL make_sel = sel_registerName("preferenceSpecifierNamed:target:set:get:detail:cell:edit:");
	id toggle = ((id (*)(id, SEL, id, id, SEL, SEL, Class, NSInteger, Class))objc_msgSend)(
	    spec_cls, make_sel, @"Allow Others to Join", self,
	    sel_registerName("setHotspotEnabled:specifier:"),
	    sel_registerName("hotspotEnabled:"), Nil, 6, Nil);
	if (toggle) {
		[list addObject:toggle];
	}

	id ssid = ((id (*)(id, SEL, id, id, SEL, SEL, Class, NSInteger, Class))objc_msgSend)(
	    spec_cls, make_sel, @"Network Name", self,
	    sel_registerName("setHotspotSSID:specifier:"),
	    sel_registerName("hotspotSSID:"), Nil, 8, Nil);
	if (ssid) {
		[list addObject:ssid];
	}

	id pass = ((id (*)(id, SEL, id, id, SEL, SEL, Class, NSInteger, Class))objc_msgSend)(
	    spec_cls, make_sel, @"Wi-Fi Password", self,
	    sel_registerName("setHotspotPass:specifier:"),
	    sel_registerName("hotspotPass:"), Nil, 8, Nil);
	if (pass) {
		[list addObject:pass];
	}

	id clients = ((id (*)(id, SEL, id, id, SEL, SEL, Class, NSInteger, Class))objc_msgSend)(
	    spec_cls, make_sel, @"Connected Devices", self,
	    NULL, sel_registerName("hotspotClients:"), Nil, 4, Nil);
	if (clients) {
		[list addObject:clients];
	}

	Ivar ivar = class_getInstanceVariable([self class], "_specifiers");
	if (ivar != NULL) {
		object_setIvar(self, ivar, [list retain]);
	}
	return list;
}

static id
root_hotspot_status(id self, SEL _cmd, id spec)
{
	(void)self;
	(void)_cmd;
	(void)spec;
	struct hakios_ap_status st;
	if (hotspot_sysctl_available(&st) && st.active) {
		return @"On";
	}
	return @"Off";
}

static id
hook_root_specifiers(id self, SEL _cmd)
{
	id res = orig_root_specifiers(self, _cmd);
	if (![res isKindOfClass:[NSMutableArray class]] || hotspot_ctrl_class == Nil) {
		return res;
	}
	struct hakios_ap_status st;
	if (!hotspot_sysctl_available(&st)) {
		return res;
	}
	NSMutableArray *arr = (NSMutableArray *)res;
	NSUInteger wifi_idx = NSNotFound;
	for (NSUInteger i = 0; i < [arr count]; i++) {
		id sp = [arr objectAtIndex:i];
		id ident = ((id (*)(id, SEL))objc_msgSend)(sp, sel_registerName("identifier"));
		if ([ident isKindOfClass:[NSString class]]) {
			if ([ident isEqualToString:@"HAKIOS_PERSONAL_HOTSPOT"]) {
				return res;
			}
			if ([ident isEqualToString:@"WIFI"]) {
				wifi_idx = i;
			}
		}
	}
	if (wifi_idx == NSNotFound) {
		return res;
	}
	Class spec_cls = objc_getClass("PSSpecifier");
	if (spec_cls == Nil) {
		return res;
	}
	SEL make_sel = sel_registerName("preferenceSpecifierNamed:target:set:get:detail:cell:edit:");
	id row = ((id (*)(id, SEL, id, id, SEL, SEL, Class, NSInteger, Class))objc_msgSend)(
	    spec_cls, make_sel, @"Personal Hotspot", self,
	    NULL, sel_registerName("hakios_hotspotStatus:"), hotspot_ctrl_class, 2, Nil);
	if (row) {
		((void (*)(id, SEL, id))objc_msgSend)(row, sel_registerName("setIdentifier:"),
		    @"HAKIOS_PERSONAL_HOTSPOT");
		[arr insertObject:row atIndex:wifi_idx + 1];
	}
	return res;
}

__attribute__((constructor))
static void
hotspot_settings_init(void)
{
	dlopen("/System/Library/PrivateFrameworks/Preferences.framework/Preferences", RTLD_LAZY | RTLD_LOCAL);
	Class list_cls = objc_getClass("PSListController");
	Class root_cls = objc_getClass("PSUIPrefsListController");
	if (list_cls == Nil || root_cls == Nil) {
		return;
	}
	hotspot_ctrl_class = objc_allocateClassPair(list_cls, "HakiosHotspotController", 0);
	if (hotspot_ctrl_class == Nil) {
		return;
	}
	class_addMethod(hotspot_ctrl_class, sel_registerName("specifiers"), (IMP)hotspot_ctrl_specifiers, "@@:");
	class_addMethod(hotspot_ctrl_class, sel_registerName("hotspotEnabled:"), (IMP)hotspot_get_enabled, "@@:@");
	class_addMethod(hotspot_ctrl_class, sel_registerName("setHotspotEnabled:specifier:"), (IMP)hotspot_set_enabled, "v@:@@");
	class_addMethod(hotspot_ctrl_class, sel_registerName("hotspotSSID:"), (IMP)hotspot_get_ssid, "@@:@");
	class_addMethod(hotspot_ctrl_class, sel_registerName("setHotspotSSID:specifier:"), (IMP)hotspot_set_ssid, "v@:@@");
	class_addMethod(hotspot_ctrl_class, sel_registerName("hotspotPass:"), (IMP)hotspot_get_pass, "@@:@");
	class_addMethod(hotspot_ctrl_class, sel_registerName("setHotspotPass:specifier:"), (IMP)hotspot_set_pass, "v@:@@");
	class_addMethod(hotspot_ctrl_class, sel_registerName("hotspotClients:"), (IMP)hotspot_get_clients, "@@:@");
	objc_registerClassPair(hotspot_ctrl_class);

	class_addMethod(root_cls, sel_registerName("hakios_hotspotStatus:"), (IMP)root_hotspot_status, "@@:@");
	Method m = class_getInstanceMethod(root_cls, sel_registerName("specifiers"));
	if (m != NULL) {
		orig_root_specifiers = (void *)method_getImplementation(m);
		method_setImplementation(m, (IMP)hook_root_specifiers);
	}
}
