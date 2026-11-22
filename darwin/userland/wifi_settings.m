#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <sys/sysctl.h>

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
	/* Synchronous getters, including powerOn, have a local unsupported path. */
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
	/* Skip the singleton initializer and its MobileWiFi MIG registration. */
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
