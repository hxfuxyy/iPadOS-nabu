#include "../fakekernel.h"
#define current_proc() proc_find(proc_selfpid())
#define proc_getpid(proc) proc_selfpid()
