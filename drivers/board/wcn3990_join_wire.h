/* WCN3990 STA VDEV preparation. Included after wcn3990_scan_wire.h. */
enum {
	WCN3990_WMI_VDEV_START = 0x5003,
	WCN3990_WMI_VDEV_STOP = 0x5006,
	WCN3990_WMI_VDEV_START_RESPONSE = 0x5001,
	WCN3990_WMI_VDEV_STOPPED = 0x5002,
	WMI_TAG_VDEV_START_RESPONSE = 40,
	WMI_TAG_VDEV_STOPPED = 41,
	WMI_TAG_VDEV_START_REQUEST = 88,
	WMI_TAG_VDEV_STOP = 93,
	WCN3990_VDEV_START_FIXED = 72,
	WCN3990_VDEV_START_SIZE = 4 + WCN3990_VDEV_START_FIXED + 28 + 4,
	WCN3990_VDEV_STOP_SIZE = 8,
};

static inline bool
wcn3990_join_valid(const struct hakios_sta_join *request)
{
	const uint8_t any_bssid[6] = { 0 };
	return request->ssid_length != 0 && request->ssid_length <= sizeof(request->ssid) &&
	       (memcmp(request->bssid, any_bssid, sizeof(any_bssid)) == 0 || wcn3990_unicast(request->bssid)) &&
	       (request->security == HAKIOS_STA_OPEN || request->security == HAKIOS_STA_WPA2_PSK);
}

/* Select the requested BSSID, or the strongest matching BSS when unspecified.
 * Privacy distinguishes open networks for this probe. Actual WPA2 association
 * will also have to negotiate suites from the cached RSN element. */
static inline const struct hakios_sta_bss *
wcn3990_join_bss(const struct hakios_sta_bss *bss, unsigned count, const struct hakios_sta_join *request)
{
	const struct hakios_sta_bss *best = NULL;
	const uint8_t any_bssid[6] = { 0 };
	bool any = memcmp(request->bssid, any_bssid, sizeof(any_bssid)) == 0;
	if (!wcn3990_join_valid(request)) {
		return NULL;
	}
	for (unsigned i = 0; i < count; i++) {
		const struct hakios_sta_bss *candidate = &bss[i];
		bool privacy = (candidate->capability & 0x10u) != 0;
		if (candidate->ssid_length != request->ssid_length ||
		    memcmp(candidate->ssid, request->ssid, request->ssid_length) != 0 ||
		    (!any && memcmp(candidate->bssid, request->bssid, sizeof(candidate->bssid)) != 0) ||
		    privacy != (request->security == HAKIOS_STA_WPA2_PSK)) {
			continue;
		}
		if (best == NULL || candidate->rssi > best->rssi) {
			best = candidate;
		}
	}
	return best;
}

/* No peer or VDEV_UP yet. The probe only tunes a passive STA vdev. */
static inline void
wcn3990_vdev_start(uint8_t out[WCN3990_VDEV_START_SIZE], const struct hakios_sta_bss *bss)
{
	memset(out, 0, WCN3990_VDEV_START_SIZE);
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_VDEV_START_REQUEST, WCN3990_VDEV_START_FIXED);
	wcn3990_wmi_put32(p, WCN3990_SCAN_VDEV);
	wcn3990_wmi_put32(p + 8, bss->beacon_interval);
	wcn3990_wmi_put32(p + 68, 1); /* disable HW ACK for the probe */
	p = wcn3990_put_tlv(p + WCN3990_VDEV_START_FIXED, WMI_TAG_CHANNEL, 24);
	wcn3990_wmi_put32(p, bss->frequency);
	wcn3990_wmi_put32(p + 4, bss->frequency);
	wcn3990_wmi_put32(p + 12, (1u << 7) | (bss->frequency < 3000 ? 1 : 0));
	wcn3990_put_tlv(p + 24, WMI_ARRAY_STRUCT, 0);
}

static inline void
wcn3990_vdev_stop(uint8_t out[WCN3990_VDEV_STOP_SIZE])
{
	uint8_t *p = wcn3990_put_tlv(out, WMI_TAG_VDEV_STOP, 4);
	wcn3990_wmi_put32(p, WCN3990_SCAN_VDEV);
}

static inline bool
wcn3990_vdev_event(uint32_t id, const uint8_t *p, unsigned size, uint32_t *status)
{
	bool start = id == WCN3990_WMI_VDEV_START_RESPONSE;
	if (!start && id != WCN3990_WMI_VDEV_STOPPED) {
		return false;
	}
	struct wcn3990_tlv fixed = { 0 };
	unsigned tag = start ? WMI_TAG_VDEV_START_RESPONSE : WMI_TAG_VDEV_STOPPED;
	if (!wcn3990_scan_tlvs(p, size, tag, &fixed, NULL) || fixed.size < (start ? 16u : 4u) ||
	    wcn3990_le32(fixed.data) != WCN3990_SCAN_VDEV) {
		return false;
	}
	if (start && (wcn3990_le32(fixed.data + 4) != 0 || wcn3990_le32(fixed.data + 8) != 0)) {
		return false;
	}
	*status = start ? wcn3990_le32(fixed.data + 12) : 0;
	return true;
}
