#ifndef HAKIOS_USB_MSC_H
#define HAKIOS_USB_MSC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dwc3_sm8150.h"

#define USB_MSC_CBW_SIGNATURE       0x43425355u
#define USB_MSC_CSW_SIGNATURE       0x53425355u
#define USB_MSC_CBW_LEN             31u
#define USB_MSC_CSW_LEN             13u
#define USB_MSC_CBW_FLAG_OUT        0x00u
#define USB_MSC_CBW_FLAG_IN         0x80u
#define USB_MSC_CSW_STATUS_PASSED   0x00u
#define USB_MSC_CSW_STATUS_FAILED   0x01u
#define USB_MSC_CSW_STATUS_PHASE_ERR 0x02u

#define USB_MSC_REQ_BOMSR           0xffu
#define USB_MSC_REQ_GET_MAX_LUN     0xfeu

#define SCSI_OP_TEST_UNIT_READY     0x00u
#define SCSI_OP_REQUEST_SENSE       0x03u
#define SCSI_OP_INQUIRY             0x12u
#define SCSI_OP_READ_CAPACITY_10    0x25u
#define SCSI_OP_READ_10             0x28u
#define SCSI_OP_WRITE_10            0x2au
#define SCSI_OP_SYNCHRONIZE_CACHE_10 0x35u

#define SCSI_INQUIRY_LEN            36u
#define SCSI_SENSE_LEN              18u
#define SCSI_READ_CAPACITY_10_LEN   8u
#define SCSI_SENSE_UNIT_ATTENTION   0x06u
#define SCSI_SENSE_DATA_PROTECT     0x07u

struct usb_msc_cbw {
	uint32_t tag;
	uint32_t data_len;
	uint8_t flags;
	uint8_t lun;
	uint8_t cdb_len;
	uint8_t cdb[16];
};

struct usb_msc_csw {
	uint32_t signature;
	uint32_t tag;
	uint32_t data_residue;
	uint8_t status;
};

struct usb_msc_inquiry {
	uint8_t peripheral_type;
	bool removable;
	char vendor[9];
	char product[17];
	char rev[5];
};

struct usb_msc_sense {
	uint8_t sense_key;
	uint8_t asc;
	uint8_t ascq;
};

struct usb_msc_dev {
	struct xhci_ctrl *ctrl;
	uint8_t iface_num;
	uint8_t lun;
	uint8_t max_lun;
	uint32_t next_tag;
	uint32_t block_size;
	uint64_t block_count;
	bool ready;
	bool read_only;
	struct usb_msc_inquiry inquiry;
	struct usb_msc_sense last_sense;
};

static inline void
usb_msc_put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline uint32_t
usb_msc_get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void
usb_msc_put_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)((v >> 8) & 0xffu);
	p[1] = (uint8_t)(v & 0xffu);
}

static inline void
usb_msc_put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)((v >> 24) & 0xffu);
	p[1] = (uint8_t)((v >> 16) & 0xffu);
	p[2] = (uint8_t)((v >> 8) & 0xffu);
	p[3] = (uint8_t)(v & 0xffu);
}

static inline uint32_t
usb_msc_get_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	    ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline bool
usb_msc_encode_cbw(const struct usb_msc_cbw *cbw, uint8_t out[USB_MSC_CBW_LEN])
{
	if (cbw == NULL || out == NULL || cbw->cdb_len == 0 || cbw->cdb_len > 16u ||
	    cbw->lun > 15u) {
		return false;
	}
	usb_msc_put_le32(out + 0u, USB_MSC_CBW_SIGNATURE);
	usb_msc_put_le32(out + 4u, cbw->tag);
	usb_msc_put_le32(out + 8u, cbw->data_len);
	out[12] = cbw->flags;
	out[13] = cbw->lun & 0x0fu;
	out[14] = cbw->cdb_len & 0x1fu;
	for (uint8_t i = 0; i < 16u; i++) {
		out[15u + i] = i < cbw->cdb_len ? cbw->cdb[i] : 0u;
	}
	return true;
}

static inline bool
usb_msc_decode_csw(const uint8_t in[USB_MSC_CSW_LEN], struct usb_msc_csw *out)
{
	if (in == NULL || out == NULL) {
		return false;
	}
	uint32_t sig = usb_msc_get_le32(in + 0u);
	if (sig != USB_MSC_CSW_SIGNATURE) {
		return false;
	}
	out->signature = sig;
	out->tag = usb_msc_get_le32(in + 4u);
	out->data_residue = usb_msc_get_le32(in + 8u);
	out->status = in[12];
	return out->status <= USB_MSC_CSW_STATUS_PHASE_ERR;
}

static inline uint8_t
usb_msc_cdb_test_unit_ready(uint8_t cdb[16])
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_TEST_UNIT_READY;
	return 6u;
}

static inline uint8_t
usb_msc_cdb_request_sense(uint8_t cdb[16], uint8_t alloc_len)
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_REQUEST_SENSE;
	cdb[4] = alloc_len;
	return 6u;
}

static inline uint8_t
usb_msc_cdb_inquiry(uint8_t cdb[16], uint8_t alloc_len)
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_INQUIRY;
	cdb[4] = alloc_len;
	return 6u;
}

static inline uint8_t
usb_msc_cdb_read_capacity_10(uint8_t cdb[16])
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_READ_CAPACITY_10;
	return 10u;
}

static inline uint8_t
usb_msc_cdb_read_10(uint8_t cdb[16], uint32_t lba, uint16_t blocks)
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_READ_10;
	usb_msc_put_be32(cdb + 2u, lba);
	usb_msc_put_be16(cdb + 7u, blocks);
	return 10u;
}

static inline uint8_t
usb_msc_cdb_write_10(uint8_t cdb[16], uint32_t lba, uint16_t blocks)
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_WRITE_10;
	usb_msc_put_be32(cdb + 2u, lba);
	usb_msc_put_be16(cdb + 7u, blocks);
	return 10u;
}

static inline uint8_t
usb_msc_cdb_sync_cache_10(uint8_t cdb[16])
{
	xhci_zero_mem(cdb, 16u);
	cdb[0] = SCSI_OP_SYNCHRONIZE_CACHE_10;
	return 10u;
}

static inline void
usb_msc_copy_ascii(char *dst, const uint8_t *src, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		uint8_t c = src[i];
		dst[i] = (c >= 0x20u && c <= 0x7eu) ? (char)c : ' ';
	}
	size_t end = len;
	while (end > 0 && dst[end - 1u] == ' ') {
		end--;
	}
	dst[end] = '\0';
}

static inline bool
usb_msc_parse_inquiry(const uint8_t *buf, size_t len, struct usb_msc_inquiry *out)
{
	if (buf == NULL || out == NULL || len < SCSI_INQUIRY_LEN) {
		return false;
	}
	out->peripheral_type = buf[0] & 0x1fu;
	out->removable = (buf[1] & 0x80u) != 0;
	usb_msc_copy_ascii(out->vendor, buf + 8u, 8u);
	usb_msc_copy_ascii(out->product, buf + 16u, 16u);
	usb_msc_copy_ascii(out->rev, buf + 32u, 4u);
	return true;
}

static inline bool
usb_msc_parse_read_capacity_10(const uint8_t *buf, size_t len,
    uint64_t *block_count_out, uint32_t *block_size_out)
{
	if (buf == NULL || block_count_out == NULL || block_size_out == NULL ||
	    len < SCSI_READ_CAPACITY_10_LEN) {
		return false;
	}
	uint32_t last_lba = usb_msc_get_be32(buf + 0u);
	uint32_t bsize = usb_msc_get_be32(buf + 4u);
	if (bsize < 512u || (bsize & (bsize - 1u)) != 0 || bsize > XHCI_BULK_BUF_SIZE) {
		return false;
	}
	*block_count_out = (uint64_t)last_lba + 1ULL;
	*block_size_out = bsize;
	return true;
}

static inline bool
usb_msc_parse_sense(const uint8_t *buf, size_t len, struct usb_msc_sense *out)
{
	if (buf == NULL || out == NULL || len < SCSI_SENSE_LEN) {
		return false;
	}
	out->sense_key = buf[2] & 0x0fu;
	out->asc = buf[12];
	out->ascq = buf[13];
	return true;
}

static inline struct xhci_trb
xhci_trb_msc_bomsr(uint8_t iface_num)
{
	return xhci_trb_setup_stage(0x21u, USB_MSC_REQ_BOMSR, 0u, iface_num, 0u,
	    XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_msc_get_max_lun(uint8_t iface_num)
{
	return xhci_trb_setup_stage(0xa1u, USB_MSC_REQ_GET_MAX_LUN, 0u, iface_num, 1u,
	    XHCI_TRB_TRT_IN_DATA);
}

static inline bool
usb_msc_reset_recovery(struct usb_msc_dev *dev, unsigned max_polls)
{
	if (dev == NULL || dev->ctrl == NULL || !dev->ctrl->bulk_configured) {
		return false;
	}
	struct xhci_ctrl *ctrl = dev->ctrl;
	uint8_t comp = 0;
	bool ok = xhci_control_no_data(ctrl, ctrl->bulk_slot_id,
	    xhci_trb_msc_bomsr(dev->iface_num), max_polls, &comp);
	if (!xhci_reset_endpoint_halt(ctrl, ctrl->bulk_slot_id, ctrl->bulk_in_dci,
	    ctrl->bulk_in_ep_addr, &ctrl->bulk_in_ring, max_polls, &comp)) {
		ok = false;
	}
	if (!xhci_reset_endpoint_halt(ctrl, ctrl->bulk_slot_id, ctrl->bulk_out_dci,
	    ctrl->bulk_out_ep_addr, &ctrl->bulk_out_ring, max_polls, &comp)) {
		ok = false;
	}
	return ok;
}

static inline bool
usb_msc_bot_command(struct usb_msc_dev *dev, const uint8_t *cdb, uint8_t cdb_len,
    bool dir_in, void *data, uint32_t data_len, unsigned max_polls,
    uint32_t *actual_out, uint8_t *csw_status_out)
{
	if (actual_out != NULL) {
		*actual_out = 0;
	}
	if (csw_status_out != NULL) {
		*csw_status_out = USB_MSC_CSW_STATUS_PHASE_ERR;
	}
	if (dev == NULL || dev->ctrl == NULL || !dev->ctrl->running ||
	    !dev->ctrl->bulk_configured || cdb == NULL || cdb_len == 0 || cdb_len > 16u ||
	    (data_len > 0 && data == NULL) || data_len > XHCI_BULK_BUF_SIZE) {
		return false;
	}
	struct xhci_ctrl *ctrl = dev->ctrl;
	dev->next_tag++;
	if (dev->next_tag == 0) {
		dev->next_tag = 1u;
	}
	struct usb_msc_cbw cbw = {
		.tag = dev->next_tag,
		.data_len = data_len,
		.flags = (data_len > 0 && dir_in) ? USB_MSC_CBW_FLAG_IN : USB_MSC_CBW_FLAG_OUT,
		.lun = dev->lun,
		.cdb_len = cdb_len,
	};
	for (uint8_t i = 0; i < cdb_len; i++) {
		cbw.cdb[i] = cdb[i];
	}
	uint8_t cbw_buf[USB_MSC_CBW_LEN];
	if (!usb_msc_encode_cbw(&cbw, cbw_buf)) {
		return false;
	}

	uint32_t xfer_actual = 0;
	uint8_t comp = 0;
	if (!xhci_bulk_transfer(ctrl, false, cbw_buf, USB_MSC_CBW_LEN, max_polls,
	    &xfer_actual, &comp)) {
		if (comp == XHCI_TRB_COMP_STALL) {
			(void)usb_msc_reset_recovery(dev, max_polls);
		}
		return false;
	}

	uint32_t data_actual = 0;
	if (data_len > 0) {
		if (!xhci_bulk_transfer(ctrl, dir_in, data, data_len, max_polls,
		    &data_actual, &comp)) {
			if (comp == XHCI_TRB_COMP_STALL) {
				uint8_t dci = dir_in ? ctrl->bulk_in_dci : ctrl->bulk_out_dci;
				uint8_t ep = dir_in ? ctrl->bulk_in_ep_addr : ctrl->bulk_out_ep_addr;
				struct xhci_ring *ring = dir_in ? &ctrl->bulk_in_ring : &ctrl->bulk_out_ring;
				if (!xhci_reset_endpoint_halt(ctrl, ctrl->bulk_slot_id, dci, ep,
				    ring, max_polls, &comp)) {
					(void)usb_msc_reset_recovery(dev, max_polls);
					return false;
				}
			} else {
				return false;
			}
		}
	}

	uint8_t csw_buf[USB_MSC_CSW_LEN] = {0};
	uint32_t csw_actual = 0;
	if (!xhci_bulk_transfer(ctrl, true, csw_buf, USB_MSC_CSW_LEN, max_polls,
	    &csw_actual, &comp)) {
		if (comp == XHCI_TRB_COMP_STALL) {
			if (!xhci_reset_endpoint_halt(ctrl, ctrl->bulk_slot_id, ctrl->bulk_in_dci,
			    ctrl->bulk_in_ep_addr, &ctrl->bulk_in_ring, max_polls, &comp) ||
			    !xhci_bulk_transfer(ctrl, true, csw_buf, USB_MSC_CSW_LEN, max_polls,
			    &csw_actual, &comp)) {
				(void)usb_msc_reset_recovery(dev, max_polls);
				return false;
			}
		} else {
			return false;
		}
	}

	struct usb_msc_csw csw;
	if (csw_actual != USB_MSC_CSW_LEN || !usb_msc_decode_csw(csw_buf, &csw) ||
	    csw.tag != cbw.tag) {
		(void)usb_msc_reset_recovery(dev, max_polls);
		return false;
	}
	if (csw_status_out != NULL) {
		*csw_status_out = csw.status;
	}
	if (actual_out != NULL) {
		*actual_out = data_actual;
	}
	if (csw.status == USB_MSC_CSW_STATUS_PHASE_ERR) {
		(void)usb_msc_reset_recovery(dev, max_polls);
		return false;
	}
	return csw.status == USB_MSC_CSW_STATUS_PASSED;
}

static inline uint8_t
usb_msc_get_max_lun(struct usb_msc_dev *dev, unsigned max_polls)
{
	if (dev == NULL || dev->ctrl == NULL || !dev->ctrl->running || !dev->ctrl->bulk_configured) {
		return 0u;
	}
	uint8_t comp = 0;
	if (xhci_control_in(dev->ctrl, dev->ctrl->bulk_slot_id,
	    xhci_trb_msc_get_max_lun(dev->iface_num), 1u, max_polls, &comp)) {
		uint8_t max_lun = dev->ctrl->xfer_buf[0];
		return max_lun <= 15u ? max_lun : 0u;
	}
	return 0u;
}

static inline bool
usb_msc_request_sense(struct usb_msc_dev *dev, unsigned max_polls, struct usb_msc_sense *out)
{
	uint8_t cdb[16];
	uint8_t cdb_len = usb_msc_cdb_request_sense(cdb, SCSI_SENSE_LEN);
	uint8_t buf[SCSI_SENSE_LEN] = {0};
	uint32_t actual = 0;
	uint8_t status = 0;
	if (!usb_msc_bot_command(dev, cdb, cdb_len, true, buf, sizeof(buf),
	    max_polls, &actual, &status) || actual < SCSI_SENSE_LEN) {
		return false;
	}
	struct usb_msc_sense sense;
	if (!usb_msc_parse_sense(buf, actual, &sense)) {
		return false;
	}
	dev->last_sense = sense;
	if (out != NULL) {
		*out = sense;
	}
	return true;
}

static inline bool
usb_msc_inquiry(struct usb_msc_dev *dev, unsigned max_polls, struct usb_msc_inquiry *out)
{
	uint8_t cdb[16];
	uint8_t cdb_len = usb_msc_cdb_inquiry(cdb, SCSI_INQUIRY_LEN);
	uint8_t buf[SCSI_INQUIRY_LEN] = {0};
	uint32_t actual = 0;
	uint8_t status = 0;
	if (!usb_msc_bot_command(dev, cdb, cdb_len, true, buf, sizeof(buf),
	    max_polls, &actual, &status) || actual < SCSI_INQUIRY_LEN) {
		return false;
	}
	struct usb_msc_inquiry inq;
	if (!usb_msc_parse_inquiry(buf, actual, &inq)) {
		return false;
	}
	dev->inquiry = inq;
	if (out != NULL) {
		*out = inq;
	}
	return true;
}

static inline bool
usb_msc_test_unit_ready(struct usb_msc_dev *dev, unsigned max_polls)
{
	uint8_t cdb[16];
	uint8_t cdb_len = usb_msc_cdb_test_unit_ready(cdb);
	uint8_t status = 0;
	if (usb_msc_bot_command(dev, cdb, cdb_len, false, NULL, 0u, max_polls, NULL, &status)) {
		return true;
	}
	if (status == USB_MSC_CSW_STATUS_FAILED) {
		(void)usb_msc_request_sense(dev, max_polls, NULL);
	}
	return false;
}

static inline bool
usb_msc_read_capacity_10(struct usb_msc_dev *dev, unsigned max_polls,
    uint64_t *blocks_out, uint32_t *bsize_out)
{
	uint8_t cdb[16];
	uint8_t cdb_len = usb_msc_cdb_read_capacity_10(cdb);
	uint8_t buf[SCSI_READ_CAPACITY_10_LEN] = {0};
	uint32_t actual = 0;
	uint8_t status = 0;
	if (!usb_msc_bot_command(dev, cdb, cdb_len, true, buf, sizeof(buf),
	    max_polls, &actual, &status)) {
		if (status == USB_MSC_CSW_STATUS_FAILED) {
			(void)usb_msc_request_sense(dev, max_polls, NULL);
		}
		return false;
	}
	uint64_t blocks = 0;
	uint32_t bsize = 0;
	if (!usb_msc_parse_read_capacity_10(buf, actual, &blocks, &bsize)) {
		return false;
	}
	dev->block_count = blocks;
	dev->block_size = bsize;
	if (blocks_out != NULL) {
		*blocks_out = blocks;
	}
	if (bsize_out != NULL) {
		*bsize_out = bsize;
	}
	return true;
}

static inline bool
usb_msc_read_10(struct usb_msc_dev *dev, uint32_t lba, uint16_t blocks,
    void *dst, unsigned max_polls)
{
	if (dev == NULL || !dev->ready || dev->block_size == 0 || dst == NULL || blocks == 0) {
		return false;
	}
	if ((uint64_t)lba >= dev->block_count || (uint64_t)blocks > dev->block_count - lba) {
		return false;
	}
	uint32_t max_blocks = XHCI_BULK_BUF_SIZE / dev->block_size;
	if (max_blocks == 0) {
		return false;
	}
	uint8_t *out = (uint8_t *)dst;
	uint32_t cur_lba = lba;
	uint16_t rem = blocks;

	while (rem > 0) {
		uint16_t take = rem > max_blocks ? (uint16_t)max_blocks : rem;
		uint32_t bytes = (uint32_t)take * dev->block_size;
		uint8_t cdb[16];
		uint8_t cdb_len = usb_msc_cdb_read_10(cdb, cur_lba, take);
		uint32_t actual = 0;
		uint8_t status = 0;
		bool ok = usb_msc_bot_command(dev, cdb, cdb_len, true, out, bytes,
		    max_polls, &actual, &status);
		if (!ok && status == USB_MSC_CSW_STATUS_FAILED) {
			struct usb_msc_sense sense = {0};
			if (usb_msc_request_sense(dev, max_polls, &sense) &&
			    sense.sense_key == SCSI_SENSE_UNIT_ATTENTION) {
				ok = usb_msc_bot_command(dev, cdb, cdb_len, true, out, bytes,
				    max_polls, &actual, &status);
			}
		}
		if (!ok || actual != bytes) {
			return false;
		}
		cur_lba += take;
		out += bytes;
		rem = (uint16_t)(rem - take);
	}
	return true;
}

static inline bool
usb_msc_write_10(struct usb_msc_dev *dev, uint32_t lba, uint16_t blocks,
    const void *src, unsigned max_polls)
{
	if (dev == NULL || !dev->ready || dev->read_only || dev->block_size == 0 ||
	    src == NULL || blocks == 0) {
		return false;
	}
	if ((uint64_t)lba >= dev->block_count || (uint64_t)blocks > dev->block_count - lba) {
		return false;
	}
	uint32_t max_blocks = XHCI_BULK_BUF_SIZE / dev->block_size;
	if (max_blocks == 0) {
		return false;
	}
	const uint8_t *in = (const uint8_t *)src;
	uint32_t cur_lba = lba;
	uint16_t rem = blocks;

	while (rem > 0) {
		uint16_t take = rem > max_blocks ? (uint16_t)max_blocks : rem;
		uint32_t bytes = (uint32_t)take * dev->block_size;
		uint8_t cdb[16];
		uint8_t cdb_len = usb_msc_cdb_write_10(cdb, cur_lba, take);
		uint32_t actual = 0;
		uint8_t status = 0;
		bool ok = usb_msc_bot_command(dev, cdb, cdb_len, false, (void *)(uintptr_t)in,
		    bytes, max_polls, &actual, &status);
		if (!ok && status == USB_MSC_CSW_STATUS_FAILED) {
			struct usb_msc_sense sense = {0};
			if (usb_msc_request_sense(dev, max_polls, &sense)) {
				if (sense.sense_key == SCSI_SENSE_DATA_PROTECT) {
					dev->read_only = true;
					return false;
				}
				if (sense.sense_key == SCSI_SENSE_UNIT_ATTENTION) {
					ok = usb_msc_bot_command(dev, cdb, cdb_len, false,
					    (void *)(uintptr_t)in, bytes, max_polls, &actual, &status);
				}
			}
		}
		if (!ok || actual != bytes) {
			return false;
		}
		cur_lba += take;
		in += bytes;
		rem = (uint16_t)(rem - take);
	}
	return true;
}

static inline bool
usb_msc_sync_cache_10(struct usb_msc_dev *dev, unsigned max_polls)
{
	if (dev == NULL || !dev->ready) {
		return false;
	}
	uint8_t cdb[16];
	uint8_t cdb_len = usb_msc_cdb_sync_cache_10(cdb);
	uint8_t status = 0;
	if (usb_msc_bot_command(dev, cdb, cdb_len, false, NULL, 0u, max_polls, NULL, &status)) {
		return true;
	}
	if (status == USB_MSC_CSW_STATUS_FAILED) {
		(void)usb_msc_request_sense(dev, max_polls, NULL);
	}
	return false;
}

static inline bool
usb_msc_attach(struct usb_msc_dev *dev, struct xhci_ctrl *ctrl, uint8_t iface_num,
    unsigned max_polls)
{
	if (dev == NULL || ctrl == NULL || !ctrl->running || !ctrl->bulk_configured ||
	    max_polls == 0) {
		return false;
	}
	*dev = (struct usb_msc_dev){
		.ctrl = ctrl,
		.iface_num = iface_num,
		.lun = 0u,
		.next_tag = 0u,
	};
	dev->max_lun = usb_msc_get_max_lun(dev, max_polls);

	if (!usb_msc_inquiry(dev, max_polls, NULL)) {
		return false;
	}
	bool tur_ok = false;
	for (unsigned i = 0; i < 10u; i++) {
		if (usb_msc_test_unit_ready(dev, max_polls)) {
			tur_ok = true;
			break;
		}
	}
	if (!tur_ok) {
		return false;
	}
	if (!usb_msc_read_capacity_10(dev, max_polls, NULL, NULL) || dev->block_count == 0) {
		return false;
	}
	dev->ready = true;
	return true;
}

#endif
