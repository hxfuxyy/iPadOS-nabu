/* WCN3990 legacy STA management frames and WMI transport, following ath10k.
 * Include after wcn3990_scan_wire.h. No transport or association state is owned here. */
enum {
	WCN3990_WMI_MGMT_TX = 0x7008,
	WCN3990_WMI_MGMT_TX_COMPLETE = 0x7006,
	WMI_TAG_MGMT_TX = 422,
	WMI_TAG_MGMT_TX_COMPLETE = 423,
	WCN3990_MGMT_HDR = 24,
	WCN3990_AUTH_LENGTH = WCN3990_MGMT_HDR + 6,
	WCN3990_MGMT_TX_INLINE = 64,
	/* The stock Nabu WLAN driver uses a 36-byte fixed TLV for 0x7008. */
	WCN3990_MGMT_TX_FIXED = 36,
	WCN3990_MGMT_TX_SIZE = 8 + WCN3990_MGMT_TX_FIXED + WCN3990_MGMT_TX_INLINE,
	WCN3990_ASSOC_RSN_MAX = 22,
	WCN3990_ASSOC_LENGTH = WCN3990_MGMT_HDR + 4 + 2 + 32 + 4 + 12,
	WCN3990_ASSOC_RSN_LENGTH = WCN3990_ASSOC_LENGTH + WCN3990_ASSOC_RSN_MAX,
};

static inline void
wcn3990_mlme_put16(uint8_t *out, uint16_t value)
{
	out[0] = (uint8_t)value;
	out[1] = (uint8_t)(value >> 8);
}

static inline bool
wcn3990_mlme_addresses(const uint8_t station[6], const uint8_t bssid[6])
{
	return wcn3990_unicast(station) && wcn3990_unicast(bssid) && memcmp(station, bssid, 6) != 0;
}

static inline void
wcn3990_mlme_request(uint8_t *out, uint8_t type, const uint8_t station[6], const uint8_t bssid[6],
    uint16_t sequence)
{
	memset(out, 0, WCN3990_MGMT_HDR);
	out[0] = type;
	memcpy(out + 4, bssid, 6);
	memcpy(out + 10, station, 6);
	memcpy(out + 16, bssid, 6);
	wcn3990_mlme_put16(out + 22, sequence << 4);
}

static inline unsigned
wcn3990_mlme_auth(uint8_t out[WCN3990_AUTH_LENGTH], const uint8_t station[6], const uint8_t bssid[6],
    uint16_t sequence)
{
	if (sequence > 4095 || !wcn3990_mlme_addresses(station, bssid)) {
		return 0;
	}
	wcn3990_mlme_request(out, 0xb0, station, bssid, sequence);
	wcn3990_mlme_put16(out + 24, 0); /* open-system algorithm */
	wcn3990_mlme_put16(out + 26, 1); /* transaction sequence */
	wcn3990_mlme_put16(out + 28, 0);
	return WCN3990_AUTH_LENGTH;
}

/* Rates are 500 kbit/s units. Reject any required rate outside the
 * legacy 11a/g capabilities of this path. */
static inline unsigned
wcn3990_mlme_rates(const struct hakios_sta_bss *bss, uint8_t out[12])
{
	static const uint8_t legacy_rates[] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 };
	unsigned count = 0;
	unsigned first = bss->frequency < 3000 ? 0 : 4;
	bool supported = false;
	if (bss->elements_length > sizeof(bss->elements)) {
		return 0;
	}
	for (unsigned off = 0; off < bss->elements_length;) {
		const uint8_t *ie = bss->elements + off;
		if (bss->elements_length - off < 2 || ie[1] > bss->elements_length - off - 2) {
			return 0;
		}
		off += 2 + ie[1];
		if (ie[0] != 1 && ie[0] != 50) {
			continue;
		}
		if (ie[0] == 1) {
			if (supported || ie[1] == 0 || ie[1] > 8) {
				return 0;
			}
			supported = true;
		}
		for (unsigned i = 0; i < ie[1]; i++) {
			uint8_t value = ie[2 + i], rate = value & 0x7f;
			bool usable = false;
			for (unsigned j = first; j < sizeof(legacy_rates); j++) {
				usable |= rate == legacy_rates[j];
			}
			if (!usable) {
				if (value & 0x80) {
					return 0;
				}
				continue;
			}
			unsigned index;
			for (index = 0; index < count && out[index] != rate; index++) {
			}
			if (index == count) {
				out[count++] = rate;
			}
		}
	}
	return supported ? count : 0;
}

static inline unsigned
wcn3990_mlme_assoc_with_rsn(uint8_t out[WCN3990_ASSOC_RSN_LENGTH], const uint8_t station[6],
    const struct hakios_sta_bss *bss, uint16_t sequence, uint16_t listen_interval,
    const uint8_t *rsn, unsigned rsn_length)
{
	uint16_t expect_cap = rsn_length != 0 ? 0x11u : 1u;
	if (sequence > 4095 || listen_interval == 0 || !wcn3990_mlme_addresses(station, bss->bssid) ||
	    bss->ssid_length == 0 || bss->ssid_length > sizeof(bss->ssid) || (bss->capability & 0x13u) != expect_cap ||
	    (rsn_length != 0 && (rsn == NULL || rsn_length > WCN3990_ASSOC_RSN_MAX))) {
		return 0;
	}
	bool known_channel = false;
	for (unsigned i = 0; i < WCN3990_SCAN_CHANNELS; i++) {
		known_channel |= wcn3990_scan_frequencies[i] == bss->frequency;
	}
	if (!known_channel) {
		return 0;
	}
	uint8_t rates[12];
	unsigned count = wcn3990_mlme_rates(bss, rates);
	if (count == 0) {
		return 0;
	}
	wcn3990_mlme_request(out, 0x00, station, bss->bssid, sequence);
	uint16_t capability = 1;
	if (bss->frequency < 3000) {
		capability |= bss->capability & (0x20u | 0x400u); /* short preamble and short slots */
	}
	wcn3990_mlme_put16(out + 24, capability);
	wcn3990_mlme_put16(out + 26, listen_interval);
	uint8_t *p = out + 28;
	*p++ = 0;
	*p++ = bss->ssid_length;
	memcpy(p, bss->ssid, bss->ssid_length);
	p += bss->ssid_length;
	unsigned basic_length = count < 8 ? count : 8;
	*p++ = 1;
	*p++ = (uint8_t)basic_length;
	memcpy(p, rates, basic_length);
	p += basic_length;
	if (count > basic_length) {
		unsigned extra = count - basic_length;
		*p++ = 50;
		*p++ = (uint8_t)extra;
		memcpy(p, rates + basic_length, extra);
		p += extra;
	}
	if (rsn_length != 0) {
		memcpy(p, rsn, rsn_length);
		p += rsn_length;
	}
	return (unsigned)(p - out);
}

static inline unsigned
wcn3990_mlme_assoc(uint8_t out[WCN3990_ASSOC_LENGTH], const uint8_t station[6],
    const struct hakios_sta_bss *bss, uint16_t sequence, uint16_t listen_interval)
{
	return wcn3990_mlme_assoc_with_rsn(out, station, bss, sequence, listen_interval, NULL, 0);
}

static inline bool
wcn3990_mlme_reply(const uint8_t *frame, unsigned length, uint8_t subtype, const uint8_t station[6],
    const uint8_t bssid[6])
{
	return length >= WCN3990_MGMT_HDR && wcn3990_mlme_addresses(station, bssid) &&
	       frame[0] == subtype && (frame[1] & 0xc7) == 0 && (frame[22] & 0xf) == 0 &&
	       memcmp(frame + 4, station, 6) == 0 && memcmp(frame + 10, bssid, 6) == 0 &&
	       memcmp(frame + 16, bssid, 6) == 0;
}

static inline bool
wcn3990_mlme_auth_reply(const uint8_t *frame, unsigned length, const uint8_t station[6],
    const uint8_t bssid[6], uint16_t *status)
{
	if (length < WCN3990_AUTH_LENGTH || !wcn3990_mlme_reply(frame, length, 0xb0, station, bssid) ||
	    wcn3990_le16(frame + 24) != 0 || wcn3990_le16(frame + 26) != 2) {
		return false;
	}
	*status = wcn3990_le16(frame + 28);
	return true;
}

static inline bool
wcn3990_mlme_assoc_reply(const uint8_t *frame, unsigned length, const uint8_t station[6],
    const uint8_t bssid[6], uint16_t *status, uint16_t *aid)
{
	if (length < WCN3990_MGMT_HDR + 6 || !wcn3990_mlme_reply(frame, length, 0x10, station, bssid)) {
		return false;
	}
	for (unsigned off = WCN3990_MGMT_HDR + 6; off < length;) {
		if (length - off < 2 || frame[off + 1] > length - off - 2) {
			return false;
		}
		off += 2 + frame[off + 1];
	}
	uint16_t result = wcn3990_le16(frame + 26);
	uint16_t id = wcn3990_le16(frame + 28);
	if (result == 0 && (id < 0xc001 || id > 0xc000 + 2007)) {
		return false;
	}
	*status = result;
	*aid = result == 0 ? id & 0x3fffu : 0;
	return true;
}

/* IOVA refers to the full frame and is retained until TX completion.
 * The WMI byte array is a padded preview, up to 64 bytes. */
static inline unsigned
wcn3990_mlme_tx(uint8_t out[WCN3990_MGMT_TX_SIZE], uint32_t descriptor, uint64_t iova,
    const uint8_t *frame, unsigned length)
{
	if (length < WCN3990_MGMT_HDR || length > 2304 || (frame[0] & 0xf) != 0 ||
	    iova == 0 || iova % 4 != 0 || iova > (UINT64_C(1) << 37) - length) {
		return 0;
	}
	unsigned copied = length < WCN3990_MGMT_TX_INLINE ? length : WCN3990_MGMT_TX_INLINE;
	unsigned padded = (copied + 3) & ~3u;
	unsigned size = 8 + WCN3990_MGMT_TX_FIXED + padded;
	memset(out, 0, size);
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_MGMT_TX, WCN3990_MGMT_TX_FIXED);
	wcn3990_wmi_put32(p, WCN3990_SCAN_VDEV);
	wcn3990_wmi_put32(p + 4, descriptor);
	wcn3990_wmi_put32(p + 12, (uint32_t)iova);
	wcn3990_wmi_put32(p + 16, (uint32_t)(iova >> 32));
	wcn3990_wmi_put32(p + 20, length);
	/* Nabu counts the bytes copied, while the ARRAY_BYTE TLV is aligned. */
	wcn3990_wmi_put32(p + 24, copied);
	p = wcn3990_put_tlv(p + WCN3990_MGMT_TX_FIXED, WMI_ARRAY_BYTE, padded);
	memcpy(p, frame, copied);
	return size;
}

struct wcn3990_mgmt_completion {
	uint32_t status, pdev, ppdu, rate, phy, retries;
	uint64_t tsf;
	bool extended;
};

static inline bool
wcn3990_mlme_tx_complete(const uint8_t *body, unsigned size, uint32_t descriptor,
    struct wcn3990_mgmt_completion *completion)
{
	struct wcn3990_tlv fixed = { 0 };
	if (!wcn3990_scan_tlvs(body, size, WMI_TAG_MGMT_TX_COMPLETE, &fixed, NULL) ||
	    fixed.size < 16 || wcn3990_le32(fixed.data) != descriptor) {
		return false;
	}
	*completion = (struct wcn3990_mgmt_completion){
		.status = wcn3990_le32(fixed.data + 4),
		.pdev = wcn3990_le32(fixed.data + 8),
		.ppdu = wcn3990_le32(fixed.data + 12),
		.extended = fixed.size >= 40,
	};
	if (completion->extended) {
		completion->rate = wcn3990_le32(fixed.data + 20);
		completion->phy = wcn3990_le32(fixed.data + 24);
		completion->retries = wcn3990_le32(fixed.data + 28);
		completion->tsf = (uint64_t)wcn3990_le32(fixed.data + 36) << 32 | wcn3990_le32(fixed.data + 32);
	}
	return true;
}

/* Decode the receive TLVs without copying or retaining firmware buffer data. */
static inline const uint8_t *
wcn3990_mlme_rx(const uint8_t *body, unsigned size, uint16_t frequency, unsigned *frame_length)
{
	struct wcn3990_tlv header = { 0 }, bytes = { 0 };
	if (!wcn3990_scan_tlvs(body, size, WMI_TAG_MGMT_RX, &header, &bytes) || header.size < 40) {
		return NULL;
	}
	uint32_t channel = wcn3990_le32(header.data);
	uint32_t length = wcn3990_le32(header.data + 16);
	uint32_t flags = wcn3990_le32(header.data + 20);
	uint32_t mhz = channel > 2000 ? channel : channel <= 13 ? 2407 + channel * 5 :
	    channel == 14 ? 2484 : 5000 + channel * 5;
	if (mhz != frequency || (flags & ~0x40u) != 0 || length < WCN3990_MGMT_HDR ||
	    length > bytes.size || (bytes.data[0] & 0xf) != 0) {
		return NULL;
	}
	*frame_length = length;
	return bytes.data;
}
