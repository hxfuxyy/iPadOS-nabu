#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOKitLib.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static const char live_path[] = "IODeviceTree:/arm-io/uart-bluetooth/bluetooth";

static bool
valid_mac(CFTypeRef data)
{
	if (data == NULL || CFGetTypeID(data) != CFDataGetTypeID() || CFDataGetLength(data) != 6) {
		return false;
	}
	const UInt8 *mac = CFDataGetBytePtr(data);

	return !(mac[0] & 1) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]);
}

static void
log_match(const char *label, io_registry_entry_t entry)
{
	io_name_t name = "?";
	io_name_t class = "?";
	uint64_t id = 0;
	io_string_t path;

	if (entry != IO_OBJECT_NULL) {
		IORegistryEntryGetName(entry, name);
		IOObjectGetClass(entry, class);
		IORegistryEntryGetRegistryEntryID(entry, &id);
	}
	bool has_dt_path = entry != IO_OBJECT_NULL && IORegistryEntryGetPath(entry, kIODeviceTreePlane, path) == KERN_SUCCESS;
	fprintf(stderr, "bt-darwin: user lookup %s port=%#x name=%s class=%s id=%#llx dt=%s\n",
	    label, entry, name, class, (unsigned long long)id, has_dt_path ? path : "-");
}

static bool
log_address(const char *label, CFTypeRef data)
{
	bool valid = valid_mac(data);

	if (data == NULL) {
		fprintf(stderr, "bt-darwin: user lookup %s NULL\n", label);
	} else if (CFGetTypeID(data) == CFDataGetTypeID()) {
		CFIndex length = CFDataGetLength(data);
		if (length == 6) {
			const UInt8 *mac = CFDataGetBytePtr(data);
			fprintf(stderr, "bt-darwin: user lookup %s CFData[6]=%02x:%02x:%02x:%02x:%02x:%02x%s\n",
			    label, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], valid ? "" : " invalid");
		} else {
			fprintf(stderr, "bt-darwin: user lookup %s invalid CFData length=%ld\n", label, (long)length);
		}
	} else {
		fprintf(stderr, "bt-darwin: user lookup %s unexpected CFTypeID=%lu\n", label, (unsigned long)CFGetTypeID(data));
	}
	return valid;
}

static bool
probe_name(const char *name, bool read_mac)
{
	CFMutableDictionaryRef match = IOServiceNameMatching(name);
	io_service_t service = match != NULL ? IOServiceGetMatchingService(MACH_PORT_NULL, match) : IO_OBJECT_NULL;
	char label[112];

	snprintf(label, sizeof(label), "IOServiceGetMatchingService(IOServiceNameMatching(\"%s\"))", name);
	log_match(label, service);
	if (service == IO_OBJECT_NULL) {
		return false;
	}
	bool ok = true;
	if (read_mac) {
		CFTypeRef data = IORegistryEntrySearchCFProperty(service, kIODeviceTreePlane, CFSTR("local-mac-address"),
		    kCFAllocatorDefault, kIORegistryIterateRecursively);
		snprintf(label, sizeof(label), "%s IORegistryEntrySearchCFProperty(IODeviceTree, local-mac-address, 0x1)", name);
		ok = log_address(label, data);
		if (data != NULL) {
			CFRelease(data);
		}
	}
	IOObjectRelease(service);
	return ok;
}

static bool
probe_registry(void)
{
	bool control = probe_name("IONetworkStack", false);
	if (!control) {
		CFMutableDictionaryRef match = IOServiceMatching("IONetworkStack");
		io_service_t service = match != NULL ? IOServiceGetMatchingService(MACH_PORT_NULL, match) : IO_OBJECT_NULL;

		log_match("IONetworkStack class control", service);
		if (service != IO_OBJECT_NULL) {
			IOObjectRelease(service);
		}
	}
	probe_name("marconi-bt", true);
	bool bluetooth = probe_name("bluetooth", true);
	io_registry_entry_t entry = IORegistryEntryFromPath(MACH_PORT_NULL, live_path);

	log_match(live_path, entry);
	if (entry != IO_OBJECT_NULL) {
		CFTypeRef data = IORegistryEntryCreateCFProperty(entry, CFSTR("local-mac-address"), kCFAllocatorDefault, 0);
		log_address("live DT direct local-mac-address", data);
		if (data != NULL) {
			CFRelease(data);
		}
		IOObjectRelease(entry);
	}
	return control && bluetooth;
}

#ifdef HAKIOS_BT_LOOKUP_TOOL
int
main(void)
{
	return probe_registry() ? 0 : 1;
}
#else
#include <errno.h>
#include <stdatomic.h>
#include <sys/socket.h>
#include <time.h>
#include <uuid/uuid.h>

#if __has_include(<xpc/xpc.h>)
#include <xpc/xpc.h>
#else
/* The userland SDK used by inj26.sh has the libSystem exports without the XPC headers. */
typedef struct _xpc_connection_s *xpc_connection_t;
typedef struct _xpc_object_s *xpc_object_t;
typedef const struct _xpc_type_s *xpc_type_t;
extern const struct _xpc_type_s _xpc_type_dictionary;
#define XPC_TYPE_DICTIONARY (&_xpc_type_dictionary)
extern xpc_type_t xpc_get_type(xpc_object_t);
extern const char *xpc_connection_get_name(xpc_connection_t);
extern xpc_object_t xpc_connection_send_message_with_reply_sync(xpc_connection_t, xpc_object_t);
extern xpc_object_t xpc_dictionary_create(const char *const *, const xpc_object_t *, size_t);
extern xpc_object_t xpc_dictionary_get_value(xpc_object_t, const char *);
extern const char *xpc_dictionary_get_string(xpc_object_t, const char *);
extern void xpc_dictionary_set_int64(xpc_object_t, const char *, int64_t);
extern void xpc_dictionary_set_string(xpc_object_t, const char *, const char *);
#endif

/* Skywalk's private userspace ABI. */
extern struct channel *os_channel_create(const uuid_t, uint16_t);

static bool
trace_once_per_second(_Atomic(time_t) *last)
{
	struct timespec now;

	if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
		return false;
	}
	time_t previous = atomic_load_explicit(last, memory_order_relaxed);
	return now.tv_sec != previous &&
	    atomic_compare_exchange_strong_explicit(last, &previous, now.tv_sec, memory_order_relaxed, memory_order_relaxed);
}

static io_registry_entry_t
copy_live_entry(mach_port_t main_port)
{
	io_registry_entry_t entry = IORegistryEntryFromPath(main_port, live_path);
	io_name_t name;

	if (entry == IO_OBJECT_NULL) {
		return IO_OBJECT_NULL;
	}
	if (IOObjectConformsTo(entry, "BoardBluetooth") &&
	    IORegistryEntryGetName(entry, name) == KERN_SUCCESS && strcmp(name, "bluetooth") == 0 &&
	    IORegistryEntryInPlane(entry, kIOServicePlane)) {
		CFTypeRef ready = IORegistryEntryCreateCFProperty(entry, CFSTR("hakios-bt-ready"), kCFAllocatorDefault, 0);
		bool live = ready == kCFBooleanTrue;

		if (ready != NULL) {
			CFRelease(ready);
		}
		if (live) {
			return entry;
		}
	}
	IOObjectRelease(entry);
	return IO_OBJECT_NULL;
}

static bool
firmware_already_loaded(void)
{
	io_registry_entry_t entry = copy_live_entry(MACH_PORT_NULL);

	if (entry == IO_OBJECT_NULL) {
		return false;
	}
	CFTypeRef property = IORegistryEntryCreateCFProperty(entry, CFSTR("hakios-bt-firmware-loaded"), kCFAllocatorDefault, 0);
	bool loaded = property == kCFBooleanTrue;

	if (property != NULL) {
		CFRelease(property);
	}
	IOObjectRelease(entry);
	return loaded;
}

static xpc_object_t
bt_bluetool_reply(xpc_connection_t connection, xpc_object_t request)
{
	const char *service = xpc_connection_get_name(connection);

	if (service != NULL && strcmp(service, "com.apple.BlueTool") == 0 && xpc_get_type(request) == XPC_TYPE_DICTIONARY) {
		const char *method = xpc_dictionary_get_string(request, "kMsgId");
		xpc_object_t args = xpc_dictionary_get_value(request, "kMsgArgs");

		if (method != NULL && strcmp(method, "RunBuiltinScript") == 0 && args != NULL &&
		    xpc_get_type(args) == XPC_TYPE_DICTIONARY) {
			const char *script = xpc_dictionary_get_string(args, "script");

			/* The kernel has completed boot and init and leaves the UART powered between sessions. */
			if (script != NULL && (strcmp(script, "boot") == 0 || strcmp(script, "init") == 0 ||
			    strcmp(script, "deepsleep") == 0) && firmware_already_loaded()) {
				xpc_object_t reply = xpc_dictionary_create(NULL, NULL, 0);

				if (reply != NULL) {
					static _Atomic(time_t) traces[3] = { -1, -1, -1 };
					unsigned phase = script[0] == 'b' ? 0 : script[0] == 'i' ? 1 : 2;

					xpc_dictionary_set_int64(reply, "result", 0);
					xpc_dictionary_set_int64(reply, "manufacturer", 29); /* Qualcomm, from Read Local Version */
					xpc_dictionary_set_string(reply, "firmware", "Qualcomm WCN3990");
					if (trace_once_per_second(&traces[phase])) {
						fprintf(stderr, "bt-darwin: BlueTool RunBuiltinScript %s result=0 (kernel-initialized WCN3990)\n", script);
					}
					return reply;
				}
			}
		}
	}
	return xpc_connection_send_message_with_reply_sync(connection, request);
}

static int
bt_control_connect(int fd, const struct sockaddr *address, socklen_t length)
{
	static _Atomic(time_t) trace = -1;
	int result = connect(fd, address, length);
	int saved_errno = errno;

	if (address != NULL && length >= 2 && (result == 0 || saved_errno != EFAULT) &&
	    address->sa_family == AF_SYSTEM && trace_once_per_second(&trace)) {
		fprintf(stderr, "bt-darwin: connect AF_SYSTEM fd=%d error=%d\n", fd, result == 0 ? 0 : saved_errno);
	}
	errno = saved_errno;
	return result;
}

static struct channel *
bt_channel_create(const uuid_t uuid, uint16_t port)
{
	static _Atomic(time_t) trace = -1;
	struct channel *channel = os_channel_create(uuid, port);
	int saved_errno = errno;

	if (trace_once_per_second(&trace)) {
		uuid_string_t name = "-";

		if (uuid != NULL) {
			uuid_unparse_upper(uuid, name);
		}
		fprintf(stderr, "bt-darwin: os_channel_create instance=%s port=%u error=%d\n",
		    name, port, channel != NULL ? 0 : saved_errno);
	}
	errno = saved_errno;
	return channel;
}

static io_service_t
bt_matching_service(mach_port_t main_port, CFDictionaryRef matching)
{
	/* The native call consumes matching. Read the name before calling it. */
	CFTypeRef name = matching != NULL ? CFDictionaryGetValue(matching, CFSTR(kIONameMatchKey)) : NULL;
	bool bluetooth = false;
	if (name != NULL && CFEqual(name, CFSTR("bluetooth"))) {
		CFMutableDictionaryRef expected = IOServiceNameMatching("bluetooth");
		if (expected != NULL) {
			bluetooth = CFEqual(matching, expected);
			CFRelease(expected);
		}
	}
	io_service_t service = IOServiceGetMatchingService(main_port, matching);

	if (service == IO_OBJECT_NULL && bluetooth) {
		service = copy_live_entry(main_port);
		if (service != IO_OBJECT_NULL) {
			log_match("bluetooth named match fallback via live DT", service);
		}
	}
	return service;
}

static CFTypeRef
bt_search_property(io_registry_entry_t entry, const io_name_t plane, CFStringRef key,
    CFAllocatorRef allocator, IOOptionBits options)
{
	CFTypeRef data = IORegistryEntrySearchCFProperty(entry, plane, key, allocator, options);
	io_name_t name;

	if (options != kIORegistryIterateRecursively || strcmp(plane, kIODeviceTreePlane) != 0 ||
	    !CFEqual(key, CFSTR("local-mac-address")) ||
	    valid_mac(data) || IORegistryEntryGetName(entry, name) != KERN_SUCCESS ||
	    strcmp(name, "bluetooth") != 0) {
		return data;
	}

	io_registry_entry_t live = copy_live_entry(MACH_PORT_NULL);
	if (live == IO_OBJECT_NULL) {
		return data;
	}
	CFTypeRef fallback = IORegistryEntryCreateCFProperty(live, key, allocator, 0);
	IOObjectRelease(live);
	if (!log_address("bluetooth MAC search fallback via live DT", fallback)) {
		if (fallback != NULL) {
			CFRelease(fallback);
		}
		return data;
	}
	if (data != NULL) {
		CFRelease(data);
	}
	return fallback;
}

__attribute__((used, section("__DATA,__interpose")))
static const struct {
	const void *replacement;
	const void *original;
} bt_interposers[] = {
	{ (const void *)bt_matching_service, (const void *)IOServiceGetMatchingService },
	{ (const void *)bt_search_property, (const void *)IORegistryEntrySearchCFProperty },
	{ (const void *)bt_bluetool_reply, (const void *)xpc_connection_send_message_with_reply_sync },
	{ (const void *)bt_control_connect, (const void *)connect },
	{ (const void *)bt_channel_create, (const void *)os_channel_create },
};

__attribute__((constructor))
static void
bt_address_init(void)
{
	/* References in the interposing image call IOKit directly. Probe the native path. */
	probe_registry();
}
#endif
