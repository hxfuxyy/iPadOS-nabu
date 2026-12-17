#include "../fakekernel.h"
#define SYSCTL_IN(req, p, l) (memcpy((p), (req)->newptr, (l)), 0)
