#include "../fakekernel.h"
#include <errno.h>
#define kauth_cred_get() NULL
#define suser(cred, flags) EPERM
