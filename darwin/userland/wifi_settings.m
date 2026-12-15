#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include "../../include/board/ap.h"
#include "hotspot_dhcp.h"
#include "hotspot_settings_logic.h"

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

static void
hotspot_log(const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n <= 0) {
		return;
	}
	size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);
	if (fd >= 0) {
		(void)write(fd, buf, len);
		close(fd);
	} else {
		(void)fwrite(buf, 1, len, stderr);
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
		hotspot_log("hakios-wifi-settings: failed to write %s (errno=%d)\n",
		    HOTSPOT_CONF_PATH, errno);
		return;
	}
	fprintf(f, "enabled=%u\nssid=%s\npassword=%s\nchannel=%u\n",
	    cfg->enabled ? 1u : 0u, cfg->ssid, cfg->password, cfg->channel);
	fclose(f);
	chmod(HOTSPOT_CONF_PATH, 0666);
	notify_post(HOTSPOT_NOTIFY_NAME);
	hotspot_log("hakios-wifi-settings: saved enabled=%u ssid=\"%s\" ch=%u\n",
	    cfg->enabled ? 1u : 0u, cfg->ssid, cfg->channel);
}

static Class hotspot_ctrl_class;
static id (*orig_root_specifiers)(id, SEL);
static id (*super_modem_init)(id, SEL);
static void (*super_modem_view_did_load)(id, SEL);
static void (*super_modem_view_did_appear)(id, SEL, BOOL);
static void (*super_modem_view_did_disappear)(id, SEL, BOOL);
static void (*super_modem_will_move)(id, SEL, id);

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
	[[NSNotificationCenter defaultCenter] postNotificationName:@"PSNETRBChangedNotification" object:nil];
	if ([self respondsToSelector:sel_registerName("reloadSpecifiers")]) {
		((void (*)(id, SEL))objc_msgSend)(self, sel_registerName("reloadSpecifiers"));
		id retained = [self retain];
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1 * NSEC_PER_SEC)),
		    dispatch_get_main_queue(), ^{
			[[NSNotificationCenter defaultCenter] postNotificationName:@"PSNETRBChangedNotification" object:nil];
			if ([retained respondsToSelector:sel_registerName("reloadSpecifiers")]) {
				((void (*)(id, SEL))objc_msgSend)(retained, sel_registerName("reloadSpecifiers"));
			}
			[retained release];
		});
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
	Ivar ivar = class_getInstanceVariable([self class], "_specifiers");
	if (ivar != NULL) {
		id existing = object_getIvar(self, ivar);
		if (existing != nil) {
			return existing;
		}
	}
	Class spec_cls = objc_getClass("PSSpecifier");
	if (spec_cls == Nil) {
		return [NSMutableArray array];
	}
	NSMutableArray *list = [NSMutableArray array];
	struct hotspot_conf cfg;
	hotspot_ui_load_conf(&cfg);
	struct hakios_ap_status st;
	bool active = hotspot_sysctl_available(&st) && st.active;

	id group = ((id (*)(id, SEL, id))objc_msgSend)(spec_cls, sel_registerName("groupSpecifierWithName:"),
	    @"Personal Hotspot");
	if (group) {
		NSString *footer;
		if (active) {
			footer = [NSString stringWithFormat:@"Broadcasting on channel %u (172.20.10.1). WPA2-PSK.", st.channel];
		} else if (cfg.enabled) {
			footer = @"Starting Personal Hotspot (WPA2-PSK)...";
		} else {
			footer = @"Allow other devices to join this iPad's Wi-Fi hotspot using WPA2-PSK.";
		}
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

	if (ivar != NULL) {
		object_setIvar(self, ivar, [list retain]);
	}
	return list;
}

static id
modem_hook_init(id self, SEL _cmd)
{
	return super_modem_init ? super_modem_init(self, _cmd) : self;
}

static void
modem_hook_view_did_load(id self, SEL _cmd)
{
	if (super_modem_view_did_load) {
		super_modem_view_did_load(self, _cmd);
	}
	if ([self respondsToSelector:sel_registerName("setTitle:")]) {
		((void (*)(id, SEL, id))objc_msgSend)(self, sel_registerName("setTitle:"), @"Personal Hotspot");
	}
}

static void
modem_hook_view_did_appear(id self, SEL _cmd, BOOL animated)
{
	if (super_modem_view_did_appear) {
		super_modem_view_did_appear(self, _cmd, animated);
	}
	if ([self respondsToSelector:sel_registerName("reloadSpecifiers")]) {
		((void (*)(id, SEL))objc_msgSend)(self, sel_registerName("reloadSpecifiers"));
	}
}

static void
modem_hook_view_did_disappear(id self, SEL _cmd, BOOL animated)
{
	if (super_modem_view_did_disappear) {
		super_modem_view_did_disappear(self, _cmd, animated);
	}
}

static void
modem_hook_will_move(id self, SEL _cmd, id parent)
{
	if (super_modem_will_move) {
		super_modem_will_move(self, _cmd, parent);
	}
}

static void
modem_noop_void(id self, SEL _cmd)
{
	(void)self;
	(void)_cmd;
}

static void
modem_noop_arg(id self, SEL _cmd, id arg)
{
	(void)self;
	(void)_cmd;
	(void)arg;
}

static void
install_hotspot_methods(Class cls)
{
	class_replaceMethod(cls, sel_registerName("specifiers"), (IMP)hotspot_ctrl_specifiers, "@@:");
	class_replaceMethod(cls, sel_registerName("hotspotEnabled:"), (IMP)hotspot_get_enabled, "@@:@");
	class_replaceMethod(cls, sel_registerName("setHotspotEnabled:specifier:"), (IMP)hotspot_set_enabled, "v@:@@");
	class_replaceMethod(cls, sel_registerName("hotspotSSID:"), (IMP)hotspot_get_ssid, "@@:@");
	class_replaceMethod(cls, sel_registerName("setHotspotSSID:specifier:"), (IMP)hotspot_set_ssid, "v@:@@");
	class_replaceMethod(cls, sel_registerName("hotspotPass:"), (IMP)hotspot_get_pass, "@@:@");
	class_replaceMethod(cls, sel_registerName("setHotspotPass:specifier:"), (IMP)hotspot_set_pass, "v@:@@");
	class_replaceMethod(cls, sel_registerName("hotspotClients:"), (IMP)hotspot_get_clients, "@@:@");
}

static void
hook_wireless_modem_controller(Class list_cls)
{
	dlopen("/System/Library/PreferenceBundles/WirelessModemSettings.bundle/WirelessModemSettings",
	    RTLD_LAZY | RTLD_LOCAL);
	Class modem_cls = objc_getClass("WirelessModemController");
	if (modem_cls == Nil) {
		hotspot_log("hakios-wifi-settings: WirelessModemController unavailable\n");
		return;
	}
	Class super_cls = class_getSuperclass(modem_cls);
	if (super_cls == Nil) {
		super_cls = list_cls;
	}
	Method m_init = class_getInstanceMethod(super_cls, sel_registerName("init"));
	Method m_vdl = class_getInstanceMethod(super_cls, sel_registerName("viewDidLoad"));
	Method m_vda = class_getInstanceMethod(super_cls, sel_registerName("viewDidAppear:"));
	Method m_vdd = class_getInstanceMethod(super_cls, sel_registerName("viewDidDisappear:"));
	Method m_wm = class_getInstanceMethod(super_cls, sel_registerName("willMoveToParentViewController:"));
	if (m_init) {
		super_modem_init = (id (*)(id, SEL))method_getImplementation(m_init);
		class_replaceMethod(modem_cls, sel_registerName("init"), (IMP)modem_hook_init, "@@:");
	}
	if (m_vdl) {
		super_modem_view_did_load = (void (*)(id, SEL))method_getImplementation(m_vdl);
		class_replaceMethod(modem_cls, sel_registerName("viewDidLoad"), (IMP)modem_hook_view_did_load, "v@:");
	}
	if (m_vda) {
		super_modem_view_did_appear = (void (*)(id, SEL, BOOL))method_getImplementation(m_vda);
		class_replaceMethod(modem_cls, sel_registerName("viewDidAppear:"), (IMP)modem_hook_view_did_appear, "v@:B");
	}
	if (m_vdd) {
		super_modem_view_did_disappear = (void (*)(id, SEL, BOOL))method_getImplementation(m_vdd);
		class_replaceMethod(modem_cls, sel_registerName("viewDidDisappear:"), (IMP)modem_hook_view_did_disappear, "v@:B");
	}
	if (m_wm) {
		super_modem_will_move = (void (*)(id, SEL, id))method_getImplementation(m_wm);
		class_replaceMethod(modem_cls, sel_registerName("willMoveToParentViewController:"),
		    (IMP)modem_hook_will_move, "v@:@");
	}
	static const char *const noop_void_sels[] = {
		"_registerAllNotificationObservers",
		"_unregisterAllNotificationObservers",
		"_fetchAndDisplayDataUsage",
		"updateDataUsageSection",
		"_updateConnectedDevicesSection",
		"_updatePersonalHotspotModificationDisableState",
	};
	for (size_t i = 0; i < sizeof(noop_void_sels) / sizeof(noop_void_sels[0]); i++) {
		SEL s = sel_registerName(noop_void_sels[i]);
		if (class_getInstanceMethod(modem_cls, s) != NULL) {
			class_replaceMethod(modem_cls, s, (IMP)modem_noop_void, "v@:");
		}
	}
	static const char *const noop_arg_sels[] = {
		"_misStateChangedHandler:",
		"_managedConfigurationChangedHandler:",
		"applicationWillResign:",
		"applicationDidBecomeActive:",
		"terminateSearching:",
	};
	for (size_t i = 0; i < sizeof(noop_arg_sels) / sizeof(noop_arg_sels[0]); i++) {
		SEL s = sel_registerName(noop_arg_sels[i]);
		if (class_getInstanceMethod(modem_cls, s) != NULL) {
			class_replaceMethod(modem_cls, s, (IMP)modem_noop_arg, "v@:@");
		}
	}
	install_hotspot_methods(modem_cls);
	hotspot_log("hakios-wifi-settings: hooked WirelessModemController\n");
}

typedef struct {
	int32_t domain;
	int32_t error;
} hakios_ct_error_t;

extern id MobileGestalt_get_current_device(void) __attribute__((weak_import));
extern bool MobileGestalt_get_isSimulator(id) __attribute__((weak_import));
extern bool MobileGestalt_get_cellularDataCapability(id) __attribute__((weak_import));
extern bool MobileGestalt_get_personalHotspotCapability(id) __attribute__((weak_import));
extern hakios_ct_error_t _CTServerConnectionGetCellularDataSettings(const void *, bool *, bool *, bool *) __attribute__((weak_import));
extern hakios_ct_error_t _CTServerConnectionGetRadioModuleIsDead(const void *, bool *) __attribute__((weak_import));
extern hakios_ct_error_t _CTServerConnectionIsUserIdentityModuleRequired(const void *, bool *) __attribute__((weak_import));
extern void *_NETRBClientCreate(dispatch_queue_t, void (^)(void *), void *) __attribute__((weak_import));
extern bool _NETRBClientGetGlobalServiceState(void *, uint32_t *, uint32_t *) __attribute__((weak_import));
extern bool _NETRBClientDestroy(void *) __attribute__((weak_import));

static __thread struct hotspot_mg_gate mg_gate;
static uint8_t hakios_netrb_sentinel;
static bool logged_mg_ph;
static bool logged_mg_cell;
static bool logged_ct_data;
static bool logged_netrb;

static bool
is_preferences_proc(void)
{
	const char *prog = getprogname();
	return prog != NULL && strcmp(prog, "Preferences") == 0;
}

static void
log_hook_once(bool *flag, const char *msg)
{
	if (!__atomic_exchange_n(flag, true, __ATOMIC_RELAXED)) {
		hotspot_log("%s", msg);
	}
}

static id
hook_mg_current_device(void)
{
	if (is_preferences_proc()) {
		hotspot_mg_on_current_device(&mg_gate);
	}
	return MobileGestalt_get_current_device != NULL ? MobileGestalt_get_current_device() : nil;
}

static bool
hook_mg_is_simulator(id dev)
{
	if (is_preferences_proc()) {
		hotspot_mg_on_is_simulator(&mg_gate);
	}
	return MobileGestalt_get_isSimulator != NULL ? MobileGestalt_get_isSimulator(dev) : false;
}

static bool
hook_mg_personal_hotspot(id dev)
{
	struct hakios_ap_status st;
	if (is_preferences_proc() && hotspot_sysctl_available(&st)) {
		log_hook_once(&logged_mg_ph, "hakios-wifi-settings: interposed personalHotspotCapability -> true\n");
		return true;
	}
	return MobileGestalt_get_personalHotspotCapability != NULL ?
	    MobileGestalt_get_personalHotspotCapability(dev) : false;
}

static bool
hook_mg_cellular_data(id dev)
{
	struct hakios_ap_status st;
	if (is_preferences_proc() &&
	    hotspot_mg_allow_cellular_for_hotspot(&mg_gate, hotspot_sysctl_available(&st))) {
		log_hook_once(&logged_mg_cell, "hakios-wifi-settings: interposed cellularDataCapability -> true\n");
		return true;
	}
	return MobileGestalt_get_cellularDataCapability != NULL ?
	    MobileGestalt_get_cellularDataCapability(dev) : false;
}

static hakios_ct_error_t
hook_ct_cellular_data_settings(const void *conn, bool *enabled, bool *active, bool *disabled)
{
	struct hakios_ap_status st;
	if (is_preferences_proc() && hotspot_sysctl_available(&st)) {
		if (enabled != NULL) {
			*enabled = true;
		}
		if (active != NULL) {
			*active = true;
		}
		if (disabled != NULL) {
			*disabled = false;
		}
		log_hook_once(&logged_ct_data, "hakios-wifi-settings: interposed CTServerConnectionGetCellularDataSettings\n");
		return (hakios_ct_error_t){ 0, 0 };
	}
	if (_CTServerConnectionGetCellularDataSettings != NULL) {
		return _CTServerConnectionGetCellularDataSettings(conn, enabled, active, disabled);
	}
	return (hakios_ct_error_t){ 1, ENXIO };
}

static hakios_ct_error_t
hook_ct_radio_dead(const void *conn, bool *dead)
{
	struct hakios_ap_status st;
	if (is_preferences_proc() && hotspot_sysctl_available(&st)) {
		if (dead != NULL) {
			*dead = false;
		}
		return (hakios_ct_error_t){ 0, 0 };
	}
	if (_CTServerConnectionGetRadioModuleIsDead != NULL) {
		return _CTServerConnectionGetRadioModuleIsDead(conn, dead);
	}
	return (hakios_ct_error_t){ 1, ENXIO };
}

static hakios_ct_error_t
hook_ct_sim_required(const void *conn, bool *required)
{
	struct hakios_ap_status st;
	if (is_preferences_proc() && hotspot_sysctl_available(&st)) {
		if (required != NULL) {
			*required = false;
		}
		return (hakios_ct_error_t){ 0, 0 };
	}
	if (_CTServerConnectionIsUserIdentityModuleRequired != NULL) {
		return _CTServerConnectionIsUserIdentityModuleRequired(conn, required);
	}
	return (hakios_ct_error_t){ 1, ENXIO };
}

static void *
hook_netrb_create(dispatch_queue_t queue, void (^handler)(void *), void *arg)
{
	struct hakios_ap_status st;
	if (is_preferences_proc() && hotspot_sysctl_available(&st)) {
		log_hook_once(&logged_netrb, "hakios-wifi-settings: interposed NETRBClient state\n");
		return (void *)&hakios_netrb_sentinel;
	}
	return _NETRBClientCreate != NULL ? _NETRBClientCreate(queue, handler, arg) : NULL;
}

static bool
hook_netrb_get_state(void *client, uint32_t *state, uint32_t *reason)
{
	if (client == (void *)&hakios_netrb_sentinel) {
		struct hakios_ap_status st;
		bool avail = hotspot_sysctl_available(&st);
		if (state != NULL) {
			*state = hotspot_netrb_service_state(avail, avail && st.active);
		}
		if (reason != NULL) {
			*reason = 0;
		}
		return true;
	}
	return _NETRBClientGetGlobalServiceState != NULL ?
	    _NETRBClientGetGlobalServiceState(client, state, reason) : false;
}

static bool
hook_netrb_destroy(void *client)
{
	if (client == (void *)&hakios_netrb_sentinel) {
		return true;
	}
	return _NETRBClientDestroy != NULL ? _NETRBClientDestroy(client) : false;
}

__attribute__((used, section("__DATA,__interpose")))
static const struct {
	const void *replacement;
	const void *original;
} hotspot_interposers[] = {
	{ (const void *)hook_mg_current_device, (const void *)MobileGestalt_get_current_device },
	{ (const void *)hook_mg_is_simulator, (const void *)MobileGestalt_get_isSimulator },
	{ (const void *)hook_mg_cellular_data, (const void *)MobileGestalt_get_cellularDataCapability },
	{ (const void *)hook_mg_personal_hotspot, (const void *)MobileGestalt_get_personalHotspotCapability },
	{ (const void *)hook_ct_cellular_data_settings, (const void *)_CTServerConnectionGetCellularDataSettings },
	{ (const void *)hook_ct_radio_dead, (const void *)_CTServerConnectionGetRadioModuleIsDead },
	{ (const void *)hook_ct_sim_required, (const void *)_CTServerConnectionIsUserIdentityModuleRequired },
	{ (const void *)hook_netrb_create, (const void *)_NETRBClientCreate },
	{ (const void *)hook_netrb_get_state, (const void *)_NETRBClientGetGlobalServiceState },
	{ (const void *)hook_netrb_destroy, (const void *)_NETRBClientDestroy },
};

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
	if (strcmp(getprogname(), "Preferences") != 0) {
		return;
	}
	dlopen("/System/Library/PrivateFrameworks/Preferences.framework/Preferences", RTLD_LAZY | RTLD_LOCAL);
	Class list_cls = objc_getClass("PSListController");
	if (list_cls == Nil) {
		hotspot_log("hakios-wifi-settings: PSListController unavailable\n");
		return;
	}
	struct hakios_ap_status st;
	bool avail = hotspot_sysctl_available(&st);
	hotspot_log("hakios-wifi-settings: hotspot interpose active (sysctl=%u active=%u)\n",
	    avail ? 1u : 0u, (avail && st.active) ? 1u : 0u);
	hook_wireless_modem_controller(list_cls);

	Class root_cls = objc_getClass("PSUIPrefsListController");
	if (root_cls == Nil) {
		return;
	}
	hotspot_ctrl_class = objc_allocateClassPair(list_cls, "HakiosHotspotController", 0);
	if (hotspot_ctrl_class == Nil) {
		return;
	}
	install_hotspot_methods(hotspot_ctrl_class);
	objc_registerClassPair(hotspot_ctrl_class);

	class_addMethod(root_cls, sel_registerName("hakios_hotspotStatus:"), (IMP)root_hotspot_status, "@@:@");
	Method m = class_getInstanceMethod(root_cls, sel_registerName("specifiers"));
	if (m != NULL) {
		orig_root_specifiers = (void *)method_getImplementation(m);
		method_setImplementation(m, (IMP)hook_root_specifiers);
	}
}
