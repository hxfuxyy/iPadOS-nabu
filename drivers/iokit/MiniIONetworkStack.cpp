/*
 * MiniIONetworkStack: a stand-in for IONetworkStack, for configd's interface namer. Interfaces here
 * are born with their BSD names, so nothing is ever named, but the namer must open this service
 * before it reports the registry quiet (Plugin:InterfaceNamer "*QUIET*"). Otherwise it waits five
 * minutes ("*TIMEOUT*"), and SCNetworkInterfaceCopyAll(), wifid and SpringBoard wait with it.
 *
 * So: the service, a user client that can be opened, and a refusal of the naming request.
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <sys/systm.h>
#include <sys/proc.h>

#include "MiniDrivers.h"

class IONetworkStack : public IOService
{
	OSDeclareDefaultStructors(IONetworkStack);

public:
	virtual bool start(IOService * provider) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IONetworkStack, IOService);

bool
IONetworkStack::start(IOService * provider)
{
	if (!IOService::start(provider)) {
		return false;
	}
	setProperty(kIOUserClientClassKey, "IONetworkStackUserClient");
	setName("IONetworkStack");
	registerService();
	return true;
}

class IONetworkStackUserClient : public IOUserClient
{
	OSDeclareDefaultStructors(IONetworkStackUserClient);

public:
	virtual bool start(IOService * provider) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	virtual IOReturn setProperties(OSObject * properties) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IONetworkStackUserClient, IOUserClient);

bool
IONetworkStackUserClient::start(IOService * provider)
{
	char who[32] = "?";

	if (!IOUserClient::start(provider)) {
		return false;
	}

	proc_selfname(who, sizeof(who));
	IOLog("MiniIONetworkStack: opened by %s; the registry's busy state is %u\n", who,
	    (unsigned) IOService::getServiceRoot()->getBusyState());
	return true;
}

IOReturn
IONetworkStackUserClient::clientClose(void)
{
	if (!isInactive()) {
		terminate();
	}
	return kIOReturnSuccess;
}

/* "Name this interface" (a dictionary: IONetworkStackUserCommand, IOPathMatch, IOInterfaceUnit). */
IOReturn
IONetworkStackUserClient::setProperties(OSObject * properties)
{
	static unsigned said;

	if (said++ < 4) {
		IOLog("MiniIONetworkStack: asked to name an interface: there are none of that kind\n");
	}
	return kIOReturnUnsupported;
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

void
MiniIONetworkStackStart(void)
{
	IOService * resources = IOService::getResourceService();
	IONetworkStack * stack = OSTypeAlloc(IONetworkStack);

	if (resources == NULL || stack == NULL || !stack->init() || !stack->attach(resources)) {
		OSSafeReleaseNULL(stack);
		IOLog("MiniIONetworkStack: cannot create the service\n");
		return;
	}
	if (!stack->start(resources)) {
		stack->detach(resources);
	}
	stack->release();
}
