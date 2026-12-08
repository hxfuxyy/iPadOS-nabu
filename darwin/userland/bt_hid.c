#include "bt_hid_parser.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <mach/mach_time.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

typedef struct __IOHIDEvent *IOHIDEventRef;
typedef struct __IOHIDEventSystemClient *IOHIDEventSystemClientRef;
typedef struct __IOHIDServiceClient *IOHIDServiceClientRef;
typedef struct __IOHIDUserDevice *IOHIDUserDeviceRef;

typedef IOReturn (*IOHIDUserDeviceReportCallback)(void *refcon, uint32_t type, uint32_t reportID,
    uint8_t *report, CFIndex reportLength);
typedef IOReturn (*IOHIDUserDeviceReportWithReturnLengthCallback)(void *refcon, uint32_t type, uint32_t reportID,
    uint8_t *report, CFIndex *pReportLength);
typedef void (*IOHIDUserDeviceHandleReportAsyncCallback)(void *refcon, IOReturn result);

struct virtual_service_callbacks {
	uint64_t version;
	void (*notification)(void *target, void *refcon, IOHIDServiceClientRef service, uint32_t type, CFDictionaryRef property);
	Boolean (*setProperty)(void *target, void *refcon, IOHIDServiceClientRef service, CFStringRef key, CFTypeRef value);
	CFTypeRef (*copyProperty)(void *target, void *refcon, IOHIDServiceClientRef service, CFStringRef key);
	IOHIDEventRef (*copyEvent)(void *target, void *refcon, IOHIDServiceClientRef service, uint32_t type,
	    IOHIDEventRef matching, uint32_t options);
	int (*setOutputEvent)(void *target, void *refcon, IOHIDServiceClientRef service, IOHIDEventRef event);
	CFTypeRef (*copyMatchingEvent)(void *target, void *refcon, IOHIDServiceClientRef service, CFDictionaryRef matching);
};

extern IOHIDEventSystemClientRef IOHIDEventSystemClientCreateWithType(CFAllocatorRef allocator, int type, CFDictionaryRef attributes);
extern void IOHIDEventSystemClientScheduleWithDispatchQueue(IOHIDEventSystemClientRef client, dispatch_queue_t queue);
extern IOHIDServiceClientRef IOHIDVirtualServiceClientCreateWithCallbacks(IOHIDEventSystemClientRef client,
    CFDictionaryRef attributes, const struct virtual_service_callbacks *callbacks, void *target, void *refcon);
extern Boolean IOHIDVirtualServiceClientRemove(IOHIDServiceClientRef service);
extern Boolean IOHIDVirtualServiceClientDispatchEvent(IOHIDServiceClientRef service, IOHIDEventRef event);
extern IOHIDEventRef IOHIDEventCreateKeyboardEvent(CFAllocatorRef allocator, uint64_t timeStamp,
    uint32_t usagePage, uint32_t usage, Boolean down, uint32_t options);
extern IOHIDEventRef IOHIDEventCreateRelativePointerEvent(CFAllocatorRef allocator, uint64_t timeStamp,
    double x, double y, double z, uint32_t buttonState, uint32_t options);
extern IOHIDEventRef IOHIDEventCreateScrollEvent(CFAllocatorRef allocator, uint64_t timeStamp,
    double x, double y, double z, uint32_t options);

extern IOHIDUserDeviceRef IOHIDUserDeviceCreate(CFAllocatorRef allocator, CFDictionaryRef properties);
extern IOHIDUserDeviceRef IOHIDUserDeviceCreateWithOptions(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options);
extern IOHIDUserDeviceRef IOHIDUserDeviceCreateWithProperties(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options);
extern void IOHIDUserDeviceScheduleWithDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue);
extern void IOHIDUserDeviceUnscheduleFromDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue);
extern void IOHIDUserDeviceSetDispatchQueue(IOHIDUserDeviceRef device, dispatch_queue_t queue);
extern void IOHIDUserDeviceActivate(IOHIDUserDeviceRef device);
extern void IOHIDUserDeviceCancel(IOHIDUserDeviceRef device);
extern void IOHIDUserDeviceRegisterGetReportWithReturnLengthCallback(IOHIDUserDeviceRef device,
    IOHIDUserDeviceReportWithReturnLengthCallback callback, void *refcon);
extern void IOHIDUserDeviceRegisterSetReportCallback(IOHIDUserDeviceRef device,
    IOHIDUserDeviceReportCallback callback, void *refcon);
extern IOReturn IOHIDUserDeviceHandleReport(IOHIDUserDeviceRef device, const uint8_t *report, CFIndex reportLength);
extern IOReturn IOHIDUserDeviceHandleReportWithTimeStamp(IOHIDUserDeviceRef device, uint64_t timestamp,
    const uint8_t *report, CFIndex reportLength);
extern IOReturn IOHIDUserDeviceHandleReportAsync(IOHIDUserDeviceRef device, const uint8_t *report, CFIndex reportLength,
    IOHIDUserDeviceHandleReportAsyncCallback callback, void *refcon);
extern IOReturn IOHIDUserDeviceHandleReportAsyncWithTimeStamp(IOHIDUserDeviceRef device, uint64_t timestamp,
    const uint8_t *report, CFIndex reportLength, IOHIDUserDeviceHandleReportAsyncCallback callback, void *refcon);
extern io_service_t IOHIDUserDeviceCopyService(IOHIDUserDeviceRef device);
extern CFTypeRef IOHIDUserDeviceCopyProperty(IOHIDUserDeviceRef device, CFStringRef key);
extern Boolean IOHIDUserDeviceSetProperty(IOHIDUserDeviceRef device, CFStringRef key, CFTypeRef property);

#define HID_CLIENT_SIMPLE          4
#define HID_CLIENT_RATE_CONTROLLED 3

#define MAX_SERVER_CLIENTS 8
#define MAX_SERVER_DEVICES 32
#define MAX_CLIENT_DEVICES 32

static bool
write_full(int fd, const void *buf, size_t len)
{
	const uint8_t *p = (const uint8_t *)buf;

	while (len > 0) {
		ssize_t n = send(fd, p, len, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return false;
		}
		if (n == 0) {
			return false;
		}
		p += (size_t)n;
		len -= (size_t)n;
	}
	return true;
}

static bool
read_full(int fd, void *buf, size_t len)
{
	uint8_t *p = (uint8_t *)buf;

	while (len > 0) {
		ssize_t n = recv(fd, p, len, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return false;
		}
		if (n == 0) {
			return false;
		}
		p += (size_t)n;
		len -= (size_t)n;
	}
	return true;
}

struct server_vsvc {
	CFMutableDictionaryRef properties;
	IOHIDServiceClientRef service;
};

struct server_device {
	bool active;
	int client_fd;
	uint32_t device_id;
	uint32_t caps;
	struct server_vsvc keyboard;
	struct server_vsvc mouse;
};

static struct server_device server_devices[MAX_SERVER_DEVICES];
static pthread_mutex_t vsvc_prop_lock = PTHREAD_MUTEX_INITIALIZER;

static CFTypeRef
vsvc_copy_property(__unused void *target, void *refcon, __unused IOHIDServiceClientRef service, CFStringRef key)
{
	struct server_vsvc *v = (struct server_vsvc *)refcon;
	CFTypeRef val = NULL;

	if (v == NULL || key == NULL) {
		return NULL;
	}
	pthread_mutex_lock(&vsvc_prop_lock);
	if (v->properties != NULL) {
		val = CFDictionaryGetValue(v->properties, key);
		if (val != NULL) {
			CFRetain(val);
		}
	}
	pthread_mutex_unlock(&vsvc_prop_lock);
	return val;
}

static Boolean
vsvc_set_property(__unused void *target, __unused void *refcon, __unused IOHIDServiceClientRef service,
    __unused CFStringRef key, __unused CFTypeRef value)
{
	return true;
}

static void
vsvc_notification(__unused void *target, __unused void *refcon, __unused IOHIDServiceClientRef service,
    __unused uint32_t type, __unused CFDictionaryRef property)
{
}

static const struct virtual_service_callbacks vsvc_callbacks = {
	.version = 2,
	.notification = vsvc_notification,
	.setProperty = vsvc_set_property,
	.copyProperty = vsvc_copy_property,
};

static void
dict_set_int(CFMutableDictionaryRef dict, CFStringRef key, int value)
{
	CFNumberRef n = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &value);

	if (n != NULL) {
		CFDictionarySetValue(dict, key, n);
		CFRelease(n);
	}
}

static void
dict_set_cstr(CFMutableDictionaryRef dict, CFStringRef key, const char *value)
{
	CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, value, kCFStringEncodingUTF8);

	if (s != NULL) {
		CFDictionarySetValue(dict, key, s);
		CFRelease(s);
	}
}

static CFDictionaryRef
make_usage_pair(int page, int usage)
{
	CFMutableDictionaryRef d = CFDictionaryCreateMutable(kCFAllocatorDefault, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

	if (d != NULL) {
		dict_set_int(d, CFSTR("DeviceUsagePage"), page);
		dict_set_int(d, CFSTR("DeviceUsage"), usage);
	}
	return d;
}

static bool
server_create_vsvc(IOHIDEventSystemClientRef client, struct server_vsvc *v, const struct bt_hid_wire_msg *msg,
    bool is_mouse)
{
	CFMutableDictionaryRef props = CFDictionaryCreateMutable(kCFAllocatorDefault, 12,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFMutableArrayRef pairs = CFArrayCreateMutable(kCFAllocatorDefault, 2, &kCFTypeArrayCallBacks);

	if (props == NULL || pairs == NULL) {
		if (props != NULL) {
			CFRelease(props);
		}
		if (pairs != NULL) {
			CFRelease(pairs);
		}
		return false;
	}

	if (is_mouse) {
		dict_set_int(props, CFSTR("PrimaryUsagePage"), BT_HID_PAGE_GENERIC_DESKTOP);
		dict_set_int(props, CFSTR("PrimaryUsage"), BT_HID_USAGE_GD_MOUSE);
		CFDictionaryRef p = make_usage_pair(BT_HID_PAGE_GENERIC_DESKTOP, BT_HID_USAGE_GD_MOUSE);
		if (p != NULL) {
			CFArrayAppendValue(pairs, p);
			CFRelease(p);
		}
	} else {
		dict_set_int(props, CFSTR("PrimaryUsagePage"), BT_HID_PAGE_GENERIC_DESKTOP);
		dict_set_int(props, CFSTR("PrimaryUsage"), BT_HID_USAGE_GD_KEYBOARD);
		CFDictionaryRef p1 = make_usage_pair(BT_HID_PAGE_GENERIC_DESKTOP, BT_HID_USAGE_GD_KEYBOARD);
		CFDictionaryRef p2 = make_usage_pair(BT_HID_PAGE_CONSUMER, BT_HID_USAGE_CONSUMER_CONTROL);
		if (p1 != NULL) {
			CFArrayAppendValue(pairs, p1);
			CFRelease(p1);
		}
		if (p2 != NULL) {
			CFArrayAppendValue(pairs, p2);
			CFRelease(p2);
		}
	}

	CFDictionarySetValue(props, CFSTR("DeviceUsagePairs"), pairs);
	CFRelease(pairs);
	CFDictionarySetValue(props, CFSTR("Built-In"), kCFBooleanFalse);
	dict_set_cstr(props, CFSTR("Transport"), msg->transport[0] != '\0' ? msg->transport : "Bluetooth");
	dict_set_cstr(props, CFSTR("Product"), msg->product[0] != '\0' ? msg->product :
	    (is_mouse ? "Bluetooth Mouse" : "Bluetooth Keyboard"));
	if (msg->vendor_id != 0) {
		dict_set_int(props, CFSTR("VendorID"), (int)msg->vendor_id);
	}
	if (msg->product_id != 0) {
		dict_set_int(props, CFSTR("ProductID"), (int)msg->product_id);
	}
	if (!is_mouse && msg->country_code != 0) {
		dict_set_int(props, CFSTR("CountryCode"), (int)msg->country_code);
	}

	pthread_mutex_lock(&vsvc_prop_lock);
	v->properties = props;
	pthread_mutex_unlock(&vsvc_prop_lock);
	v->service = IOHIDVirtualServiceClientCreateWithCallbacks(client, props, &vsvc_callbacks, NULL, v);
	if (v->service == NULL) {
		pthread_mutex_lock(&vsvc_prop_lock);
		v->properties = NULL;
		pthread_mutex_unlock(&vsvc_prop_lock);
		CFRelease(props);
		return false;
	}
	return true;
}

static void
server_destroy_vsvc(struct server_vsvc *v)
{
	if (v->service != NULL) {
		IOHIDVirtualServiceClientRemove(v->service);
		CFRelease(v->service);
		v->service = NULL;
	}
	pthread_mutex_lock(&vsvc_prop_lock);
	CFMutableDictionaryRef old = v->properties;
	v->properties = NULL;
	pthread_mutex_unlock(&vsvc_prop_lock);
	if (old != NULL) {
		CFRelease(old);
	}
}

static void
server_destroy_device(struct server_device *d)
{
	if (!d->active) {
		return;
	}
	server_destroy_vsvc(&d->keyboard);
	server_destroy_vsvc(&d->mouse);
	d->active = false;
	d->client_fd = -1;
	d->device_id = 0;
	d->caps = 0;
}

static struct server_device *
server_find_device(int client_fd, uint32_t device_id)
{
	for (size_t i = 0; i < MAX_SERVER_DEVICES; i++) {
		if (server_devices[i].active && server_devices[i].client_fd == client_fd &&
		    server_devices[i].device_id == device_id) {
			return &server_devices[i];
		}
	}
	return NULL;
}

static void
server_handle_msg(IOHIDEventSystemClientRef client, int client_fd, const struct bt_hid_wire_msg *msg)
{
	if (msg->type == BT_HID_WIRE_REGISTER) {
		struct server_device *d = server_find_device(client_fd, msg->device_id);
		if (d != NULL) {
			server_destroy_device(d);
		} else {
			for (size_t i = 0; i < MAX_SERVER_DEVICES; i++) {
				if (!server_devices[i].active) {
					d = &server_devices[i];
					break;
				}
			}
		}
		if (d == NULL) {
			return;
		}
		memset(d, 0, sizeof(*d));
		d->active = true;
		d->client_fd = client_fd;
		d->device_id = msg->device_id;
		d->caps = msg->caps;
		if ((msg->caps & (BT_HID_CAP_KEYBOARD | BT_HID_CAP_CONSUMER)) != 0) {
			server_create_vsvc(client, &d->keyboard, msg, false);
		}
		if ((msg->caps & BT_HID_CAP_MOUSE) != 0) {
			server_create_vsvc(client, &d->mouse, msg, true);
		}
		fprintf(stderr, "bt-hid: registered virtual HID device id=%u caps=%#x product=\"%s\" kbd=%d mouse=%d\n",
		    msg->device_id, msg->caps, msg->product, d->keyboard.service != NULL, d->mouse.service != NULL);
	} else if (msg->type == BT_HID_WIRE_UNREGISTER) {
		struct server_device *d = server_find_device(client_fd, msg->device_id);
		if (d != NULL) {
			server_destroy_device(d);
			fprintf(stderr, "bt-hid: unregistered virtual HID device id=%u\n", msg->device_id);
		}
	} else if (msg->type == BT_HID_WIRE_EVENT) {
		struct server_device *d = server_find_device(client_fd, msg->device_id);
		uint64_t ts = msg->timestamp != 0 ? msg->timestamp : mach_absolute_time();
		IOHIDEventRef ev = NULL;
		IOHIDServiceClientRef target = NULL;

		if (d == NULL) {
			return;
		}
		if (msg->event.type == BT_HID_EVT_KEY && d->keyboard.service != NULL) {
			ev = IOHIDEventCreateKeyboardEvent(kCFAllocatorDefault, ts,
			    msg->event.usage_page, msg->event.usage, msg->event.down != 0, 0);
			target = d->keyboard.service;
		} else if (msg->event.type == BT_HID_EVT_POINTER && d->mouse.service != NULL) {
			ev = IOHIDEventCreateRelativePointerEvent(kCFAllocatorDefault, ts,
			    (double)msg->event.x, (double)msg->event.y, 0.0, msg->event.buttons, 0);
			target = d->mouse.service;
		} else if (msg->event.type == BT_HID_EVT_SCROLL && d->mouse.service != NULL) {
			ev = IOHIDEventCreateScrollEvent(kCFAllocatorDefault, ts,
			    (double)msg->event.x, (double)msg->event.y, 0.0, 0);
			target = d->mouse.service;
		}
		if (ev != NULL && target != NULL) {
			IOHIDVirtualServiceClientDispatchEvent(target, ev);
		}
		if (ev != NULL) {
			CFRelease(ev);
		}
	}
}

static void *
bthid_server_thread(__unused void *arg)
{
	static const int types[] = { HID_CLIENT_SIMPLE, HID_CLIENT_RATE_CONTROLLED };
	IOHIDEventSystemClientRef client = NULL;

	for (unsigned attempt = 0; attempt < 60 && client == NULL; attempt++) {
		for (size_t i = 0; i < sizeof(types) / sizeof(types[0]) && client == NULL; i++) {
			client = IOHIDEventSystemClientCreateWithType(kCFAllocatorDefault, types[i], NULL);
		}
		if (client == NULL) {
			usleep(250000);
		}
	}
	if (client == NULL) {
		fprintf(stderr, "bt-hid: backboardd failed to create IOHIDEventSystemClient\n");
		return NULL;
	}
	IOHIDEventSystemClientScheduleWithDispatchQueue(client,
	    dispatch_queue_create("hakios.bthid.server", DISPATCH_QUEUE_SERIAL));

	int listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (listen_fd < 0) {
		fprintf(stderr, "bt-hid: socket failed (%s)\n", strerror(errno));
		return NULL;
	}
	int nosigpipe = 1;
	setsockopt(listen_fd, SOL_SOCKET, SO_NOSIGPIPE, &nosigpipe, sizeof(nosigpipe));

	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, BT_HID_SOCK_PATH, sizeof(addr.sun_path) - 1);
	unlink(BT_HID_SOCK_PATH);
	if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(listen_fd, 8) < 0) {
		fprintf(stderr, "bt-hid: bind/listen %s failed (%s)\n", BT_HID_SOCK_PATH, strerror(errno));
		close(listen_fd);
		return NULL;
	}
	chmod(BT_HID_SOCK_PATH, 0666);
	fprintf(stderr, "bt-hid: backboardd virtual HID bridge listening on %s\n", BT_HID_SOCK_PATH);

	int clients[MAX_SERVER_CLIENTS];
	for (size_t i = 0; i < MAX_SERVER_CLIENTS; i++) {
		clients[i] = -1;
	}

	for (;;) {
		struct pollfd pfds[1 + MAX_SERVER_CLIENTS];
		pfds[0].fd = listen_fd;
		pfds[0].events = POLLIN;
		pfds[0].revents = 0;
		nfds_t nfds = 1;

		for (size_t i = 0; i < MAX_SERVER_CLIENTS; i++) {
			if (clients[i] >= 0) {
				pfds[nfds].fd = clients[i];
				pfds[nfds].events = POLLIN;
				pfds[nfds].revents = 0;
				nfds++;
			}
		}
		if (poll(pfds, nfds, -1) < 0) {
			if (errno == EINTR) {
				continue;
			}
			usleep(50000);
			continue;
		}
		if ((pfds[0].revents & POLLIN) != 0) {
			int fd = accept(listen_fd, NULL, NULL);
			if (fd >= 0) {
				struct timeval rcvtv = { .tv_sec = 0, .tv_usec = 500000 };
				setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosigpipe, sizeof(nosigpipe));
				setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rcvtv, sizeof(rcvtv));
				bool placed = false;
				for (size_t i = 0; i < MAX_SERVER_CLIENTS; i++) {
					if (clients[i] < 0) {
						clients[i] = fd;
						placed = true;
						break;
					}
				}
				if (!placed) {
					close(fd);
				}
			}
		}
		for (nfds_t i = 1; i < nfds; i++) {
			if ((pfds[i].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL)) == 0) {
				continue;
			}
			int cfd = pfds[i].fd;
			struct bt_hid_wire_msg msg;
			if (!read_full(cfd, &msg, sizeof(msg))) {
				for (size_t d = 0; d < MAX_SERVER_DEVICES; d++) {
					if (server_devices[d].active && server_devices[d].client_fd == cfd) {
						server_destroy_device(&server_devices[d]);
					}
				}
				close(cfd);
				for (size_t c = 0; c < MAX_SERVER_CLIENTS; c++) {
					if (clients[c] == cfd) {
						clients[c] = -1;
					}
				}
				continue;
			}
			msg.product[sizeof(msg.product) - 1] = '\0';
			msg.transport[sizeof(msg.transport) - 1] = '\0';
			server_handle_msg(client, cfd, &msg);
		}
	}
}

/* ---- client side (bluetoothd / BTLEServer) ---- */

struct client_device {
	bool active;
	IOHIDUserDeviceRef handle;
	uint32_t device_id;
	uint32_t vendor_id;
	uint32_t product_id;
	uint32_t country_code;
	char product[64];
	char transport[32];
	CFMutableDictionaryRef properties;
	dispatch_queue_t queue;
	struct bt_hid_parsed parsed;
	struct bt_hid_state state;
	bool registered;
};

static const uint8_t bt_hid_token_magic[8] = { 'H', 'K', 'B', 'T', 'H', 'I', 'D', '1' };

static bool
is_virtual_token(IOHIDUserDeviceRef device)
{
	if (device == NULL || CFGetTypeID(device) != CFDataGetTypeID()) {
		return false;
	}
	CFDataRef data = (CFDataRef)device;
	if (CFDataGetLength(data) < (CFIndex)sizeof(bt_hid_token_magic)) {
		return false;
	}
	const uint8_t *bytes = CFDataGetBytePtr(data);
	return bytes != NULL && memcmp(bytes, bt_hid_token_magic, sizeof(bt_hid_token_magic)) == 0;
}

static pthread_mutex_t client_lock = PTHREAD_MUTEX_INITIALIZER;
static struct client_device client_devices[MAX_CLIENT_DEVICES];
static uint32_t next_device_id = 1;
static int client_sock = -1;

static void
client_disconnect_locked(void)
{
	if (client_sock >= 0) {
		close(client_sock);
		client_sock = -1;
	}
	for (size_t i = 0; i < MAX_CLIENT_DEVICES; i++) {
		if (client_devices[i].active) {
			client_devices[i].registered = false;
		}
	}
}

static bool
client_ensure_connected_locked(void)
{
	if (client_sock >= 0) {
		return true;
	}
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) {
		return false;
	}
	int nosigpipe = 1;
	struct timeval sndtv = { .tv_sec = 0, .tv_usec = 200000 };
	setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &nosigpipe, sizeof(nosigpipe));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &sndtv, sizeof(sndtv));

	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, BT_HID_SOCK_PATH, sizeof(addr.sun_path) - 1);
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		close(fd);
		return false;
	}
	client_sock = fd;
	return true;
}

static bool
client_send_locked(const struct bt_hid_wire_msg *msg)
{
	if (!client_ensure_connected_locked()) {
		return false;
	}
	if (!write_full(client_sock, msg, sizeof(*msg))) {
		client_disconnect_locked();
		return false;
	}
	return true;
}

static void
client_register_locked(struct client_device *d)
{
	struct bt_hid_wire_msg msg;

	memset(&msg, 0, sizeof(msg));
	msg.type = BT_HID_WIRE_REGISTER;
	msg.device_id = d->device_id;
	msg.caps = d->parsed.caps;
	msg.vendor_id = d->vendor_id;
	msg.product_id = d->product_id;
	msg.country_code = d->country_code;
	strncpy(msg.product, d->product, sizeof(msg.product) - 1);
	strncpy(msg.transport, d->transport, sizeof(msg.transport) - 1);
	if (client_send_locked(&msg)) {
		d->registered = true;
	}
}

static struct client_device *
client_find_locked(IOHIDUserDeviceRef device)
{
	if (device == NULL) {
		return NULL;
	}
	for (size_t i = 0; i < MAX_CLIENT_DEVICES; i++) {
		if (client_devices[i].active && client_devices[i].handle == device) {
			return &client_devices[i];
		}
	}
	return NULL;
}

static uint32_t
dict_get_u32(CFDictionaryRef dict, CFStringRef key)
{
	CFTypeRef v = dict != NULL ? CFDictionaryGetValue(dict, key) : NULL;
	int64_t num = 0;

	if (v != NULL && CFGetTypeID(v) == CFNumberGetTypeID() && CFNumberGetValue((CFNumberRef)v, kCFNumberSInt64Type, &num)) {
		return (uint32_t)num;
	}
	return 0;
}

static void
dict_get_cstr(CFDictionaryRef dict, CFStringRef key, char *out, size_t out_len)
{
	CFTypeRef v = dict != NULL ? CFDictionaryGetValue(dict, key) : NULL;

	if (out_len == 0) {
		return;
	}
	out[0] = '\0';
	if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID()) {
		CFStringGetCString((CFStringRef)v, out, (CFIndex)out_len, kCFStringEncodingUTF8);
	}
}

static IOHIDUserDeviceRef
client_create_virtual(CFAllocatorRef allocator, CFDictionaryRef properties)
{
	struct bt_hid_parsed parsed;
	bool ok = false;

	memset(&parsed, 0, sizeof(parsed));
	CFTypeRef desc_val = properties != NULL ? CFDictionaryGetValue(properties, CFSTR("ReportDescriptor")) : NULL;
	if (desc_val != NULL && CFGetTypeID(desc_val) == CFDataGetTypeID()) {
		const uint8_t *bytes = CFDataGetBytePtr((CFDataRef)desc_val);
		CFIndex length = CFDataGetLength((CFDataRef)desc_val);
		if (bytes != NULL && length > 0) {
			ok = bt_hid_parse_descriptor(&parsed, bytes, (size_t)length);
		}
	}
	uint32_t prim_page = dict_get_u32(properties, CFSTR("PrimaryUsagePage"));
	uint32_t prim_usage = dict_get_u32(properties, CFSTR("PrimaryUsage"));
	if (!ok) {
		if (prim_page == BT_HID_PAGE_GENERIC_DESKTOP &&
		    (prim_usage == BT_HID_USAGE_GD_MOUSE || prim_usage == BT_HID_USAGE_GD_POINTER)) {
			bt_hid_init_boot_mouse(&parsed);
		} else {
			bt_hid_init_boot_keyboard(&parsed);
		}
	}
	if (parsed.caps == 0) {
		if (prim_page == BT_HID_PAGE_GENERIC_DESKTOP &&
		    (prim_usage == BT_HID_USAGE_GD_MOUSE || prim_usage == BT_HID_USAGE_GD_POINTER)) {
			parsed.caps = BT_HID_CAP_MOUSE;
		} else {
			parsed.caps = BT_HID_CAP_KEYBOARD;
		}
	}

	CFMutableDataRef token = CFDataCreateMutable(allocator, (CFIndex)sizeof(bt_hid_token_magic));
	if (token == NULL) {
		return NULL;
	}
	CFDataAppendBytes(token, bt_hid_token_magic, (CFIndex)sizeof(bt_hid_token_magic));

	pthread_mutex_lock(&client_lock);
	struct client_device *slot = NULL;
	for (size_t i = 0; i < MAX_CLIENT_DEVICES; i++) {
		if (!client_devices[i].active) {
			slot = &client_devices[i];
			break;
		}
	}
	if (slot == NULL) {
		pthread_mutex_unlock(&client_lock);
		CFRelease(token);
		return NULL;
	}
	memset(slot, 0, sizeof(*slot));
	slot->active = true;
	slot->handle = (IOHIDUserDeviceRef)token;
	slot->device_id = next_device_id++;
	slot->vendor_id = dict_get_u32(properties, CFSTR("VendorID"));
	slot->product_id = dict_get_u32(properties, CFSTR("ProductID"));
	slot->country_code = dict_get_u32(properties, CFSTR("CountryCode"));
	dict_get_cstr(properties, CFSTR("Product"), slot->product, sizeof(slot->product));
	dict_get_cstr(properties, CFSTR("Transport"), slot->transport, sizeof(slot->transport));
	if (slot->transport[0] == '\0') {
		strncpy(slot->transport, "Bluetooth", sizeof(slot->transport) - 1);
	}
	slot->properties = properties != NULL ?
	    CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, properties) :
	    CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	slot->parsed = parsed;
	bt_hid_state_init(&slot->state);
	client_register_locked(slot);
	fprintf(stderr, "bt-hid: %s created virtual IOHIDUserDevice id=%u caps=%#x fields=%zu product=\"%s\"\n",
	    getprogname(), slot->device_id, slot->parsed.caps, slot->parsed.field_count, slot->product);
	pthread_mutex_unlock(&client_lock);

	return (IOHIDUserDeviceRef)token;
}

static void
client_remove_device(IOHIDUserDeviceRef device)
{
	dispatch_queue_t old_queue = NULL;

	pthread_mutex_lock(&client_lock);
	struct client_device *d = client_find_locked(device);
	if (d != NULL) {
		if (d->registered) {
			struct bt_hid_wire_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg.type = BT_HID_WIRE_UNREGISTER;
			msg.device_id = d->device_id;
			client_send_locked(&msg);
		}
		if (d->properties != NULL) {
			CFRelease(d->properties);
			d->properties = NULL;
		}
		old_queue = d->queue;
		d->queue = NULL;
		d->active = false;
		d->handle = NULL;
	}
	pthread_mutex_unlock(&client_lock);
	if (old_queue != NULL) {
		dispatch_release(old_queue);
	}
}

static void
client_set_queue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
	dispatch_queue_t old = NULL;

	pthread_mutex_lock(&client_lock);
	struct client_device *d = client_find_locked(device);
	if (d != NULL) {
		old = d->queue;
		if (queue != NULL) {
			dispatch_retain(queue);
		}
		d->queue = queue;
	}
	pthread_mutex_unlock(&client_lock);
	if (old != NULL) {
		dispatch_release(old);
	}
}

struct async_report_ctx {
	IOHIDUserDeviceHandleReportAsyncCallback callback;
	void *refcon;
	IOReturn result;
};

static void
async_report_invoke(void *arg)
{
	struct async_report_ctx *ctx = (struct async_report_ctx *)arg;
	IOHIDUserDeviceHandleReportAsyncCallback cb = ctx->callback;
	void *refcon = ctx->refcon;
	IOReturn r = ctx->result;

	free(ctx);
	cb(refcon, r);
}

static dispatch_queue_t
client_copy_queue(IOHIDUserDeviceRef device)
{
	dispatch_queue_t q = NULL;

	pthread_mutex_lock(&client_lock);
	struct client_device *d = client_find_locked(device);
	if (d != NULL && d->queue != NULL) {
		q = d->queue;
		dispatch_retain(q);
	}
	pthread_mutex_unlock(&client_lock);
	return q;
}

static void
client_dispatch_async_cb(IOHIDUserDeviceRef device, IOHIDUserDeviceHandleReportAsyncCallback callback,
    void *refcon, IOReturn result)
{
	if (callback == NULL) {
		return;
	}
	dispatch_queue_t saved = client_copy_queue(device);
	dispatch_queue_t q = saved != NULL ? saved : dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
	struct async_report_ctx *ctx = malloc(sizeof(*ctx));
	if (ctx != NULL) {
		ctx->callback = callback;
		ctx->refcon = refcon;
		ctx->result = result;
		dispatch_async_f(q, ctx, async_report_invoke);
	} else {
		callback(refcon, result);
	}
	if (saved != NULL) {
		dispatch_release(saved);
	}
}

static IOReturn
client_process_report(IOHIDUserDeviceRef device, uint64_t timestamp, const uint8_t *report, CFIndex reportLength)
{
	struct bt_hid_event events[32];
	size_t count = 0;

	pthread_mutex_lock(&client_lock);
	struct client_device *d = client_find_locked(device);
	if (d == NULL) {
		pthread_mutex_unlock(&client_lock);
		return kIOReturnNotOpen;
	}
	if (!d->registered) {
		client_register_locked(d);
	}
	if (report != NULL && reportLength > 0) {
		count = bt_hid_decode_report(&d->parsed, &d->state, report, (size_t)reportLength,
		    events, sizeof(events) / sizeof(events[0]));
		for (size_t i = 0; i < count; i++) {
			struct bt_hid_wire_msg msg;
			memset(&msg, 0, sizeof(msg));
			msg.type = BT_HID_WIRE_EVENT;
			msg.device_id = d->device_id;
			msg.timestamp = timestamp;
			msg.event = events[i];
			if (!client_send_locked(&msg)) {
				break;
			}
		}
	}
	pthread_mutex_unlock(&client_lock);
	return kIOReturnSuccess;
}

static IOHIDUserDeviceRef
hook_create_with_options(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options)
{
	IOHIDUserDeviceRef dev = IOHIDUserDeviceCreateWithOptions(allocator, properties, options);

	return dev != NULL ? dev : client_create_virtual(allocator, properties);
}

static IOHIDUserDeviceRef
hook_create(CFAllocatorRef allocator, CFDictionaryRef properties)
{
	IOHIDUserDeviceRef dev = IOHIDUserDeviceCreate(allocator, properties);

	return dev != NULL ? dev : client_create_virtual(allocator, properties);
}

static IOHIDUserDeviceRef
hook_create_with_properties(CFAllocatorRef allocator, CFDictionaryRef properties, IOOptionBits options)
{
	IOHIDUserDeviceRef dev = IOHIDUserDeviceCreateWithProperties(allocator, properties, options);

	return dev != NULL ? dev : client_create_virtual(allocator, properties);
}

static void
hook_schedule_queue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
	if (is_virtual_token(device)) {
		client_set_queue(device, queue);
		return;
	}
	IOHIDUserDeviceScheduleWithDispatchQueue(device, queue);
}

static void
hook_unschedule_queue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
	if (is_virtual_token(device)) {
		client_remove_device(device);
		return;
	}
	IOHIDUserDeviceUnscheduleFromDispatchQueue(device, queue);
}

static void
hook_set_queue(IOHIDUserDeviceRef device, dispatch_queue_t queue)
{
	if (is_virtual_token(device)) {
		client_set_queue(device, queue);
		return;
	}
	IOHIDUserDeviceSetDispatchQueue(device, queue);
}

static void
hook_activate(IOHIDUserDeviceRef device)
{
	if (is_virtual_token(device)) {
		return;
	}
	IOHIDUserDeviceActivate(device);
}

static void
hook_cancel(IOHIDUserDeviceRef device)
{
	if (is_virtual_token(device)) {
		client_remove_device(device);
		return;
	}
	IOHIDUserDeviceCancel(device);
}

static void
hook_reg_get_report(IOHIDUserDeviceRef device, IOHIDUserDeviceReportWithReturnLengthCallback callback, void *refcon)
{
	if (is_virtual_token(device)) {
		return;
	}
	IOHIDUserDeviceRegisterGetReportWithReturnLengthCallback(device, callback, refcon);
}

static void
hook_reg_set_report(IOHIDUserDeviceRef device, IOHIDUserDeviceReportCallback callback, void *refcon)
{
	if (is_virtual_token(device)) {
		return;
	}
	IOHIDUserDeviceRegisterSetReportCallback(device, callback, refcon);
}

static IOReturn
hook_handle_report(IOHIDUserDeviceRef device, const uint8_t *report, CFIndex reportLength)
{
	if (is_virtual_token(device)) {
		return client_process_report(device, mach_absolute_time(), report, reportLength);
	}
	return IOHIDUserDeviceHandleReport(device, report, reportLength);
}

static IOReturn
hook_handle_report_ts(IOHIDUserDeviceRef device, uint64_t timestamp, const uint8_t *report, CFIndex reportLength)
{
	if (is_virtual_token(device)) {
		return client_process_report(device, timestamp, report, reportLength);
	}
	return IOHIDUserDeviceHandleReportWithTimeStamp(device, timestamp, report, reportLength);
}

static IOReturn
hook_handle_report_async(IOHIDUserDeviceRef device, const uint8_t *report, CFIndex reportLength,
    IOHIDUserDeviceHandleReportAsyncCallback callback, void *refcon)
{
	if (is_virtual_token(device)) {
		IOReturn r = client_process_report(device, mach_absolute_time(), report, reportLength);
		client_dispatch_async_cb(device, callback, refcon, r);
		return r;
	}
	return IOHIDUserDeviceHandleReportAsync(device, report, reportLength, callback, refcon);
}

static IOReturn
hook_handle_report_async_ts(IOHIDUserDeviceRef device, uint64_t timestamp, const uint8_t *report, CFIndex reportLength,
    IOHIDUserDeviceHandleReportAsyncCallback callback, void *refcon)
{
	if (is_virtual_token(device)) {
		IOReturn r = client_process_report(device, timestamp, report, reportLength);
		client_dispatch_async_cb(device, callback, refcon, r);
		return r;
	}
	return IOHIDUserDeviceHandleReportAsyncWithTimeStamp(device, timestamp, report, reportLength, callback, refcon);
}

static io_service_t
hook_copy_service(IOHIDUserDeviceRef device)
{
	if (is_virtual_token(device)) {
		return IO_OBJECT_NULL;
	}
	return IOHIDUserDeviceCopyService(device);
}

static CFTypeRef
hook_copy_property(IOHIDUserDeviceRef device, CFStringRef key)
{
	if (is_virtual_token(device)) {
		CFTypeRef val = NULL;
		pthread_mutex_lock(&client_lock);
		struct client_device *d = client_find_locked(device);
		if (d != NULL && d->properties != NULL && key != NULL) {
			val = CFDictionaryGetValue(d->properties, key);
			if (val != NULL) {
				CFRetain(val);
			}
		}
		pthread_mutex_unlock(&client_lock);
		return val;
	}
	return IOHIDUserDeviceCopyProperty(device, key);
}

static Boolean
hook_set_property(IOHIDUserDeviceRef device, CFStringRef key, CFTypeRef property)
{
	if (is_virtual_token(device)) {
		Boolean ok = false;
		pthread_mutex_lock(&client_lock);
		struct client_device *d = client_find_locked(device);
		if (d != NULL) {
			if (d->properties != NULL && key != NULL && property != NULL) {
				CFDictionarySetValue(d->properties, key, property);
			}
			ok = true;
		}
		pthread_mutex_unlock(&client_lock);
		return ok;
	}
	return IOHIDUserDeviceSetProperty(device, key, property);
}

__attribute__((used, section("__DATA,__interpose")))
static const struct {
	const void *replacement;
	const void *original;
} bt_hid_interposers[] = {
	{ (const void *)hook_create_with_options, (const void *)IOHIDUserDeviceCreateWithOptions },
	{ (const void *)hook_create, (const void *)IOHIDUserDeviceCreate },
	{ (const void *)hook_create_with_properties, (const void *)IOHIDUserDeviceCreateWithProperties },
	{ (const void *)hook_schedule_queue, (const void *)IOHIDUserDeviceScheduleWithDispatchQueue },
	{ (const void *)hook_unschedule_queue, (const void *)IOHIDUserDeviceUnscheduleFromDispatchQueue },
	{ (const void *)hook_set_queue, (const void *)IOHIDUserDeviceSetDispatchQueue },
	{ (const void *)hook_activate, (const void *)IOHIDUserDeviceActivate },
	{ (const void *)hook_cancel, (const void *)IOHIDUserDeviceCancel },
	{ (const void *)hook_reg_get_report, (const void *)IOHIDUserDeviceRegisterGetReportWithReturnLengthCallback },
	{ (const void *)hook_reg_set_report, (const void *)IOHIDUserDeviceRegisterSetReportCallback },
	{ (const void *)hook_handle_report, (const void *)IOHIDUserDeviceHandleReport },
	{ (const void *)hook_handle_report_ts, (const void *)IOHIDUserDeviceHandleReportWithTimeStamp },
	{ (const void *)hook_handle_report_async, (const void *)IOHIDUserDeviceHandleReportAsync },
	{ (const void *)hook_handle_report_async_ts, (const void *)IOHIDUserDeviceHandleReportAsyncWithTimeStamp },
	{ (const void *)hook_copy_service, (const void *)IOHIDUserDeviceCopyService },
	{ (const void *)hook_copy_property, (const void *)IOHIDUserDeviceCopyProperty },
	{ (const void *)hook_set_property, (const void *)IOHIDUserDeviceSetProperty },
};

__attribute__((constructor))
static void
bt_hid_init(void)
{
	const char *prog = getprogname();

	if (prog != NULL && strcmp(prog, "backboardd") == 0) {
		pthread_t tid;
		pthread_attr_t attr;

		pthread_attr_init(&attr);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		pthread_create(&tid, &attr, bthid_server_thread, NULL);
		pthread_attr_destroy(&attr);
	}
}
