/* WCN3990 WMI-TLV scan ABI. Included after wcn3990_wmi.h. */
enum {
	WCN3990_WMI_START_SCAN = 0x3001, WCN3990_WMI_STOP_SCAN = 0x3002,
	WCN3990_WMI_SCAN_CHAN_LIST = 0x3003, WCN3990_WMI_PDEV_PARAM = 0x4003,
	WCN3990_WMI_VDEV_CREATE = 0x5001,
	WCN3990_WMI_SCAN_EVENT = 0x3001, WCN3990_WMI_MGMT_RX = 0x7001,
	WCN3990_SCAN_REQUESTOR = 0xa001, WCN3990_SCAN_VDEV = 0,
	WCN3990_SCAN_STARTED = 1, WCN3990_SCAN_COMPLETED = 2,
	WCN3990_SCAN_FOREIGN_CHANNEL = 8, WCN3990_SCAN_START_FAILED = 64,
	WCN3990_SCAN_MAX_MS = 10000,
	WMI_TAG_SCAN_EVENT = 36, WMI_TAG_MGMT_RX = 44, WMI_ARRAY_BYTE = 17,
	WMI_ARRAY_FIXED = 19, WMI_TAG_START_SCAN = 77, WMI_TAG_STOP_SCAN = 78,
	WMI_TAG_SCAN_CHAN_LIST = 79, WMI_TAG_CHANNEL = 80,
	WMI_TAG_PDEV_PARAM = 82, WMI_TAG_VDEV_CREATE = 86,
};

static const uint16_t wcn3990_scan_frequencies[] = {
	2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 2467, 2472,
	5180, 5200, 5220, 5240, 5745, 5765, 5785, 5805, 5825,
};

#define WCN3990_SCAN_CHANNELS (sizeof(wcn3990_scan_frequencies) / sizeof(wcn3990_scan_frequencies[0]))
#define WCN3990_CHANNEL_LIST_SIZE (12 + 28 * WCN3990_SCAN_CHANNELS)
#define WCN3990_SCAN_FIXED_SIZE 100u
#define WCN3990_SCAN_CMD_SIZE (4 + WCN3990_SCAN_FIXED_SIZE + 16 + 8 + 4 * WCN3990_SCAN_CHANNELS)

static inline uint8_t *
wcn3990_put_tlv(uint8_t *p, unsigned tag, unsigned size)
{
	wcn3990_wmi_put32(p, tag << 16 | size);
	return p + 4;
}

static inline bool
wcn3990_unicast(const uint8_t mac[6])
{
	return !(mac[0] & 1) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) != 0;
}

static inline void
wcn3990_serial_mac(uint8_t mac[6], const uint8_t *serial, unsigned size)
{
	const char domain[] = "nabu-wlan";
	uint64_t hash = 14695981039346656037ull;
	for (unsigned i = 0; i < sizeof(domain); i++) {
		hash = (hash ^ (uint8_t)domain[i]) * 1099511628211ull;
	}
	for (unsigned i = 0; i < size; i++) {
		hash = (hash ^ serial[i]) * 1099511628211ull;
	}
	for (unsigned i = 0; i < 6; i++) {
		mac[i] = (uint8_t)(hash >> (8 * i));
	}
	mac[0] = (mac[0] & 0xfc) | 2;
}

static inline void
wcn3990_channel_list(uint8_t out[WCN3990_CHANNEL_LIST_SIZE])
{
	memset(out, 0, WCN3990_CHANNEL_LIST_SIZE);
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_SCAN_CHAN_LIST, 4);
	wcn3990_wmi_put32(p, WCN3990_SCAN_CHANNELS);
	p = wcn3990_put_tlv(p + 4, WMI_ARRAY_STRUCT, WCN3990_SCAN_CHANNELS * 28);
	for (unsigned i = 0; i < WCN3990_SCAN_CHANNELS; i++, p += 24) {
		uint32_t frequency = wcn3990_scan_frequencies[i];
		p = wcn3990_put_tlv(p, WMI_TAG_CHANNEL, 24);
		wcn3990_wmi_put32(p, frequency);
		wcn3990_wmi_put32(p + 4, frequency);
		/* Passive, legacy 11g/11a channel mode, no TX power configured. */
		wcn3990_wmi_put32(p + 12, (1u << 7) | (frequency < 3000 ? 1 : 0));
	}
}

static inline unsigned
wcn3990_start_scan(uint8_t out[WCN3990_SCAN_CMD_SIZE], unsigned id,
    const uint16_t *frequencies, unsigned count, unsigned dwell)
{
	if (count == 0 || count > WCN3990_SCAN_CHANNELS) {
		return 0;
	}
	/* Fixed part is 15 common dwords, six TLV-specific dwords and two WMI MACs. */
	const uint32_t config[] = {
		id, WCN3990_SCAN_REQUESTOR, WCN3990_SCAN_VDEV, 1,
		WCN3990_SCAN_STARTED | WCN3990_SCAN_COMPLETED | WCN3990_SCAN_FOREIGN_CHANNEL | WCN3990_SCAN_START_FAILED,
		dwell, dwell, 50, 500, 0, 0, 0, WCN3990_SCAN_MAX_MS, 0,
		0x21, /* passive and TLV's inverted probe-request filter */
		0, count, 1, 0, 0, 0,
	};
	_Static_assert(sizeof(config) + 16 == WCN3990_SCAN_FIXED_SIZE, "scan fixed layout");
	memset(out, 0, WCN3990_SCAN_CMD_SIZE);
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_START_SCAN, WCN3990_SCAN_FIXED_SIZE);
	for (unsigned i = 0; i < sizeof(config) / sizeof(config[0]); i++) {
		wcn3990_wmi_put32(p + 4 * i, config[i]);
	}
	p = wcn3990_put_tlv(p + WCN3990_SCAN_FIXED_SIZE, WMI_ARRAY_UINT32, count * 4);
	for (unsigned i = 0; i < count; i++, p += 4) {
		wcn3990_wmi_put32(p, frequencies[i]);
	}
	p = wcn3990_put_tlv(p, WMI_ARRAY_FIXED, 0); /* SSIDs */
	p = wcn3990_put_tlv(p, WMI_ARRAY_FIXED, 8); /* wildcard BSSID */
	memset(p, 0xff, 6);
	p = wcn3990_put_tlv(p + 8, WMI_ARRAY_BYTE, 0); /* probe IEs */
	return (unsigned)(p - out);
}

struct wcn3990_tlv {
	const uint8_t *data;
	unsigned size;
};

/* Find up to two TLVs while validating the complete stream. */
static inline bool
wcn3990_scan_tlvs(const uint8_t *p, unsigned size, unsigned fixed_tag, struct wcn3990_tlv *fixed,
    struct wcn3990_tlv *bytes)
{
	while (size >= 4) {
		unsigned length = wcn3990_le16(p), tag = wcn3990_le16(p + 2);
		if (length > size - 4) {
			return false;
		}
		struct wcn3990_tlv *out = tag == fixed_tag ? fixed : tag == WMI_ARRAY_BYTE ? bytes : NULL;
		if (out != NULL) {
			if (out->data != NULL) {
				return false;
			}
			*out = (struct wcn3990_tlv){ p + 4, length };
		}
		p += 4 + length;
		size -= 4 + length;
	}
	return size == 0 && fixed->data != NULL && (bytes == NULL || bytes->data != NULL);
}

static inline bool
wcn3990_scan_bss(const uint8_t *p, unsigned size, struct hakios_sta_bss *bss)
{
	struct wcn3990_tlv header = { 0 }, bytes = { 0 };
	if (!wcn3990_scan_tlvs(p, size, WMI_TAG_MGMT_RX, &header, &bytes) || header.size < 40) {
		return false;
	}
	uint32_t channel = wcn3990_le32(header.data), snr = wcn3990_le32(header.data + 4);
	uint32_t length = wcn3990_le32(header.data + 16), status = wcn3990_le32(header.data + 20);
	const uint8_t *frame = bytes.data;
	if ((status & ~0x40u) != 0 || length < 36 || length > bytes.size || snr > 95 ||
	    (frame[0] != 0x80 && frame[0] != 0x50) || !wcn3990_unicast(frame + 16)) {
		return false;
	}

	unsigned frequency = channel > 2000 ? channel : channel <= 13 ? 2407 + channel * 5 :
	    channel == 14 ? 2484 : 5000 + channel * 5;
	bool supported = false;
	for (unsigned i = 0; i < WCN3990_SCAN_CHANNELS; i++) {
		supported |= frequency == wcn3990_scan_frequencies[i];
	}
	if (!supported) {
		return false;
	}
	memset(bss, 0, sizeof(*bss));
	memcpy(bss->bssid, frame + 16, 6);
	bss->frequency = (uint16_t)frequency;
	bss->rssi = (int16_t)((int)snr - 95); /* ath10k's WMI noise-floor estimate */
	bss->beacon_interval = wcn3990_le16(frame + 32);
	bss->capability = wcn3990_le16(frame + 34);
	bool ssid = false;
	for (unsigned off = 36; off < length;) {
		if (length - off < 2 || frame[off + 1] > length - off - 2) {
			return false;
		}
		const uint8_t *ie = frame + off;
		unsigned n = ie[1];
		if (ie[0] == 0) {
			if (ssid || n > sizeof(bss->ssid)) {
				return false;
			}
			ssid = true;
			bss->ssid_length = (uint8_t)n;
			memcpy(bss->ssid, ie + 2, n);
		}
		if (bss->elements_length == off - 36 && n + 2 <= sizeof(bss->elements) - bss->elements_length) {
			memcpy(bss->elements + bss->elements_length, ie, n + 2);
			bss->elements_length += (uint16_t)(n + 2);
		}
		off += n + 2;
	}
	return ssid;
}
