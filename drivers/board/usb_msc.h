/*
 * USB Mass Storage Bulk-Only Transport (BOT), SCSI transparent command builders/parsers,
 * and MBR/GPT partition table parser.
 * Pure C header — shared by drivers/board/usbhost.c and host unit tests.
 */
#ifndef HAKIOS_USB_MSC_H
#define HAKIOS_USB_MSC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "xhci_usb.h"

#define USB_MSC_CBW_SIGNATURE   0x43425355u /* "USBC" */
#define USB_MSC_CSW_SIGNATURE   0x53425355u /* "USBS" */
#define USB_MSC_CBW_FLAG_OUT    0x00u
#define USB_MSC_CBW_FLAG_IN     0x80u

#define USB_MSC_CSW_OK          0x00u
#define USB_MSC_CSW_FAILED      0x01u
#define USB_MSC_CSW_PHASE_ERR   0x02u

#define USB_MSC_REQ_BOM_RESET   0xffu
#define USB_MSC_REQ_GET_MAX_LUN 0xfeu

#define SCSI_OP_TEST_UNIT_READY 0x00u
#define SCSI_OP_REQUEST_SENSE   0x03u
#define SCSI_OP_INQUIRY         0x12u
#define SCSI_OP_READ_CAP10      0x25u
#define SCSI_OP_READ10          0x28u
#define SCSI_OP_WRITE10         0x2au
#define SCSI_OP_SYNC_CACHE10    0x35u
#define SCSI_OP_READ16          0x88u
#define SCSI_OP_WRITE16         0x8au
#define SCSI_OP_SERVICE_ACT16   0x9eu

#define USB_MSC_BOT_ATTEMPTS 3u
#define USB_MSC_PROBE_TIMEOUT_MS 16000u
#define USB_MSC_IO_TIMEOUT_MS 10000u
#define USB_MSC_PROBE_PHASE_MS 6000u
#define USB_MSC_IO_PHASE_MS 5000u

struct usb_msc_timeout {
	uint64_t deadline;
	unsigned phase_ms;
};

static inline struct usb_msc_timeout
usb_msc_timeout_start(uint64_t now, uint8_t opcode)
{
	bool probe = opcode == SCSI_OP_INQUIRY || opcode == SCSI_OP_TEST_UNIT_READY ||
	    opcode == SCSI_OP_READ_CAP10 || opcode == SCSI_OP_SERVICE_ACT16;
	return (struct usb_msc_timeout){
		.deadline = now + (probe ? USB_MSC_PROBE_TIMEOUT_MS : USB_MSC_IO_TIMEOUT_MS) * 1000ULL,
		.phase_ms = probe ? USB_MSC_PROBE_PHASE_MS : USB_MSC_IO_PHASE_MS,
	};
}

static inline uint64_t
usb_msc_phase_deadline(uint64_t now, uint64_t deadline, unsigned limit_ms)
{
	uint64_t limit = now + limit_ms * 1000ULL;
	return limit < deadline ? limit : deadline;
}

enum usb_msc_bot_action {
	USB_MSC_BOT_DONE,
	USB_MSC_BOT_RESET,
	USB_MSC_BOT_COMMAND,
};

static inline enum usb_msc_bot_action
usb_msc_bot_next(unsigned round, bool connected, bool reset_needed, uint64_t now, uint64_t deadline)
{
	if (round >= USB_MSC_BOT_ATTEMPTS || !connected || now >= deadline) return USB_MSC_BOT_DONE;
	return reset_needed ? USB_MSC_BOT_RESET : USB_MSC_BOT_COMMAND;
}
#define SCSI_SA_READ_CAP16      0x10u

#define SCSI_SK_NO_SENSE        0x00u
#define SCSI_SK_RECOVERED_ERR   0x01u
#define SCSI_SK_NOT_READY       0x02u
#define SCSI_SK_MEDIUM_ERR      0x03u
#define SCSI_SK_HARDWARE_ERR    0x04u
#define SCSI_SK_ILLEGAL_REQ     0x05u
#define SCSI_SK_UNIT_ATTENTION  0x06u
#define SCSI_SK_DATA_PROTECT    0x07u
#define SCSI_SK_ABORTED_CMD     0x0bu

#define SCSI_ASC_NOT_READY      0x04u
#define SCSI_ASC_NO_MEDIUM      0x3au

#define USB_MSC_MAX_PARTS       8u

static inline unsigned
usb_msc_publish_slice(unsigned index, unsigned part_count)
{
	return index == part_count ? 0u : index + 1u;
}

struct __attribute__((packed)) usb_msc_cbw {
	uint32_t signature;
	uint32_t tag;
	uint32_t data_length;
	uint8_t flags;
	uint8_t lun;
	uint8_t cb_length;
	uint8_t cb[16];
};
_Static_assert(sizeof(struct usb_msc_cbw) == 31u, "USB MSC CBW must be 31 bytes");

struct __attribute__((packed)) usb_msc_csw {
	uint32_t signature;
	uint32_t tag;
	uint32_t data_residue;
	uint8_t status;
};
_Static_assert(sizeof(struct usb_msc_csw) == 13u, "USB MSC CSW must be 13 bytes");

struct usb_msc_inquiry_info {
	uint8_t pdt;
	bool removable;
	char vendor[9];
	char product[17];
};

struct usb_msc_sense_info {
	uint8_t response_code;
	uint8_t sense_key;
	uint8_t asc;
	uint8_t ascq;
};

enum usb_msc_sense_action {
	USB_MSC_SENSE_OK = 0,
	USB_MSC_SENSE_RETRY_IMMEDIATE,
	USB_MSC_SENSE_RETRY_DELAY,
	USB_MSC_SENSE_NO_MEDIA,
	USB_MSC_SENSE_FATAL,
};

struct usb_msc_partition {
	uint64_t start_lba;
	uint64_t num_blocks;
	uint8_t mbr_type;
};

static inline uint16_t
usb_msc_le16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t
usb_msc_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t
usb_msc_le64(const uint8_t *p)
{
	return (uint64_t)usb_msc_le32(p) | ((uint64_t)usb_msc_le32(p + 4) << 32);
}

static inline uint32_t
usb_msc_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	    ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline uint64_t
usb_msc_be64(const uint8_t *p)
{
	return ((uint64_t)usb_msc_be32(p) << 32) | (uint64_t)usb_msc_be32(p + 4);
}

static inline struct xhci_trb
xhci_trb_msc_bom_reset(uint8_t iface)
{
	return xhci_trb_setup_stage(0x21u, USB_MSC_REQ_BOM_RESET, 0u, iface, 0u,
	    XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_msc_get_max_lun(uint8_t iface)
{
	return xhci_trb_setup_stage(0xa1u, USB_MSC_REQ_GET_MAX_LUN, 0u, iface, 1u,
	    XHCI_TRB_TRT_IN_DATA);
}

static inline bool
usb_msc_reset_requests(uint8_t iface, uint8_t bulk_in, uint8_t bulk_out, uint64_t deadline,
    bool (*request)(void *, struct xhci_trb, uint64_t), void (*settle)(void), void *ctx)
{
	if (!request(ctx, xhci_trb_msc_bom_reset(iface), deadline)) return false;
	settle();
	return request(ctx, xhci_trb_clear_ep_halt(bulk_in), deadline) &&
	    request(ctx, xhci_trb_clear_ep_halt(bulk_out), deadline);
}

static inline void
usb_msc_build_cbw(struct usb_msc_cbw *cbw, uint32_t tag, uint32_t data_len,
    bool dir_in, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len)
{
	memset(cbw, 0, sizeof(*cbw));
	cbw->signature = USB_MSC_CBW_SIGNATURE;
	cbw->tag = tag;
	cbw->data_length = data_len;
	cbw->flags = dir_in ? USB_MSC_CBW_FLAG_IN : USB_MSC_CBW_FLAG_OUT;
	cbw->lun = lun & 0x0fu;
	if (cdb_len > 16u) {
		cdb_len = 16u;
	}
	cbw->cb_length = cdb_len;
	if (cdb != NULL && cdb_len > 0) {
		memcpy(cbw->cb, cdb, cdb_len);
	}
}

static inline bool
usb_msc_csw_valid(const struct usb_msc_csw *csw, uint32_t expected_tag, uint32_t data_len)
{
	if (csw == NULL) {
		return false;
	}
	if (csw->signature != USB_MSC_CSW_SIGNATURE || csw->tag != expected_tag) {
		return false;
	}
	if (csw->status > USB_MSC_CSW_PHASE_ERR) {
		return false;
	}
	if (csw->data_residue > data_len) {
		return false;
	}
	return true;
}

static inline uint8_t
scsi_cdb_inquiry(uint8_t cdb[16], uint8_t alloc_len)
{
	memset(cdb, 0, 16u);
	cdb[0] = SCSI_OP_INQUIRY;
	cdb[4] = alloc_len;
	return 6u;
}

static inline uint8_t
scsi_cdb_test_unit_ready(uint8_t cdb[16])
{
	memset(cdb, 0, 16u);
	cdb[0] = SCSI_OP_TEST_UNIT_READY;
	return 6u;
}

static inline uint8_t
scsi_cdb_request_sense(uint8_t cdb[16], uint8_t alloc_len)
{
	memset(cdb, 0, 16u);
	cdb[0] = SCSI_OP_REQUEST_SENSE;
	cdb[4] = alloc_len;
	return 6u;
}

static inline uint8_t
scsi_cdb_read_capacity10(uint8_t cdb[16])
{
	memset(cdb, 0, 16u);
	cdb[0] = SCSI_OP_READ_CAP10;
	return 10u;
}

static inline uint8_t
scsi_cdb_read_capacity16(uint8_t cdb[16], uint32_t alloc_len)
{
	memset(cdb, 0, 16u);
	cdb[0] = SCSI_OP_SERVICE_ACT16;
	cdb[1] = SCSI_SA_READ_CAP16;
	cdb[10] = (uint8_t)(alloc_len >> 24);
	cdb[11] = (uint8_t)(alloc_len >> 16);
	cdb[12] = (uint8_t)(alloc_len >> 8);
	cdb[13] = (uint8_t)alloc_len;
	return 16u;
}

static inline uint8_t
scsi_cdb_rw10(uint8_t cdb[16], bool is_write, uint32_t lba, uint16_t blocks)
{
	memset(cdb, 0, 16u);
	cdb[0] = is_write ? SCSI_OP_WRITE10 : SCSI_OP_READ10;
	cdb[2] = (uint8_t)(lba >> 24);
	cdb[3] = (uint8_t)(lba >> 16);
	cdb[4] = (uint8_t)(lba >> 8);
	cdb[5] = (uint8_t)lba;
	cdb[7] = (uint8_t)(blocks >> 8);
	cdb[8] = (uint8_t)blocks;
	return 10u;
}

static inline uint8_t
scsi_cdb_rw16(uint8_t cdb[16], bool is_write, uint64_t lba, uint32_t blocks)
{
	memset(cdb, 0, 16u);
	cdb[0] = is_write ? SCSI_OP_WRITE16 : SCSI_OP_READ16;
	cdb[2] = (uint8_t)(lba >> 56);
	cdb[3] = (uint8_t)(lba >> 48);
	cdb[4] = (uint8_t)(lba >> 40);
	cdb[5] = (uint8_t)(lba >> 32);
	cdb[6] = (uint8_t)(lba >> 24);
	cdb[7] = (uint8_t)(lba >> 16);
	cdb[8] = (uint8_t)(lba >> 8);
	cdb[9] = (uint8_t)lba;
	cdb[10] = (uint8_t)(blocks >> 24);
	cdb[11] = (uint8_t)(blocks >> 16);
	cdb[12] = (uint8_t)(blocks >> 8);
	cdb[13] = (uint8_t)blocks;
	return 16u;
}

static inline uint8_t
scsi_cdb_sync_cache10(uint8_t cdb[16])
{
	memset(cdb, 0, 16u);
	cdb[0] = SCSI_OP_SYNC_CACHE10;
	return 10u;
}

static inline void
scsi_trim_ascii(const uint8_t *src, size_t n, char *dst)
{
	size_t len = n;
	while (len > 0 && (src[len - 1u] == ' ' || src[len - 1u] == '\0')) {
		len--;
	}
	for (size_t i = 0; i < len; i++) {
		uint8_t c = src[i];
		dst[i] = (c >= 0x20u && c < 0x7fu) ? (char)c : ' ';
	}
	dst[len] = '\0';
}

static inline bool
scsi_parse_inquiry(const uint8_t *buf, size_t len, struct usb_msc_inquiry_info *out)
{
	if (buf == NULL || out == NULL || len < 36u) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	out->pdt = buf[0] & 0x1fu;
	out->removable = (buf[1] & 0x80u) != 0;
	scsi_trim_ascii(buf + 8, 8u, out->vendor);
	scsi_trim_ascii(buf + 16, 16u, out->product);
	return true;
}

static inline bool
scsi_parse_sense(const uint8_t *buf, size_t len, struct usb_msc_sense_info *out)
{
	if (buf == NULL || out == NULL || len < 8u) {
		return false;
	}
	uint8_t code = buf[0] & 0x7fu;
	memset(out, 0, sizeof(*out));
	out->response_code = code;
	if (code == 0x70u || code == 0x71u) {
		out->sense_key = buf[2] & 0x0fu;
		if (len >= 13u && buf[7] >= 5u) {
			out->asc = buf[12];
		}
		if (len >= 14u && buf[7] >= 6u) {
			out->ascq = buf[13];
		}
		return true;
	}
	if (code == 0x72u || code == 0x73u) {
		out->sense_key = buf[1] & 0x0fu;
		out->asc = buf[2];
		out->ascq = buf[3];
		return true;
	}
	return false;
}

static inline enum usb_msc_sense_action
scsi_classify_sense(const struct usb_msc_sense_info *s)
{
	if (s == NULL) {
		return USB_MSC_SENSE_FATAL;
	}
	switch (s->sense_key) {
	case SCSI_SK_NO_SENSE:
	case SCSI_SK_RECOVERED_ERR:
		return USB_MSC_SENSE_OK;
	case SCSI_SK_UNIT_ATTENTION:
	case SCSI_SK_ABORTED_CMD:
		return USB_MSC_SENSE_RETRY_IMMEDIATE;
	case SCSI_SK_NOT_READY:
		if (s->asc == SCSI_ASC_NO_MEDIUM) {
			return USB_MSC_SENSE_NO_MEDIA;
		}
		return USB_MSC_SENSE_RETRY_DELAY;
	case SCSI_SK_ILLEGAL_REQ:
	case SCSI_SK_DATA_PROTECT:
	case SCSI_SK_MEDIUM_ERR:
	case SCSI_SK_HARDWARE_ERR:
	default:
		return USB_MSC_SENSE_FATAL;
	}
}

/*
 * Parse 8-byte READ CAPACITY(10) response.
 * Sets *needs_cap16 = true if last_lba == 0xffffffff (capacity > 2 TiB).
 */
static inline bool
scsi_parse_read_capacity10(const uint8_t buf[8], uint64_t *num_blocks, uint32_t *block_size,
    bool *needs_cap16)
{
	if (buf == NULL || num_blocks == NULL || block_size == NULL) {
		return false;
	}
	uint32_t last_lba = usb_msc_be32(buf);
	uint32_t bsize = usb_msc_be32(buf + 4);
	if (needs_cap16 != NULL) {
		*needs_cap16 = (last_lba == 0xffffffffu);
	}
	if (bsize < 512u || bsize > 65536u || (bsize & (bsize - 1u)) != 0) {
		return false;
	}
	*num_blocks = (uint64_t)last_lba + 1ull;
	*block_size = bsize;
	return true;
}

static inline bool
scsi_parse_read_capacity16(const uint8_t buf[32], uint64_t *num_blocks, uint32_t *block_size)
{
	if (buf == NULL || num_blocks == NULL || block_size == NULL) {
		return false;
	}
	uint64_t last_lba = usb_msc_be64(buf);
	uint32_t bsize = usb_msc_be32(buf + 8);
	if (last_lba == UINT64_MAX || bsize < 512u || bsize > 65536u || (bsize & (bsize - 1u)) != 0) {
		return false;
	}
	*num_blocks = last_lba + 1ull;
	*block_size = bsize;
	return true;
}

/*
 * Parse a 512-byte MBR sector.
 * Sets *is_gpt = true when a protective GPT entry (type 0xEE) is found.
 */
static inline size_t
usb_msc_parse_mbr(const uint8_t sector[512], uint64_t disk_blocks,
    struct usb_msc_partition *out, size_t max_out, bool *is_gpt)
{
	if (is_gpt != NULL) {
		*is_gpt = false;
	}
	if (sector == NULL || out == NULL || max_out == 0 || disk_blocks == 0) {
		return 0;
	}
	if (sector[510] != 0x55u || sector[511] != 0xaau) {
		return 0;
	}
	/* Reject superfloppy FAT/exFAT VBRs whose boot sector also ends in 55 AA. */
	if ((sector[0] == 0xebu || sector[0] == 0xe9u) &&
	    (memcmp(sector + 54, "FAT", 3) == 0 || memcmp(sector + 82, "FAT32", 5) == 0 ||
	    memcmp(sector + 3, "EXFAT   ", 8) == 0 || memcmp(sector + 3, "NTFS    ", 8) == 0)) {
		return 0;
	}
	size_t count = 0;
	for (unsigned i = 0; i < 4u; i++) {
		const uint8_t *e = sector + 446u + i * 16u;
		uint8_t boot = e[0];
		uint8_t ptype = e[4];
		uint32_t start = usb_msc_le32(e + 8);
		uint32_t len = usb_msc_le32(e + 12);
		if (boot != 0x00u && boot != 0x80u) {
			return 0; /* Invalid boot flag -> not an MBR partition table. */
		}
		if (ptype == 0u || len == 0u) {
			continue;
		}
		if (ptype == 0xeeu) {
			if (is_gpt != NULL) {
				*is_gpt = true;
			}
			return 0;
		}
		if (start == 0u || (uint64_t)start >= disk_blocks ||
		    (uint64_t)len > disk_blocks - (uint64_t)start) {
			continue;
		}
		if (count < max_out) {
			out[count].start_lba = start;
			out[count].num_blocks = len;
			out[count].mbr_type = ptype;
			count++;
		}
	}
	return count;
}

/*
 * Parse a GPT header (LBA 1) and extract partition table location, entry count, and entry size.
 */
static inline bool
usb_msc_parse_gpt_header(const uint8_t *hdr, size_t hdr_len, uint64_t disk_blocks,
    uint64_t *entries_lba, uint32_t *entry_count, uint32_t *entry_size)
{
	if (hdr == NULL || hdr_len < 92u || entries_lba == NULL ||
	    entry_count == NULL || entry_size == NULL) {
		return false;
	}
	if (memcmp(hdr, "EFI PART", 8) != 0) {
		return false;
	}
	uint32_t hsize = usb_msc_le32(hdr + 12);
	uint64_t elba = usb_msc_le64(hdr + 72);
	uint32_t ecount = usb_msc_le32(hdr + 80);
	uint32_t esize = usb_msc_le32(hdr + 84);
	if (hsize < 92u || esize < 128u || esize > 1024u || (esize & (esize - 1u)) != 0 ||
	    ecount == 0 || ecount > 1024u || elba == 0 || elba >= disk_blocks) {
		return false;
	}
	*entries_lba = elba;
	*entry_count = ecount;
	*entry_size = esize;
	return true;
}

static inline size_t
usb_msc_parse_gpt_entries(const uint8_t *entries, size_t entries_bytes, uint32_t entry_count,
    uint32_t entry_size, uint64_t disk_blocks, struct usb_msc_partition *out, size_t max_out)
{
	if (entries == NULL || out == NULL || max_out == 0 || entry_size < 128u) {
		return 0;
	}
	size_t count = 0;
	for (uint32_t i = 0; i < entry_count && count < max_out; i++) {
		size_t off = (size_t)i * entry_size;
		if (off + 128u > entries_bytes) {
			break;
		}
		const uint8_t *e = entries + off;
		/* Empty partition entry has an all-zero Type GUID (bytes 0..15). */
		bool nonzero = false;
		for (unsigned b = 0; b < 16u; b++) {
			if (e[b] != 0) {
				nonzero = true;
				break;
			}
		}
		if (!nonzero) {
			continue;
		}
		uint64_t first = usb_msc_le64(e + 32);
		uint64_t last = usb_msc_le64(e + 40);
		if (first == 0 || last < first || last >= disk_blocks) {
			continue;
		}
		out[count].start_lba = first;
		out[count].num_blocks = (last - first) + 1ull;
		out[count].mbr_type = 0xeeu;
		count++;
	}
	return count;
}

#endif /* HAKIOS_USB_MSC_H */
