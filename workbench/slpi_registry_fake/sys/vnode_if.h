#ifndef SLPI_TEST_VNODE_IF_H
#define SLPI_TEST_VNODE_IF_H

#include <sys/vnode.h>

struct direntry {
	uint64_t d_ino, d_seekoff;
	uint16_t d_reclen, d_namlen;
	uint8_t d_type;
	char d_name[1024];
};

int VNOP_READDIR(vnode_t, struct uio *, int, int *, int *, vfs_context_t);

#endif
