/*
 * bluetoothd and BlueTool match "bluetooth" by IOService name and read its
 * properties in the IODeviceTree plane. Put the same entry in both planes.
 * Encoding 3 selects H4BC, backed by the UART kernel control and Skywalk pipe.
 *
 * Based on the HakiOS MediaTek port and frxncyyy/ios-denniz, piece 0722,
 * under the Apple Public Source License 2.0.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOKitKeysPrivate.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSData.h>
#include <sys/errno.h>

extern "C" int board_bt_prepare(const uint8_t address[6], uint32_t baud, uint32_t chip_id, bool firmware_loaded);
extern "C" void board_bt_publish(void);
extern "C" void board_bt_unpublish(void);
extern "C" void loader_log_line(const char *line);

class BoardBluetooth : public IOService
{
	OSDeclareDefaultStructors(BoardBluetooth);
};

OSDefineMetaClassAndStructors(BoardBluetooth, IOService);

static BoardBluetooth *bluetooth;
static IORegistryEntry *uart;
static const char bluetooth_name[] = "bluetooth";
static const char address_key[] = "local-mac-address";
static const char ready_key[] = "hakios-bt-ready";

static bool
set_data(IORegistryEntry *entry, const char *key, const void *bytes, unsigned size)
{
	OSData *data = OSData::withBytes(bytes, size);
	bool ok = data != NULL && entry->setProperty(key, data);

	OSSafeReleaseNULL(data);
	return ok;
}

int
board_bt_prepare(const uint8_t address[6], uint32_t baud, uint32_t chip_id, bool firmware_loaded)
{
	static const uint32_t encoding = 3;
	IOService *platform = IOService::getPlatform();
	IORegistryEntry *arm_io = IORegistryEntry::fromPath("/arm-io", gIODTPlane);
	BoardBluetooth *service = OSTypeAlloc(BoardBluetooth);
	IORegistryEntry *parent = OSTypeAlloc(IORegistryEntry);
	int error = ENOMEM;

	if (platform == NULL || arm_io == NULL ||
	    (address[0] & 1) || !(address[0] | address[1] | address[2] | address[3] | address[4] | address[5])) {
		error = ENXIO;
	} else if (service != NULL && parent != NULL && service->init() && parent->init() &&
	    set_data(service, "name", bluetooth_name, sizeof(bluetooth_name)) &&
	    set_data(service, "device_type", bluetooth_name, sizeof(bluetooth_name)) &&
	    set_data(service, address_key, address, 6) &&
	    service->setProperty(ready_key, false) &&
	    service->setProperty("hakios-bt-firmware-loaded", firmware_loaded) &&
	    set_data(service, "transport-encoding", &encoding, sizeof(encoding)) &&
	    set_data(service, "transport-speed", &baud, sizeof(baud)) &&
	    (chip_id == 0 || set_data(service, "chip-id", &chip_id, sizeof(chip_id)))) {
		parent->setName("uart-bluetooth", gIODTPlane);
		service->setName(bluetooth_name);
		service->setName(bluetooth_name, gIOServicePlane);
		service->setName(bluetooth_name, gIODTPlane);
		/* Matching uses the global name. All planes on this object share one property table. */
		if (strcmp(service->getName(), bluetooth_name) == 0 &&
		    strcmp(service->getName(gIODTPlane), bluetooth_name) == 0 &&
		    parent->attachToParent(arm_io, gIODTPlane) && service->attachToParent(parent, gIODTPlane) &&
		    service->attach(platform) && service->start(platform)) {
			bluetooth = service;
			uart = parent;
			arm_io->release();
			return 0;
		}
		if (service->getProvider() == platform) {
			service->detach(platform);
		}
		service->detachFromParent(parent, gIODTPlane);
		parent->detachFromParent(arm_io, gIODTPlane);
		error = ENXIO;
	}
	OSSafeReleaseNULL(arm_io);
	OSSafeReleaseNULL(service);
	OSSafeReleaseNULL(parent);
	return error;
}

void
board_bt_publish(void)
{
	bluetooth->registerService(kIOServiceSynchronous);
	const IOOptionBits state = bluetooth->getState();
	const bool ready = (state & (kIOServiceRegisteredState | kIOServiceInactiveState)) == kIOServiceRegisteredState &&
	    bluetooth->setProperty(ready_key, true);
	OSDictionary *match = IOService::nameMatching(bluetooth_name);
	/* Mirror the visibility filter applied by the userspace matching RPC. */
	IOService *found = match != NULL && match->setObject(kIOServiceNotificationUserKey, kOSBooleanTrue)
	    ? IOService::copyMatchingService(match) : NULL;
	OSObject *value = found != NULL
	    ? found->copyProperty(address_key, gIODTPlane, kIORegistryIterateRecursively) : NULL;
	OSData *mac = OSDynamicCast(OSData, value);
	char line[256];

	snprintf(line, sizeof(line),
	    "bt-darwin: registry name=%s dt-name=%s id=%#llx state=%#x ready=%u user-visible match=%s id=%#llx MAC OSData length=%d\n",
	    bluetooth->getName(), bluetooth->getName(gIODTPlane), (unsigned long long)bluetooth->getRegistryEntryID(),
	    state, (unsigned)ready, found != NULL ? found->getMetaClass()->getClassName() : "missing",
	    found != NULL ? (unsigned long long)found->getRegistryEntryID() : 0ULL, mac != NULL ? (int)mac->getLength() : -1);
	loader_log_line(line);
	IOLog("%s", line);
	OSSafeReleaseNULL(value);
	OSSafeReleaseNULL(found);
	OSSafeReleaseNULL(match);
}

void
board_bt_unpublish(void)
{
	if (bluetooth != NULL) {
		bluetooth->setProperty(ready_key, false);
		bluetooth->terminate(kIOServiceSynchronous);
		bluetooth->detachFromParent(uart, gIODTPlane);
		uart->detachAll(gIODTPlane);
		OSSafeReleaseNULL(bluetooth);
		OSSafeReleaseNULL(uart);
	}
}
