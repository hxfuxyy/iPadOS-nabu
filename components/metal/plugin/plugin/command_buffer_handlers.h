#ifndef HAKIOS_COMMAND_BUFFER_HANDLERS_H
#define HAKIOS_COMMAND_BUFFER_HANDLERS_H

#include <Block.h>
#include <CoreFoundation/CFArray.h>

static inline void
hm_release_command_buffer_handler(CFAllocatorRef allocator, const void *handler)
{
	(void)allocator;
	_Block_release(handler);
}

static inline void
hm_append_command_buffer_handler(CFMutableArrayRef *handlers, const void *handler)
{
	static const CFArrayCallBacks callbacks = {
		.release = hm_release_command_buffer_handler,
	};
	if (*handlers == NULL) {
		*handlers = CFArrayCreateMutable(NULL, 0, &callbacks);
	}
	if (*handlers != NULL) {
		const void *owned = _Block_copy(handler);
		if (owned != NULL) {
			CFArrayAppendValue(*handlers, owned);
		}
	}
}

#endif
