#ifndef SLPI_TEST_VNODE_H
#define SLPI_TEST_VNODE_H

#include "fakekernel.h"

#define VNODE_LOOKUP_NOFOLLOW_ANY 8
#define VNODE_READDIR_EXTENDED 1

typedef struct test_vnode *vnode_t;
typedef void *vfs_context_t;
typedef uintptr_t user_addr_t;

struct vnode_attr {
	uint64_t va_data_size, va_total_size, va_fileid;
	uint32_t va_mode, va_nlink;
	struct timespec va_access_time, va_modify_time, va_change_time;
};

#define VATTR_INIT(attr) memset(attr, 0, sizeof(*(attr)))
#define VATTR_WANTED(attr, field) ((void)(attr))
#define VATTR_IS_SUPPORTED(attr, field) ((void)(attr), true)

vfs_context_t vfs_context_kernel(void);
void *vfs_context_ucred(vfs_context_t);
void *vfs_context_proc(vfs_context_t);
int vnode_lookup(const char *, int, vnode_t *, vfs_context_t);
bool vnode_isreg(vnode_t);
bool vnode_isdir(vnode_t);
int vnode_getattr(vnode_t, struct vnode_attr *, vfs_context_t);
int vnode_ref(vnode_t);
int vnode_getwithref(vnode_t);
void vnode_rele(vnode_t);
void vnode_put(vnode_t);
int vn_rdwr(int, vnode_t, caddr_t, int, off_t, int, int, void *, int *, void *);

#define UIO_READ 0
#define UIO_SYSSPACE 1
typedef struct uio *uio_t;
uio_t uio_create(int, off_t, int, int);
int uio_addiov(uio_t, user_addr_t, size_t);
void uio_free(uio_t);
#endif
