/* Part of the loader (included by loader.c, not compiled alone): the MTP interface's bulk streams, carried to XNU's MTP daemon. */
static uint8_t mtp_storage[HK_MTP_MAP_SIZE + HK_MTP_PAGE - 1];
static struct hk_mtp_shared *mtp_shared;
static int mtp_rx_busy, mtp_tx_busy, mtp_tx_zlp;
static uint32_t mtp_tx_slot_end;
static uint64_t mtp_last_data;

#define MTP_CACHE(op, object) do {                                      \
	uint64_t at = (uint64_t)(uintptr_t)&(object);                     \
	op(at, at + sizeof(object));                                    \
} while (0)

static void
mtp_prepare(void)
{
	if (USB == NULL || mtp_rx_buf == NULL) return;
	USB->abort_xfer(HK_MTP_EP_OUT);
	USB->abort_xfer(HK_MTP_EP_IN);
	uintptr_t pa = ((uintptr_t)mtp_storage + HK_MTP_PAGE - 1) & ~(uintptr_t)(HK_MTP_PAGE - 1);
	mtp_shared = (void *)pa;
	memset(mtp_shared, 0, __builtin_offsetof(struct hk_mtp_shared, out_ring));
	mtp_shared->magic = HK_MTP_MAGIC;
	mtp_shared->version = HK_MTP_VERSION;
	mtp_shared->link.value = usb_connected ? 3 : 2;
	mtp_rx_busy = mtp_tx_busy = mtp_tx_zlp = 0;
	clean_dcache((uint64_t)pa, (uint64_t)pa + __builtin_offsetof(struct hk_mtp_shared, out_ring));
}

static unsigned
mtp_max_packet(void)
{
	if (PLAT->usb == 0) return 512;
	uint32_t speed = *(volatile uint32_t *)(uintptr_t)(PLAT->usb + DWC3_DSTS) & 7u;
	return speed == 4 || speed == 5 ? 1024 : speed == 0 ? 512 : 64;
}

static void
mtp_link_changed(void)
{
	if (mtp_shared == NULL) return;
	if (!usb_connected || mtp_rx_busy) USB->abort_xfer(HK_MTP_EP_OUT);
	if (!usb_connected || mtp_tx_busy) USB->abort_xfer(HK_MTP_EP_IN);
	mtp_rx_busy = mtp_tx_busy = mtp_tx_zlp = 0;
	uint32_t link = mtp_shared->link.value + 1;
	if ((link & 1u) != (usb_connected ? 1u : 0u)) link++;
	mtp_shared->link.value = link;
	MTP_CACHE(clean_dcache, mtp_shared->link);
	MTP_CACHE(flush_dcache, mtp_shared->in_head);
	mtp_shared->in_tail.value = mtp_shared->in_head.value;
	MTP_CACHE(clean_dcache, mtp_shared->in_tail);
}

static int
mtp_event(uint32_t msg, const usb_device_event_data *data)
{
	if (mtp_shared == NULL || msg != UsbDeviceEventTransferNotification) return 0;
	uint8_t endpoint = data->transfer.endpoint_index;
	if (endpoint == HK_MTP_EP_OUT) {
		if (data->transfer.status == UsbDeviceTransferStatusActive) return 1;
		mtp_rx_busy = 0;
		mtp_last_data = READ_SYSREG(CNTVCT_EL0);
		uint64_t bytes = data->transfer.bytes_completed;
		if (data->transfer.status != UsbDeviceTransferStatusCompleteOK || bytes == 0 || bytes > HK_MTP_XFER)
			return 1;
		invalidate_dcache((uintptr_t)mtp_rx_buf, (uintptr_t)mtp_rx_buf + bytes);
		uint32_t head = mtp_shared->out_head.value;
		uint32_t at = head % HK_MTP_OUT_RING, first = HK_MTP_OUT_RING - at;
		if (first > bytes) first = (uint32_t)bytes;
		memcpy(mtp_shared->out_ring + at, mtp_rx_buf, first);
		clean_dcache((uint64_t)(uintptr_t)(mtp_shared->out_ring + at),
		    (uint64_t)(uintptr_t)(mtp_shared->out_ring + at + first));
		if (first < bytes) {
			memcpy(mtp_shared->out_ring, mtp_rx_buf + first, (size_t)(bytes - first));
			clean_dcache((uint64_t)(uintptr_t)mtp_shared->out_ring,
			    (uint64_t)(uintptr_t)(mtp_shared->out_ring + (bytes - first)));
		}
		__asm__ volatile ("dsb sy" ::: "memory");
		mtp_shared->out_head.value = head + (uint32_t)bytes;
		MTP_CACHE(clean_dcache, mtp_shared->out_head);
		return 1;
	}
	if (endpoint == HK_MTP_EP_IN) {
		if (data->transfer.status == UsbDeviceTransferStatusActive) return 1;
		mtp_tx_busy = 0;
		mtp_last_data = READ_SYSREG(CNTVCT_EL0);
		if (mtp_tx_zlp && data->transfer.status == UsbDeviceTransferStatusCompleteOK &&
		    !EFI_ERROR(usb_submit(HK_MTP_EP_IN, 0, mtp_tx_buf))) {
			mtp_tx_zlp = 0;
			mtp_tx_busy = 1;
			return 1;
		}
		mtp_tx_zlp = 0;
		mtp_shared->in_tail.value = mtp_tx_slot_end;
		MTP_CACHE(clean_dcache, mtp_shared->in_tail);
		return 1;
	}
	return endpoint == HK_MTP_EP_EVENT;
}

static int
mtp_busy(void)
{
	return mtp_shared != NULL && READ_SYSREG(CNTVCT_EL0) - mtp_last_data < READ_SYSREG(CNTFRQ_EL0) / 10;
}

static void
mtp_poll(void)
{
	if (mtp_shared == NULL || running_live == NULL) return;
	MTP_CACHE(flush_dcache, mtp_shared->daemon);
	if (!usb_mtp_exposed) {
		if (mtp_shared->daemon.value != 0 && usb_expose_mtp()) mtp_link_changed();
		return;
	}
	if (!hk_mtp_live(mtp_shared->link.value, mtp_shared->daemon.value)) return;
	if (!mtp_rx_busy) {
		MTP_CACHE(flush_dcache, mtp_shared->out_tail);
		uint32_t used = mtp_shared->out_head.value - mtp_shared->out_tail.value;
		if (used <= HK_MTP_OUT_RING - HK_MTP_XFER &&
		    !EFI_ERROR(usb_submit(HK_MTP_EP_OUT, HK_MTP_XFER, mtp_rx_buf)))
			mtp_rx_busy = 1;
	}
	if (mtp_tx_busy) return;
	MTP_CACHE(flush_dcache, mtp_shared->in_head);
	uint32_t tail = mtp_shared->in_tail.value, head = mtp_shared->in_head.value;
	if (tail == head || head - tail > HK_MTP_IN_SLOTS) return;
	uint32_t length = 0, end = tail, flags = 0;
	while (end != head) {
		struct hk_mtp_slot_head *slot = &mtp_shared->in_heads[end % HK_MTP_IN_SLOTS];
		MTP_CACHE(flush_dcache, *slot);
		uint32_t bytes = slot->length;
		if (slot->link != mtp_shared->link.value || bytes > HK_MTP_XFER) {
			if (end == tail) {
				mtp_shared->in_tail.value = tail + 1;
				MTP_CACHE(clean_dcache, mtp_shared->in_tail);
			}
			return;
		}
		if (length + bytes > HK_MTP_XFER) break;
		uint8_t *src = mtp_shared->in_data[end % HK_MTP_IN_SLOTS];
		flush_dcache((uint64_t)(uintptr_t)src, (uint64_t)(uintptr_t)(src + bytes));
		memcpy(mtp_tx_buf + length, src, bytes);
		length += bytes;
		flags = slot->flags;
		end++;
		if (flags & HK_MTP_END) break;
	}
	if (end == tail) return;
	if (EFI_ERROR(usb_submit(HK_MTP_EP_IN, length, mtp_tx_buf))) return;
	mtp_tx_busy = 1;
	mtp_tx_slot_end = end;
	mtp_tx_zlp = (flags & HK_MTP_END) && length % mtp_max_packet() == 0;
}
