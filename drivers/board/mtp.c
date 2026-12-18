/* Root-only sysctl that lets the MTP daemon move the loader's MTP bulk streams. */
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <miscfs/devfs/devfs.h>
#include <sys/conf.h>
#include <sys/uio.h>
#include "../../../osfmk/arm64/ramlog_layout.h"
#include <libkern/libkern.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <pexpert/boot.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/kauth.h>
#include <sys/board/mtp.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include "kernel.h"

static struct hk_mtp_shared *mtp;
static unsigned mtp_lock;
SYSCTL_DECL(_kern_hakios);

static void
mtp_barrier(void)
{
	__asm__ volatile("dsb sy" ::: "memory");
}

static int
mtp_map(void)
{
	DTEntry chosen;
	const void *value;
	unsigned int size;
	uint64_t pa;

	if (mtp) return 0;
	if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
	    SecureDTGetProperty(chosen, "mtp-shared-pa", &value, &size) != kSuccess || size != sizeof(pa))
		return ENXIO;
	memcpy(&pa, value, sizeof(pa));
	if (!pa || pa % HK_MTP_PAGE || pa > UINT64_MAX - HK_MTP_MAP_SIZE) return ENXIO;
	struct hk_mtp_shared *s = (void *)ml_io_map_unmappable((vm_offset_t)pa, HK_MTP_MAP_SIZE, VM_WIMG_WCOMB);
	if (!s) return ENOMEM;
	if (s->magic != HK_MTP_MAGIC || s->version != HK_MTP_VERSION) {
		ml_io_unmap((vm_offset_t)s, HK_MTP_MAP_SIZE);
		return ENXIO;
	}
	mtp = s;
	return 0;
}

static void
mtp_copy_in(volatile uint8_t *dst, const uint8_t *src, uint32_t length)
{
	uint32_t i = 0;
	while (i < length && (((uintptr_t)(dst + i) | (uintptr_t)(src + i)) & 7u) != 0) {
		dst[i] = src[i];
		i++;
	}
	for (; i + 8 <= length; i += 8)
		*(volatile uint64_t *)(dst + i) = *(const uint64_t *)(src + i);
	for (; i < length; i++)
		dst[i] = src[i];
}

static void
mtp_copy_out(uint8_t *dst, const volatile uint8_t *src, uint32_t length)
{
	uint32_t i = 0;
	while (i < length && (((uintptr_t)(dst + i) | (uintptr_t)(src + i)) & 7u) != 0) {
		dst[i] = src[i];
		i++;
	}
	for (; i + 8 <= length; i += 8)
		*(uint64_t *)(dst + i) = *(const volatile uint64_t *)(src + i);
	for (; i < length; i++)
		dst[i] = src[i];
}

static void
mtp_fill_status(struct hk_mtp_status *status)
{
	status->link = mtp->link.value;
	status->served = mtp->daemon.value;
	status->out_avail = mtp->out_head.value - mtp->out_tail.value;
	status->in_free = HK_MTP_IN_SLOTS - (mtp->in_head.value - mtp->in_tail.value);
}

static int
mtp_read(struct sysctl_req *req, struct hk_mtp_status *status, uint32_t want)
{
	uint8_t *buffer = NULL;
	uint32_t n = 0;
	if (req->oldlen < sizeof(*status)) return EINVAL;
	if (hk_mtp_live(status->link, status->served)) {
		n = status->out_avail;
		if (n > HK_MTP_OUT_RING) return EIO;
		if (n > want) n = want;
		if (n > req->oldlen - sizeof(*status)) n = (uint32_t)(req->oldlen - sizeof(*status));
		if (n > HK_MTP_XFER) n = HK_MTP_XFER;
	}
	if (n) {
		buffer = kalloc_data(n, Z_WAITOK);
		if (!buffer) return ENOMEM;
		uint32_t tail = mtp->out_tail.value;
		uint32_t at = tail % HK_MTP_OUT_RING, first = HK_MTP_OUT_RING - at;
		if (first > n) first = n;
		mtp_copy_out(buffer, mtp->out_ring + at, first);
		if (first < n) mtp_copy_out(buffer + first, mtp->out_ring, n - first);
		mtp_barrier();
		mtp->out_tail.value = tail + n;
		mtp_barrier();
		status->out_avail -= n;
	}
	status->length = n;
	int error = SYSCTL_OUT(req, status, sizeof(*status));
	if (!error && n) error = SYSCTL_OUT(req, buffer, n);
	if (buffer) kfree_data(buffer, n);
	return error;
}

static int
mtp_write(struct sysctl_req *req, struct hk_mtp_status *status, const struct hk_mtp_packet *p)
{
	if (!hk_mtp_live(status->link, status->served) || p->link != status->link) return ESTALE;
	if (p->length > HK_MTP_XFER || req->newlen != sizeof(*p) + p->length) return EINVAL;
	if (!status->in_free) return EAGAIN;
	uint32_t head = mtp->in_head.value;
	uint32_t slot = head % HK_MTP_IN_SLOTS;
	if (p->length) {
		uint8_t *buffer = kalloc_data(p->length, Z_WAITOK);
		if (!buffer) return ENOMEM;
		int error = SYSCTL_IN(req, buffer, p->length);
		if (!error) mtp_copy_in(mtp->in_data[slot], buffer, p->length);
		kfree_data(buffer, p->length);
		if (error) return error;
	}
	mtp->in_heads[slot].length = p->length;
	mtp->in_heads[slot].flags = p->flags & HK_MTP_END;
	mtp->in_heads[slot].link = p->link;
	mtp_barrier();
	mtp->in_head.value = head + 1;
	mtp_barrier();
	status->in_free--;
	status->length = p->length;
	return req->oldptr ? SYSCTL_OUT(req, status, sizeof(*status)) : 0;
}

static int
mtp_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	struct hk_mtp_packet p;
	struct hk_mtp_status status = { 0 };
	int error;

	if (suser(kauth_cred_get(), NULL)) return EPERM;
	if (!req->newptr || req->newlen < sizeof(p)) return EINVAL;
	if (__sync_lock_test_and_set(&mtp_lock, 1)) return EBUSY;
	if ((error = mtp_map())) goto out;
	if ((error = SYSCTL_IN(req, &p, sizeof(p)))) goto out;
	mtp_barrier();
	mtp_fill_status(&status);
	switch (p.op) {
	case HK_MTP_ATTACH:
		if (req->newlen != sizeof(p)) { error = EINVAL; break; }
		mtp->daemon.value = 0;
		mtp_barrier();
		mtp->out_tail.value = mtp->out_head.value;
		mtp_barrier();
		mtp->daemon.value = status.link;
		mtp_barrier();
		mtp_fill_status(&status);
		error = req->oldptr ? SYSCTL_OUT(req, &status, sizeof(status)) : 0;
		break;
	case HK_MTP_READ:
		error = req->newlen != sizeof(p) ? EINVAL : mtp_read(req, &status, p.length);
		break;
	case HK_MTP_WRITE:
		error = mtp_write(req, &status, &p);
		break;
	default:
		error = EINVAL;
	}
out:
	__sync_lock_release(&mtp_lock);
	return error;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, mtp, CTLTYPE_OPAQUE | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL, 0, mtp_sysctl, "S,hk_mtp_status", "root: the loader's MTP bulk streams");

extern size_t hakios_log_copy(char *dst, size_t max);

#define HK_LOG_MAX HK_RAMLOG_SIZE
#define HK_PANIC_MAX (512u << 10)

static int
dt_phys_sysctl(struct sysctl_req *req, const char *pa_prop, const char *size_prop, uint64_t max_len)
{
	DTEntry chosen;
	const void *value;
	unsigned int size;
	uint64_t pa, len;

	if (suser(kauth_cred_get(), NULL)) return EPERM;
	if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
	    SecureDTGetProperty(chosen, pa_prop, &value, &size) != kSuccess || size != sizeof(pa))
		return ENOENT;
	memcpy(&pa, value, sizeof(pa));
	if (SecureDTGetProperty(chosen, size_prop, &value, &size) != kSuccess || size != sizeof(len))
		return ENOENT;
	memcpy(&len, value, sizeof(len));
	if (!pa || !len || len > max_len || (pa & 0xfffu)) return ENOENT;
	uint64_t off = pa & (PAGE_SIZE - 1);
	vm_size_t map = round_page(off + len);
	const boot_args *args = PE_state.bootArgs;
	if (!args || pa - off > UINT64_MAX - map || args->physBase > UINT64_MAX - args->memSize ||
	    (pa - off < args->physBase + args->memSize && pa - off + map > args->physBase)) return EINVAL;
	if (!req->oldptr) return SYSCTL_OUT(req, NULL, len);
	const volatile uint8_t *src = (const volatile uint8_t *)ml_io_map_unmappable((vm_offset_t)(pa - off), map, VM_WIMG_WCOMB);
	if (!src) return ENOMEM;
	uint8_t *buffer = kalloc_data(len, Z_WAITOK);
	int error = ENOMEM;
	if (buffer) {
		mtp_copy_out(buffer, src + off, (uint32_t)len);
		error = SYSCTL_OUT(req, buffer, len);
		kfree_data(buffer, len);
	}
	ml_io_unmap((vm_offset_t)src, map);
	return error;
}

static int
lastlog_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	return dt_phys_sysctl(req, "lastlog-pa", "lastlog-size", HK_LOG_MAX);
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, lastlog, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, lastlog_sysctl, "S", "root: the log of the run before this one");

static int
lastpanic_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	return dt_phys_sysctl(req, "lastpanic-pa", "lastpanic-size", HK_PANIC_MAX);
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, lastpanic, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, lastpanic_sysctl, "S", "root: the panic log of the run before this one");

static int
log_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	if (suser(kauth_cred_get(), NULL)) return EPERM;
	if (!req->oldptr) return SYSCTL_OUT(req, NULL, HK_LOG_MAX);
	char *buffer = kalloc_data(HK_LOG_MAX, Z_WAITOK);
	if (!buffer) return ENOMEM;
	size_t n = hakios_log_copy(buffer, HK_LOG_MAX);
	int error = SYSCTL_OUT(req, buffer, n);
	kfree_data(buffer, HK_LOG_MAX);
	return error;
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, log, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, log_sysctl, "S", "root: this run's log");

bool hakios_mtp_host_present(void);

bool
hakios_mtp_host_present(void)
{
	bool present = true;

	if (__sync_lock_test_and_set(&mtp_lock, 1)) return true;
	if (!mtp_map()) {
		mtp_barrier();
		present = (mtp->link.value & 1u) != 0;
	}
	__sync_lock_release(&mtp_lock);
	return present;
}

#include "oslog_queue.h"

static LCK_GRP_DECLARE(oslog_group, "hakios-oslog");
static LCK_MTX_DECLARE(oslog_lock, &oslog_group);
static struct hk_oslog_queue oslog_queue;
static uint64_t console_cursor, console_dropped;
extern size_t hakios_log_read(char *dst, size_t cap, uint64_t *cursor);

static int
oslog_open_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	return 0;
}

static int
oslog_write(dev_t dev, struct uio *uio, __unused int flags)
{
	char buf[1024];
	if (minor(dev)) return EPERM;
	while (uio_resid(uio) > 0) {
		unsigned n = uio_resid(uio) > (user_ssize_t)sizeof(buf) ? sizeof(buf) : (unsigned)uio_resid(uio);
		int error = uiomove(buf, n, uio);
		if (error) return error;
		lck_mtx_lock(&oslog_lock);
		hk_oslog_push(&oslog_queue, buf, n);
		lck_mtx_unlock(&oslog_lock);
	}
	return 0;
}

static int
oslog_read(dev_t dev, struct uio *uio, __unused int flags)
{
	char buf[1024];
	if (suser(kauth_cred_get(), NULL)) return EPERM;
	while (uio_resid(uio) > 0) {
		unsigned n = uio_resid(uio) > (user_ssize_t)sizeof(buf) ? sizeof(buf) : (unsigned)uio_resid(uio);
		lck_mtx_lock(&oslog_lock);
		if (minor(dev)) {
			uint64_t before = console_cursor;
			n = (unsigned)hakios_log_read(buf, n, &console_cursor);
			console_dropped += console_cursor - before - n;
		} else {
			n = hk_oslog_pop(&oslog_queue, buf, n);
		}
		lck_mtx_unlock(&oslog_lock);
		if (!n) break;
		int error = uiomove(buf, n, uio);
		if (error) return error;
	}
	return 0;
}

static int
oslog_loss(__unused struct sysctl_oid *oidp, __unused void *arg1, int arg2, struct sysctl_req *req)
{
	lck_mtx_lock(&oslog_lock);
	uint64_t dropped = arg2 ? console_dropped : oslog_queue.dropped;
	lck_mtx_unlock(&oslog_lock);
	return SYSCTL_OUT(req, &dropped, sizeof(dropped));
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, oslog_dropped, CTLTYPE_QUAD | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, oslog_loss, "Q", "stderr queue overflow in bytes");

SYSCTL_PROC(_kern_hakios, OID_AUTO, console_dropped, CTLTYPE_QUAD | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 1, oslog_loss, "Q", "console ring overflow in bytes");

static const struct cdevsw oslog_cdevsw = {
	.d_open = oslog_open_close, .d_close = oslog_open_close, .d_read = oslog_read, .d_write = oslog_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

void hakios_oslog_init(void);
void
hakios_oslog_init(void)
{
	int major = cdevsw_add(-1, &oslog_cdevsw);
	if (major < 0 || !devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0600, "hakios-oslog") ||
	    !devfs_make_node(makedev(major, 1), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0400, "hakios-console"))
		printf("hakios-oslog: device unavailable\n");
}
