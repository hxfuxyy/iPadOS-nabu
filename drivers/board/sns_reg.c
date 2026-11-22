/* apps_std services for the SLPI sensors protection domain. */
#include <kern/kalloc.h>
#include <libkern/libkern.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/stat.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>

#include "fastrpc_wire.h"
#include "log.h"
#include "sns_reg_path.h"

#define APPS_STD_HANDLE 0x100u
#define AEE_BAD_PARAMETER 14
#define AEE_UNSUPPORTED 20
#define AEE_NO_MODULE 0x3e
#define SNS_DIR_BUFFER 4096

/* VNOP_READDIR with flags zero always returns the legacy XNU dirent. */
struct sns_dirent {
	uint32_t ino;
	uint16_t reclen;
	uint8_t type, namlen;
	char name[];
};

#define SNS_OVERLAY_ENTRIES 512
#define SNS_FILE_LIMIT (128u * 1024)
#define SNS_OVERLAY_LIMIT (4u * 1024 * 1024)

/* Only the SLPI worker uses these tables. A name with no node hides a staged
 * entry. Open streams keep their node alive across unlink and replacement. */
static struct sns_node {
	uint8_t *data;
	uint32_t size, capacity, ino, mode;
	unsigned refs;
} nodes[SNS_OVERLAY_ENTRIES];

static struct sns_name {
	char path[SNS_REG_PATH_MAX];
	struct sns_node *node;
	bool staged;
} names[SNS_OVERLAY_ENTRIES];

static struct sns_file {
	char path[SNS_REG_PATH_MAX];
	vnode_t vnode;
	struct sns_node *node;
	uint32_t token;
	bool directory, eof, dir_eof, isdir, readable, writable, append;
	unsigned dots;
	int error;
	uint64_t size;
	off_t offset;
	uint8_t *dir_buffer;
	size_t dir_at, dir_size;
	unsigned overlay_at;
} files[16];
static uint32_t next_token, next_ino;
static uint32_t overlay_bytes;
static struct sns_env {
	char key[SNS_REG_PATH_MAX], value[SNS_REG_PATH_MAX];
} environment[8];

static const char *
rpc_string(struct sns_reg_arg arg, uint32_t length)
{
	if (!length || length > arg.size || length > SNS_REG_PATH_MAX || arg.data[length - 1]) {
		return NULL;
	}
	for (uint32_t i = 0; i + 1 < length; i++) {
		if (arg.data[i] < ' ' || arg.data[i] >= 127) {
			return NULL;
		}
	}
	return (const char *)arg.data;
}

static void sns_close(struct sns_file *file);

/* Darwin 26 mounts the small image at /hakios. It can also be the root. */
static int
sns_staged(const char *path, vnode_t *vn)
{
	char full[SNS_REG_PATH_MAX + sizeof("/hakios/fw/sensors")];
	snprintf(full, sizeof(full), "/hakios/fw/sensors%s", path);
	int error = vnode_lookup(full, VNODE_LOOKUP_NOFOLLOW_ANY, vn, vfs_context_kernel());
	if (error == ENOENT || error == ENOTDIR) {
		error = vnode_lookup(full + sizeof("/hakios") - 1, VNODE_LOOKUP_NOFOLLOW_ANY,
		    vn, vfs_context_kernel());
	}
	if (!error && !vnode_isreg(*vn) && !vnode_isdir(*vn)) {
		vnode_put(*vn);
		return ENOENT;
	}
	return error;
}

static struct sns_name *
sns_name(const char *path, bool reserve)
{
	struct sns_name *free_slot = NULL;
	for (unsigned i = 0; i < SNS_OVERLAY_ENTRIES; i++) {
		if (!names[i].path[0]) {
			if (!free_slot) {
				free_slot = &names[i];
			}
		} else if (!strcmp(names[i].path, path)) {
			return &names[i];
		}
	}
	return reserve ? free_slot : NULL;
}

static int
sns_lookup(const char *path, vnode_t *vn, struct sns_node **node)
{
	*vn = NULL;
	*node = NULL;
	struct sns_name *name = sns_name(path, false);
	if (name) {
		*node = name->node;
		return *node ? 0 : ENOENT;
	}
	return sns_staged(path, vn);
}

static bool
sns_isdir(vnode_t vn, const struct sns_node *node)
{
	return node ? S_ISDIR(node->mode) : vnode_isdir(vn);
}

static bool
sns_mutable(const char *path)
{
	static const char root[] = "/mnt/vendor/persist/sensors/";
	return !strncmp(path, root, sizeof(root) - 1);
}

static int
sns_parent(const char *path)
{
	char parent[SNS_REG_PATH_MAX];
	memcpy(parent, path, strlen(path) + 1);
	*strrchr(parent, '/') = 0;
	vnode_t vn;
	struct sns_node *node;
	int error = sns_lookup(parent, &vn, &node);
	if (!error && !sns_isdir(vn, node)) {
		error = ENOTDIR;
	}
	if (vn) {
		vnode_put(vn);
	}
	return error;
}

static int
sns_attr(vnode_t vn, struct vnode_attr *attr)
{
	VATTR_INIT(attr);
	VATTR_WANTED(attr, va_data_size);
	VATTR_WANTED(attr, va_fileid);
	VATTR_WANTED(attr, va_mode);
	return vnode_getattr(vn, attr, vfs_context_kernel());
}

static void
sns_node_put(struct sns_node *node)
{
	if (--node->refs == 0) {
		if (node->data) {
			kfree_data(node->data, node->capacity);
		}
		overlay_bytes -= node->capacity;
		*node = (struct sns_node){ 0 };
	}
}

static int
sns_resize(struct sns_node *node, uint32_t size)
{
	if (size > SNS_FILE_LIMIT) {
		return EFBIG;
	}
	if (size > node->capacity) {
		uint32_t capacity = rpc_align(size, 512);
		if (capacity - node->capacity > SNS_OVERLAY_LIMIT - overlay_bytes) {
			return ENOSPC;
		}
		uint8_t *data = kalloc_data(capacity, Z_WAITOK);
		if (!data) {
			return ENOMEM;
		}
		if (node->data) {
			memcpy(data, node->data, node->size);
			kfree_data(node->data, node->capacity);
		}
		overlay_bytes += capacity - node->capacity;
		node->capacity = capacity;
		node->data = data;
	}
	if (size > node->size) {
		memset(node->data + node->size, 0, size - node->size);
	}
	node->size = size;
	return 0;
}

static int
sns_vread(vnode_t vn, uint8_t *dest, int length, off_t offset, int *residual)
{
	vfs_context_t ctx = vfs_context_kernel();
	return vn_rdwr(UIO_READ, vn, (caddr_t)dest, length, offset,
	    UIO_SYSSPACE, 0, vfs_context_ucred(ctx), residual, vfs_context_proc(ctx));
}

/* Publish a copy only after the staged contents have been read successfully. */
static int
sns_copyup(const char *path, vnode_t vn, bool truncate, uint32_t mode, struct sns_node **result)
{
	struct sns_name *name = sns_name(path, true);
	if (!name) {
		return ENOSPC;
	}
	struct sns_node *node = NULL;
	for (unsigned i = 0; i < SNS_OVERLAY_ENTRIES; i++) {
		if (!nodes[i].refs) {
			node = &nodes[i];
			break;
		}
	}
	if (!node) {
		return ENOSPC;
	}
	*node = (struct sns_node){ .refs = 1, .mode = mode, .ino = 0x40000000u + ++next_ino };
	int error = 0;
	if (vn) {
		struct vnode_attr attr;
		error = sns_attr(vn, &attr);
		if (!error && !VATTR_IS_SUPPORTED(&attr, va_data_size)) {
			error = EIO;
		}
		if (!error) {
			node->mode = S_IFREG | (attr.va_mode & 0777);
			node->ino = (uint32_t)attr.va_fileid;
			if (!truncate && attr.va_data_size) {
				error = attr.va_data_size > SNS_FILE_LIMIT ? EFBIG :
				    sns_resize(node, (uint32_t)attr.va_data_size);
				if (!error) {
					int residual = 0;
					error = sns_vread(vn, node->data, (int)node->size, 0, &residual);
					if (!error && residual) {
						error = EIO;
					}
				}
			}
		}
	}
	if (error) {
		sns_node_put(node);
		return error;
	}
	name->staged |= vn != NULL;
	memcpy(name->path, path, strlen(path) + 1);
	name->node = node;
	for (unsigned i = 0; vn && i < sizeof(files) / sizeof(files[0]); i++) {
		if (files[i].vnode == vn && !strcmp(files[i].path, path)) {
			vnode_rele(files[i].vnode);
			files[i].vnode = NULL;
			files[i].node = node;
			node->refs++;
		}
	}
	*result = node;
	return 0;
}

static int
sns_open(const char *path, const char *mode, bool directory, struct sns_file *reopen,
    uint64_t *token)
{
	if (!path || (!directory && !mode)) {
		return AEE_BAD_PARAMETER;
	}
	char mapped[SNS_REG_PATH_MAX];
	if (!sns_reg_path(path, mapped)) {
		return ENOENT;
	}
	bool read = true, write = false, append = false, truncate = false, create = false;
	if (!directory) {
		if (*mode != 'r' && *mode != 'w' && *mode != 'a') {
			return EINVAL;
		}
		bool plus = false, binary = false;
		for (const char *flag = mode + 1; *flag; flag++) {
			if (*flag == '+' && !plus) {
				plus = true;
			} else if (*flag == 'b' && !binary) {
				binary = true;
			} else {
				return EINVAL;
			}
		}
		create = *mode != 'r';
		read = *mode == 'r' || plus;
		write = create || plus;
		append = *mode == 'a';
		truncate = *mode == 'w';
	}
	struct sns_file *file = reopen;
	for (unsigned i = 0; !file && i < sizeof(files) / sizeof(files[0]); i++) {
		if (!files[i].token) {
			file = &files[i];
		}
	}
	if (!file) {
		return EMFILE;
	}
	vnode_t vn;
	struct sns_node *node;
	int error = sns_lookup(mapped, &vn, &node);
	bool isdir = !error && sns_isdir(vn, node);
	uint64_t size = 0;
	if (directory && !error && !isdir) {
		error = ENOTDIR;
	} else if (write && isdir) {
		error = EISDIR;
	} else if (write && !sns_mutable(mapped)) {
		error = EROFS;
	} else if (write && (!error || (error == ENOENT && create))) {
		if (error) {
			error = sns_parent(mapped);
		}
		if (!error && !node) {
			error = sns_copyup(mapped, vn, truncate, S_IFREG | 0666, &node);
		} else if (!error && truncate) {
			error = sns_resize(node, 0);
		}
	}
	if (!error && !node) {
		if (!isdir) {
			struct vnode_attr attr;
			error = sns_attr(vn, &attr);
			if (!error && !VATTR_IS_SUPPORTED(&attr, va_data_size)) {
				error = EIO;
			}
			size = error ? 0 : attr.va_data_size;
		}
		if (!error) {
			error = vnode_ref(vn);
		}
	}
	if (!error) {
		if (node) {
			node->refs++;
		}
		if (reopen) {
			sns_close(reopen);
		}
		uint32_t id = (++next_token & 0x07ffffffu) << 4;
		if (!id) {
			id = (++next_token & 0x07ffffffu) << 4;
		}
		id |= (uint32_t)(file - files);
		*file = (struct sns_file){
			.vnode = node ? NULL : vn, .node = node, .directory = directory,
			.isdir = isdir, .token = id, .size = size, .readable = read,
			.writable = write, .append = append, .dir_eof = !vn,
			.offset = append && !read ? node->size : 0,
		};
		memcpy(file->path, mapped, strlen(mapped) + 1);
		*token = id;
	}
	if (vn) {
		vnode_put(vn);
	}
	return error;
}

static struct sns_file *
sns_file(uint64_t token, bool directory)
{
	struct sns_file *file = &files[token & 15];
	return token && token == file->token && directory == file->directory ? file : NULL;
}

static void
sns_close(struct sns_file *file)
{
	if (file->dir_buffer) {
		kfree_data(file->dir_buffer, SNS_DIR_BUFFER);
	}
	if (file->vnode) {
		vnode_rele(file->vnode);
	}
	if (file->node) {
		sns_node_put(file->node);
	}
	*file = (struct sns_file){ 0 };
}

void
sns_reg_release(void)
{
	for (unsigned i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		if (files[i].token) {
			sns_close(&files[i]);
		}
	}
	for (unsigned i = 0; i < SNS_OVERLAY_ENTRIES; i++) {
		if (names[i].node) {
			sns_node_put(names[i].node);
		}
		names[i] = (struct sns_name){ 0 };
	}
	memset(environment, 0, sizeof(environment));
}

static uint64_t
sns_length(const struct sns_file *file)
{
	return file->node ? file->node->size : file->size;
}

static int
sns_read(struct sns_file *file, uint8_t *dest, uint32_t requested, bool line, uint32_t *count)
{
	uint64_t size = sns_length(file);
	uint64_t remaining = (uint64_t)file->offset < size ? size - file->offset : 0;
	if (!file->readable || file->isdir) {
		return file->isdir ? EISDIR : EBADF;
	}
	uint32_t want = requested - (line ? 1 : 0);
	int length = (int)(want < remaining ? want : remaining);
	int residual = 0;
	if (length && file->node) {
		memcpy(dest, file->node->data + file->offset, length);
	} else if (length) {
		int error = vnode_getwithref(file->vnode);
		if (error) {
			return error;
		}
		error = sns_vread(file->vnode, dest, length, file->offset, &residual);
		vnode_put(file->vnode);
		if (error) {
			return error;
		}
	}
	if (residual < 0 || residual > length) {
		return EIO;
	}
	uint32_t done = length - residual;
	if (line) {
		uint8_t *newline = memchr(dest, '\n', done);
		if (newline) {
			uint32_t end = (uint32_t)(newline - dest) + 1;
			memset(dest + end, 0, done - end);
			done = end;
		}
		dest[done] = 0;
	}
	if (done < want && (!line || !done || dest[done - 1] != '\n')) {
		file->eof = true;
	}
	file->offset += done;
	*count = done;
	return 0;
}

static int
sns_refill_dir(struct sns_file *file)
{
	if (!file->dir_buffer) {
		file->dir_buffer = kalloc_data(SNS_DIR_BUFFER, Z_WAITOK);
		if (!file->dir_buffer) {
			return ENOMEM;
		}
	}
	int error = vnode_getwithref(file->vnode);
	if (error) {
		return error;
	}
	uio_t uio = uio_create(1, file->offset, UIO_SYSSPACE, UIO_READ);
	int eof = 0, entries = 0;
	error = uio ? 0 : ENOMEM;
	if (uio && uio_addiov(uio, (user_addr_t)file->dir_buffer, SNS_DIR_BUFFER)) {
		error = EINVAL;
	}
	if (!error) {
		error = VNOP_READDIR(file->vnode, uio, 0, &eof, &entries, vfs_context_kernel());
	}
	if (!error) {
		off_t next = uio_offset(uio);
		size_t residual = (size_t)uio_resid(uio);
		if (residual > SNS_DIR_BUFFER || (!eof && next == file->offset)) {
			error = EIO;
		} else {
			file->dir_at = 0;
			file->dir_size = SNS_DIR_BUFFER - residual;
			file->offset = next;
			file->dir_eof = eof;
		}
	}
	if (uio) {
		uio_free(uio);
	}
	vnode_put(file->vnode);
	if (error) {
		hakios_say("snsreg: VNOP_READDIR path=%s offset=%llu error=%d\n",
		    file->path, (unsigned long long)file->offset, error);
	}
	return error;
}

/* Implement the QAIC DIRENT (260 bytes) followed by a 32-bit EOF flag. */
static int
sns_readdir(struct sns_file *file, uint8_t *out)
{
	memset(out, 0, 264);
	if (!file->vnode && file->dots < 2) {
		rpc_store(out, file->node->ino);
		out[4] = '.';
		if (file->dots++) {
			out[5] = '.';
		}
		return 0;
	}
	while (!file->dir_eof || file->dir_at != file->dir_size) {
		if (file->dir_at == file->dir_size) {
			int error = sns_refill_dir(file);
			if (error) {
				return error;
			}
			continue;
		}
		struct sns_dirent entry;
		const size_t header = offsetof(struct sns_dirent, name);
		const uint8_t *record = file->dir_buffer + file->dir_at;
		size_t available = file->dir_size - file->dir_at;
		if (available < header) {
			return EIO;
		}
		memcpy(&entry, record, header);
		const char *name = (const char *)record + header;
		if (entry.reclen > available || entry.reclen < header + (size_t)entry.namlen + 1 ||
		    name[entry.namlen]) {
			return EIO;
		}
		file->dir_at += entry.reclen;
		if (!entry.ino || !entry.namlen || entry.namlen >= 255 ||
		    (entry.type != DT_REG && entry.type != DT_DIR && entry.type != DT_UNKNOWN)) {
			continue;
		}
		char path[SNS_REG_PATH_MAX];
		int len = snprintf(path, sizeof(path), "%s/%s", file->path, name);
		if (len >= (int)sizeof(path) || sns_name(path, false)) {
			continue;
		}
		rpc_store(out, (uint32_t)entry.ino);
		memcpy(out + 4, name, entry.namlen + 1);
		return 0;
	}
	size_t length = strlen(file->path);
	while (file->overlay_at < SNS_OVERLAY_ENTRIES) {
		const struct sns_name *entry = &names[file->overlay_at++];
		if (!entry->node || strncmp(entry->path, file->path, length) || entry->path[length] != '/') {
			continue;
		}
		const char *name = entry->path + length + 1;
		if (strchr(name, '/')) {
			continue;
		}
		rpc_store(out, entry->node->ino);
		memcpy(out + 4, name, strlen(name) + 1);
		return 0;
	}
	rpc_store(out + 260, 1);
	return 0;
}

static void
sns_unlink_name(struct sns_name *name, const char *path, bool staged)
{
	if (name->node) {
		sns_node_put(name->node);
	}
	name->node = NULL;
	name->staged |= staged;
	if (name->staged) {
		memcpy(name->path, path, strlen(path) + 1);
	} else {
		name->path[0] = 0;
	}
}

static int
sns_remove(const char *path, bool dir_only)
{
	if (!sns_mutable(path)) {
		return EROFS;
	}
	vnode_t vn;
	struct sns_node *node;
	int error = sns_lookup(path, &vn, &node);
	if (error) {
		return error;
	}
	if (sns_isdir(vn, node)) {
		uint8_t out[264];
		struct sns_file dir = { .vnode = vn, .dir_eof = !vn, .dots = 2 };
		memcpy(dir.path, path, strlen(path) + 1);
		if (vn) {
			error = vnode_ref(vn);
		}
		if (!error) {
			const char *entry = (const char *)out + 4;
			do {
				error = sns_readdir(&dir, out);
			} while (!error && (!strcmp(entry, ".") || !strcmp(entry, "..")));
			sns_close(&dir);
			if (!error && !rpc_word(out + 260)) {
				error = ENOTEMPTY;
			}
		}
	} else if (dir_only) {
		error = ENOTDIR;
	}
	if (!error) {
		struct sns_name *name = sns_name(path, true);
		if (name) {
			sns_unlink_name(name, path, vn != NULL);
		} else {
			error = ENOSPC;
		}
	}
	if (vn) {
		vnode_put(vn);
	}
	return error;
}

static int
sns_mkdir(const char *path, uint32_t mode)
{
	if (!sns_mutable(path)) {
		return EROFS;
	}
	vnode_t vn;
	struct sns_node *node;
	int error = sns_lookup(path, &vn, &node);
	if (vn) {
		vnode_put(vn);
	}
	if (error != ENOENT) {
		return error ? error : EEXIST;
	}
	error = sns_parent(path);
	return error ? error : sns_copyup(path, NULL, false, S_IFDIR | (mode & 0777), &node);
}

/* Registry regeneration publishes temporary regular files by renaming them. */
static int
sns_rename(const char *old, const char *new)
{
	if (!sns_mutable(old) || !sns_mutable(new)) {
		return EROFS;
	}
	vnode_t from, to;
	struct sns_node *node, *replaced;
	int error = sns_lookup(old, &from, &node);
	if (error) {
		return error;
	}
	if (!strcmp(old, new)) {
		if (from) {
			vnode_put(from);
		}
		return 0;
	}
	int target = sns_lookup(new, &to, &replaced);
	if (!target && sns_isdir(to, replaced)) {
		error = EISDIR;
	} else if (sns_isdir(from, node)) {
		error = EOPNOTSUPP;
	} else {
		error = target == ENOENT ? sns_parent(new) : target;
	}
	struct sns_name *dest = NULL;
	if (!error) {
		dest = sns_name(new, true);
		if (!dest) {
			error = ENOSPC;
		}
	}
	if (!error) {
		/* Mark the destination while choosing a distinct free slot for copy-up. */
		bool reserved = !dest->path[0];
		if (reserved) {
			memcpy(dest->path, new, strlen(new) + 1);
		}
		if (!node) {
			error = sns_copyup(old, from, false, 0, &node);
		}
		if (error && reserved) {
			*dest = (struct sns_name){ 0 };
		}
	}
	if (!error) {
		if (dest->node) {
			sns_node_put(dest->node);
		}
		dest->node = node;
		dest->staged |= to != NULL;
		node->refs++;
		sns_unlink_name(sns_name(old, false), old, from != NULL);
	}
	if (to) {
		vnode_put(to);
	}
	if (from) {
		vnode_put(from);
	}
	return error;
}

static void
sns_config_mtime(const char *path, uint64_t *time)
{
	static const char directory[] = "/vendor/etc/sensors/config/";
	if (strncmp(path, directory, sizeof(directory) - 1)) {
		return;
	}
	const char *name = path + sizeof(directory) - 1;
	if (!*name || strchr(name, '/')) {
		return;
	}
	char sidecar[SNS_REG_PATH_MAX];
	snprintf(sidecar, sizeof(sidecar), "/.sns_config_mtime/%s", name);
	vnode_t vn;
	if (sns_staged(sidecar, &vn)) {
		return;
	}
	uint64_t captured[2];
	int residual = 0;
	if (vnode_isreg(vn) && !sns_vread(vn, (uint8_t *)captured, sizeof(captured), 0, &residual) &&
	    !residual && captured[1] < 1000000000) {
		memcpy(time, captured, sizeof(captured));
	}
	vnode_put(vn);
}

static int
sns_stat(const char *path, vnode_t vn, const struct sns_node *node, uint8_t *out)
{
	if (node) {
		uint64_t values[12] = {
			node->size, 0, node->ino, (1ull << 32) | node->mode, 0, node->size,
		};
		memcpy(out, values, sizeof(values));
		return 0;
	}
	struct vnode_attr attr = { 0 };
	VATTR_INIT(&attr);
	VATTR_WANTED(&attr, va_data_size);
	VATTR_WANTED(&attr, va_total_size);
	VATTR_WANTED(&attr, va_fileid);
	VATTR_WANTED(&attr, va_mode);
	VATTR_WANTED(&attr, va_nlink);
	VATTR_WANTED(&attr, va_access_time);
	VATTR_WANTED(&attr, va_modify_time);
	VATTR_WANTED(&attr, va_change_time);
	int error = vnode_getattr(vn, &attr, vfs_context_kernel());
	if (!error) {
		uint64_t values[] = {
			attr.va_total_size, 0, attr.va_fileid,
			(uint64_t)attr.va_nlink << 32 | (attr.va_mode & 0777) |
			    (vnode_isdir(vn) ? S_IFDIR : S_IFREG),
			0, attr.va_data_size, attr.va_access_time.tv_sec, attr.va_access_time.tv_nsec,
			attr.va_modify_time.tv_sec, attr.va_modify_time.tv_nsec,
			attr.va_change_time.tv_sec, attr.va_change_time.tv_nsec,
		};
		if (vnode_isreg(vn)) {
			sns_config_mtime(path, values + 8);
		}
		memcpy(out, values, sizeof(values));
	}
	return error;
}

static int
apps_remotectl(uint32_t sc, struct sns_reg_arg *in, struct sns_reg_arg *out)
{
	switch (sc) {
	case RPC_SC(0, 2, 2): {
		if (in[0].size != 8 || out[0].size < 8 || rpc_word(in[0].data + 4) > out[1].size) {
			return AEE_BAD_PARAMETER;
		}
		const char *name = rpc_string(in[1], rpc_word(in[0].data));
		if (!name) {
			return AEE_BAD_PARAMETER;
		}
		hakios_say("fastrpc: reverse module open %s\n", name);
		if (strcmp(name, "apps_std")) {
			rpc_store(out[0].data + 4, AEE_NO_MODULE);
		} else {
			rpc_store(out[0].data, APPS_STD_HANDLE);
		}
		return 0;
	}
	case RPC_SC(1, 1, 2):
		if (in[0].size != 8 || out[0].size < 4 || rpc_word(in[0].data) != APPS_STD_HANDLE ||
		    rpc_word(in[0].data + 4) > out[1].size) {
			return AEE_BAD_PARAMETER;
		}
		return 0;
	default:
		return AEE_UNSUPPORTED;
	}
}

/* QAIC puts method IDs >= 31 in the first input word. */
static const char *const apps_std_methods[] = {
	"fopen", "freopen", "fflush", "fclose", "fread", "fwrite", "fgetpos", "fsetpos",
	"ftell", "fseek", "flen", "rewind", "feof", "ferror", "clearerr", "print_string",
	"getenv", "setenv", "unsetenv", "fopen_with_env", "fgets", "get_search_paths_with_env",
	"fileExists", "fsync", "fremove", "fdopen_decrypt", "opendir", "closedir", "readdir",
	"mkdir", "rmdir", "stat", "ftrunc", "frename", "fopen_fd", "fclose_fd", "fopen_with_env_fd",
};

static bool
sns_library_env(const char *name)
{
	return !strcmp(name, "ADSP_LIBRARY_PATH") || !strcmp(name, "DSP_LIBRARY_PATH");
}

static const char *const sensor_search_paths[] = {
	"/vendor/etc/sensors", "/vendor/etc/sensors/config",
	"/mnt/vendor/persist/sensors/registry/registry",
};

static struct sns_env *
sns_env_find(const char *name, bool reserve)
{
	struct sns_env *free_slot = NULL;
	for (unsigned i = 0; i < sizeof(environment) / sizeof(environment[0]); i++) {
		if (!environment[i].key[0]) {
			if (!free_slot) {
				free_slot = &environment[i];
			}
		} else if (!strcmp(environment[i].key, name)) {
			return &environment[i];
		}
	}
	return reserve ? free_slot : NULL;
}

struct sns_search {
	const char *cursor, *delimiter;
	unsigned next_default;
	bool library;
};

static struct sns_search
sns_search_begin(const char *env, const char *delimiter)
{
	bool library = sns_library_env(env);
	struct sns_env *entry = !strcmp(env, "ADSP_LIBRARY_PATH") ?
	    sns_env_find("DSP_LIBRARY_PATH", false) : NULL;
	if (!entry) {
		entry = sns_env_find(env, false);
	}
	return (struct sns_search){ entry ? entry->value : NULL, delimiter, 0, library };
}

static bool
sns_search_next(struct sns_search *search, char path[SNS_REG_PATH_MAX])
{
	size_t delim_len = strlen(search->delimiter);
	while (search->cursor) {
		const char *start = search->cursor, *end = start;
		while (*end && strncmp(end, search->delimiter, delim_len)) {
			end++;
		}
		size_t length = (size_t)(end - start);
		search->cursor = *end ? end + delim_len : NULL;
		if (length) {
			memcpy(path, start, length);
			path[length] = 0;
			return true;
		}
	}
	if (search->library && search->next_default < sizeof(sensor_search_paths) / sizeof(sensor_search_paths[0])) {
		const char *base = sensor_search_paths[search->next_default++];
		memcpy(path, base, strlen(base) + 1);
		return true;
	}
	return false;
}

static int
sns_open_env(const char *env, const char *delimiter, const char *path, const char *mode, uint64_t *token)
{
	if (path[0] == '/') {
		return sns_open(path, mode, false, NULL, token);
	}
	struct sns_search search = sns_search_begin(env, delimiter);
	char base[SNS_REG_PATH_MAX];
	int error = ENOENT;
	while (sns_search_next(&search, base)) {
		char full[SNS_REG_PATH_MAX];
		int n = snprintf(full, sizeof(full), "%s/%s", base, path);
		if (n < 0 || n >= (int)sizeof(full)) {
			continue;
		}
		int attempt = sns_open(full, mode, false, NULL, token);
		if (!attempt) {
			return 0;
		}
		if (attempt != ENOENT && error == ENOENT) {
			error = attempt;
		}
	}
	return error;
}

static int
sns_search_paths(struct sns_reg_arg *in, unsigned ni, struct sns_reg_arg *out, unsigned no)
{
	if (ni != 4 || in[0].size < 12 || !no || out[0].size < 6) {
		return AEE_BAD_PARAMETER;
	}
	const char *env = rpc_string(in[1], rpc_word(in[0].data));
	const char *delim = rpc_string(in[2], rpc_word(in[0].data + 4));
	uint32_t slots = rpc_word(in[0].data + 8);
	if (!env || !delim || !*delim || slots != no - 1 || slots > in[3].size / 4) {
		return AEE_BAD_PARAMETER;
	}
	for (unsigned i = 0; i < slots; i++) {
		if (rpc_word(in[3].data + i * 4) > out[i + 1].size) {
			return AEE_BAD_PARAMETER;
		}
	}
	uint32_t count = 0;
	uint16_t maxlen = 0;
	struct sns_search search = sns_search_begin(env, delim);
	char path[SNS_REG_PATH_MAX], mapped[SNS_REG_PATH_MAX];
	while (sns_search_next(&search, path)) {
		vnode_t vn;
		struct sns_node *node;
		if (!sns_reg_path(path, mapped) || sns_lookup(mapped, &vn, &node)) {
			continue;
		}
		bool dir = sns_isdir(vn, node);
		if (vn) {
			vnode_put(vn);
		}
		if (!dir) {
			continue;
		}
		uint16_t len = (uint16_t)(strlen(path) + 1);
		if (count < slots && rpc_word(in[3].data + count * 4) >= len) {
			memcpy(out[count + 1].data, path, len);
		}
		if (maxlen < len) {
			maxlen = len;
		}
		count++;
	}
	rpc_store(out[0].data, count);
	memcpy(out[0].data + 4, &maxlen, sizeof(maxlen));
	return 0;
}

static int
sns_lookup_path(const char *path, bool search_relative, char mapped[SNS_REG_PATH_MAX],
    vnode_t *vn, struct sns_node **node)
{
	if (sns_reg_path(path, mapped)) {
		return sns_lookup(mapped, vn, node);
	}
	if (!search_relative || path[0] == '/') {
		return ENOENT;
	}
	struct sns_search search = sns_search_begin("ADSP_LIBRARY_PATH", ";");
	char base[SNS_REG_PATH_MAX], full[SNS_REG_PATH_MAX];
	while (sns_search_next(&search, base)) {
		int n = snprintf(full, sizeof(full), "%s/%s", base, path);
		if (n < 0 || n >= (int)sizeof(full) || !sns_reg_path(full, mapped)) {
			continue;
		}
		int error = sns_lookup(mapped, vn, node);
		if (error != ENOENT) {
			return error;
		}
	}
	return ENOENT;
}

/* Android and XNU differ on several POSIX error numbers. */
static int
sns_wire_error(int error)
{
	switch (error) {
	case ENOTEMPTY: return 39;
	case ENAMETOOLONG: return 36;
	case ELOOP: return 40;
	case EOVERFLOW: return 75;
	case EOPNOTSUPP: return 95;
	default: return error;
	}
}

static int
apps_std(uint32_t sc, unsigned method, struct sns_reg_arg *in, unsigned ni,
    struct sns_reg_arg *out, unsigned no, const char **path_log, const char **mode_log)
{
	uint32_t first = ni && in[0].size >= 4 ? rpc_word(in[0].data) : 0;
	uint32_t out_size = no ? out[0].size : 0;
	struct sns_file *file = sns_file(first, false);

	if (method == 21 && !(sc & 255)) {
		return sns_search_paths(in, ni, out, no);
	}
	switch (sc) {
	case RPC_SC(0, 3, 1): /* fopen */
	case RPC_SC(1, 3, 1): /* freopen */
	case RPC_SC(26, 2, 1): { /* opendir */
		bool dir = method == 26;
		unsigned skip = method == 1 ? 4 : 0;
		if (in[0].size < (dir ? 4 : 8 + skip) || out_size < (dir ? 8 : 4)) {
			return AEE_BAD_PARAMETER;
		}
		*path_log = rpc_string(in[1], rpc_word(in[0].data + skip));
		*mode_log = dir ? NULL : rpc_string(in[2], rpc_word(in[0].data + skip + 4));
		if (!*path_log || (!dir && !*mode_log)) {
			return AEE_BAD_PARAMETER;
		}
		if (skip && !file) {
			return EBADF;
		}
		uint64_t token;
		int error = sns_open(*path_log, *mode_log, dir, skip ? file : NULL, &token);
		if (!error) {
			memcpy(out[0].data, &token, dir ? 8 : 4);
		} else if (skip) {
			sns_close(file);
		}
		return error;
	}
	case RPC_SC(16, 2, 2): /* getenv */
	case RPC_SC(17, 3, 0): /* setenv */
	case RPC_SC(18, 2, 0): { /* unsetenv */
		if (in[0].size < (method == 17 ? 12 : method == 16 ? 8 : 4)) {
			return AEE_BAD_PARAMETER;
		}
		const char *key = rpc_string(in[1], first);
		if (!key || !*key || strchr(key, '=')) {
			return EINVAL;
		}
		struct sns_env *entry = sns_env_find(key, method == 17);
		if (method == 17) {
			const char *value = rpc_string(in[2], rpc_word(in[0].data + 4));
			if (!value) {
				return AEE_BAD_PARAMETER;
			}
			if (!entry) {
				return ENOMEM;
			}
			if (!entry->key[0] || rpc_word(in[0].data + 8)) {
				memcpy(entry->key, key, strlen(key) + 1);
				memcpy(entry->value, value, strlen(value) + 1);
			}
		} else if (method == 18) {
			if (entry) {
				entry->key[0] = 0;
			}
		} else {
			uint32_t capacity = rpc_word(in[0].data + 4);
			if (out_size < 4 || capacity > out[1].size) {
				return AEE_BAD_PARAMETER;
			}
			if (!entry) {
				return -1;
			}
			uint32_t length = (uint32_t)strlen(entry->value) + 1;
			rpc_store(out[0].data, length);
			if (capacity) {
				uint32_t copy = length < capacity ? length : capacity;
				memcpy(out[1].data, entry->value, copy - 1);
				out[1].data[copy - 1] = 0;
			}
		}
		return 0;
	}
	case RPC_SC(19, 5, 1): { /* fopen_with_env */
		if (in[0].size < 16 || out_size < 4) {
			return AEE_BAD_PARAMETER;
		}
		const char *env = rpc_string(in[1], first);
		const char *delim = rpc_string(in[2], rpc_word(in[0].data + 4));
		*path_log = rpc_string(in[3], rpc_word(in[0].data + 8));
		*mode_log = rpc_string(in[4], rpc_word(in[0].data + 12));
		if (!env || !delim || !*delim || !*path_log || !*mode_log) {
			return AEE_BAD_PARAMETER;
		}
		uint64_t token;
		int error = sns_open_env(env, delim, *path_log, *mode_log, &token);
		if (!error) {
			rpc_store(out[0].data, (uint32_t)token);
		}
		return error;
	}
	case RPC_SC(22, 2, 1): /* fileExists */
	case RPC_SC(31, 2, 1): { /* stat */
		bool stat = method == 31;
		if (method != 22 && !stat) {
			return AEE_UNSUPPORTED;
		}
		if (in[0].size < (stat ? 8 : 4) || out_size < (stat ? 96 : 1)) {
			return AEE_BAD_PARAMETER;
		}
		*path_log = rpc_string(in[1], stat ? rpc_word(in[0].data + 4) : first);
		if (!*path_log) {
			return AEE_BAD_PARAMETER;
		}
		char mapped[SNS_REG_PATH_MAX];
		vnode_t vn = NULL;
		struct sns_node *node;
		int error = sns_lookup_path(*path_log, stat, mapped, &vn, &node);
		if (!stat) {
			out[0].data[0] = !error;
		} else if (!error) {
			error = sns_stat(mapped, vn, node, out[0].data);
		}
		if (vn) {
			vnode_put(vn);
		}
		return stat ? error : 0;
	}
	case RPC_SC(27, 1, 0): /* closedir */
	case RPC_SC(28, 1, 1): { /* readdir */
		uint64_t token;
		if (in[0].size < 8 || (method == 28 && out_size < 264)) {
			return AEE_BAD_PARAMETER;
		}
		memcpy(&token, in[0].data, sizeof(token));
		file = sns_file(token, true);
		if (!file) {
			return token ? EBADF : EINVAL;
		}
		if (method == 28) {
			*path_log = file->path;
			return sns_readdir(file, out[0].data);
		}
		sns_close(file);
		return 0;
	}
	case RPC_SC(2, 1, 0): /* fflush */
	case RPC_SC(23, 1, 0): /* fsync */
	case RPC_SC(3, 1, 0): /* fclose */
	case RPC_SC(11, 1, 0): /* rewind */
	case RPC_SC(14, 1, 0): /* clearerr */
		if (in[0].size < 4 || !file) {
			return in[0].size < 4 ? AEE_BAD_PARAMETER : EBADF;
		}
		if (method == 3) {
			sns_close(file);
		} else if (method == 11 || method == 14) {
			if (method == 11) {
				file->offset = 0;
			}
			file->eof = false;
			file->error = 0;
		}
		return 0;
	case RPC_SC(4, 1, 2): /* fread */
	case RPC_SC(6, 1, 2): /* fgetpos */
	case RPC_SC(20, 1, 2): { /* fgets */
		if (in[0].size < 8 || out_size < (method == 4 ? 8 : 4)) {
			return AEE_BAD_PARAMETER;
		}
		if (!file) {
			return EBADF;
		}
		uint32_t requested = rpc_word(in[0].data + 4), count;
		if (requested > out[1].size || requested > INT32_MAX || (method == 20 && !requested)) {
			return AEE_BAD_PARAMETER;
		}
		if (method == 6) {
			int64_t pos = file->offset;
			memcpy(out[1].data, &pos, requested < sizeof(pos) ? requested : sizeof(pos));
			rpc_store(out[0].data, sizeof(pos));
			return 0;
		}
		int error = sns_read(file, out[1].data, requested, method == 20, &count);
		if (error) {
			file->error = 1;
			return error;
		}
		if (method == 20) {
			rpc_store(out[0].data, count == 0 && file->eof);
		} else {
			rpc_store(out[0].data, count);
			rpc_store(out[0].data + 4, file->eof);
			file->eof = false;
			file->error = 0;
		}
		return 0;
	}
	case RPC_SC(5, 2, 1): { /* fwrite */
		if (in[0].size < 8 || out_size < 8) {
			return AEE_BAD_PARAMETER;
		}
		uint32_t length = rpc_word(in[0].data + 4);
		if (length > in[1].size) {
			return AEE_BAD_PARAMETER;
		}
		if (!file || !file->writable) {
			if (file) {
				file->error = 1;
			}
			return EBADF;
		}
		uint64_t pos = file->append ? file->node->size : (uint64_t)file->offset;
		if (length && pos + length > file->node->size) {
			int error = pos + length > SNS_FILE_LIMIT ? EFBIG :
			    sns_resize(file->node, (uint32_t)(pos + length));
			if (error) {
				file->error = 1;
				return error;
			}
		}
		if (length) {
			memcpy(file->node->data + pos, in[1].data, length);
			file->offset = pos + length;
		}
		rpc_store(out[0].data, length);
		rpc_store(out[0].data + 4, file->eof);
		file->eof = false;
		file->error = 0;
		return 0;
	}
	case RPC_SC(8, 1, 1):  /* ftell */
	case RPC_SC(10, 1, 1): /* flen */
	case RPC_SC(12, 1, 1): /* feof */
	case RPC_SC(13, 1, 1): /* ferror */
		if (in[0].size < 4 || out_size < (method == 10 ? 8 : 4)) {
			return AEE_BAD_PARAMETER;
		}
		if (!file) {
			return EBADF;
		}
		if (method == 10) {
			uint64_t length = sns_length(file);
			memcpy(out[0].data, &length, 8);
		} else if (method == 8) {
			if (file->offset > INT32_MAX) {
				return EOVERFLOW;
			}
			rpc_store(out[0].data, (uint32_t)file->offset);
		} else {
			rpc_store(out[0].data, method == 12 ? file->eof : file->error);
		}
		return 0;
	case RPC_SC(7, 2, 0): /* fsetpos */
	case RPC_SC(9, 1, 0): { /* fseek */
		if (in[0].size < (method == 9 ? 12 : 8)) {
			return AEE_BAD_PARAMETER;
		}
		if (!file) {
			return EBADF;
		}
		int64_t pos;
		if (method == 7) {
			uint32_t length = rpc_word(in[0].data + 4);
			if (length > in[1].size) {
				return AEE_BAD_PARAMETER;
			}
			if (length != sizeof(pos)) {
				return EBADF;
			}
			memcpy(&pos, in[1].data, sizeof(pos));
		} else {
			uint32_t whence = rpc_word(in[0].data + 8);
			if (whence > 2) {
				return EINVAL;
			}
			uint64_t base = whence == 1 ? (uint64_t)file->offset : whence == 2 ? sns_length(file) : 0;
			int32_t delta = (int32_t)rpc_word(in[0].data + 4);
			if (base > (uint64_t)(INT64_MAX - INT32_MAX)) {
				return EOVERFLOW;
			}
			pos = (int64_t)base + delta;
		}
		if (pos < 0) {
			return EINVAL;
		}
		file->offset = pos;
		file->eof = false;
		return 0;
	}
	case RPC_SC(31, 1, 0): /* ftrunc */
		if (method != 32) {
			return AEE_UNSUPPORTED;
		}
		if (in[0].size < 12) {
			return AEE_BAD_PARAMETER;
		}
		file = sns_file(rpc_word(in[0].data + 4), false);
		if (!file || !file->writable) {
			return EBADF;
		}
		first = rpc_word(in[0].data + 8);
		return (int32_t)first < 0 ? EINVAL : sns_resize(file->node, first);
	case RPC_SC(24, 2, 0): /* fremove */
	case RPC_SC(29, 2, 0): /* mkdir */
	case RPC_SC(30, 2, 0): /* rmdir */
	case RPC_SC(31, 3, 0): { /* frename */
		bool rename = method == 33;
		if (method == 31 || (sc == RPC_SC(31, 3, 0) && !rename)) {
			return AEE_UNSUPPORTED;
		}
		if (in[0].size < (rename ? 12 : method == 29 ? 8 : 4)) {
			return AEE_BAD_PARAMETER;
		}
		*path_log = rpc_string(in[1], rename ? rpc_word(in[0].data + 4) : first);
		char mapped[SNS_REG_PATH_MAX];
		if (!*path_log || !sns_reg_path(*path_log, mapped)) {
			return *path_log ? ENOENT : AEE_BAD_PARAMETER;
		}
		if (rename) {
			const char *new = rpc_string(in[2], rpc_word(in[0].data + 8));
			char target[SNS_REG_PATH_MAX];
			if (!new || !sns_reg_path(new, target)) {
				return new ? ENOENT : AEE_BAD_PARAMETER;
			}
			return sns_rename(mapped, target);
		}
		return method == 29 ? sns_mkdir(mapped, rpc_word(in[0].data + 4)) :
		    sns_remove(mapped, method == 30);
	}
	case RPC_SC(15, 2, 0): { /* print_string */
		const char *line = in[0].size >= 4 ? rpc_string(in[1], first) : NULL;
		if (!line) {
			return AEE_BAD_PARAMETER;
		}
		hakios_say("snsreg: DSP: %s\n", line);
		return 0;
	}
	default:
		return AEE_UNSUPPORTED;
	}
}

int
sns_reg_invoke(uint32_t handle, uint32_t sc, struct sns_reg_arg *in, unsigned ni,
    struct sns_reg_arg *out, unsigned no)
{
	if (ni != ((sc >> 16) & 255) || no != ((sc >> 8) & 255) ||
	    ni > RPC_MAX_ARGS || no > RPC_MAX_ARGS) {
		return AEE_BAD_PARAMETER;
	}
	if (!handle) {
		return apps_remotectl(sc, in, out);
	}
	if (handle != APPS_STD_HANDLE) {
		return AEE_UNSUPPORTED;
	}
	unsigned method = sc >> 24 & 31;
	if (method == 31) {
		method = ni && in[0].size >= 4 ? rpc_word(in[0].data) : UINT32_MAX;
		/* Never interpret an extended method word as a legacy method. */
		if (method < 31) {
			method = UINT32_MAX;
		}
	}
	const char *path = NULL, *mode = NULL;
	int error = method == UINT32_MAX ? AEE_BAD_PARAMETER :
	    sns_wire_error(apps_std(sc & 0x1fffffffu, method, in, ni, out, no, &path, &mode));
	const char *name = method < sizeof(apps_std_methods) / sizeof(apps_std_methods[0]) ?
	    apps_std_methods[method] : "unknown";
	hakios_say("snsreg: apps_std %s sc=%#x in0=%u out0=%u path=%s mode=%s result=%#x\n",
	    name, sc, ni ? in[0].size : 0, no ? out[0].size : 0, path ? path : "-",
	    mode ? mode : "-", error);
	return error;
}
