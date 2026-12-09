/* nabu Type-C and PD diagnostics while firmware owns the USB port. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/buf.h>
#include <sys/conf.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"
#include "cache.h"
#include "display_power.h"
#include "dwc3_sm8150.h"
#include "kernel.h"
#include "log.h"
#include "pd_pm8150b.h"
#include "usb_msc.h"
#include "usb_part.h"
#include "usb_uac.h"
#include "usbhost_pm8150b.h"

static uint32_t
rd(vm_offset_t address)
{
	return *(volatile uint32_t *)address;
}

static void
wr(vm_offset_t address, uint32_t value)
{
	*(volatile uint32_t *)address = value;
}

#include "spmi.h"

#define PM8150B_CHGR          0x210u
#define PM8150B_DCDC          0x211u
#define PM8150B_USBIN         0x213u
#define PM8150B_TYPEC         0x215u
#define PM8150B_PDPHY         0x217u
#define CHGR_TEMP_STATUS      0x0d
#define CHGR_FCC_CFG          0x61
#define CHGR_FV_CFG           0x70
#define CHGR_JEITA_CFG        0x90
#define DCDC_AICL_ICL_STATUS  0x08
#define USBIN_APSD_STATUS     0x07
#define USBIN_APSD_RESULT     0x08
#define USBIN_QC_STATUS       0x09
#define USBIN_QC_AUTH_DONE    (1u << 2)
#define USBIN_ALLOW_OVERRIDE  0x44
#define USBIN_ADAPTER_ALLOW   0x60
#define USBIN_OPTIONS_1       0x62
#define USBIN_HVDCP_ENABLE    (1u << 2)
#define USBIN_ICL_CFG         0x70
#define USB_POLL_MS           100u
#define USB_POLL_DARK_MS      500u
#define SMB5_POLL_MS          5000u
#define USBHOST_MAX_PORTS     16u
#define USBHOST_ENUM_RETRIES  5u
#define USBHOST_ENUM_COOLDOWN 3u
#define USBHOST_START_RETRIES 3u
#define USBHOST_START_COOLDOWN 5u

extern int hakios_battery_temperature(void);

struct pm8150b_chan {
	uint32_t index;
	uint32_t owner;
	vm_offset_t observer;
	vm_offset_t write;
	bool found;
};

static struct hakios_spmi arb;
static struct pm8150b_chan chgr_ch, dcdc_ch, usbin_ch, typec_ch, pd_ch;
static struct smb5_spmi_owners smb5_owners;
static vm_offset_t typec_observer, dcdc_observer, pd_observer;
static vm_offset_t chgr_observer, usbin_observer;
static vm_offset_t gcc_base, qusb2_base, usb0_base;
static vm_offset_t xhci_dma_va;
static uint64_t xhci_dma_pa;
static struct xhci_ctrl xhci_ctrl;
static enum usb_iface_kind xhci_hid_kind;
static uint8_t xhci_hid_last_report[8];
static bool xhci_hid_have_report;
static bool dwc3_in_host_mode;
static int xhci_active_port = -1;
static uint8_t xhci_active_slot;
static bool usb_audio_attached;
static struct usb_uac_stream usb_audio_stream;
static uint8_t xhci_port_retries[USBHOST_MAX_PORTS];
static uint8_t xhci_port_cooldown[USBHOST_MAX_PORTS];
static uint8_t host_start_retries;
static uint8_t host_start_cooldown;
static bool monitor_host, monitor_pd, usbnet_active;
static LCK_GRP_DECLARE(usbhost_lck_grp, "hakios-usbhost");
static LCK_MTX_DECLARE(xhci_lock, &usbhost_lck_grp);
static struct usb_msc_dev usb_msc;
static struct usb_part_table usb_disk_parts;
static uint32_t usb_disk_slice_bsize[USB_PART_MAX + 1u];
static bool usb_disk_attached;
static int usb_disk_bmajor = -1, usb_disk_cmajor = -1;
static void *usb_disk_bnode, *usb_disk_cnode;
static void *usb_disk_part_bnodes[USB_PART_MAX];
static void *usb_disk_part_cnodes[USB_PART_MAX];

void hakios_usbhost_init(void);

static uint32_t
mmio_read32(void *ctx, uint32_t offset)
{
	return rd(*(vm_offset_t *)ctx + offset);
}

static void
mmio_write32(void *ctx, uint32_t offset, uint32_t value)
{
	wr(*(vm_offset_t *)ctx + offset, value);
}

static void
usbhost_cache_sync(void *ctx __unused, uintptr_t va, size_t len, bool to_device)
{
	if (to_device) {
		hakios_cache_clean(va, va + len);
	} else {
		hakios_cache_invalidate(va, va + len);
	}
}

static bool
usbhost_alloc_dma(void)
{
	if (xhci_dma_va != 0 && xhci_dma_pa != 0) {
		return true;
	}
	vm_size_t size = round_page(XHCI_DMA_POOL_SIZE);
	vm_offset_t mem = 0;
	if (kmem_alloc_contig(kernel_map, &mem, size, PAGE_MASK | 0xffffu, 0, 0,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		return false;
	}
	uint64_t pa = kvtophys(mem);
	if (pa == 0 || (pa & 0x3fu) != 0) {
		return false;
	}
	xhci_dma_va = mem;
	xhci_dma_pa = pa;
	return true;
}

static uint64_t
usb_disk_total_bytes(void)
{
	return usb_msc.block_count * usb_msc.block_size;
}

static int
usb_disk_read_bytes(uint64_t offset, uint8_t *dst, uint64_t len)
{
	uint8_t *bounce = NULL;
	int error = 0;

	lck_mtx_lock(&xhci_lock);
	if (!usb_disk_attached || !usb_msc.ready || !xhci_ctrl.running) {
		lck_mtx_unlock(&xhci_lock);
		return ENXIO;
	}
	uint32_t nbs = usb_msc.block_size;
	uint64_t per = XHCI_BULK_BUF_SIZE / nbs;
	if (nbs == 0 || per == 0) {
		lck_mtx_unlock(&xhci_lock);
		return EIO;
	}
	lck_mtx_unlock(&xhci_lock);

	if ((offset % nbs) != 0 || (len % nbs) != 0) {
		bounce = kalloc_data(XHCI_BULK_BUF_SIZE, Z_WAITOK);
		if (bounce == NULL) {
			return ENOMEM;
		}
	}

	while (len > 0 && error == 0) {
		uint64_t first = offset / nbs;
		uint64_t skip = offset % nbs;
		uint64_t count = (skip + len + nbs - 1u) / nbs;
		if (count > per) {
			count = per;
		}
		if (count > 0xffffu) {
			count = 0xffffu;
		}
		if (first > UINT32_MAX) {
			error = EINVAL;
			break;
		}
		uint64_t take = count * nbs - skip;
		if (take > len) {
			take = len;
		}
		lck_mtx_lock(&xhci_lock);
		if (!usb_disk_attached || !usb_msc.ready || !xhci_ctrl.running) {
			error = ENXIO;
		} else if (skip == 0 && take == count * nbs) {
			if (!usb_msc_read_10(&usb_msc, (uint32_t)first, (uint16_t)count, dst, 20000u)) {
				error = EIO;
			}
		} else {
			if (!usb_msc_read_10(&usb_msc, (uint32_t)first, (uint16_t)count, bounce, 20000u)) {
				error = EIO;
			} else {
				memcpy(dst, bounce + skip, (size_t)take);
			}
		}
		lck_mtx_unlock(&xhci_lock);
		offset += take;
		dst += take;
		len -= take;
	}
	if (bounce != NULL) {
		kfree_data(bounce, XHCI_BULK_BUF_SIZE);
	}
	return error;
}

static int
usb_disk_write_bytes(uint64_t offset, const uint8_t *src, uint64_t len)
{
	int error = 0;

	lck_mtx_lock(&xhci_lock);
	if (!usb_disk_attached || !usb_msc.ready || !xhci_ctrl.running) {
		lck_mtx_unlock(&xhci_lock);
		return ENXIO;
	}
	if (usb_msc.read_only) {
		lck_mtx_unlock(&xhci_lock);
		return EROFS;
	}
	uint32_t nbs = usb_msc.block_size;
	uint64_t per = XHCI_BULK_BUF_SIZE / nbs;
	uint64_t size = usb_disk_total_bytes();
	lck_mtx_unlock(&xhci_lock);

	if (nbs == 0 || per == 0) {
		return EIO;
	}
	if (len == 0) {
		return 0;
	}
	if ((offset % nbs) != 0 || (len % nbs) != 0 || offset > size || len > size - offset) {
		return EINVAL;
	}

	while (len > 0 && error == 0) {
		uint64_t first = offset / nbs;
		uint64_t count = len / nbs;
		if (count > per) {
			count = per;
		}
		if (count > 0xffffu) {
			count = 0xffffu;
		}
		if (first > UINT32_MAX) {
			error = EINVAL;
			break;
		}
		lck_mtx_lock(&xhci_lock);
		if (!usb_disk_attached || !usb_msc.ready || !xhci_ctrl.running) {
			error = ENXIO;
		} else if (usb_msc.read_only) {
			error = EROFS;
		} else if (!usb_msc_write_10(&usb_msc, (uint32_t)first, (uint16_t)count, src, 20000u)) {
			error = usb_msc.read_only ? EROFS : EIO;
		}
		lck_mtx_unlock(&xhci_lock);
		uint64_t done = count * nbs;
		offset += done;
		src += done;
		len -= done;
	}
	return error;
}

static bool
usb_disk_slice_info_locked(dev_t dev, uint64_t *off_out, uint64_t *len_out, uint32_t **bsize_out)
{
	int m = minor(dev);
	if (m < 0 || !usb_disk_attached || !usb_msc.ready || !xhci_ctrl.running) {
		return false;
	}
	uint32_t nbs = usb_msc.block_size;
	if (nbs == 0u) {
		return false;
	}
	if (m == 0) {
		if (off_out != NULL) {
			*off_out = 0u;
		}
		if (len_out != NULL) {
			*len_out = usb_disk_total_bytes();
		}
		if (bsize_out != NULL) {
			*bsize_out = &usb_disk_slice_bsize[0];
		}
		return true;
	}
	uint32_t idx = (uint32_t)(m - 1);
	if (idx >= usb_disk_parts.count || idx >= USB_PART_MAX) {
		return false;
	}
	const struct usb_part_entry *p = &usb_disk_parts.entries[idx];
	if (p->start_lba > UINT64_MAX / nbs || p->block_count > UINT64_MAX / nbs) {
		return false;
	}
	if (off_out != NULL) {
		*off_out = p->start_lba * nbs;
	}
	if (len_out != NULL) {
		*len_out = p->block_count * nbs;
	}
	if (bsize_out != NULL) {
		*bsize_out = &usb_disk_slice_bsize[m];
	}
	return true;
}

static int
usb_disk_open(dev_t dev, int flags, __unused int devtype, __unused proc_t p)
{
	lck_mtx_lock(&xhci_lock);
	bool ready = usb_disk_slice_info_locked(dev, NULL, NULL, NULL);
	bool ro = usb_msc.read_only;
	lck_mtx_unlock(&xhci_lock);
	if (!ready) {
		return ENXIO;
	}
	if ((flags & FWRITE) != 0 && ro) {
		return EROFS;
	}
	return 0;
}

static int
usb_disk_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static void
usb_disk_strategy(buf_t bp)
{
	uint64_t len = buf_count(bp);
	int error = 0, mapped = 0;
	bool writing = (buf_flags(bp) & B_READ) == 0;
	caddr_t addr = NULL;
	uint64_t slice_off = 0, size = 0;
	uint32_t *bsize_ptr = NULL;

	buf_setresid(bp, buf_count(bp));
	lck_mtx_lock(&xhci_lock);
	bool ready = usb_disk_slice_info_locked(buf_device(bp), &slice_off, &size, &bsize_ptr);
	bool ro = usb_msc.read_only;
	uint32_t bsize = ready && bsize_ptr != NULL ? *bsize_ptr : 0u;
	uint32_t nbs = usb_msc.block_size;
	lck_mtx_unlock(&xhci_lock);

	if (!ready || bsize == 0 || nbs == 0) {
		error = ENXIO;
		goto done;
	}
	if (writing && ro) {
		error = EROFS;
		goto done;
	}
	if (buf_blkno(bp) < 0 || (uint64_t)buf_blkno(bp) > UINT64_MAX / bsize) {
		error = EINVAL;
		goto done;
	}
	uint64_t offset = (uint64_t)buf_blkno(bp) * bsize;
	if (offset > size || (writing && len > size - offset)) {
		error = EINVAL;
		goto done;
	}
	if (len > size - offset) {
		len = size - offset;
	}
	if (len == 0) {
		goto done;
	}
	if (writing && ((offset % nbs) != 0 || (len % nbs) != 0)) {
		error = EINVAL;
		goto done;
	}
	error = buf_map(bp, &addr);
	if (error != 0) {
		goto done;
	}
	mapped = 1;
	error = writing ? usb_disk_write_bytes(slice_off + offset, (const uint8_t *)addr, len) :
	    usb_disk_read_bytes(slice_off + offset, (uint8_t *)addr, len);
	if (error == 0) {
		buf_setresid(bp, (uint32_t)(buf_count(bp) - len));
	}
done:
	if (mapped) {
		(void)buf_unmap(bp);
	}
	if (error != 0) {
		buf_seterror(bp, error);
	}
	buf_biodone(bp);
}

static int
usb_disk_ioctl(dev_t dev, u_long cmd, caddr_t data, __unused int fflag, __unused proc_t p)
{
	uint64_t total = 0;
	uint32_t *bsize_ptr = NULL;

	lck_mtx_lock(&xhci_lock);
	if (!usb_disk_slice_info_locked(dev, NULL, &total, &bsize_ptr) || bsize_ptr == NULL) {
		lck_mtx_unlock(&xhci_lock);
		return ENXIO;
	}
	uint32_t native = usb_msc.block_size;
	bool ro = usb_msc.read_only;
	int error = 0;

	switch (cmd) {
	case DKIOCGETBLOCKSIZE:
		*(uint32_t *)data = *bsize_ptr;
		break;
	case DKIOCSETBLOCKSIZE: {
		uint32_t req = *(uint32_t *)data;
		if (req < 512u || req > XHCI_BULK_BUF_SIZE || (req & (req - 1u)) != 0 ||
		    (req < native && (native % req) != 0)) {
			error = EINVAL;
		} else {
			*bsize_ptr = req;
		}
		break;
	}
	case DKIOCGETPHYSICALBLOCKSIZE:
		*(uint32_t *)data = native;
		break;
	case DKIOCGETBLOCKCOUNT:
		*(uint64_t *)data = *bsize_ptr != 0 ? total / *bsize_ptr : 0;
		break;
	case DKIOCISWRITABLE:
		*(uint32_t *)data = ro ? 0u : 1u;
		break;
	case DKIOCSYNCHRONIZECACHE:
	case DKIOCSYNCHRONIZE:
		if (ro) {
			error = EROFS;
		} else if (!usb_msc_sync_cache_10(&usb_msc, 20000u)) {
			error = EIO;
		}
		break;
	case DKIOCGETMAXBLOCKCOUNTWRITE:
		*(uint64_t *)data = ro || *bsize_ptr == 0 ? 0u : XHCI_BULK_BUF_SIZE / *bsize_ptr;
		break;
	case DKIOCGETMAXBYTECOUNTWRITE:
		*(uint64_t *)data = ro ? 0u : XHCI_BULK_BUF_SIZE;
		break;
	case DKIOCGETMAXBLOCKCOUNTREAD:
		*(uint64_t *)data = *bsize_ptr == 0 ? 0u : XHCI_BULK_BUF_SIZE / *bsize_ptr;
		break;
	default:
		error = ENOTTY;
		break;
	}
	lck_mtx_unlock(&xhci_lock);
	return error;
}

static int
usb_disk_psize(dev_t dev)
{
	uint32_t *bsize_ptr = NULL;
	lck_mtx_lock(&xhci_lock);
	int bsize = (usb_disk_slice_info_locked(dev, NULL, NULL, &bsize_ptr) && bsize_ptr != NULL) ?
	    (int)*bsize_ptr : -1;
	lck_mtx_unlock(&xhci_lock);
	return bsize;
}

static int
usb_disk_cread(dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint64_t slice_off = 0, size = 0;
	lck_mtx_lock(&xhci_lock);
	bool ready = usb_disk_slice_info_locked(dev, &slice_off, &size, NULL);
	lck_mtx_unlock(&xhci_lock);
	if (!ready) {
		return ENXIO;
	}
	if (uio_offset(uio) < 0) {
		return EINVAL;
	}
	uint8_t *bounce = kalloc_data(XHCI_BULK_BUF_SIZE, Z_WAITOK);
	if (bounce == NULL) {
		return ENOMEM;
	}
	int error = 0;
	while (error == 0 && uio_resid(uio) > 0 && (uint64_t)uio_offset(uio) < size) {
		uint64_t at = (uint64_t)uio_offset(uio);
		uint64_t want = (uint64_t)uio_resid(uio);
		if (want > XHCI_BULK_BUF_SIZE) {
			want = XHCI_BULK_BUF_SIZE;
		}
		if (want > size - at) {
			want = size - at;
		}
		error = usb_disk_read_bytes(slice_off + at, bounce, want);
		if (error == 0) {
			error = uiomove((caddr_t)bounce, (int)want, uio);
		}
	}
	kfree_data(bounce, XHCI_BULK_BUF_SIZE);
	return error;
}

static int
usb_disk_cwrite(dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint64_t slice_off = 0, size = 0;
	lck_mtx_lock(&xhci_lock);
	bool ready = usb_disk_slice_info_locked(dev, &slice_off, &size, NULL);
	bool ro = usb_msc.read_only;
	uint32_t nbs = usb_msc.block_size;
	lck_mtx_unlock(&xhci_lock);
	if (!ready || nbs == 0) {
		return ENXIO;
	}
	if (ro) {
		return EROFS;
	}
	if (uio_offset(uio) < 0 || uio_resid(uio) < 0 ||
	    ((uint64_t)uio_offset(uio) % nbs) != 0 || ((uint64_t)uio_resid(uio) % nbs) != 0 ||
	    (uint64_t)uio_offset(uio) > size ||
	    (uint64_t)uio_resid(uio) > size - (uint64_t)uio_offset(uio)) {
		return EINVAL;
	}
	uint8_t *bounce = kalloc_data(XHCI_BULK_BUF_SIZE, Z_WAITOK);
	if (bounce == NULL) {
		return ENOMEM;
	}
	int error = 0;
	while (error == 0 && uio_resid(uio) > 0) {
		off_t at = uio_offset(uio);
		user_ssize_t before = uio_resid(uio);
		user_ssize_t want = before > (user_ssize_t)XHCI_BULK_BUF_SIZE ?
		    (user_ssize_t)XHCI_BULK_BUF_SIZE : before;
		error = uiomove((caddr_t)bounce, (int)want, uio);
		if (error == 0) {
			error = usb_disk_write_bytes(slice_off + (uint64_t)at, bounce, (uint64_t)want);
		}
		if (error != 0) {
			uio_setoffset(uio, at);
			uio_setresid(uio, before);
		}
	}
	kfree_data(bounce, XHCI_BULK_BUF_SIZE);
	return error;
}

static const struct bdevsw usb_disk_bdevsw = {
	.d_open     = usb_disk_open,
	.d_close    = usb_disk_close,
	.d_strategy = usb_disk_strategy,
	.d_ioctl    = usb_disk_ioctl,
	.d_dump     = eno_dump,
	.d_psize    = usb_disk_psize,
	.d_type     = D_DISK,
};

static const struct cdevsw usb_disk_cdevsw = {
	.d_open       = usb_disk_open,
	.d_close      = usb_disk_close,
	.d_read       = usb_disk_cread,
	.d_write      = usb_disk_cwrite,
	.d_ioctl      = usb_disk_ioctl,
	.d_stop       = eno_stop,
	.d_reset      = eno_reset,
	.d_ttys       = NULL,
	.d_select     = eno_select,
	.d_mmap       = eno_mmap,
	.d_strategy   = eno_strat,
	.d_reserved_1 = eno_getc,
	.d_reserved_2 = eno_putc,
	.d_type       = D_DISK,
};

static bool
usb_disk_part_read(__unused void *ctx, uint64_t byte_offset, uint8_t *buf, size_t len)
{
	return usb_disk_read_bytes(byte_offset, buf, (uint64_t)len) == 0;
}

static void
usbhost_detach_msc(void)
{
	lck_mtx_lock(&xhci_lock);
	bool was_attached = usb_disk_attached;
	usb_disk_attached = false;
	usb_msc.ready = false;
	usb_disk_parts.scheme = USB_PART_NONE;
	usb_disk_parts.count = 0u;
	for (uint32_t i = 0; i <= USB_PART_MAX; i++) {
		usb_disk_slice_bsize[i] = 0u;
	}
	lck_mtx_unlock(&xhci_lock);

	if (usb_disk_bnode != NULL) {
		devfs_remove(usb_disk_bnode);
		usb_disk_bnode = NULL;
	}
	if (usb_disk_cnode != NULL) {
		devfs_remove(usb_disk_cnode);
		usb_disk_cnode = NULL;
	}
	for (uint32_t i = 0; i < USB_PART_MAX; i++) {
		if (usb_disk_part_bnodes[i] != NULL) {
			devfs_remove(usb_disk_part_bnodes[i]);
			usb_disk_part_bnodes[i] = NULL;
		}
		if (usb_disk_part_cnodes[i] != NULL) {
			devfs_remove(usb_disk_part_cnodes[i]);
			usb_disk_part_cnodes[i] = NULL;
		}
	}
	if (was_attached) {
		hakios_say("usbhost: /dev/usb_disk0 detached\n");
	}
}

static void
usbhost_attach_msc(const struct xhci_enum_result *res, const struct usb_interface_info *msc)
{
	if (!msc->has_bulk_in || !msc->has_bulk_out) {
		return;
	}
	if (usb_disk_attached || usb_disk_bnode != NULL || usb_disk_cnode != NULL) {
		usbhost_detach_msc();
	}
	uint8_t comp = 0;
	bool attached = false;
	struct usb_msc_inquiry inq = {0};
	uint64_t blocks = 0;
	uint32_t bsize = 0;

	lck_mtx_lock(&xhci_lock);
	if (!xhci_ctrl.bulk_configured &&
	    xhci_configure_bulk_eps(&xhci_ctrl, res->slot_id, res->port, res->speed,
	    &msc->bulk_out, &msc->bulk_in, 2000u, &comp)) {
		if (usb_msc_attach(&usb_msc, &xhci_ctrl, msc->iface_num, 5000u)) {
			usb_disk_slice_bsize[0] = usb_msc.block_size;
			usb_disk_parts.scheme = USB_PART_NONE;
			usb_disk_parts.count = 0u;
			usb_disk_attached = true;
			attached = true;
			inq = usb_msc.inquiry;
			blocks = usb_msc.block_count;
			bsize = usb_msc.block_size;
		} else {
			hakios_say("usbhost: slot %u MSC attach failed (sense=%02x/%02x/%02x)\n",
			    (unsigned)res->slot_id, (unsigned)usb_msc.last_sense.sense_key,
			    (unsigned)usb_msc.last_sense.asc, (unsigned)usb_msc.last_sense.ascq);
		}
	} else if (!xhci_ctrl.bulk_configured) {
		hakios_say("usbhost: slot %u MSC bulk EP configure failed (comp=%u)\n",
		    (unsigned)res->slot_id, (unsigned)comp);
	}
	lck_mtx_unlock(&xhci_lock);

	if (!attached) {
		return;
	}
	if (usb_disk_bmajor < 0) {
		usb_disk_bmajor = bdevsw_add(-1, &usb_disk_bdevsw);
		usb_disk_cmajor = usb_disk_bmajor < 0 ? -1 :
		    cdevsw_add_with_bdev(-1, &usb_disk_cdevsw, usb_disk_bmajor);
	}
	if (usb_disk_bmajor < 0 || usb_disk_cmajor < 0) {
		hakios_say("usbhost: MSC device numbers unavailable\n");
		usbhost_detach_msc();
		return;
	}

	struct usb_part_table scanned = {0};
	(void)usb_part_scan(usb_disk_part_read, NULL, bsize, blocks, &scanned);

	lck_mtx_lock(&xhci_lock);
	usb_disk_parts = scanned;
	for (uint32_t i = 0; i < scanned.count && i < USB_PART_MAX; i++) {
		usb_disk_slice_bsize[i + 1u] = bsize;
	}
	lck_mtx_unlock(&xhci_lock);

	for (uint32_t i = 0; i < scanned.count && i < USB_PART_MAX; i++) {
		int m = (int)(i + 1u);
		usb_disk_part_bnodes[i] = devfs_make_node(makedev(usb_disk_bmajor, m), DEVFS_BLOCK,
		    UID_ROOT, GID_OPERATOR, 0640, "usb_disk0s%u", (unsigned)m);
		usb_disk_part_cnodes[i] = devfs_make_node(makedev(usb_disk_cmajor, m), DEVFS_CHAR,
		    UID_ROOT, GID_OPERATOR, 0640, "rusb_disk0s%u", (unsigned)m);
	}

	usb_disk_bnode = devfs_make_node(makedev(usb_disk_bmajor, 0), DEVFS_BLOCK,
	    UID_ROOT, GID_OPERATOR, 0640, "usb_disk0");
	usb_disk_cnode = devfs_make_node(makedev(usb_disk_cmajor, 0), DEVFS_CHAR,
	    UID_ROOT, GID_OPERATOR, 0640, "rusb_disk0");
	if (usb_disk_bnode == NULL || usb_disk_cnode == NULL) {
		hakios_say("usbhost: MSC devfs node creation failed\n");
		usbhost_detach_msc();
		return;
	}
	hakios_say("usbhost: /dev/usb_disk0 ready (%s %s: %llu x %uB = %llu MiB, %u %s)\n",
	    inq.vendor[0] ? inq.vendor : "USB", inq.product[0] ? inq.product : "Disk",
	    (unsigned long long)blocks, (unsigned)bsize,
	    (unsigned long long)((blocks * bsize) >> 20),
	    (unsigned)scanned.count,
	    scanned.scheme == USB_PART_GPT ? "GPT" :
	    (scanned.scheme == USB_PART_MBR ? "MBR" : "raw"));
}

static const char *
usb_iface_kind_name(enum usb_iface_kind kind)
{
	switch (kind) {
	case USB_IFACE_HID_KEYBOARD: return "HID keyboard";
	case USB_IFACE_HID_MOUSE:    return "HID mouse";
	case USB_IFACE_MASS_STORAGE: return "Mass Storage";
	case USB_IFACE_AUDIO:        return "Audio";
	default:                     return "other";
	}
}

static void
usbhost_configure_device(const struct xhci_enum_result *res)
{
	struct usb_config_summary cfg;
	struct usb_uac_stream uac_stream = {0};
	bool have_uac = false;
	uint8_t comp = 0;

	lck_mtx_lock(&xhci_lock);
	bool got_cfg = xhci_get_config_descriptor(&xhci_ctrl, res->slot_id, 0u, 2000u, &cfg, &comp);
	if (got_cfg && cfg.has_audio) {
		size_t raw_len = cfg.total_length > XHCI_XFER_BUF_SIZE ?
		    XHCI_XFER_BUF_SIZE : cfg.total_length;
		have_uac = usb_uac_parse_config(xhci_ctrl.xfer_buf, raw_len, &uac_stream);
	}
	lck_mtx_unlock(&xhci_lock);
	if (!got_cfg) {
		hakios_say("usbhost: slot %u config descriptor failed (comp=%u)\n",
		    (unsigned)res->slot_id, (unsigned)comp);
		return;
	}
	hakios_say("usbhost: slot %u cfg=%u total=%u ifaces=%u\n",
	    (unsigned)res->slot_id, (unsigned)cfg.config_value,
	    (unsigned)cfg.total_length, (unsigned)cfg.iface_count);
	for (uint8_t i = 0; i < cfg.iface_count; i++) {
		const struct usb_interface_info *ifc = &cfg.ifaces[i];
		hakios_say("usbhost: slot %u iface %u: %s (%02x/%02x/%02x) intr_in=0x%02x(%u,%u) bulk_in=0x%02x bulk_out=0x%02x\n",
		    (unsigned)res->slot_id, (unsigned)ifc->iface_num,
		    usb_iface_kind_name(ifc->kind),
		    (unsigned)ifc->iface_class, (unsigned)ifc->iface_subclass,
		    (unsigned)ifc->iface_protocol,
		    (unsigned)(ifc->has_intr_in ? ifc->intr_in.ep_addr : 0u),
		    (unsigned)(ifc->has_intr_in ? ifc->intr_in.max_packet : 0u),
		    (unsigned)(ifc->has_intr_in ? ifc->intr_in.interval : 0u),
		    (unsigned)(ifc->has_bulk_in ? ifc->bulk_in.ep_addr : 0u),
		    (unsigned)(ifc->has_bulk_out ? ifc->bulk_out.ep_addr : 0u));
	}

	lck_mtx_lock(&xhci_lock);
	bool set_cfg = xhci_control_no_data(&xhci_ctrl, res->slot_id,
	    xhci_trb_set_configuration(cfg.config_value), 2000u, &comp);
	lck_mtx_unlock(&xhci_lock);
	if (!set_cfg) {
		hakios_say("usbhost: slot %u SET_CONFIGURATION(%u) failed (comp=%u)\n",
		    (unsigned)res->slot_id, (unsigned)cfg.config_value, (unsigned)comp);
		return;
	}
	hakios_say("usbhost: slot %u configured (cfg=%u)\n",
	    (unsigned)res->slot_id, (unsigned)cfg.config_value);

	if (have_uac) {
		lck_mtx_lock(&xhci_lock);
		usb_audio_stream = uac_stream;
		usb_audio_attached = true;
		lck_mtx_unlock(&xhci_lock);
		hakios_say("usbhost: slot %u UAC%u audio detected (iface=%u alt=%u ep=0x%02x %uch %u-bit %uHz mps=%u)\n",
		    (unsigned)res->slot_id, (unsigned)uac_stream.uac_ver,
		    (unsigned)uac_stream.as_iface, (unsigned)uac_stream.alt_setting,
		    (unsigned)uac_stream.ep_addr, (unsigned)uac_stream.channels,
		    (unsigned)uac_stream.bit_res, (unsigned)uac_stream.rate,
		    (unsigned)uac_stream.max_packet);
	}

	int hid_idx = cfg.hid_kbd_index >= 0 ? cfg.hid_kbd_index : cfg.hid_mouse_index;
	if (hid_idx >= 0) {
		const struct usb_interface_info *hid = &cfg.ifaces[hid_idx];
		if (hid->has_intr_in) {
			lck_mtx_lock(&xhci_lock);
			bool hid_ready = false;
			bool hid_tried = false;
			uint8_t hid_dci = 0;
			if (!xhci_ctrl.intr_configured) {
				hid_tried = true;
				(void)xhci_control_no_data(&xhci_ctrl, res->slot_id,
				    xhci_trb_hid_set_protocol(hid->iface_num, 0u), 2000u, &comp);
				(void)xhci_control_no_data(&xhci_ctrl, res->slot_id,
				    xhci_trb_hid_set_idle(hid->iface_num, 0u, 0u), 2000u, &comp);
				if (xhci_configure_intr_in_ep(&xhci_ctrl, res->slot_id, res->port,
				    res->speed, &hid->intr_in, 2000u, &comp)) {
					xhci_hid_kind = hid->kind;
					xhci_hid_have_report = false;
					hid_ready = true;
					hid_dci = xhci_ctrl.intr_dci;
				}
			}
			lck_mtx_unlock(&xhci_lock);
			if (hid_ready) {
				hakios_say("usbhost: slot %u %s intr_in ep=0x%02x dci=%u mps=%u interval=%u ready\n",
				    (unsigned)res->slot_id, usb_iface_kind_name(hid->kind),
				    (unsigned)hid->intr_in.ep_addr, (unsigned)hid_dci,
				    (unsigned)hid->intr_in.max_packet, (unsigned)hid->intr_in.interval);
			} else if (hid_tried) {
				hakios_say("usbhost: slot %u %s intr_in configure failed (comp=%u)\n",
				    (unsigned)res->slot_id, usb_iface_kind_name(hid->kind),
				    (unsigned)comp);
			}
		}
	}

	if (cfg.msc_index >= 0) {
		usbhost_attach_msc(res, &cfg.ifaces[cfg.msc_index]);
	}
}

static void
usbhost_poll_hid(void)
{
	if (!monitor_host || usbnet_active) {
		return;
	}
	uint8_t report[8] = {0};
	uint8_t comp = 0;
	enum usb_iface_kind kind = USB_IFACE_OTHER;
	int n = 0;

	lck_mtx_lock(&xhci_lock);
	if (xhci_ctrl.running && xhci_ctrl.intr_configured) {
		kind = xhci_hid_kind;
		n = xhci_poll_intr_in(&xhci_ctrl, report, sizeof(report), &comp);
		if (n < 0) {
			xhci_ctrl.intr_configured = false;
			xhci_ctrl.intr_pending = false;
		}
	}
	lck_mtx_unlock(&xhci_lock);

	if (n > 0) {
		if (!xhci_hid_have_report || memcmp(report, xhci_hid_last_report, sizeof(report)) != 0) {
			memcpy(xhci_hid_last_report, report, sizeof(report));
			xhci_hid_have_report = true;
			hakios_say("usbhost: %s report (%dB): %02x %02x %02x %02x %02x %02x %02x %02x\n",
			    usb_iface_kind_name(kind), n,
			    (unsigned)report[0], (unsigned)report[1], (unsigned)report[2],
			    (unsigned)report[3], (unsigned)report[4], (unsigned)report[5],
			    (unsigned)report[6], (unsigned)report[7]);
		}
	} else if (n < 0) {
		hakios_say("usbhost: %s intr_in poll error (comp=%u)\n",
		    usb_iface_kind_name(kind), (unsigned)comp);
	}
}

static void
usbhost_detach_device(bool disable_slot)
{
	usbhost_detach_msc();

	bool was_audio = false;
	lck_mtx_lock(&xhci_lock);
	if (disable_slot && xhci_ctrl.running && xhci_active_slot != 0) {
		(void)xhci_disable_slot(&xhci_ctrl, xhci_active_slot, 2000u, NULL);
	}
	xhci_ctrl.intr_configured = false;
	xhci_ctrl.intr_pending = false;
	xhci_ctrl.intr_slot_id = 0;
	xhci_ctrl.bulk_configured = false;
	xhci_ctrl.bulk_slot_id = 0;
	xhci_hid_kind = USB_IFACE_OTHER;
	xhci_hid_have_report = false;
	was_audio = usb_audio_attached;
	usb_audio_attached = false;
	memset(&usb_audio_stream, 0, sizeof(usb_audio_stream));
	xhci_active_port = -1;
	xhci_active_slot = 0;
	lck_mtx_unlock(&xhci_lock);

	if (was_audio) {
		hakios_say("usbhost: USB audio detached\n");
	}
}

static void
usbhost_stop_host(void)
{
	usbhost_detach_device(true);

	lck_mtx_lock(&xhci_lock);
	if (xhci_ctrl.running) {
		(void)xhci_ctrl_stop(&xhci_ctrl, 200u);
	}
	memset(xhci_port_retries, 0, sizeof(xhci_port_retries));
	memset(xhci_port_cooldown, 0, sizeof(xhci_port_cooldown));
	lck_mtx_unlock(&xhci_lock);

	if (dwc3_in_host_mode && !usbnet_active && usb0_base != 0) {
		struct dwc3_mmio usb0_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &usb0_base };
		uint32_t snpsid = 0;
		bool restored = dwc3_set_device_mode(&usb0_io, usbnet_active, &snpsid);
		dwc3_in_host_mode = false;
		hakios_say("usbhost: DWC3 device mode restore %s\n", restored ? "ok" : "failed");
	}
}

static bool
usbhost_enumerate_and_configure_port(uint8_t p)
{
	struct xhci_enum_result res;
	lck_mtx_lock(&xhci_lock);
	bool enum_ok = xhci_enumerate_port(&xhci_ctrl, p, 2000u, &res);
	if (!enum_ok && res.slot_id != 0 && xhci_ctrl.running) {
		(void)xhci_disable_slot(&xhci_ctrl, res.slot_id, 2000u, NULL);
	}
	if (enum_ok) {
		xhci_active_port = (int)p;
		xhci_active_slot = res.slot_id;
	}
	lck_mtx_unlock(&xhci_lock);

	if (enum_ok) {
		hakios_say("usbhost: port %u enumerated: slot=%u speed=%u vid=0x%04x pid=0x%04x class=%02x/%02x/%02x mps0=%u\n",
		    (unsigned)res.port, (unsigned)res.slot_id, (unsigned)res.speed,
		    (unsigned)res.desc.idVendor, (unsigned)res.desc.idProduct,
		    (unsigned)res.desc.bDeviceClass, (unsigned)res.desc.bDeviceSubClass,
		    (unsigned)res.desc.bDeviceProtocol, (unsigned)res.desc.bMaxPacketSize0);
		usbhost_configure_device(&res);
		return true;
	}
	hakios_say("usbhost: port %u enumeration failed stage=%u slot=%u speed=%u comp=%u\n",
	    (unsigned)res.port, (unsigned)res.stage, (unsigned)res.slot_id,
	    (unsigned)res.speed, (unsigned)res.comp_code);
	return false;
}

static void
usbhost_poll_ports(void)
{
	if (!monitor_host || usbnet_active || usb0_base == 0) {
		return;
	}
	lck_mtx_lock(&xhci_lock);
	bool running = xhci_ctrl.running;
	uint8_t max_ports = xhci_ctrl.info.max_ports;
	uint8_t caplength = xhci_ctrl.info.caplength;
	lck_mtx_unlock(&xhci_lock);
	if (!running) {
		return;
	}
	if (max_ports > USBHOST_MAX_PORTS) {
		max_ports = USBHOST_MAX_PORTS;
	}

	for (uint8_t p = 0; p < max_ports; p++) {
		uint32_t portsc = mmio_read32(&usb0_base, caplength + XHCI_OP_PORTSC(p));
		enum xhci_port_action act = xhci_port_hotplug_action(portsc,
		    xhci_active_port == (int)p, xhci_active_port >= 0);

		if (act == XHCI_PORT_ACTION_DETACH || act == XHCI_PORT_ACTION_REATTACH) {
			struct xhci_port_status st = xhci_decode_portsc(portsc);
			hakios_say("usbhost: port %u %s (raw=0x%08x ccs=%u ped=%u oca=%u)\n",
			    (unsigned)(p + 1u),
			    st.overcurrent ? "overcurrent" :
			    (act == XHCI_PORT_ACTION_REATTACH ? "reattach" : "disconnected"),
			    portsc, (unsigned)st.connected, (unsigned)st.enabled,
			    (unsigned)st.overcurrent);
			usbhost_detach_device(true);
			lck_mtx_lock(&xhci_lock);
			xhci_port_clear_changes(&xhci_ctrl, p);
			lck_mtx_unlock(&xhci_lock);
			xhci_port_retries[p] = 0;
			xhci_port_cooldown[p] = 0;
			if (act == XHCI_PORT_ACTION_REATTACH) {
				act = XHCI_PORT_ACTION_ATTACH;
			}
		}

		if (act == XHCI_PORT_ACTION_ATTACH) {
			if (xhci_port_cooldown[p] > 0) {
				xhci_port_cooldown[p]--;
				continue;
			}
			if (xhci_port_retries[p] >= USBHOST_ENUM_RETRIES) {
				continue;
			}
			if (usbhost_enumerate_and_configure_port(p)) {
				xhci_port_retries[p] = 0;
				xhci_port_cooldown[p] = 0;
			} else {
				xhci_port_retries[p]++;
				xhci_port_cooldown[p] = USBHOST_ENUM_COOLDOWN;
			}
		} else if (act == XHCI_PORT_ACTION_CLEAR_CHANGES) {
			lck_mtx_lock(&xhci_lock);
			xhci_port_clear_changes(&xhci_ctrl, p);
			lck_mtx_unlock(&xhci_lock);
			if ((portsc & XHCI_PORTSC_CCS) == 0) {
				xhci_port_retries[p] = 0;
				xhci_port_cooldown[p] = 0;
			}
		}
	}

	if (xhci_active_port >= 0 && xhci_ctrl.running && xhci_ctrl.intr_configured) {
		usbhost_poll_hid();
	}
}

static bool
usbhost_start_host(void)
{
	if (!monitor_host || usbnet_active || gcc_base == 0 || qusb2_base == 0 || usb0_base == 0) {
		return false;
	}
	usbhost_detach_device(false);
	struct dwc3_mmio gcc_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &gcc_base };
	struct dwc3_mmio qusb2_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &qusb2_base };
	struct dwc3_mmio usb0_io = { .read32 = mmio_read32, .write32 = mmio_write32, .ctx = &usb0_base };
	uint32_t gdscr = 0, master = 0;

	if (!gcc_usb30_prim_powered(&gcc_io, &gdscr, &master)) {
		hakios_say("usbhost: GCC USB30_PRIM not powered (gdscr=0x%08x master=0x%08x)\n",
		    gdscr, master);
		return false;
	}
	bool phy_ok = qusb2_sm8150_init(&qusb2_io, usbnet_active, 200u);
	hakios_say("usbhost: QUSB2 HS PHY init %s\n", phy_ok ? "locked" : "timeout");

	uint32_t snpsid = 0;
	if (!dwc3_set_host_mode(&usb0_io, usbnet_active, &snpsid)) {
		hakios_say("usbhost: DWC3 host mode switch failed (GSNPSID=0x%08x)\n", snpsid);
		return false;
	}
	dwc3_in_host_mode = true;
	hakios_say("usbhost: DWC3 host mode active (GSNPSID=0x%08x)\n", snpsid);

	struct xhci_probe_info info;
	if (!xhci_reset_and_probe(&usb0_io, usbnet_active, 200u, &info)) {
		hakios_say("usbhost: xHCI reset/probe failed\n");
		usbhost_stop_host();
		return false;
	}
	hakios_say("usbhost: xHCI v%x.%02x slots=%u ports=%u intrs=%u csz=%u dboff=0x%x rtsoff=0x%x sts=0x%08x\n",
	    (unsigned)(info.hciversion >> 8), (unsigned)(info.hciversion & 0xffu),
	    (unsigned)info.max_slots, (unsigned)info.max_ports, (unsigned)info.max_intrs,
	    (unsigned)xhci_context_size(info.hccparams1),
	    info.dboff, info.rtsoff, info.usbsts);

	if (!usbhost_alloc_dma()) {
		hakios_say("usbhost: xHCI DMA pool allocation failed\n");
		usbhost_stop_host();
		return false;
	}
	lck_mtx_lock(&xhci_lock);
	bool started = xhci_ctrl_init(&xhci_ctrl, &usb0_io, &info, (void *)xhci_dma_va, xhci_dma_pa,
	    XHCI_DMA_POOL_SIZE, usbhost_cache_sync, NULL) &&
	    xhci_ctrl_start(&xhci_ctrl, usbnet_active, 200u);
	uint8_t max_slots_en = xhci_ctrl.max_slots_en;
	memset(xhci_port_retries, 0, sizeof(xhci_port_retries));
	memset(xhci_port_cooldown, 0, sizeof(xhci_port_cooldown));
	xhci_active_port = -1;
	xhci_active_slot = 0;
	lck_mtx_unlock(&xhci_lock);
	if (!started) {
		hakios_say("usbhost: xHCI controller start failed\n");
		usbhost_stop_host();
		return false;
	}
	hakios_say("usbhost: xHCI running (dma_pa=0x%llx max_slots=%u)\n",
	    (unsigned long long)xhci_dma_pa, (unsigned)max_slots_en);

	for (uint8_t p = 0; p < info.max_ports && p < USBHOST_MAX_PORTS; p++) {
		uint32_t portsc = mmio_read32(&usb0_base, info.caplength + XHCI_OP_PORTSC(p));
		struct xhci_port_status st = xhci_decode_portsc(portsc);
		hakios_say("usbhost: xHCI port %u: raw=0x%08x ccs=%u ped=%u pp=%u speed=%u pls=%u\n",
		    (unsigned)(p + 1u), portsc, (unsigned)st.connected, (unsigned)st.enabled,
		    (unsigned)st.powered, (unsigned)st.speed, (unsigned)st.link_state);
	}
	usbhost_poll_ports();
	return true;
}

static bool
find_channel(struct pm8150b_chan *ch, uint32_t peripheral)
{
	memset(ch, 0, sizeof(*ch));
	for (uint32_t n = 0; n < arb.channels; n++) {
		if (SPMI_ID_OF(hakios_spmi_channel_map(&arb, n)) == peripheral) {
			ch->index = n;
			ch->owner = hakios_spmi_channel_owner(&arb, n);
			ch->observer = hakios_spmi_observer(&arb, n);
			if (ch->owner == arb.system) {
				ch->write = hakios_spmi_map_write(n);
			}
			ch->found = true;
			return true;
		}
	}
	return false;
}

static bool
read_registers(vm_offset_t observer, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	if (observer == 0) {
		return false;
	}
	hakios_spmi_lock();
	const char *problem = hakios_spmi_read(observer, reg, bytes, count);
	hakios_spmi_unlock();
	return problem == NULL;
}

static bool
write_register(vm_offset_t writer, uint8_t reg, uint8_t value)
{
	if (writer == 0) {
		return false;
	}
	hakios_spmi_lock();
	const char *problem = hakios_spmi_write(writer, reg, value);
	hakios_spmi_unlock();
	return problem == NULL;
}

static bool
read_pd(void *context, uint8_t reg, uint8_t *bytes, uint32_t count)
{
	return read_registers(*(vm_offset_t *)context, reg, bytes, count);
}

struct smb5_status {
	uint8_t apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS + 1];
	uint8_t allow, allow_override, options, icl, aicl, fcc, fv, temp, jeita;
};

static bool
read_smb5_status(struct smb5_status *status)
{
	return read_registers(usbin_observer, USBIN_APSD_STATUS, status->apsd, sizeof(status->apsd)) &&
	    read_registers(usbin_observer, USBIN_ADAPTER_ALLOW, &status->allow, 1) &&
	    read_registers(usbin_observer, USBIN_ALLOW_OVERRIDE, &status->allow_override, 1) &&
	    read_registers(usbin_observer, USBIN_OPTIONS_1, &status->options, 1) &&
	    read_registers(usbin_observer, USBIN_ICL_CFG, &status->icl, 1) &&
	    read_registers(dcdc_observer, DCDC_AICL_ICL_STATUS, &status->aicl, 1) &&
	    read_registers(chgr_observer, CHGR_FCC_CFG, &status->fcc, 1) &&
	    read_registers(chgr_observer, CHGR_FV_CFG, &status->fv, 1) &&
	    read_registers(chgr_observer, CHGR_TEMP_STATUS, &status->temp, 1) &&
	    read_registers(chgr_observer, CHGR_JEITA_CFG, &status->jeita, 1);
}

static void
report_smb5(const struct smb5_status *status)
{
	hakios_say("smb5: APSD=0x%02x result=0x%02x QC=0x%02x auth_done=%u HVDCP=%u "
	    "allow=0x%02x override=0x%02x options=0x%02x "
	    "ICL_cfg=%u mA AICL=%u mA FCC_cfg=%u mA FV_cfg=%u mV temp_status=0x%02x JEITA_cfg=0x%02x\n",
	    (unsigned)status->apsd[0], (unsigned)status->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS],
	    (unsigned)status->apsd[USBIN_QC_STATUS - USBIN_APSD_STATUS],
	    (unsigned)!!(status->apsd[0] & USBIN_QC_AUTH_DONE),
	    (unsigned)!!(status->options & USBIN_HVDCP_ENABLE), (unsigned)status->allow,
	    (unsigned)status->allow_override, (unsigned)status->options,
	    status->icl * SMB5_CURRENT_STEP_MA, status->aicl * SMB5_CURRENT_STEP_MA,
	    status->fcc * SMB5_CURRENT_STEP_MA, 3600u + status->fv * 10u,
	    (unsigned)status->temp, (unsigned)status->jeita);
}

static bool
write_smb5_reg(void *context __unused, enum smb5_reg_target target, uint8_t reg, uint8_t value)
{
	switch (target) {
	case SMB5_TARGET_USBIN:
		return write_register(usbin_ch.write, reg, value);
	case SMB5_TARGET_CHGR:
		return write_register(chgr_ch.write, reg, value);
	case SMB5_TARGET_DCDC:
		return write_register(dcdc_ch.write, reg, value);
	}
	return false;
}

static void
apply_fastcharge_plan(const struct smb5_status *status, uint8_t typec_sink,
    bool *fastcharge_active, bool *logged_sdp)
{
	struct smb5_regs regs = {
		.apsd_status = status->apsd[0],
		.apsd_result = status->apsd[USBIN_APSD_RESULT - USBIN_APSD_STATUS],
		.typec_sink = typec_sink,
		.allow = status->allow,
		.options = status->options,
		.icl = status->icl,
		.fcc = status->fcc,
		.temp_status = status->temp,
		.jeita_cfg = status->jeita,
	};

	if ((regs.apsd_result & SMB5_APSD_SDP) != 0) {
		if (*fastcharge_active) {
			bool ok = smb5_reset_fastcharge(&smb5_owners, status->options,
			    write_smb5_reg, NULL);
			hakios_say("smb5: SDP detected; fastcharge reset %s (5000 mV ICL=%u mA)\n",
			    ok ? "ok" : "failed", SMB5_SAFE_ICL_MA);
			*fastcharge_active = false;
			*logged_sdp = true;
		} else if (!*logged_sdp) {
			hakios_say("smb5: SDP detected; keeping ICL=%u mA (5000 mV)\n",
			    status->icl * SMB5_CURRENT_STEP_MA);
			*logged_sdp = true;
		}
		return;
	}
	*logged_sdp = false;

	if (!smb5_fastcharge_writable(&smb5_owners)) {
		return;
	}

	int temp_c = hakios_battery_temperature();
	struct smb5_apply_result res = smb5_apply_fastcharge(&smb5_owners, &regs, temp_c,
	    write_smb5_reg, NULL);
	if (res.plan.permit_write) {
		*fastcharge_active = true;
	}
	if (res.changed) {
		hakios_say("smb5: fastcharge %s target=%u mV HVDCP=%u ICL=%u mA FCC=%u mA T=%d C temp_status=0x%02x\n",
		    res.ok ? "applied" : "write failed", res.plan.voltage_mv,
		    (unsigned)res.plan.hvdcp_enable, res.plan.icl_ma, res.plan.fcc_ma,
		    temp_c, (unsigned)status->temp);
	}
}

static const char *
attachment_name(enum typec_attachment attachment)
{
	switch (attachment) {
	case TYPEC_DETACHED:       return "detached";
	case TYPEC_UNSTABLE:       return "CC debounce in progress";
	case TYPEC_FAULT:          return "Type-C fault";
	case TYPEC_PARTNER_SOURCE: return "source partner, tablet is sink";
	case TYPEC_PARTNER_SINK:   return "DFP attach (Rd sink partner)";
	case TYPEC_ACCESSORY:      return "accessory or unknown termination";
	}
	return "unknown";
}

static const char *
vbus_name(enum usbhost_vbus_state state)
{
	switch (state) {
	case USBHOST_VBUS_INACTIVE:   return "no source attach";
	case USBHOST_VBUS_WAITING:    return "source VBUS unsettled";
	case USBHOST_VBUS_SAFE0:      return "source VBUS at vSafe0V";
	case USBHOST_VBUS_SAFE5:      return "source VBUS at vSafe5V";
	case USBHOST_VBUS_UNEXPECTED: return "inconsistent source VBUS readings";
	}
	return "unknown";
}

static const char *
typec_mode_name(uint8_t config)
{
	switch (config & TYPEC_ROLE_MASK) {
	case 0:                   return "hardware DRP";
	case TYPEC_ROLE_SOURCE:   return "source-only";
	case TYPEC_ROLE_SINK:     return "sink-only";
	case TYPEC_ROLE_DISABLED: return "disabled";
	default:                 return "unrecognized";
	}
}

static void
report_pd(const struct pd_frame *frame)
{
	uint16_t header = pd_header(frame);
	if (header & 0x8000u) {
		return;
	}
	if (pd_source_caps(header)) {
		for (unsigned i = 0; i < pd_object_count(header); i++) {
			unsigned mv, ma;
			if (pd_fixed_supply(frame, i, &mv, &ma)) {
				hakios_say("usbpd: source offer PDO %u: %u mV, %u mA\n", i + 1, mv, ma);
			}
		}
	} else if ((header & 0xf100u) == 0x0100u) {
		unsigned type = header & 0x1fu;
		if (type == 3 || type == 6) {
			hakios_say("usbpd: source sent %s; contract voltage and current unavailable\n",
			    type == 3 ? "Accept" : "PS_RDY");
		}
	}
}

static void
usb_monitor(void *arg __unused, wait_result_t result __unused)
{
	struct pd_frame last_frame = {0};
	struct smb5_status last_charge = {0};
	bool typec_failed = false, pd_failed = false;
	bool have_charge = false, charge_failed = false;
	bool fastcharge_active = false, logged_sdp = false;
	bool otg_boost_active = false;
	const unsigned poll_ms = monitor_host || monitor_pd ? USB_POLL_MS : SMB5_POLL_MS;
	unsigned charge_wait_ms = 0;
	int last_state = -1;
	uint8_t last_misc = 0, last_sm = 0;
	int last_boost = -2;
	bool dark_said = false;

	thread_set_thread_name(current_thread(), "nabu USB port monitor");
	for (;;) {
		uint8_t status[TYPEC_MISC_STATUS - TYPEC_SINK_STATUS + 1];
		if (!read_registers(typec_observer, TYPEC_SINK_STATUS, status, sizeof(status))) {
			if (!typec_failed) {
				hakios_say("%s: PM8150B Type-C status read failed\n",
				    monitor_host ? "usbhost" : monitor_pd ? "usbpd" : "smb5");
			}
			usbhost_stop_host();
			if (otg_boost_active) {
				struct smb5_otg_context fault_ctx = {
					.attachment = TYPEC_FAULT,
					.otg_cmd = DCDC_OTG_ENABLE,
					.host_requested = monitor_host,
					.usbnet_active = usbnet_active,
					.boost_active = true,
				};
				struct smb5_otg_result otg_res = smb5_apply_otg_vbus(&smb5_owners,
				    &fault_ctx, write_smb5_reg, NULL);
				if (otg_res.changed) {
					otg_boost_active = otg_res.enabled;
					hakios_say("smb5: OTG VBUS %s (Type-C read failed)\n",
					    otg_res.ok ? "disabled" : "disable failed");
				}
			}
			typec_failed = true;
			host_start_retries = 0;
			host_start_cooldown = 0;
			last_state = -1;
			last_frame.length = 0;
			have_charge = false;
			goto sleep;
		}
		typec_failed = false;
		uint8_t misc = status[TYPEC_MISC_STATUS - TYPEC_SINK_STATUS];
		uint8_t sm = status[TYPEC_SM_STATUS - TYPEC_SINK_STATUS] & (TYPEC_VSAFE0V | TYPEC_VSAFE5V);
		enum typec_attachment attachment = typec_attachment(misc, status[TYPEC_SOURCE_STATUS - TYPEC_SINK_STATUS]);
		if (monitor_host) {
			uint8_t command = 0, otg_cfg = 0;
			bool have_cmd = read_registers(dcdc_observer, DCDC_OTG_COMMAND, &command, 1);
			bool have_cfg = read_registers(dcdc_observer, DCDC_OTG_CONFIG, &otg_cfg, 1);
			int boost = have_cmd ? !!(command & DCDC_OTG_ENABLE) : -1;
			if (attachment != TYPEC_PARTNER_SINK) {
				if (xhci_ctrl.running || dwc3_in_host_mode) {
					usbhost_stop_host();
				}
				host_start_retries = 0;
				host_start_cooldown = 0;
			}
			if (have_cmd && have_cfg) {
				struct smb5_otg_context otg_ctx = {
					.attachment = attachment,
					.typec_misc = misc,
					.typec_sm = sm,
					.otg_cmd = command,
					.otg_cfg = otg_cfg,
					.host_requested = monitor_host,
					.usbnet_active = usbnet_active,
					.boost_active = otg_boost_active,
				};
				struct smb5_otg_result otg_res = smb5_apply_otg_vbus(&smb5_owners,
				    &otg_ctx, write_smb5_reg, NULL);
				if (otg_res.changed) {
					otg_boost_active = otg_res.enabled;
					boost = otg_res.enabled ? 1 : 0;
					hakios_say("smb5: OTG VBUS %s (%s)\n",
					    otg_res.desired ? (otg_res.ok ? "enabled" : "enable failed") :
						(otg_res.ok ? "disabled" : "disable failed"),
					    attachment_name(attachment));
				}
			}
			if (usbhost_should_run_host(monitor_host, usbnet_active, attachment, misc, sm,
			    have_cfg, otg_cfg)) {
				if (!xhci_ctrl.running) {
					if (host_start_cooldown > 0) {
						host_start_cooldown--;
					} else if (host_start_retries < USBHOST_START_RETRIES) {
						if (usbhost_start_host()) {
							host_start_retries = 0;
							host_start_cooldown = 0;
						} else {
							host_start_retries++;
							host_start_cooldown = USBHOST_START_COOLDOWN;
						}
					}
				} else {
					usbhost_poll_ports();
				}
			} else if (xhci_ctrl.running || dwc3_in_host_mode) {
				usbhost_stop_host();
			}
			if (last_state != (int)attachment || last_misc != misc || last_sm != sm || last_boost != boost) {
				hakios_say("usbhost: %s; CC2=%u VBUS=%u vSafe0V=%u vSafe5V=%u boost command=%s; %s\n",
				    attachment_name(attachment), !!(misc & TYPEC_CC2), !!(misc & TYPEC_VBUS_PRESENT),
				    !!(sm & TYPEC_VSAFE0V), !!(sm & TYPEC_VSAFE5V),
				    boost < 0 ? "unavailable" : boost ? "on" : "off",
				    vbus_name(usbhost_vbus_state(attachment, misc, sm)));
			}
			last_state = attachment;
			last_misc = misc;
			last_sm = sm;
			last_boost = boost;
		}
		const bool sink_vbus = attachment == TYPEC_PARTNER_SOURCE && (misc & TYPEC_VBUS_PRESENT);
		if (monitor_pd && sink_vbus) {
			struct pd_frame frame;
			enum pd_capture capture = pd_peek(read_pd, &pd_observer, &frame);
			if (capture == PD_READ_ERROR && !pd_failed) {
				hakios_say("usbpd: PM8150B PD PHY read failed\n");
			}
			pd_failed = capture == PD_READ_ERROR;
			if (capture == PD_FRAME && (frame.length != last_frame.length ||
			    memcmp(frame.bytes, last_frame.bytes, frame.length) != 0)) {
				report_pd(&frame);
				memcpy(last_frame.bytes, frame.bytes, frame.length);
				last_frame.length = frame.length;
			}
		} else {
			last_frame.length = 0;
		}
		if (!sink_vbus) {
			if (fastcharge_active) {
				bool ok = smb5_reset_fastcharge(&smb5_owners, last_charge.options,
				    write_smb5_reg, NULL);
				hakios_say("smb5: sink VBUS unavailable; fastcharge reset %s (5000 mV ICL=%u mA)\n",
				    ok ? "ok" : "failed", SMB5_SAFE_ICL_MA);
				fastcharge_active = false;
			} else if (have_charge || charge_failed) {
				hakios_say("smb5: sink VBUS unavailable\n");
			}
			have_charge = charge_failed = logged_sdp = false;
			charge_wait_ms = 0;
		} else if (usbin_observer && charge_wait_ms == 0) {
			struct smb5_status charge;
			if (read_smb5_status(&charge)) {
				if (!have_charge || memcmp(&charge, &last_charge, sizeof(charge)) != 0) {
					report_smb5(&charge);
					last_charge = charge;
				}
				apply_fastcharge_plan(&charge, status[0], &fastcharge_active, &logged_sdp);
				have_charge = true;
				charge_failed = false;
			} else {
				if (!charge_failed) {
					hakios_say("smb5: charger status read failed\n");
				}
				have_charge = false;
				charge_failed = true;
			}
			charge_wait_ms = SMB5_POLL_MS;
		}
sleep:
		if (monitor_host && !monitor_pd && !xhci_ctrl.running && !dwc3_in_host_mode && hakios_display_dark()) {
			if (!dark_said) {
				dark_said = true;
				hakios_say("sleep_key: usb port monitor every %u ms while dark and idle (lit: %u ms)\n",
				    USB_POLL_DARK_MS, USB_POLL_MS);
			}
			hakios_display_sleep_ms(USB_POLL_DARK_MS);
			charge_wait_ms = charge_wait_ms > USB_POLL_DARK_MS ? charge_wait_ms - USB_POLL_DARK_MS : 0;
			continue;
		}
		dark_said = false;
		delay_for_interval(poll_ms, NSEC_PER_MSEC);
		charge_wait_ms = charge_wait_ms > poll_ms ? charge_wait_ms - poll_ms : 0;
	}
}

void
hakios_usbhost_init(void)
{
	uint32_t host = 0, pd = 0, net = 0;
	bool has_host_arg = PE_parse_boot_argn("usbhost", &host, sizeof(host));
	monitor_pd = PE_parse_boot_argn("usbpd", &pd, sizeof(pd)) && pd == 1;
	usbnet_active = PE_parse_boot_argn("usbnet", &net, sizeof(net)) && net == 1;
	monitor_host = usbhost_default_monitor(has_host_arg, host, usbnet_active);
	const char *prefix = monitor_host ? "usbhost" : monitor_pd ? "usbpd" : "smb5";
	const struct hakios_board *board = hakios_board();
	if (board == NULL || strcmp(board->name, "nabu") != 0) {
		if (monitor_host || monitor_pd) {
			hakios_say("%s: PM8150B monitor requires nabu\n", prefix);
		}
		return;
	}
	if (!hakios_spmi_map(&arb) || !find_channel(&typec_ch, PM8150B_TYPEC)) {
		hakios_say("%s: PM8150B Type-C channel unavailable\n", prefix);
		return;
	}
	typec_observer = typec_ch.observer;
	find_channel(&dcdc_ch, PM8150B_DCDC);
	find_channel(&chgr_ch, PM8150B_CHGR);
	find_channel(&usbin_ch, PM8150B_USBIN);
	find_channel(&pd_ch, PM8150B_PDPHY);
	dcdc_observer = dcdc_ch.observer;
	chgr_observer = chgr_ch.observer;
	usbin_observer = usbin_ch.observer;
	smb5_owners = (struct smb5_spmi_owners){
		.system_ee = arb.system,
		.chgr_found = chgr_ch.found,
		.dcdc_found = dcdc_ch.found,
		.usbin_found = usbin_ch.found,
		.chgr_owner = chgr_ch.owner,
		.dcdc_owner = dcdc_ch.owner,
		.usbin_owner = usbin_ch.owner,
		.chgr_writable = chgr_ch.write != 0,
		.dcdc_writable = dcdc_ch.write != 0,
		.usbin_writable = usbin_ch.write != 0,
	};
	hakios_say("smb5: SPMI owners (EE=%u): CHGR=%d DCDC=%d USBIN=%d TYPEC=%d PDPHY=%d\n",
	    arb.system,
	    chgr_ch.found ? (int)chgr_ch.owner : -1,
	    dcdc_ch.found ? (int)dcdc_ch.owner : -1,
	    usbin_ch.found ? (int)usbin_ch.owner : -1,
	    typec_ch.found ? (int)typec_ch.owner : -1,
	    pd_ch.found ? (int)pd_ch.owner : -1);
	hakios_say("smb5: fastcharge %s\n",
	    smb5_fastcharge_writable(&smb5_owners) ? "enabled" : "read-only");
	if (!dcdc_observer || !chgr_observer || !usbin_observer) {
		hakios_say("smb5: PM8150B charger channels unavailable\n");
		usbin_observer = 0;
	}
	if (monitor_host) {
		uint8_t mode;
		uint8_t otg[DCDC_OTG_CONFIG - DCDC_OTG_LIMIT + 1];
		hakios_say("usbhost: monitoring CC and VBUS; DWC3 and boost are firmware-owned\n");
		if (read_registers(typec_observer, TYPEC_MODE_CFG, &mode, 1)) {
			hakios_say("usbhost: initial PM8150B Type-C policy %s (0x%02x)\n",
			    typec_mode_name(mode), (unsigned)mode);
		} else {
			hakios_say("usbhost: initial PM8150B Type-C policy unavailable\n");
		}
		if (read_registers(dcdc_observer, DCDC_OTG_LIMIT, otg, sizeof(otg))) {
			hakios_say("usbhost: initial PM8150B OTG enable source %s, current-limit selector %u, writable=%u\n",
			    otg[DCDC_OTG_CONFIG - DCDC_OTG_LIMIT] & DCDC_OTG_HW_ENABLE ? "hardware" : "software",
			    otg[0] & DCDC_OTG_LIMIT_MASK,
			    (unsigned)usbhost_otg_writable(&smb5_owners));
		} else {
			hakios_say("usbhost: initial PM8150B OTG configuration unavailable\n");
		}
		if (usbnet_active) {
			hakios_say("smb5: OTG VBUS inhibited while usbnet=1 owns DWC3\n");
		} else {
			gcc_base = ml_io_map(SM8150_GCC_BASE, SM8150_GCC_SIZE);
			qusb2_base = ml_io_map(SM8150_QUSB2_PHY_BASE, SM8150_QUSB2_PHY_SIZE);
			usb0_base = ml_io_map(SM8150_USB0_BASE, SM8150_USB0_SIZE);
			if (gcc_base != 0) {
				struct dwc3_mmio gcc_io = { .read32 = mmio_read32, .write32 = NULL, .ctx = &gcc_base };
				uint32_t gdscr = 0, master = 0;
				bool powered = gcc_usb30_prim_powered(&gcc_io, &gdscr, &master);
				hakios_say("usbhost: GCC USB30_PRIM gdscr=0x%08x master=0x%08x (%s)\n",
				    gdscr, master, powered ? "powered" : "off");
			}
		}
	}
	if (monitor_pd) {
		pd_observer = pd_ch.observer;
		if (pd_observer == 0) {
			hakios_say("usbpd: PM8150B PD PHY channel unavailable\n");
			monitor_pd = false;
		} else {
			hakios_say("usbpd: monitoring pending RX; 9 V requires authorization from firmware charger policy\n");
		}
	}
	if (monitor_host || monitor_pd || usbin_observer) {
		thread_t thread;
		if (kernel_thread_start(usb_monitor, NULL, &thread) == KERN_SUCCESS) {
			thread_deallocate(thread);
		} else {
			hakios_say("%s: could not start USB monitor\n", prefix);
		}
	}
}
