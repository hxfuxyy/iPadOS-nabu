/* MTP bulk streams between the resident loader and XNU. One producer per index.
 * link: loader, bumped on every USB state change, odd while configured.
 * daemon: XNU, the link value being served. The loader moves bytes only while
 * daemon == link. OUT is a byte ring; IN is a ring of slots, one USB transfer
 * each; a slot with HK_MTP_END closes a transfer, with a ZLP when needed. */
#ifndef HK_MTP_H
#define HK_MTP_H

#define HK_MTP_MAGIC    0x3150544du
#define HK_MTP_VERSION  1u
#define HK_MTP_PAGE     16384u
#define HK_MTP_XFER     (128u * 1024u)
#define HK_MTP_OUT_RING (1024u * 1024u)
#define HK_MTP_IN_SLOTS 8u
#define HK_MTP_END      1u

#define HK_MTP_EP_OUT   0x02
#define HK_MTP_EP_IN    0x82
#define HK_MTP_EP_EVENT 0x83

#define HK_MTP_ATTACH   1u
#define HK_MTP_READ     2u
#define HK_MTP_WRITE    3u

struct hk_mtp_index {
	volatile uint32_t value;
} __attribute__((aligned(128)));

struct hk_mtp_slot_head {
	volatile uint32_t length, flags, link;
} __attribute__((aligned(128)));

struct hk_mtp_shared {
	uint32_t magic, version;
	struct hk_mtp_index link;
	struct hk_mtp_index daemon;
	struct hk_mtp_index out_head;
	struct hk_mtp_index out_tail;
	struct hk_mtp_index in_head;
	struct hk_mtp_index in_tail;
	struct hk_mtp_slot_head in_heads[HK_MTP_IN_SLOTS];
	uint8_t out_ring[HK_MTP_OUT_RING] __attribute__((aligned(128)));
	uint8_t in_data[HK_MTP_IN_SLOTS][HK_MTP_XFER];
};

#define HK_MTP_MAP_SIZE ((sizeof(struct hk_mtp_shared) + HK_MTP_PAGE - 1) & ~(HK_MTP_PAGE - 1))

struct hk_mtp_packet {
	uint32_t op, link, flags, length;
};

struct hk_mtp_status {
	uint32_t link, served, out_avail, in_free, length;
};

static inline int
hk_mtp_live(uint32_t link, uint32_t daemon)
{
	return (link & 1u) && daemon == link;
}
#endif
