/*
 * MiniIOSurface: a stand-in for Apple's closed IOSurface.kext, enough of it for the Darwin
 * window server and its clients to share pixel buffers on a machine without Apple hardware.
 *
 * The protocol (user client selectors, traps and the layout of the structures the kernel
 * hands to IOSurface.framework) was worked out from the user-space side of Darwin 16.5.
 */
#ifndef _IOKIT_MINIIOSURFACE_H
#define _IOKIT_MINIIOSURFACE_H

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOBufferMemoryDescriptor.h>

#include "MiniDrivers.h"

#define MINISURF_MAX_PLANES     4
#define MINISURF_RESULT_MAX     0xa68

/* One plane, as IOSurface.framework reads it (0x80 bytes). */
struct minisurf_plane {
	uint32_t width;
	uint32_t height;
	uint32_t reserved08;
	uint32_t offset;
	uint32_t bytesPerRow;
	uint32_t size;
	uint16_t bytesPerElement;
	uint8_t  elementWidth;
	uint8_t  elementHeight;
	uint8_t  componentCount;
	uint8_t  addressFormat;
	uint8_t  reserved1e[2];
	uint8_t  componentBitDepth[4];
	uint8_t  componentBitOffset[4];
	uint8_t  componentName[4];
	uint8_t  componentType[4];
	uint8_t  componentRange[4];
	uint8_t  reserved34[0x20];
	uint8_t  compression;
	uint8_t  reserved55[0x1b];
	uint32_t extendedPixels[4];
};

/* What "create" and the lookups return: this header, then the planes (at least one). */
struct minisurf_result {
	uint64_t base;
	uint64_t shared;
	uint64_t aux;
	uint32_t sid;
	uint32_t allocSize;
	uint32_t width;
	uint32_t height;
	uint32_t bytesPerRow;
	uint32_t offset;
	uint32_t pixelFormat;
	uint32_t reserved34;
	uint32_t planeCount;
	uint32_t reserved3c;
	uint16_t bytesPerElement;
	uint8_t  elementWidth;
	uint8_t  elementHeight;
	uint32_t cacheMode;
	uint32_t lockSeed;
	uint8_t  subsampling;
	uint8_t  prohibitUseCount;
	uint16_t reserved4e;
	uint32_t parentID;
	uint32_t sliceCount;
	uint64_t traceID;
	uint64_t protectionOptions;
};

/* State that every client reads straight from memory shared with the kernel. */
struct minisurf_shared {
	uint64_t registryID;
	uint16_t accelID;
	uint16_t accelSubID;
	uint32_t seed;
	uint32_t reserved10;
	uint8_t  tiled;
	uint8_t  reserved15[3];
	uint64_t useCount;
	uint32_t valuesSeed;
	uint32_t ycbcrMatrix;
	uint32_t valuesSize;
	uint8_t  pixelSizeCasting;
	uint8_t  displayable;
	uint8_t  sysMemOnly;
	uint8_t  reserved2f;
	uint8_t  attachments[0x70];
};

struct minisurf_aux {
	uint64_t timestamps[4];
	uint64_t detachModeCode;
};

#define MINISURF_AUX_OFFSET     0x400

class MiniIOSurface : public OSObject
{
	OSDeclareDefaultStructors(MiniIOSurface);

public:
	uint32_t                        sid;
	uint32_t                        holders;
	IOBufferMemoryDescriptor *      memory;
	uint8_t *                       kbase;
	/*
	 * ... unless the surface was made around memory its maker has already (IOSurfaceAddress):
	 * then the pixels are that memory, held in place and seen from the kernel as well, and
	 * `memory` is the page of shared state alone.
	 */
	IOMemoryDescriptor *            client;
	IOMemoryMap *                   clientMap;
	task_t                          clientTask;
	mach_vm_address_t               clientAddress;
	uint8_t *                       kpixels;
	/*
	 * ... and for a surface made around its maker's memory, a copy of the pixels as they were when it was made (or
	 * last written under a lock: snapshotSeed), which is what the GPU draws from (BoardGPU.cpp). Its maker may draw
	 * the next picture into the same memory as soon as the surface is handed over -- iconservicesagent does, and the
	 * icons on the home screen showed the labels of other icons -- and what was handed over is what was there then.
	 */
	IOBufferMemoryDescriptor *      snapshot;
	uint32_t                        snapshotSeed;
	uint32_t                        drawnSeed;
	uint32_t                        drawn;
	/*
	 * The display's driver is copying the pixels to the panel (MiniIOMobileFramebuffer show()): a submission that has the
	 * GPU draw into them waits until it is done (BoardGPU.cpp submit). The window server draws its next frame into the
	 * page of its display it swapped two frames before; while it waited for the GPU between frames that page's copy was
	 * long over, and once it drew a frame while the GPU had the one before, the GPU wrote the page under the copy -- rows
	 * of two frames in one picture.
	 */
	volatile uint32_t               shownReading;
	volatile uint32_t               scanoutReading;
	bool                            flipPoolBacked;
	struct minisurf_result          info;
	struct minisurf_plane           planes[MINISURF_MAX_PLANES];
	OSDictionary *                  values;
	uint32_t                        useCount[2];
	uint32_t                        purgeable;
	bool                            traced;

	virtual bool
	init(void) APPLE_KEXT_OVERRIDE
	{
		return OSObject::init();
	}
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	struct minisurf_shared *
	shared(void) const
	{
		return (struct minisurf_shared *) kbase;
	}
	struct minisurf_aux *
	aux(void) const
	{
		return (struct minisurf_aux *) (kbase + MINISURF_AUX_OFFSET);
	}
	/* The first byte of the pixels (the "base address" clients see). */
	uint8_t *
	pixels(void) const
	{
		return kpixels + info.offset;
	}
	void updateValuesState(void);
};

/*
 * For other parts of the kernel (the framebuffer).
 * A surface found or made here is held until MiniIOSurfaceDrop().
 */
MiniIOSurface * MiniIOSurfaceCopy(uint32_t sid);
/*
 * What making and freeing surfaces has cost since this was last asked: how many, microseconds
 * each; how many got memory that was kept from one before.
 */
void            MiniIOSurfaceCost(uint32_t * made, uint64_t * making, uint32_t * freed, uint64_t * freeing, uint32_t * again);
/* Clear the memory that is kept of surfaces that are gone, for the next ones: when the caller has a moment. */
void            MiniIOSurfaceClearKept(void);
/* Wait, for so many milliseconds at most, until the GPU is done with a surface's pixels (BoardGPU.cpp). */
bool            MiniIOSurfaceDrawn(MiniIOSurface * surface, uint64_t milliseconds);
MiniIOSurface * MiniIOSurfaceCreateSimple(uint32_t width, uint32_t height, uint32_t pixelFormat);
void            MiniIOSurfaceDrop(MiniIOSurface * surface);
/* A Mach send right for the surface in the task (what IOSurfaceCreateMachPort gives); 0 on failure. */
mach_port_name_t MiniIOSurfaceMakeSendRight(task_t task, MiniIOSurface * surface);

#endif
