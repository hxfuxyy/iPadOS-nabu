/* WCN3990 peer commands and event matching. Include after wcn3990_scan_wire.h. */
enum {
	WCN3990_WMI_PEER_CREATE = 0x6001,
	WCN3990_WMI_PEER_DELETE = 0x6002,
	WCN3990_WMI_PEER_ASSOC = 0x6005,
	WCN3990_WMI_PEER_ASSOC_CONF = 0x6006,
	WCN3990_WMI_PEER_DELETE_RESPONSE = 0x6007,
	WMI_TAG_PEER_CREATE = 97,
	WMI_TAG_PEER_DELETE = 98,
	WMI_TAG_PEER_ASSOC = 101,
	WMI_TAG_PEER_VHT_RATE_SET = 102,
	WMI_TAG_PEER_ASSOC_CONF = 434,
	WMI_TAG_PEER_DELETE_RESPONSE = 451,
	WCN3990_PEER_CREATE_SIZE = 20,
	WCN3990_PEER_DELETE_SIZE = 16,
	WCN3990_PEER_ASSOC_FIXED = 164,
	WCN3990_PEER_ASSOC_SIZE = 204 + 12,
	WCN3990_HTT_PEER_MAP = 3,
	WCN3990_HTT_PEER_UNMAP = 4,
};

/* ath10k uses the generic peer type (0) for the STA's remote AP. */
static inline void
wcn3990_peer_create(uint8_t out[WCN3990_PEER_CREATE_SIZE], const uint8_t bssid[6])
{
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_PEER_CREATE, WCN3990_PEER_CREATE_SIZE - 4);
	memset(p, 0, WCN3990_PEER_CREATE_SIZE - 4);
	wcn3990_wmi_put32(p, WCN3990_SCAN_VDEV);
	memcpy(p + 4, bssid, 6);
}

static inline void
wcn3990_peer_delete(uint8_t out[WCN3990_PEER_DELETE_SIZE], const uint8_t bssid[6])
{
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_PEER_DELETE, WCN3990_PEER_DELETE_SIZE - 4);
	memset(p, 0, WCN3990_PEER_DELETE_SIZE - 4);
	wcn3990_wmi_put32(p, WCN3990_SCAN_VDEV);
	memcpy(p + 4, bssid, 6);
}

static inline unsigned
wcn3990_peer_assoc_for_band(uint8_t out[WCN3990_PEER_ASSOC_SIZE], const uint8_t bssid[6],
    uint16_t aid, uint16_t capability, const uint8_t *rates, unsigned count, uint32_t peer_flags,
    uint32_t phymode)
{
	if (!wcn3990_unicast(bssid) || aid < 1 || aid > 2007 || count == 0 || count > 12) {
		return 0;
	}
	unsigned rate_bytes = (count + 3) & ~3u;
	unsigned size = 204 + rate_bytes;
	memset(out, 0, size);
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_PEER_ASSOC, WCN3990_PEER_ASSOC_FIXED);
	memcpy(p, bssid, 6);
	wcn3990_wmi_put32(p + 8, WCN3990_SCAN_VDEV);
	wcn3990_wmi_put32(p + 12, 1); /* New association. */
	wcn3990_wmi_put32(p + 16, aid);
	wcn3990_wmi_put32(p + 20, peer_flags);
	wcn3990_wmi_put32(p + 24, capability);
	wcn3990_wmi_put32(p + 28, 10); /* Same listen interval as ASSOC. */
	wcn3990_wmi_put32(p + 48, 1); /* One spatial stream. */
	wcn3990_wmi_put32(p + 56, phymode);
	wcn3990_wmi_put32(p + 68, count);
	p = wcn3990_put_tlv(p + WCN3990_PEER_ASSOC_FIXED, WMI_ARRAY_BYTE, rate_bytes);
	memcpy(p, rates, count);
	p = wcn3990_put_tlv(p + rate_bytes, WMI_ARRAY_BYTE, 0); /* HT rates. */
	p = wcn3990_put_tlv(p, WMI_TAG_PEER_VHT_RATE_SET, 20);
	wcn3990_put_tlv(p + 20, WMI_ARRAY_STRUCT, 0); /* HE rates. */
	return size;
}

static inline unsigned
wcn3990_peer_assoc_with_flags(uint8_t out[WCN3990_PEER_ASSOC_SIZE], const uint8_t bssid[6],
    uint16_t aid, uint16_t capability, const uint8_t *rates, unsigned count, uint32_t peer_flags)
{
	return wcn3990_peer_assoc_for_band(out, bssid, aid, capability, rates, count, peer_flags,
	    WCN3990_MODE_11G);
}

static inline unsigned
wcn3990_peer_assoc(uint8_t out[WCN3990_PEER_ASSOC_SIZE], const uint8_t bssid[6],
    uint16_t aid, uint16_t capability, const uint8_t *rates, unsigned count)
{
	return wcn3990_peer_assoc_with_flags(out, bssid, aid, capability, rates, count, 1);
}

static inline bool
wcn3990_peer_assoc_confirm(const uint8_t *p, unsigned size, const uint8_t bssid[6], uint32_t *status)
{
	struct wcn3990_tlv fixed = { 0 };
	if (!wcn3990_scan_tlvs(p, size, WMI_TAG_PEER_ASSOC_CONF, &fixed, NULL) || fixed.size < 16 ||
	    wcn3990_le32(fixed.data) != WCN3990_SCAN_VDEV || memcmp(fixed.data + 4, bssid, 6) != 0) {
		return false;
	}
	*status = wcn3990_le32(fixed.data + 12);
	return true;
}

/* These are complete HTT payloads after removing the HTC envelope. */
static inline bool
wcn3990_peer_map(const uint8_t *p, unsigned size, const uint8_t bssid[6], uint16_t *peer)
{
	if (size < 12 || p[0] != WCN3990_HTT_PEER_MAP || p[1] != WCN3990_SCAN_VDEV ||
	    memcmp(p + 4, bssid, 6) != 0) {
		return false;
	}
	*peer = wcn3990_le16(p + 2);
	return true;
}

static inline bool
wcn3990_peer_unmap(const uint8_t *p, unsigned size, uint16_t peer)
{
	return size >= 4 && p[0] == WCN3990_HTT_PEER_UNMAP && wcn3990_le16(p + 2) == peer;
}

static inline bool
wcn3990_peer_delete_response(const uint8_t *p, unsigned size, const uint8_t bssid[6])
{
	struct wcn3990_tlv fixed = { 0 };
	return wcn3990_scan_tlvs(p, size, WMI_TAG_PEER_DELETE_RESPONSE, &fixed, NULL) &&
	       fixed.size >= 12 && wcn3990_le32(fixed.data) == WCN3990_SCAN_VDEV &&
	       memcmp(fixed.data + 4, bssid, 6) == 0;
}
