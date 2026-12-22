#include <kern/kalloc.h>
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <miscfs/fat/fat_core.h>
#include <miscfs/fat/fat_nfc.h>
#include <sys/attr.h>
#include <sys/buf.h>
#include <sys/dirent.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/stat.h>
#include <sys/systm.h>
#include <sys/time.h>
#include <sys/ubc.h>
#include <sys/uio.h>
#include <sys/unistd.h>
#include <sys/vnode_internal.h>
#include <sys/xattr.h>
#include <vfs/vfs_support.h>
#include <vm/vm_pageout.h>
#include <sys/mman.h>

#define FAT_HASH_BUCKETS    128u
#define FAT_IO_CHUNK_MAX    (64u * 1024u)
#define FAT_NFC_NAME_MAX    (MAXNAMLEN + 1)

struct hakios_msdos_mount_args {
	user_addr_t fspec;
	uid_t uid;
	gid_t gid;
	mode_t mask;
	uint32_t flags;
	uint32_t magic;
	int seconds_west;
	char label[11];
};

struct fat_node {
	struct fat_mount *fn_mount;
	vnode_t fn_vp;
	struct fat_node_info fn_info;
	uint64_t fn_parent_ino;
	struct fat_node *fn_next;
	bool fn_attached;
	lck_mtx_t fn_write;
};

struct fat_mount {
	mount_t fm_mp;
	vnode_t fm_devvp;
	uint32_t fm_devblock;
	lck_mtx_t fm_lock;
	lck_mtx_t fm_namespace;
	uint64_t fm_write_epoch;
	struct fat_vol fm_vol;
	uid_t fm_uid;
	gid_t fm_gid;
	mode_t fm_mask;
	char fm_label[128];
	struct fat_node *fm_hash[FAT_HASH_BUCKETS];
};

static LCK_GRP_DECLARE(fat_lck_grp, "hakios_fat");
int (**fat_vnodeop_p)(void *);

static inline struct fat_mount *
fat_mp(mount_t mp)
{
	return (struct fat_mount *)vfs_fsprivate(mp);
}

static inline struct fat_node *
fat_vn(vnode_t vp)
{
	return (struct fat_node *)vnode_fsnode(vp);
}

static inline uint32_t
fat_hash_idx(uint64_t ino)
{
	return (uint32_t)((ino ^ (ino >> 24)) & (FAT_HASH_BUCKETS - 1u));
}

static int64_t
fat_now_sec(void)
{
	struct timespec ts;
	nanotime(&ts);
	return (int64_t)ts.tv_sec;
}

static void *
fat_kern_alloc(size_t len)
{
	return kalloc_data(len ? len : 1u, Z_WAITOK | Z_ZERO);
}

static void
fat_kern_free(void *ptr, size_t len)
{
	if (ptr != NULL) {
		kfree_data(ptr, len ? len : 1u);
	}
}

static int
fat_dev_rw(struct fat_mount *fm, bool is_write, uint64_t off, void *buf, size_t len)
{
	uint32_t bsz = fm->fm_devblock;
	if (bsz == 0u || (off % bsz) != 0u || (len % bsz) != 0u) {
		return EINVAL;
	}
	uint8_t *ptr = (uint8_t *)buf;
	while (len > 0u) {
		size_t chunk = len > FAT_IO_CHUNK_MAX ? FAT_IO_CHUNK_MAX : len;
		buf_t bp = buf_alloc(fm->fm_devvp);
		if (bp == NULL) {
			return ENOMEM;
		}
		buf_reset(bp, is_write ? B_WRITE : B_READ);
		buf_setblkno(bp, (daddr64_t)(off / bsz));
		buf_setlblkno(bp, (daddr64_t)(off / bsz));
		buf_setcount(bp, (uint32_t)chunk);
		buf_setsize(bp, (uint32_t)chunk);
		buf_setdataptr(bp, (uintptr_t)ptr);
		int error = VNOP_STRATEGY(bp);
		if (error == 0) {
			error = (int)buf_biowait(bp);
		}
		if (error == 0 && (buf_resid(bp) != 0 || buf_count(bp) != chunk)) {
			error = EIO;
		}
		buf_free(bp);
		if (error != 0) {
			return error;
		}
		ptr += chunk;
		off += chunk;
		len -= chunk;
	}
	return 0;
}

static int
fat_io_read(void *ctx, uint64_t off, void *buf, size_t len)
{
	return fat_dev_rw((struct fat_mount *)ctx, false, off, buf, len);
}

static int
fat_io_write(void *ctx, uint64_t off, const void *buf, size_t len)
{
	struct fat_mount *fm = ctx;
	fm->fm_write_epoch++;
	return fat_dev_rw(fm, true, off, (void *)(uintptr_t)buf, len);
}

static int
fat_io_sync(void *ctx)
{
	struct fat_mount *fm = (struct fat_mount *)ctx;
	return VNOP_IOCTL(fm->fm_devvp, DKIOCSYNCHRONIZECACHE, NULL, FWRITE, vfs_context_kernel());
}

static bool
fat_nfc_name(const struct componentname *cnp, char *buf, size_t bufsz, size_t *len)
{
	return cnp->cn_namelen > 0 &&
	    fat_nfc_compose(cnp->cn_nameptr, (size_t)cnp->cn_namelen, buf, bufsz, len);
}

static const char *
fat_disk_name(struct fat_vol *vol, const struct fat_node_info *dir,
    const struct componentname *cnp, char *buf, size_t bufsz, size_t *len)
{
	struct fat_node_info probe;
	*len = (size_t)cnp->cn_namelen;
	if (fat_lookup(vol, dir, cnp->cn_nameptr, *len, &probe) == ENOENT &&
	    fat_nfc_name(cnp, buf, bufsz, len)) {
		return buf;
	}
	*len = (size_t)cnp->cn_namelen;
	return cnp->cn_nameptr;
}

static int
fat_get_vnode(struct fat_mount *fm, const struct fat_node_info *info,
    uint64_t parent_ino, vnode_t dvp, struct componentname *cnp, vnode_t *vpp)
{
	uint32_t b = fat_hash_idx(info->ino);

retry:
	lck_mtx_lock(&fm->fm_lock);
	for (struct fat_node *fn = fm->fm_hash[b]; fn != NULL; fn = fn->fn_next) {
		if (fn->fn_info.ino == info->ino) {
			vnode_t vp = fn->fn_vp;
			uint32_t vid = vnode_vid(vp);
			lck_mtx_unlock(&fm->fm_lock);
			if (vnode_getwithvid(vp, vid) == 0) {
				*vpp = vp;
				return 0;
			}
			goto retry;
		}
	}
	lck_mtx_unlock(&fm->fm_lock);

	struct fat_node *fn = kalloc_type(struct fat_node, Z_WAITOK | Z_ZERO);
	if (fn == NULL) {
		return ENOMEM;
	}
	lck_mtx_init(&fn->fn_write, &fat_lck_grp, LCK_ATTR_NULL);
	fn->fn_mount = fm;
	fn->fn_info = *info;
	fn->fn_parent_ino = parent_ino;

	struct vnode_fsparam vfsp;
	bzero(&vfsp, sizeof(vfsp));
	vfsp.vnfs_mp = fm->fm_mp;
	vfsp.vnfs_vtype = info->is_dir ? VDIR : VREG;
	vfsp.vnfs_str = (fm->fm_vol.kind == FAT_KIND_EXFAT) ? "exfat" : "msdos";
	vfsp.vnfs_dvp = dvp;
	vfsp.vnfs_fsnode = fn;
	vfsp.vnfs_vops = fat_vnodeop_p;
	vfsp.vnfs_markroot = info->is_root ? 1 : 0;
	vfsp.vnfs_marksystem = 0;
	vfsp.vnfs_rdev = 0;
	vfsp.vnfs_filesize = (off_t)info->size;
	vfsp.vnfs_cnp = cnp;
	vfsp.vnfs_flags = (dvp != NULLVP && cnp != NULL) ? 0 : VNFS_NOCACHE;

	int error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &vfsp, &fn->fn_vp);
	if (error != 0) {
		lck_mtx_destroy(&fn->fn_write, &fat_lck_grp);
		kfree_type(struct fat_node, fn);
		return error;
	}
	vnode_settag(fn->fn_vp, VT_OTHER);

	lck_mtx_lock(&fm->fm_lock);
	for (struct fat_node *cur = fm->fm_hash[b]; cur != NULL; cur = cur->fn_next) {
		if (cur->fn_info.ino == info->ino) {
			vnode_t dup = cur->fn_vp;
			uint32_t vid = vnode_vid(dup);
			lck_mtx_unlock(&fm->fm_lock);
			vnode_recycle(fn->fn_vp);
			vnode_put(fn->fn_vp);
			if (vnode_getwithvid(dup, vid) == 0) {
				*vpp = dup;
				return 0;
			}
			goto retry;
		}
	}
	fn->fn_next = fm->fm_hash[b];
	fm->fm_hash[b] = fn;
	fn->fn_attached = true;
	lck_mtx_unlock(&fm->fm_lock);

	*vpp = fn->fn_vp;
	return 0;
}

static void
fat_detach_locked(struct fat_node *fn)
{
	struct fat_mount *fm = fn->fn_mount;
	uint32_t b = fat_hash_idx(fn->fn_info.ino);
	for (struct fat_node **pp = &fm->fm_hash[b]; *pp != NULL; pp = &(*pp)->fn_next) {
		if (*pp == fn) {
			*pp = fn->fn_next;
			break;
		}
	}
	fn->fn_attached = false;
}

static int
fat_mount_common(mount_t mp, vnode_t devvp, user_addr_t data,
    vfs_context_t ctx, enum fat_kind expected_kind)
{
	if (vfs_flags(mp) & MNT_UPDATE) {
		return ENOTSUP;
	}
	if (devvp == NULLVP) {
		return EINVAL;
	}

	struct hakios_msdos_mount_args args;
	bzero(&args, sizeof(args));
	args.uid = 501;
	args.gid = 501;
	args.mask = 0755;
	if (data != USER_ADDR_NULL && !vfs_iskernelmount(mp)) {
		int cerr = copyin(data, &args, sizeof(args));
		if (cerr != 0) {
			return cerr;
		}
	}

	uint32_t devblock = 0, physical = 0;
	uint64_t blocks = 0;
	int err = VNOP_IOCTL(devvp, DKIOCGETBLOCKSIZE, (caddr_t)&devblock, 0, ctx);
	if (err) return err;
	err = VNOP_IOCTL(devvp, DKIOCGETBLOCKCOUNT, (caddr_t)&blocks, 0, ctx);
	if (err) return err;
	if (devblock < 512 || devblock > 4096 || (devblock & (devblock - 1)) ||
	    !blocks || blocks > UINT64_MAX / devblock) return EINVAL;
	if (VNOP_IOCTL(devvp, DKIOCGETPHYSICALBLOCKSIZE, (caddr_t)&physical, 0, ctx) ||
	    physical < devblock) physical = devblock;
	err = buf_invalidateblks(devvp, BUF_WRITE_DATA, 0, 0);
	if (err) return err;

	struct fat_mount *fm = kalloc_type(struct fat_mount, Z_WAITOK | Z_ZERO);
	if (fm == NULL) {
		return ENOMEM;
	}
	fm->fm_mp = mp;
	fm->fm_devvp = devvp;
	fm->fm_devblock = devblock;
	fm->fm_uid = args.uid;
	fm->fm_gid = args.gid;
	fm->fm_mask = args.mask ? (args.mask & 0777) : 0755;
	lck_mtx_init(&fm->fm_namespace, &fat_lck_grp, LCK_ATTR_NULL);
	lck_mtx_init(&fm->fm_lock, &fat_lck_grp, LCK_ATTR_NULL);

	struct fat_io io = {
		.ctx = fm,
		.read = fat_io_read,
		.write = fat_io_write,
		.sync = fat_io_sync,
		.alloc = fat_kern_alloc,
		.free = fat_kern_free,
		.block_size = physical,
		.device_bytes = blocks * devblock,
	};
	bool rdonly = vfs_isrdonly(mp) != 0;
	int error = fat_mount(&fm->fm_vol, &io, expected_kind, rdonly);
	if (!error && !rdonly) {
		error = fat_sync(&fm->fm_vol);
		if (error) fat_unmount(&fm->fm_vol);
	}
	if (error != 0) {
		lck_mtx_destroy(&fm->fm_namespace, &fat_lck_grp);
		lck_mtx_destroy(&fm->fm_lock, &fat_lck_grp);
		kfree_type(struct fat_mount, fm);
		return error;
	}

	strlcpy(fm->fm_label, fm->fm_vol.volume_label[0] ? fm->fm_vol.volume_label : "USB",
	    sizeof(fm->fm_label));
	vfs_setfsprivate(mp, fm);
	vfs_getnewfsid(mp);
	vfs_setlocklocal(mp);
	vfs_setioattr(mp, &(struct vfsioattr){
		.io_maxreadcnt = FAT_IO_CHUNK_MAX,
		.io_maxwritecnt = FAT_IO_CHUNK_MAX,
		.io_segreadcnt = 16,
		.io_segwritecnt = 16,
		.io_maxsegreadsize = FAT_IO_CHUNK_MAX,
		.io_maxsegwritesize = FAT_IO_CHUNK_MAX,
		.io_devblocksize = devblock,
	});
	return 0;
}

static int
msdos_vfs_mount(mount_t mp, vnode_t devvp, user_addr_t data, vfs_context_t ctx)
{
	return fat_mount_common(mp, devvp, data, ctx, FAT_KIND_ANY);
}

static int
exfat_vfs_mount(mount_t mp, vnode_t devvp, user_addr_t data, vfs_context_t ctx)
{
	return fat_mount_common(mp, devvp, data, ctx, FAT_KIND_EXFAT);
}

static int
fat_push(vnode_t vp, void *ctx)
{
	int *error = ctx;
	if (vnode_isreg(vp)) {
		off_t size = ubc_getsize(vp);
		if (size > 0) *error = ubc_msync(vp, 0, size, NULL, UBC_PUSHDIRTY | UBC_SYNC);
	}
	return *error ? VNODE_RETURNED_DONE : VNODE_RETURNED;
}

static int
fat_flush(mount_t mp)
{
	struct fat_mount *fm = fat_mp(mp);
	if (!fm || fm->fm_vol.read_only) return 0;
	int error = 0;
	int err = vnode_iterate(mp, VNODE_WAIT, fat_push, &error);
	if (err || error) return err ? err : error;
	lck_mtx_lock(&fm->fm_lock);
	error = fm->fm_vol.dirty ? fat_sync(&fm->fm_vol) : fm->fm_vol.io_error;
	lck_mtx_unlock(&fm->fm_lock);
	return error;
}

static int
fat_vfs_unmount(mount_t mp, int mntflags, __unused vfs_context_t ctx)
{
	struct fat_mount *fm = fat_mp(mp);
	bool force = (mntflags & MNT_FORCE) != 0;
	int error = force ? 0 : fat_flush(mp);
	if (error) return error;
	error = vflush(mp, NULLVP, force ? FORCECLOSE : 0);
	if (error != 0) {
		return error;
	}
	if (fm != NULL) {
		lck_mtx_lock(&fm->fm_lock);
		if (!force && !fm->fm_vol.read_only) error = fat_sync(&fm->fm_vol);
		if (error) {
			lck_mtx_unlock(&fm->fm_lock);
			return error;
		}
		fat_discard(&fm->fm_vol);
		lck_mtx_unlock(&fm->fm_lock);
		vfs_setfsprivate(mp, NULL);
		lck_mtx_destroy(&fm->fm_namespace, &fat_lck_grp);
		lck_mtx_destroy(&fm->fm_lock, &fat_lck_grp);
		kfree_type(struct fat_mount, fm);
	}
	return 0;
}

static int
fat_vfs_root(mount_t mp, vnode_t *vpp, __unused vfs_context_t ctx)
{
	struct fat_mount *fm = fat_mp(mp);
	struct fat_node_info root;
	fat_root_info(&fm->fm_vol, &root);
	return fat_get_vnode(fm, &root, FAT_ROOT_INO, NULLVP, NULL, vpp);
}

static int
fat_vfs_getattr(mount_t mp, struct vfs_attr *fsap, __unused vfs_context_t ctx)
{
	struct fat_mount *fm = fat_mp(mp);
	uint32_t bsize = fm->fm_vol.cluster_size;
	uint64_t blocks = fm->fm_vol.cluster_count;
	uint64_t bfree = fm->fm_vol.free_clusters;
	uint32_t serial = fm->fm_vol.volume_serial;

	VFSATTR_RETURN(fsap, f_bsize, bsize);
	VFSATTR_RETURN(fsap, f_iosize, bsize);
	VFSATTR_RETURN(fsap, f_blocks, blocks);
	VFSATTR_RETURN(fsap, f_bfree, bfree);
	VFSATTR_RETURN(fsap, f_bavail, bfree);
	VFSATTR_RETURN(fsap, f_bused, blocks > bfree ? blocks - bfree : 0u);
	VFSATTR_RETURN(fsap, f_files, 0u);
	VFSATTR_RETURN(fsap, f_ffree, 0u);

	if (VFSATTR_IS_ACTIVE(fsap, f_capabilities)) {
		vol_capabilities_attr_t *cap = &fsap->f_capabilities;
		bzero(cap, sizeof(*cap));
		cap->capabilities[VOL_CAPABILITIES_FORMAT] =
		    VOL_CAP_FMT_CASE_PRESERVING |
		    VOL_CAP_FMT_64BIT_OBJECT_IDS |
		    VOL_CAP_FMT_FAST_STATFS |
		    VOL_CAP_FMT_NO_ROOT_TIMES |
		    VOL_CAP_FMT_HIDDEN_FILES |
		    (fm->fm_vol.kind == FAT_KIND_EXFAT ? VOL_CAP_FMT_2TB_FILESIZE : 0);
		cap->valid[VOL_CAPABILITIES_FORMAT] =
		    VOL_CAP_FMT_PERSISTENTOBJECTIDS |
		    VOL_CAP_FMT_SYMBOLICLINKS |
		    VOL_CAP_FMT_HARDLINKS |
		    VOL_CAP_FMT_JOURNAL |
		    VOL_CAP_FMT_JOURNAL_ACTIVE |
		    VOL_CAP_FMT_NO_ROOT_TIMES |
		    VOL_CAP_FMT_SPARSE_FILES |
		    VOL_CAP_FMT_ZERO_RUNS |
		    VOL_CAP_FMT_CASE_SENSITIVE |
		    VOL_CAP_FMT_CASE_PRESERVING |
		    VOL_CAP_FMT_64BIT_OBJECT_IDS |
		    VOL_CAP_FMT_FAST_STATFS |
		    VOL_CAP_FMT_2TB_FILESIZE |
		    VOL_CAP_FMT_HIDDEN_FILES |
		    VOL_CAP_FMT_PATH_FROM_ID;
		cap->capabilities[VOL_CAPABILITIES_INTERFACES] =
		    VOL_CAP_INT_ADVLOCK |
		    VOL_CAP_INT_FLOCK;
		cap->valid[VOL_CAPABILITIES_INTERFACES] =
		    VOL_CAP_INT_SEARCHFS |
		    VOL_CAP_INT_NFSEXPORT |
		    VOL_CAP_INT_READDIRATTR |
		    VOL_CAP_INT_EXCHANGEDATA |
		    VOL_CAP_INT_COPYFILE |
		    VOL_CAP_INT_ALLOCATE |
		    VOL_CAP_INT_VOL_RENAME |
		    VOL_CAP_INT_ADVLOCK |
		    VOL_CAP_INT_FLOCK |
		    VOL_CAP_INT_EXTENDED_ATTR;
		VFSATTR_SET_SUPPORTED(fsap, f_capabilities);
	}
	if (VFSATTR_IS_ACTIVE(fsap, f_uuid)) {
		uint8_t *u = fsap->f_uuid;
		memcpy(u, "HKFT", 4u);
		memcpy(u + 4u, &serial, sizeof(serial));
		memcpy(u + 8u, &blocks, sizeof(uint32_t));
		memcpy(u + 12u, &bsize, sizeof(bsize));
		u[6] = (uint8_t)((u[6] & 0x0fu) | 0x30u);
		u[8] = (uint8_t)((u[8] & 0x3fu) | 0x80u);
		VFSATTR_SET_SUPPORTED(fsap, f_uuid);
	}
	if (VFSATTR_IS_ACTIVE(fsap, f_vol_name)) {
		strlcpy(fsap->f_vol_name, fm->fm_label, MAXPATHLEN);
		VFSATTR_SET_SUPPORTED(fsap, f_vol_name);
	}
	return 0;
}

static int
fat_vfs_sync(mount_t mp, __unused int waitfor, __unused vfs_context_t ctx)
{
	return fat_flush(mp);
}

static int
fat_vfs_init(__unused struct vfsconf *vfsc)
{
	return 0;
}

struct fat_dir_scan {
	struct fat_vol vol;
	struct fat_node_info info;
	uint64_t parent_ino;
	uint64_t write_epoch;
	uint8_t *root_cache;
};

static int
fat_dir_scan_begin(struct fat_node *fn, struct fat_dir_scan **out)
{
	struct fat_mount *fm = fn->fn_mount;
	struct fat_dir_scan *scan = kalloc_data(sizeof(*scan), Z_WAITOK | Z_ZERO);
	if (!scan) return ENOMEM;
	if (vnode_isvroot(fn->fn_vp)) {
		scan->root_cache = kalloc_data(FAT_ROOT_CACHE_SIZE, Z_WAITOK);
	}
	lck_mtx_lock(&fm->fm_lock);
	int error = !fn->fn_attached ? ESTALE : fm->fm_vol.io_error;
	if (!error) {
		scan->vol = fm->fm_vol;
		scan->info = fn->fn_info;
		scan->parent_ino = fn->fn_parent_ino;
		scan->write_epoch = fm->fm_write_epoch;
		scan->vol.scan_fat = NULL;
		scan->vol.root_cache = NULL;
		if (scan->info.is_root && scan->root_cache && fm->fm_vol.root_cache) {
			memcpy(scan->root_cache, fm->fm_vol.root_cache,
			    fm->fm_vol.root_cache_entries * FAT_DIRENT_SIZE);
			scan->vol.root_cache = scan->root_cache;
		}
	}
	lck_mtx_unlock(&fm->fm_lock);
	if (error) {
		if (scan->root_cache) kfree_data(scan->root_cache, FAT_ROOT_CACHE_SIZE);
		kfree_data(scan, sizeof(*scan));
		return error;
	}
	*out = scan;
	return 0;
}

static int
fat_dir_scan_end(struct fat_node *fn, struct fat_dir_scan *scan, int error)
{
	struct fat_mount *fm = fn->fn_mount;
	lck_mtx_lock(&fm->fm_lock);
	if (!fn->fn_attached) {
		error = ESTALE;
	} else if (scan->write_epoch != fm->fm_write_epoch) {
		error = EAGAIN;
	} else if (fm->fm_vol.io_error) {
		error = fm->fm_vol.io_error;
	} else if (scan->vol.io_error) {
		fm->fm_vol.io_error = scan->vol.io_error;
		error = scan->vol.io_error;
	} else if (scan->vol.root_cache && fm->fm_vol.root_cache &&
	    scan->vol.root_cache_entries >= fm->fm_vol.root_cache_entries) {
		memcpy(fm->fm_vol.root_cache, scan->root_cache,
		    scan->vol.root_cache_entries * FAT_DIRENT_SIZE);
		fm->fm_vol.root_cache_entries = scan->vol.root_cache_entries;
		fm->fm_vol.root_cache_eof |= scan->vol.root_cache_eof;
	}
	lck_mtx_unlock(&fm->fm_lock);
	if (scan->root_cache) kfree_data(scan->root_cache, FAT_ROOT_CACHE_SIZE);
	kfree_data(scan, sizeof(*scan));
	return error;
}

static int
fat_vnop_lookup(struct vnop_lookup_args *ap)
{
	vnode_t dvp = ap->a_dvp;
	struct componentname *cnp = ap->a_cnp;
	struct fat_node *dn = fat_vn(dvp);
	struct fat_mount *fm = dn->fn_mount;
	*ap->a_vpp = NULLVP;

	if (!vnode_isdir(dvp)) {
		return ENOTDIR;
	}
	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		int err = vnode_get(dvp);
		if (err == 0) *ap->a_vpp = dvp;
		return err;
	}
	if (cnp->cn_flags & ISDOTDOT) {
		if (vnode_isvroot(dvp)) {
			int err = vnode_get(dvp);
			if (err == 0) *ap->a_vpp = dvp;
			return err;
		}
		vnode_t parent = vnode_getparent(dvp);
		if (parent != NULLVP) {
			*ap->a_vpp = parent;
			return 0;
		}
		return ESTALE;
	}

	struct fat_node_info found;
	char nfc[FAT_NFC_NAME_MAX];
	size_t nfc_len = 0u;
	struct fat_dir_scan *scan;
	int error = fat_dir_scan_begin(dn, &scan);
	if (error) return error;
	error = fat_lookup(&scan->vol, &scan->info, cnp->cn_nameptr,
	    (size_t)cnp->cn_namelen, &found);
	if (error == ENOENT && fat_nfc_name(cnp, nfc, sizeof(nfc), &nfc_len)) {
		error = fat_lookup(&scan->vol, &scan->info, nfc, nfc_len, &found);
	}
	uint64_t parent_ino = scan->info.ino;
	lck_mtx_lock(&fm->fm_namespace);
	error = fat_dir_scan_end(dn, scan, error);
	if (!error) error = fat_get_vnode(fm, &found, parent_ino, dvp, cnp, ap->a_vpp);
	lck_mtx_unlock(&fm->fm_namespace);
	if (error == ENOENT) {
		if ((cnp->cn_nameiop == CREATE || cnp->cn_nameiop == RENAME) &&
		    (cnp->cn_flags & ISLASTCN)) {
			if (fm->fm_vol.read_only) {
				return EROFS;
			}
			return EJUSTRETURN;
		}
		return ENOENT;
	}
	return error;
}

static int
fat_vnop_open(struct vnop_open_args *ap)
{
	struct fat_node *fn = fat_vn(ap->a_vp);
	struct fat_mount *fm = fn->fn_mount;
	lck_mtx_lock(&fm->fm_lock);
	int error = fn->fn_attached ? fm->fm_vol.io_error : ESTALE;
	if (!error && (ap->a_mode & (FWRITE | O_TRUNC))) {
		if (fm->fm_vol.read_only) error = EROFS;
		else if (fn->fn_info.attr & FAT_ATTR_READ_ONLY) error = EACCES;
	}
	lck_mtx_unlock(&fm->fm_lock);
	return error;
}

static int
fat_vnop_close(__unused struct vnop_close_args *ap)
{
	return 0;
}

static void
fat_fill_attr(struct fat_mount *fm, const struct fat_node_info *info,
    uint64_t parent_ino, struct vnode_attr *vap)
{
	uint32_t csize = fm->fm_vol.cluster_size;
	mode_t mode = fm->fm_mask;
	if (!info->is_dir) {
		mode &= (mode_t)~0111;
	}
	if ((info->attr & FAT_ATTR_READ_ONLY) != 0u || fm->fm_vol.read_only) {
		mode &= (mode_t)~0222;
	}

	uint64_t alloc = info->size == 0u ? 0u :
	    ((info->size + csize - 1u) / csize) * csize;

	vap->va_vaflags |= VA_64BITOBJIDS;
	VATTR_RETURN(vap, va_type, info->is_dir ? VDIR : VREG);
	VATTR_RETURN(vap, va_mode, mode);
	VATTR_RETURN(vap, va_nlink, info->is_dir ? 2u : 1u);
	VATTR_RETURN(vap, va_uid, fm->fm_uid);
	VATTR_RETURN(vap, va_gid, fm->fm_gid);
	VATTR_RETURN(vap, va_data_size, info->size);
	VATTR_RETURN(vap, va_total_size, info->size);
	VATTR_RETURN(vap, va_data_alloc, alloc);
	VATTR_RETURN(vap, va_total_alloc, alloc);
	VATTR_RETURN(vap, va_iosize, csize);
	VATTR_RETURN(vap, va_fileid, info->ino);
	VATTR_RETURN(vap, va_linkid, info->ino);
	VATTR_RETURN(vap, va_parentid, parent_ino);
	fsid_t fsid = vfs_statfs(fm->fm_mp)->f_fsid;
	VATTR_RETURN(vap, va_fsid, fsid.val[0]);
	VATTR_RETURN(vap, va_fsid64, fsid);
	VATTR_RETURN(vap, va_flags, (info->attr & FAT_ATTR_HIDDEN) ? UF_HIDDEN : 0u);
	VATTR_RETURN(vap, va_gen, 1u);
	VATTR_RETURN(vap, va_filerev, 1u);

	struct timespec ts_c = { .tv_sec = (time_t)info->ctime_sec, .tv_nsec = 0 };
	struct timespec ts_m = { .tv_sec = (time_t)info->mtime_sec, .tv_nsec = 0 };
	struct timespec ts_a = { .tv_sec = (time_t)info->atime_sec, .tv_nsec = 0 };
	VATTR_RETURN(vap, va_create_time, ts_c);
	VATTR_RETURN(vap, va_modify_time, ts_m);
	VATTR_RETURN(vap, va_change_time, ts_m);
	VATTR_RETURN(vap, va_access_time, ts_a);
}

static int
fat_vnop_getattr(struct vnop_getattr_args *ap)
{
	struct fat_node *fn = fat_vn(ap->a_vp);
	struct fat_mount *fm = fn->fn_mount;
	lck_mtx_lock(&fm->fm_lock);
	struct fat_node_info info = fn->fn_info;
	uint64_t parent_ino = fn->fn_parent_ino;
	lck_mtx_unlock(&fm->fm_lock);
	fat_fill_attr(fm, &info, parent_ino, ap->a_vap);
	return 0;
}

static int
fat_vnop_setattr(struct vnop_setattr_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct fat_node *fn = fat_vn(vp);
	struct fat_mount *fm = fn->fn_mount;
	struct vnode_attr *vap = ap->a_vap;

	if (fm->fm_vol.read_only) {
		return EROFS;
	}
	int error = 0;
	if (VATTR_IS_ACTIVE(vap, va_data_size)) {
		if (vnode_isdir(vp)) {
			return EISDIR;
		}
		lck_mtx_lock(&fn->fn_write);
		lck_mtx_lock(&fm->fm_lock);
		error = !fn->fn_attached ? ESTALE : fat_truncate(&fm->fm_vol, &fn->fn_info, vap->va_data_size, fat_now_sec());
		uint64_t new_sz = fn->fn_info.size;
		lck_mtx_unlock(&fm->fm_lock);
		if (!error) error = ubc_setsize_ex(vp, (off_t)new_sz, 0);
		lck_mtx_unlock(&fn->fn_write);
		if (error) return error;
		VATTR_SET_SUPPORTED(vap, va_data_size);
	}
	if (VATTR_IS_ACTIVE(vap, va_modify_time) || VATTR_IS_ACTIVE(vap, va_access_time)) {
		int64_t mt = VATTR_IS_ACTIVE(vap, va_modify_time) ? (int64_t)vap->va_modify_time.tv_sec : 0;
		int64_t at = VATTR_IS_ACTIVE(vap, va_access_time) ? (int64_t)vap->va_access_time.tv_sec : 0;
		lck_mtx_lock(&fm->fm_lock);
		error = !fn->fn_attached ? ESTALE : fat_set_times(&fm->fm_vol, &fn->fn_info, mt, at);
		lck_mtx_unlock(&fm->fm_lock);
		if (error != 0) {
			return error;
		}
		if (VATTR_IS_ACTIVE(vap, va_modify_time)) VATTR_SET_SUPPORTED(vap, va_modify_time);
		if (VATTR_IS_ACTIVE(vap, va_access_time)) VATTR_SET_SUPPORTED(vap, va_access_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_mode)) VATTR_SET_SUPPORTED(vap, va_mode);
	if (VATTR_IS_ACTIVE(vap, va_uid)) VATTR_SET_SUPPORTED(vap, va_uid);
	if (VATTR_IS_ACTIVE(vap, va_gid)) VATTR_SET_SUPPORTED(vap, va_gid);
	if (VATTR_IS_ACTIVE(vap, va_flags)) VATTR_SET_SUPPORTED(vap, va_flags);
	if (VATTR_IS_ACTIVE(vap, va_create_time)) VATTR_SET_SUPPORTED(vap, va_create_time);
	return 0;
}

static int
fat_vnop_read(struct vnop_read_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct fat_node *fn = fat_vn(vp);
	struct fat_mount *fm = fn->fn_mount;

	if (vnode_isdir(vp)) return EISDIR;
	if (!vnode_isreg(vp)) return EINVAL;
	if (uio_offset(uio) < 0) return EINVAL;
	if (uio_resid(uio) == 0) return 0;

	uint8_t *kbuf = kalloc_data(FAT_IO_CHUNK_MAX, Z_WAITOK);
	if (kbuf == NULL) return ENOMEM;

	int error = 0;
	while (uio_resid(uio) > 0) {
		size_t want = (size_t)uio_resid(uio);
		if (want > FAT_IO_CHUNK_MAX) want = FAT_IO_CHUNK_MAX;
		size_t got = 0u;
		lck_mtx_lock(&fm->fm_lock);
		error = !fn->fn_attached ? ESTALE : fat_read_file(&fm->fm_vol, &fn->fn_info, (uint64_t)uio_offset(uio),
		    kbuf, want, &got);
		lck_mtx_unlock(&fm->fm_lock);
		if (error != 0 || got == 0u) {
			break;
		}
		error = uiomove((caddr_t)kbuf, (int)got, uio);
		if (error != 0) {
			break;
		}
	}
	kfree_data(kbuf, FAT_IO_CHUNK_MAX);
	return error;
}

static int
fat_vnop_write(struct vnop_write_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct fat_node *fn = fat_vn(vp);
	struct fat_mount *fm = fn->fn_mount;

	if (fm->fm_vol.read_only) return EROFS;
	if (vnode_isdir(vp)) return EISDIR;
	if (!vnode_isreg(vp)) return EINVAL;
	if (uio_resid(uio) == 0) return 0;

	if (uio_offset(uio) < 0 && !(ap->a_ioflag & IO_APPEND)) return EINVAL;
	uint8_t *kbuf = kalloc_data(FAT_IO_CHUNK_MAX, Z_WAITOK);
	if (!kbuf) return ENOMEM;
	lck_mtx_lock(&fn->fn_write);
	if (ap->a_ioflag & IO_APPEND) {
		lck_mtx_lock(&fm->fm_lock);
		uio_setoffset(uio, (off_t)fn->fn_info.size);
		lck_mtx_unlock(&fm->fm_lock);
	}
	int error = 0;
	uio_t copy = uio_duplicate(uio);
	if (!copy) error = ENOMEM;
	while (!error && uio_resid(uio) > 0) {
		uio_update(uio, 0);
		size_t want = uio_curriovlen(uio);
		if (want > FAT_IO_CHUNK_MAX) want = FAT_IO_CHUNK_MAX;
		off_t pos = uio_offset(uio);
		if (!want || want > (uint64_t)INT64_MAX - pos) {
			error = EFBIG;
			break;
		}
		error = uiomove((caddr_t)kbuf, (int)want, copy);
		if (!error) error = ubc_msync(vp, pos, pos + want, NULL, UBC_PUSHDIRTY | UBC_SYNC);
		if (error) break;
		size_t written = 0;
		lck_mtx_lock(&fm->fm_lock);
		error = !fn->fn_attached ? ESTALE : fat_write_file(&fm->fm_vol, &fn->fn_info,
		    (uint64_t)pos, kbuf, want, &written, fat_now_sec());
		off_t size = (off_t)fn->fn_info.size;
		lck_mtx_unlock(&fm->fm_lock);
		if (error) break;
		uio_update(uio, written);
		error = ubc_setsize_ex(vp, size, 0);
		if (!error) error = ubc_msync(vp, pos, pos + written, NULL,
		    UBC_PUSHDIRTY | UBC_SYNC | UBC_INVALIDATE);
	}
	if (!error && (ap->a_ioflag & IO_SYNC)) {
		lck_mtx_lock(&fm->fm_lock);
		error = fat_sync(&fm->fm_vol);
		lck_mtx_unlock(&fm->fm_lock);
	}
	if (copy) uio_free(copy);
	lck_mtx_unlock(&fn->fn_write);
	kfree_data(kbuf, FAT_IO_CHUNK_MAX);
	return error;
}

static int
fat_vnop_pagein(struct vnop_pagein_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct fat_node *fn = fat_vn(vp);
	struct fat_mount *fm = fn->fn_mount;
	upl_t upl = ap->a_pl;
	upl_offset_t upl_offset = ap->a_pl_offset;
	off_t offset = ap->a_f_offset;
	vm_offset_t address = 0;
	int error = 0;

	if (!upl || !ap->a_size || upl_offset > upl_get_size(upl) ||
	    ap->a_size > upl_get_size(upl) - upl_offset) return EINVAL;
	if (offset < 0 || (offset & PAGE_MASK_64) || (ap->a_size & PAGE_MASK) ||
	    (upl_offset & PAGE_MASK)) {
		error = EINVAL;
	} else if (ubc_upl_map(upl, &address) != KERN_SUCCESS) {
		error = ENOMEM;
	}
	if (error != 0) {
		if (!(ap->a_flags & UPL_NOCOMMIT)) {
			ubc_upl_abort_range(upl, upl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_FREE_ON_EMPTY | UPL_ABORT_ERROR);
		}
		return error;
	}

	uint8_t *dst = (uint8_t *)address + upl_offset;
	size_t got = 0u;
	lck_mtx_lock(&fm->fm_lock);
	error = !fn->fn_attached ? ESTALE : (uint64_t)offset >= fn->fn_info.size ? EFAULT :
	    fat_read_file(&fm->fm_vol, &fn->fn_info, (uint64_t)offset, dst,
	    (size_t)ap->a_size, &got);
	lck_mtx_unlock(&fm->fm_lock);
	if (error == 0 && got < (size_t)ap->a_size) {
		bzero(dst + got, (size_t)ap->a_size - got);
	}
	ubc_upl_unmap(upl);

	if (!(ap->a_flags & UPL_NOCOMMIT)) {
		if (error != 0) {
			ubc_upl_abort_range(upl, upl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_FREE_ON_EMPTY | UPL_ABORT_ERROR);
		} else {
			ubc_upl_commit_range(upl, upl_offset, (upl_size_t)ap->a_size,
			    UPL_COMMIT_CLEAR_DIRTY | UPL_COMMIT_FREE_ON_EMPTY);
		}
	}
	return error;
}

static int
fat_vnop_pageout(struct vnop_pageout_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct fat_node *fn = fat_vn(vp);
	struct fat_mount *fm = fn->fn_mount;
	upl_t upl = ap->a_pl;
	upl_offset_t upl_offset = ap->a_pl_offset;
	off_t offset = ap->a_f_offset;
	vm_offset_t address = 0;
	int error = 0;

	if (!upl || !ap->a_size || upl_offset > upl_get_size(upl) ||
	    ap->a_size > upl_get_size(upl) - upl_offset) return EINVAL;
	if (offset < 0 || (offset & PAGE_MASK_64) || (ap->a_size & PAGE_MASK) ||
	    (upl_offset & PAGE_MASK)) {
		error = EINVAL;
	} else if (fm->fm_vol.read_only) {
		error = EROFS;
	} else if (ubc_upl_map(upl, &address) != KERN_SUCCESS) {
		error = ENOMEM;
	}
	if (error != 0) {
		if (!(ap->a_flags & UPL_NOCOMMIT)) {
			ubc_upl_abort_range(upl, upl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_FREE_ON_EMPTY);
		}
		return error;
	}

	lck_mtx_lock(&fm->fm_lock);
	uint64_t fsize = fn->fn_info.size;
	if (!fn->fn_attached) {
		error = ESTALE;
	} else if ((uint64_t)offset < fsize) {
		size_t want = (size_t)ap->a_size;
		if ((uint64_t)want > fsize - (uint64_t)offset) {
			want = (size_t)(fsize - (uint64_t)offset);
		}
		error = fat_write_file(&fm->fm_vol, &fn->fn_info, (uint64_t)offset,
		    (const uint8_t *)address + upl_offset, want, NULL, fat_now_sec());
	}
	lck_mtx_unlock(&fm->fm_lock);
	ubc_upl_unmap(upl);

	if (!(ap->a_flags & UPL_NOCOMMIT)) {
		if (error != 0) {
			ubc_upl_abort_range(upl, upl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_FREE_ON_EMPTY);
		} else {
			ubc_upl_commit_range(upl, upl_offset, (upl_size_t)ap->a_size,
			    UPL_COMMIT_CLEAR_DIRTY | UPL_COMMIT_FREE_ON_EMPTY);
		}
	}
	return error;
}

static int
fat_vnop_create_common(vnode_t dvp, struct componentname *cnp, bool is_dir, vnode_t *vpp)
{
	struct fat_node *dn = fat_vn(dvp);
	struct fat_mount *fm = dn->fn_mount;
	if (fm->fm_vol.read_only) return EROFS;

	struct fat_node_info created;
	char nfc[FAT_NFC_NAME_MAX];
	size_t nfc_len = 0u;
	const char *name = cnp->cn_nameptr;
	size_t name_len = (size_t)cnp->cn_namelen;
	if (fat_nfc_name(cnp, nfc, sizeof(nfc), &nfc_len)) {
		name = nfc;
		name_len = nfc_len;
	}
	lck_mtx_lock(&fm->fm_namespace);
	lck_mtx_lock(&fm->fm_lock);
	int error = !dn->fn_attached ? ESTALE : fat_create(&fm->fm_vol, &dn->fn_info, name, name_len,
	    is_dir, fat_now_sec(), &created);
	lck_mtx_unlock(&fm->fm_lock);
	if (!error) {
		cache_purge_negatives(dvp);
		error = fat_get_vnode(fm, &created, dn->fn_info.ino, dvp, cnp, vpp);
	}
	lck_mtx_unlock(&fm->fm_namespace);
	return error;
}

static int
fat_vnop_create(struct vnop_create_args *ap)
{
	return fat_vnop_create_common(ap->a_dvp, ap->a_cnp, false, ap->a_vpp);
}

static int
fat_vnop_mkdir(struct vnop_mkdir_args *ap)
{
	return fat_vnop_create_common(ap->a_dvp, ap->a_cnp, true, ap->a_vpp);
}

static int
fat_vnop_remove_common(vnode_t dvp, vnode_t vp, struct componentname *cnp, bool is_dir)
{
	struct fat_node *dn = fat_vn(dvp);
	struct fat_mount *fm = dn->fn_mount;
	if (fm->fm_vol.read_only) return EROFS;

	struct fat_node *fn = fat_vn(vp);
	char nfc[FAT_NFC_NAME_MAX];
	lck_mtx_lock(&fm->fm_namespace);
	lck_mtx_lock(&fm->fm_lock);
	size_t name_len = (size_t)cnp->cn_namelen;
	const char *name = fat_disk_name(&fm->fm_vol, &dn->fn_info, cnp, nfc, sizeof(nfc), &name_len);
	struct fat_node_info current;
	int error = !dn->fn_attached || !fn->fn_attached ? ESTALE :
	    fat_lookup(&fm->fm_vol, &dn->fn_info, name, name_len, &current);
	if (!error && current.ino != fn->fn_info.ino) error = ESTALE;
	if (!error && vnode_isinuse(vp, 0)) error = EBUSY;
	if (!error) error = fat_unlink(&fm->fm_vol, &dn->fn_info, name, name_len, is_dir);
	if (!error) fat_detach_locked(fn);
	lck_mtx_unlock(&fm->fm_lock);
	if (!error) {
		cache_purge(vp);
		cache_purge(dvp);
		vnode_recycle(vp);
	}
	lck_mtx_unlock(&fm->fm_namespace);
	return error;
}

static int
fat_vnop_remove(struct vnop_remove_args *ap)
{
	return fat_vnop_remove_common(ap->a_dvp, ap->a_vp, ap->a_cnp, false);
}

static int
fat_vnop_rmdir(struct vnop_rmdir_args *ap)
{
	return fat_vnop_remove_common(ap->a_dvp, ap->a_vp, ap->a_cnp, true);
}

static int
fat_vnop_rename(struct vnop_rename_args *ap)
{
	struct fat_node *fdn = fat_vn(ap->a_fdvp);
	struct fat_node *tdn = fat_vn(ap->a_tdvp);
	struct fat_mount *fm = fdn->fn_mount;
	if (fm->fm_vol.read_only) return EROFS;
	if (tdn->fn_mount != fm) return EXDEV;

	struct fat_node *fn = fat_vn(ap->a_fvp);
	struct fat_node *tn = ap->a_tvp ? fat_vn(ap->a_tvp) : NULL;
	struct componentname *from = ap->a_fcnp, *to = ap->a_tcnp;
	char from_nfc[FAT_NFC_NAME_MAX];
	char to_nfc[FAT_NFC_NAME_MAX];
	size_t to_len = 0u;
	const char *to_name = to_nfc;
	if (!fat_nfc_name(to, to_nfc, sizeof(to_nfc), &to_len)) {
		to_name = to->cn_nameptr;
		to_len = (size_t)to->cn_namelen;
	}
	lck_mtx_lock(&fm->fm_namespace);
	lck_mtx_lock(&fm->fm_lock);
	size_t from_len = (size_t)from->cn_namelen;
	const char *from_name = fat_disk_name(&fm->fm_vol, &fdn->fn_info, from, from_nfc, sizeof(from_nfc), &from_len);
	struct fat_node_info current;
	int error = !fdn->fn_attached || !tdn->fn_attached || !fn->fn_attached ? ESTALE :
	    fat_lookup(&fm->fm_vol, &fdn->fn_info, from_name, from_len, &current);
	if (!error && current.ino != fn->fn_info.ino) error = ESTALE;
	if (!error) {
		error = fat_lookup(&fm->fm_vol, &tdn->fn_info, to_name, to_len, &current);
		if (!error && (!tn || !tn->fn_attached || tn->fn_info.ino != current.ino)) error = ESTALE;
		if (error == ENOENT && !tn) error = 0;
	}
	if (!error && tn && tn != fn && vnode_isinuse(ap->a_tvp, 0)) error = EBUSY;
	if (!error && tn != fn) {
		error = fat_rename(&fm->fm_vol, &fdn->fn_info, from_name, from_len,
		    &tdn->fn_info, to_name, to_len, fat_now_sec());
		if (!error) {
			if (tn) fat_detach_locked(tn);
			fat_detach_locked(fn);
			error = fat_lookup(&fm->fm_vol, &tdn->fn_info, to_name, to_len, &current);
			if (!error) {
				fn->fn_info = current;
				fn->fn_parent_ino = tdn->fn_info.ino;
				uint32_t b = fat_hash_idx(current.ino);
				fn->fn_next = fm->fm_hash[b];
				fm->fm_hash[b] = fn;
				fn->fn_attached = true;
				if (current.is_dir) {
					for (unsigned i = 0; i < FAT_HASH_BUCKETS; i++)
						for (struct fat_node *child = fm->fm_hash[i]; child; child = child->fn_next)
							if (child->fn_info.parent_cluster == current.first_cluster)
								child->fn_parent_ino = current.ino;
				}
			}
		}
	}
	lck_mtx_unlock(&fm->fm_lock);
	if (!error && tn != fn) {
		cache_purge(ap->a_fvp);
		if (tn) {
			cache_purge(ap->a_tvp);
			vnode_recycle(ap->a_tvp);
		}
		cache_purge_negatives(ap->a_tdvp);
		vnode_update_identity(ap->a_fvp, ap->a_tdvp, to->cn_nameptr, to->cn_namelen,
		    to->cn_hash, VNODE_UPDATE_PARENT | VNODE_UPDATE_NAME);
	}
	lck_mtx_unlock(&fm->fm_namespace);
	return error;
}

struct fat_rd_ctx {
	uint8_t *data;
	size_t capacity;
	size_t used;
	off_t rd_pos;
	int rd_count;
	bool rd_full;
	bool extended;
};

static int
fat_readdir_emit(struct fat_rd_ctx *rc, const char *name, size_t name_len,
    uint64_t ino, uint8_t d_type, off_t next)
{
	size_t reclen;
	if (rc->extended) {
		if (name_len >= sizeof(((struct direntry *)0)->d_name)) return EINVAL;
		reclen = (offsetof(struct direntry, d_name) + name_len + 1u + 7u) & ~7u;
	} else {
		if (name_len > MAXNAMLEN) {
			rc->rd_pos = next;
			return 0;
		}
		reclen = (offsetof(struct dirent, d_name) + name_len + 1u + 3u) & ~3u;
	}
	if (reclen > rc->capacity - rc->used) {
		rc->rd_full = true;
		return EEXIST;
	}

	if (rc->extended) {
		struct direntry de = {0};
		de.d_ino = ino;
		de.d_seekoff = next;
		de.d_type = d_type;
		de.d_namlen = (uint16_t)name_len;
		de.d_reclen = (uint16_t)reclen;
		memcpy(de.d_name, name, name_len);
		memcpy(rc->data + rc->used, &de, reclen);
	} else {
		struct dirent de = {0};
		de.d_fileno = (ino_t)ino;
		de.d_type = d_type;
		de.d_namlen = (uint8_t)name_len;
		de.d_reclen = (uint16_t)reclen;
		memcpy(de.d_name, name, name_len);
		memcpy(rc->data + rc->used, &de, reclen);
	}
	rc->used += reclen;
	rc->rd_count++;
	rc->rd_pos = next;
	return 0;
}

static int
fat_readdir_cb_impl(void *ctx, const char *name, size_t name_len,
    const struct fat_node_info *info)
{
	return fat_readdir_emit((struct fat_rd_ctx *)ctx, name, name_len,
	    info->ino, info->is_dir ? DT_DIR : DT_REG,
	    (off_t)info->lfn_start_index + info->entry_count + 2);
}

static int
fat_vnop_readdir(struct vnop_readdir_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct fat_node *fn = fat_vn(vp);
	if (!vnode_isdir(vp)) return ENOTDIR;

	struct fat_rd_ctx rc = {0};
	rc.extended = (ap->a_flags & VNODE_READDIR_EXTENDED) != 0;
	rc.rd_pos = uio_offset(ap->a_uio);
	if (rc.rd_pos < 0 || rc.rd_pos > UINT32_MAX || uio_resid(ap->a_uio) <= 0)
		return EINVAL;
	rc.capacity = MIN((size_t)uio_resid(ap->a_uio), FAT_IO_CHUNK_MAX);
	rc.data = kalloc_data(rc.capacity, Z_WAITOK);
	if (!rc.data) return ENOMEM;
	struct fat_dir_scan *scan;
	int error = fat_dir_scan_begin(fn, &scan);
	if (!error) {
		if (rc.rd_pos == 0)
			error = fat_readdir_emit(&rc, ".", 1u, scan->info.ino, DT_DIR, 1);
		if (!error && rc.rd_pos == 1)
			error = fat_readdir_emit(&rc, "..", 2u, scan->parent_ino, DT_DIR, 2);
		if (!error)
			error = fat_readdir_from(&scan->vol, &scan->info,
			    (uint32_t)(rc.rd_pos - 2), fat_readdir_cb_impl, &rc);
		error = fat_dir_scan_end(fn, scan, error);
	}
	if (error == EEXIST) error = rc.used ? 0 : EINVAL;
	if (!error && rc.used) error = uiomove((caddr_t)rc.data, (int)rc.used, ap->a_uio);
	kfree_data(rc.data, rc.capacity);
	if (error != 0) return error;

	uio_setoffset(ap->a_uio, rc.rd_pos);
	if (ap->a_eofflag != NULL) *ap->a_eofflag = rc.rd_full ? 0 : 1;
	if (ap->a_numdirent != NULL) *ap->a_numdirent = rc.rd_count;
	return 0;
}

#define FAT_BULK_PAGE_ENTRIES 32u

struct fat_bulk_entry {
	struct fat_node_info info;
	char name[FAT_MAX_NAME_UTF8];
};

struct fat_bulk_page {
	struct fat_bulk_entry entries[FAT_BULK_PAGE_ENTRIES];
	unsigned count;
};

static int
fat_bulk_collect(void *ctx, const char *name, size_t len,
    const struct fat_node_info *info)
{
	struct fat_bulk_page *page = ctx;
	if (page->count == FAT_BULK_PAGE_ENTRIES) return EEXIST;
	if (len >= sizeof(page->entries[0].name)) return ENAMETOOLONG;
	struct fat_bulk_entry *entry = &page->entries[page->count++];
	entry->info = *info;
	memcpy(entry->name, name, len);
	entry->name[len] = '\0';
	return 0;
}

static int
fat_bulk_pack(struct vnop_getattrlistbulk_args *ap, struct fat_mount *fm,
    uint64_t parent_ino, const struct fat_bulk_entry *entry, uint8_t *data,
    size_t remaining, size_t *packed)
{
	struct vnode_attr attrs = {0};
	struct vnode_attr *vap = &attrs;
	const struct fat_node_info *info = &entry->info;
	if (remaining < sizeof(uint32_t)) return 0;
	vap->va_name = ap->a_vap->va_name;
	fat_fill_attr(fm, info, parent_ino, vap);
	strlcpy(vap->va_name, entry->name, MAXPATHLEN);
	VATTR_SET_SUPPORTED(vap, va_name);
	VATTR_RETURN(vap, va_objtype, info->is_dir ? VDIR : VREG);
	vap->va_mode |= info->is_dir ? S_IFDIR : S_IFREG;
	VATTR_RETURN(vap, va_objtag, VT_OTHER);
	VATTR_RETURN(vap, va_devid, vfs_statfs(fm->fm_mp)->f_fsid.val[0]);
	VATTR_RETURN(vap, va_rsrc_length, 0);
	VATTR_RETURN(vap, va_rsrc_alloc, 0);

	uio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
	if (!uio) return ENOMEM;
	int error = uio_addiov(uio, CAST_USER_ADDR_T(data), remaining);
	if (!error) {
		error = vfs_attr_pack_ext(fm->fm_mp, NULLVP, uio, ap->a_alist,
		    ap->a_options, vap, NULL, ap->a_context);
		*packed = remaining - (size_t)uio_resid(uio);
	}
	uio_free(uio);
	return error;
}

static int
fat_vnop_getattrlistbulk(struct vnop_getattrlistbulk_args *ap)
{
	struct attrlist *al = ap->a_alist;
	if ((al->commonattr & (ATTR_CMN_USERACCESS | ATTR_CMN_FULLPATH |
	    ATTR_CMN_EXTENDED_SECURITY | ATTR_CMN_UUID | ATTR_CMN_GRPUUID)) ||
	    (al->dirattr & ATTR_DIR_MOUNTSTATUS) ||
	    (al->forkattr & (ATTR_CMNEXT_RELPATH | ATTR_CMNEXT_NOFIRMLINKPATH))) {
		return ENOTSUP;
	}
	struct fat_node *fn = fat_vn(ap->a_vp);
	struct fat_mount *fm = fn->fn_mount;
	off_t pos = uio_offset(ap->a_uio);
	if (pos < 0 || pos > UINT32_MAX || uio_resid(ap->a_uio) <= 0)
		return EINVAL;
	size_t capacity = MIN((size_t)uio_resid(ap->a_uio), FAT_IO_CHUNK_MAX);
	uint8_t *data = kalloc_data(capacity, Z_WAITOK | Z_ZERO);
	struct fat_bulk_page *page = kalloc_data(sizeof(*page), Z_WAITOK | Z_ZERO);
	if (!data || !page) {
		if (data) kfree_data(data, capacity);
		if (page) kfree_data(page, sizeof(*page));
		return ENOMEM;
	}
	struct fat_dir_scan *scan;
	uint64_t parent_ino = 0;
	int error = fat_dir_scan_begin(fn, &scan);
	if (!error) {
		parent_ino = scan->info.ino;
		error = fat_readdir_from(&scan->vol, &scan->info,
		    (uint32_t)(pos > 2 ? pos - 2 : 0), fat_bulk_collect, page);
		error = fat_dir_scan_end(fn, scan, error);
	}
	bool eof = error == 0;
	if (error == EEXIST) error = 0;
	size_t used = 0;
	unsigned count = 0;
	while (!error && count < page->count) {
		const struct fat_bulk_entry *entry = &page->entries[count];
		size_t packed = 0;
		error = fat_bulk_pack(ap, fm, parent_ino, entry, data + used,
		    capacity - used, &packed);
		if (error || !packed) break;
		used += packed;
		pos = (off_t)entry->info.lfn_start_index + entry->info.entry_count + 2;
		count++;
	}
	if (!error && used) error = uiomove((caddr_t)data, (int)used, ap->a_uio);
	if (count != page->count) eof = false;
	kfree_data(page, sizeof(*page));
	kfree_data(data, capacity);
	if (error) return error;
	uio_setoffset(ap->a_uio, pos);
	*ap->a_actualcount = (int)count;
	*ap->a_eofflag = eof;
	return 0;
}

static int
fat_vnop_fsync(struct vnop_fsync_args *ap)
{
	struct fat_mount *fm = fat_vn(ap->a_vp)->fn_mount;
	if (fm->fm_vol.read_only) return 0;
	int error = 0;
	fat_push(ap->a_vp, &error);
	if (error) return error;
	lck_mtx_lock(&fm->fm_lock);
	error = fat_sync(&fm->fm_vol);
	lck_mtx_unlock(&fm->fm_lock);
	return error;
}

static int
fat_vnop_getxattr(__unused struct vnop_getxattr_args *ap)
{
	return ENOATTR;
}

static int
fat_vnop_listxattr(struct vnop_listxattr_args *ap)
{
	if (ap->a_uio == NULL && ap->a_size != NULL) {
		*ap->a_size = 0;
	}
	return 0;
}

static int
fat_vnop_mmap_check(struct vnop_mmap_check_args *ap)
{
	return (ap->a_flags & PROT_WRITE) ? EACCES : 0;
}

static int
fat_vnop_mmap(__unused struct vnop_mmap_args *ap)
{
	return 0;
}

static int
fat_vnop_mnomap(__unused struct vnop_mnomap_args *ap)
{
	return 0;
}

static int
fat_vnop_ioctl(__unused struct vnop_ioctl_args *ap)
{
	return ENOTTY;
}

static int
fat_vnop_pathconf(struct vnop_pathconf_args *ap)
{
	switch (ap->a_name) {
	case _PC_LINK_MAX:          *ap->a_retval = 1; return 0;
	case _PC_NAME_MAX:          *ap->a_retval = 255; return 0;
	case _PC_PATH_MAX:          *ap->a_retval = PATH_MAX; return 0;
	case _PC_CHOWN_RESTRICTED:  *ap->a_retval = 1; return 0;
	case _PC_NO_TRUNC:          *ap->a_retval = 1; return 0;
	case _PC_CASE_SENSITIVE:    *ap->a_retval = 0; return 0;
	case _PC_CASE_PRESERVING:   *ap->a_retval = 1; return 0;
	default:                    return EINVAL;
	}
}

static int
fat_vnop_inactive(__unused struct vnop_inactive_args *ap)
{
	return 0;
}

static int
fat_vnop_reclaim(struct vnop_reclaim_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct fat_node *fn = fat_vn(vp);
	if (fn != NULL) {
		struct fat_mount *fm = fn->fn_mount;
		lck_mtx_lock(&fm->fm_lock);
		if (fn->fn_attached) fat_detach_locked(fn);
		lck_mtx_unlock(&fm->fm_lock);
		vnode_clearfsnode(vp);
		lck_mtx_destroy(&fn->fn_write, &fat_lck_grp);
		kfree_type(struct fat_node, fn);
	}
	return 0;
}

#define VOPFUNC int (*)(void *)

static const struct vnodeopv_entry_desc fat_vnodeop_entries[] = {
	{ .opve_op = &vnop_default_desc,   .opve_impl = (VOPFUNC)vn_default_error },
	{ .opve_op = &vnop_lookup_desc,    .opve_impl = (VOPFUNC)fat_vnop_lookup },
	{ .opve_op = &vnop_open_desc,      .opve_impl = (VOPFUNC)fat_vnop_open },
	{ .opve_op = &vnop_close_desc,     .opve_impl = (VOPFUNC)fat_vnop_close },
	{ .opve_op = &vnop_getattr_desc,   .opve_impl = (VOPFUNC)fat_vnop_getattr },
	{ .opve_op = &vnop_setattr_desc,   .opve_impl = (VOPFUNC)fat_vnop_setattr },
	{ .opve_op = &vnop_read_desc,      .opve_impl = (VOPFUNC)fat_vnop_read },
	{ .opve_op = &vnop_write_desc,     .opve_impl = (VOPFUNC)fat_vnop_write },
	{ .opve_op = &vnop_create_desc,    .opve_impl = (VOPFUNC)fat_vnop_create },
	{ .opve_op = &vnop_mkdir_desc,     .opve_impl = (VOPFUNC)fat_vnop_mkdir },
	{ .opve_op = &vnop_remove_desc,    .opve_impl = (VOPFUNC)fat_vnop_remove },
	{ .opve_op = &vnop_rmdir_desc,     .opve_impl = (VOPFUNC)fat_vnop_rmdir },
	{ .opve_op = &vnop_rename_desc,    .opve_impl = (VOPFUNC)fat_vnop_rename },
	{ .opve_op = &vnop_getattrlistbulk_desc, .opve_impl = (VOPFUNC)fat_vnop_getattrlistbulk },
	{ .opve_op = &vnop_readdir_desc,   .opve_impl = (VOPFUNC)fat_vnop_readdir },
	{ .opve_op = &vnop_fsync_desc,     .opve_impl = (VOPFUNC)fat_vnop_fsync },
	{ .opve_op = &vnop_getxattr_desc,  .opve_impl = (VOPFUNC)fat_vnop_getxattr },
	{ .opve_op = &vnop_listxattr_desc, .opve_impl = (VOPFUNC)fat_vnop_listxattr },
	{ .opve_op = &vnop_mmap_check_desc, .opve_impl = (VOPFUNC)fat_vnop_mmap_check },
	{ .opve_op = &vnop_mmap_desc,      .opve_impl = (VOPFUNC)fat_vnop_mmap },
	{ .opve_op = &vnop_mnomap_desc,    .opve_impl = (VOPFUNC)fat_vnop_mnomap },
	{ .opve_op = &vnop_pagein_desc,    .opve_impl = (VOPFUNC)fat_vnop_pagein },
	{ .opve_op = &vnop_pageout_desc,   .opve_impl = (VOPFUNC)fat_vnop_pageout },
	{ .opve_op = &vnop_ioctl_desc,     .opve_impl = (VOPFUNC)fat_vnop_ioctl },
	{ .opve_op = &vnop_pathconf_desc,  .opve_impl = (VOPFUNC)fat_vnop_pathconf },
	{ .opve_op = &vnop_inactive_desc,  .opve_impl = (VOPFUNC)fat_vnop_inactive },
	{ .opve_op = &vnop_reclaim_desc,   .opve_impl = (VOPFUNC)fat_vnop_reclaim },
	{ .opve_op = (struct vnodeop_desc *)NULL, .opve_impl = (VOPFUNC)NULL }
};

static const struct vnodeopv_desc fat_vnodeop_opv_desc = {
	.opv_desc_vector_p = &fat_vnodeop_p,
	.opv_desc_ops = fat_vnodeop_entries
};

static struct vfsops msdos_vfsops = {
	.vfs_mount = msdos_vfs_mount,
	.vfs_unmount = fat_vfs_unmount,
	.vfs_root = fat_vfs_root,
	.vfs_getattr = fat_vfs_getattr,
	.vfs_sync = fat_vfs_sync,
	.vfs_init = fat_vfs_init,
};

static struct vfsops exfat_vfsops = {
	.vfs_mount = exfat_vfs_mount,
	.vfs_unmount = fat_vfs_unmount,
	.vfs_root = fat_vfs_root,
	.vfs_getattr = fat_vfs_getattr,
	.vfs_sync = fat_vfs_sync,
	.vfs_init = fat_vfs_init,
};

void
hakios_fat_init(void)
{
	static vfstable_t msdos_handle;
	static vfstable_t exfat_handle;
	struct vnodeopv_desc *ops[] = {
		(struct vnodeopv_desc *)&fat_vnodeop_opv_desc,
	};
	uint64_t flags = VFS_TBLNOTYPENUM | VFS_TBLLOCALVOL |
	    VFS_TBL64BITREADY | VFS_TBLTHREADSAFE | VFS_TBLREADDIR_EXTENDED;

	struct vfs_fsentry msdos_entry = {
		.vfe_vfsops = &msdos_vfsops,
		.vfe_vopcnt = 1,
		.vfe_opvdescs = ops,
		.vfe_fsname = "msdos",
		.vfe_flags = flags,
	};
	int err = vfs_fsadd(&msdos_entry, &msdos_handle);
	if (err != 0) {
		printf("fat: msdos vfs_fsadd failed: %d\n", err);
	}

	struct vfs_fsentry exfat_entry = {
		.vfe_vfsops = &exfat_vfsops,
		.vfe_vopcnt = 1,
		.vfe_opvdescs = ops,
		.vfe_fsname = "exfat",
		.vfe_flags = flags,
	};
	err = vfs_fsadd(&exfat_entry, &exfat_handle);
	if (err != 0) {
		printf("fat: exfat vfs_fsadd failed: %d\n", err);
	}
}
