#include "../fakekernel.h"
#include <errno.h>
#define vfs_switch_root(incoming, outgoing, flags) ENOTSUP
