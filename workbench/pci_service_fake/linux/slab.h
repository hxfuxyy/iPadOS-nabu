#include <stdlib.h>
#define GFP_KERNEL 0
#define kzalloc(size, flags) calloc(1, (size))
#define kfree(ptr) free(ptr)
