#ifndef HAKIOS_FWPART_H
#define HAKIOS_FWPART_H

#include <sys/types.h>

#define HAKIOS_FWPART_IMAGE "/modem-part/image"

/* Return the next usable modem slot after a previous result (NULL on the first call).
 * Keep the resulting GPT name for the entire split image.
 */
const char *hakios_fwpart_find(const char *name, const char *also, const char *after);
/* Read a path relative to /image. The caller gives a successful result back with kfree_data. */
const uint8_t *hakios_fwpart_read(const char *partition, const char *name, uint64_t limit, uint64_t *size);

#endif
