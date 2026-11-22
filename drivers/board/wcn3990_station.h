/* Included by mpss.c after the SNOC transport. Hardware operations hold dsp_lock. */
#include "wcn3990_htt.h"
#include "wcn3990_scan_wire.h"
#include "wcn3990_join_wire.h"

#define WCN3990_BSS_MAX 128u

static struct {
	struct hakios_sta_bss bss[WCN3990_BSS_MAX];
	const struct hakios_sta_scan *request;
	enum hakios_sta_phase phase;
	unsigned count, wmi_rx, mgmt_rx, channels_2g, channels_5g;
	unsigned id, event, reason;
	uint32_t vdev_wait, vdev_status;
	unsigned htt_major, htt_minor;
	uint64_t boot_scan_us;
	bool htt_version, finished, published, scan_blocked;
} wcn3990_sta;

_Static_assert(WCN3990_CHANNEL_LIST_SIZE + WCN3990_HTC_HEADER + 4 <= WCN3990_TX_STRIDE &&
    WCN3990_HTT_RING_CMD_SIZE + WCN3990_HTC_HEADER <= WCN3990_HTT_TX_STRIDE, "WLAN commands fit CE slots");

static bool
wcn3990_transport_live(void)
{
	return dsp_started && link_runs && !os_atomic_load(&wcn3990_gone, acquire) &&
	    !os_atomic_load(&wcn3990_wlan_pd_lost, acquire);
}

static void
wcn3990_scan_receive(const uint8_t *data, unsigned length)
{
	struct hakios_sta_bss bss;
	const struct hakios_sta_scan *request = wcn3990_sta.request;
	if (!wcn3990_scan_bss(data, length, &bss) || (request->ssid_length != 0 &&
	    (request->ssid_length != bss.ssid_length || memcmp(request->ssid, bss.ssid, bss.ssid_length) != 0))) {
		return;
	}
	if (request->frequency_count != 0) {
		bool requested_channel = false;
		for (unsigned i = 0; i < request->frequency_count; i++) {
			requested_channel |= request->frequencies[i] == bss.frequency;
		}
		if (!requested_channel) {
			return;
		}
	}
	unsigned slot;
	for (slot = 0; slot < wcn3990_sta.count; slot++) {
		struct hakios_sta_bss *old = &wcn3990_sta.bss[slot];
		if (old->frequency == bss.frequency && memcmp(old->bssid, bss.bssid, 6) == 0) {
			if ((old->ssid_length == 0 && bss.ssid_length != 0) ||
			    ((old->ssid_length == 0 || bss.ssid_length != 0) && bss.rssi > old->rssi)) {
				*old = bss;
			}
			return;
		}
	}
	if (slot < WCN3990_BSS_MAX) {
		wcn3990_sta.bss[slot] = bss;
		wcn3990_sta.count++;
	}
}

static void
wcn3990_station_rx(const uint8_t *frame, unsigned length)
{
	unsigned size;
	uint8_t endpoint = frame[0];
	wcn3990_dma.wmi_credits = MIN(1, wcn3990_dma.wmi_credits +
	    wcn3990_htc_credits(frame, length, wcn3990_dma.wmi_endpoint));
	const uint8_t *p = wcn3990_htc_payload(frame, length, endpoint, &size);
	if (p == NULL || size < 4) {
		return;
	}
	if (endpoint == wcn3990_dma.htt_endpoint) {
		if (p[0] == 0 && !wcn3990_sta.htt_version) { /* VERSION_CONF */
			wcn3990_sta.htt_minor = p[1];
			wcn3990_sta.htt_major = p[2];
			wcn3990_sta.htt_version = true;
		}
		return;
	}
	if (endpoint != wcn3990_dma.wmi_endpoint) {
		return;
	}
	uint32_t id = wcn3990_le32(p) & 0xffffff;
	p += 4;
	size -= 4;
	if (id == wcn3990_sta.vdev_wait && wcn3990_vdev_event(id, p, size, &wcn3990_sta.vdev_status)) {
		wcn3990_sta.vdev_wait = 0;
		return;
	}
	if (wcn3990_sta.request == NULL || wcn3990_sta.finished) {
		return;
	}
	wcn3990_sta.wmi_rx++;
	if (id == WCN3990_WMI_MGMT_RX) {
		wcn3990_sta.mgmt_rx++;
		wcn3990_scan_receive(p, size);
	} else if (id == WCN3990_WMI_SCAN_EVENT) {
		struct wcn3990_tlv event = { 0 };
		if (!wcn3990_scan_tlvs(p, size, WMI_TAG_SCAN_EVENT, &event, NULL) || event.size < 24) {
			return;
		}
		unsigned type = wcn3990_le32(event.data), requestor = wcn3990_le32(event.data + 12);
		unsigned scan_id = wcn3990_le32(event.data + 16), vdev = wcn3990_le32(event.data + 20);
		if (requestor != WCN3990_SCAN_REQUESTOR || scan_id != wcn3990_sta.id || vdev != WCN3990_SCAN_VDEV) {
			if (type != WCN3990_SCAN_FOREIGN_CHANNEL) {
				tell("WCN3990: ignoring WMI SCAN event=%#x requestor=%#x id=%#x vdev=%u\n",
				    type, requestor, scan_id, vdev);
			}
			return;
		}
		if (type == WCN3990_SCAN_FOREIGN_CHANNEL) {
			unsigned frequency = wcn3990_le32(event.data + 8);
			wcn3990_sta.channels_2g += frequency >= 2412 && frequency <= 2484;
			wcn3990_sta.channels_5g += frequency >= 5000 && frequency < 5900;
			return;
		}
		wcn3990_sta.event = type;
		wcn3990_sta.reason = wcn3990_le32(event.data + 4);
		tell("WCN3990: WMI SCAN event=%#x reason=%u id=%#x\n", wcn3990_sta.event, wcn3990_sta.reason, wcn3990_sta.id);
		wcn3990_sta.finished = (wcn3990_sta.event & (WCN3990_SCAN_COMPLETED | WCN3990_SCAN_START_FAILED)) != 0;
	}
}

static bool
wcn3990_station_poll(void)
{
	if (!wcn3990_transport_live() || !wcn3990_ce_dma_ok()) {
		return false;
	}
	for (unsigned i = 0; i < 2; i++) {
		vm_offset_t reg = wcn3990_dma.ce + (i + 1) * WCN3990_CE_STRIDE;
		uint32_t status = rd(reg + CE_MISC_IS);
		struct wcn3990_ce_desc *ring = (void *)(wcn3990_dma.memory + i * WCN3990_RX_ENTRIES * sizeof(*ring));
		if (status & CE_ERROR_MASK) {
			tell("WCN3990: CE%u runtime RX error %#x\n", i + 1, status);
			return false;
		}
		FlushPoC_DcacheRegion((vm_offset_t)ring, WCN3990_RX_ENTRIES * sizeof(*ring));
		unsigned first = wcn3990_dma.first[i], posted = wcn3990_dma.posted[i];
		while (first != posted && ring[first].length != 0) {
			unsigned length = ring[first].length;
			if (length < WCN3990_HTC_HEADER || length > WCN3990_RX_SIZE) {
				tell("WCN3990: CE%u runtime RX invalid length %u\n", i + 1, length);
				return false;
			}
			vm_offset_t buffer = wcn3990_dma.memory + WCN3990_RX_DATA +
			    (i * WCN3990_RX_ENTRIES + first) * WCN3990_RX_SIZE;
			FlushPoC_DcacheRegion(buffer, length);
			wcn3990_station_rx((const void *)buffer, length);
			first = (first + 1) % WCN3990_RX_ENTRIES;
		}
		wcn3990_dma.first[i] = first;

		/* Repost only entire host-owned cache blocks. DMA may still be updating adjacent blocks. */
		unsigned free = first > posted ? first - posted : WCN3990_RX_ENTRIES + first - posted;
		while (free > WCN3990_RX_BATCH) {
			for (unsigned j = 0; j < WCN3990_RX_BATCH; j++) {
				ring[posted + j].length = 0;
			}
			FlushPoC_DcacheRegion((vm_offset_t)&ring[posted], WCN3990_RX_BATCH * sizeof(*ring));
			posted = (posted + WCN3990_RX_BATCH) % WCN3990_RX_ENTRIES;
			free -= WCN3990_RX_BATCH;
		}
		if (posted != wcn3990_dma.posted[i]) {
			settle();
			wcn3990_dma.posted[i] = posted;
			wr(reg + CE_DST_WR, posted);
		}
	}
	return true;
}

static bool
wcn3990_htt_send(const uint8_t *command, unsigned size)
{
	uint8_t frame[WCN3990_HTT_TX_STRIDE] = { 0 };

	if (size > sizeof(frame) - WCN3990_HTC_HEADER) {
		return false;
	}
	wcn3990_wmi_put32(frame, wcn3990_dma.htt_endpoint | size << 16);
	frame[5] = wcn3990_dma.htt_seq++;
	memcpy(frame + WCN3990_HTC_HEADER, command, size);
	return wcn3990_ce_send(2, frame, WCN3990_HTC_HEADER + size);
}

static bool
wcn3990_htt_init(void)
{
	const uint8_t version[4] = { 0 }; /* VERSION_REQ */
	if (!wcn3990_ce_init_tx(2) || !wcn3990_htt_send(version, sizeof(version))) {
		return false;
	}
	tell("WCN3990: HTT VERSION_REQ sent via CE4\n");
	uint64_t deadline = now_us() + 2000000;
	while (!wcn3990_sta.htt_version && now_us() < deadline) {
		if (!wcn3990_station_poll()) {
			return false;
		}
		if (!wcn3990_sta.htt_version) {
			sleep_ms(2);
		}
	}
	if (!wcn3990_sta.htt_version) {
		tell("WCN3990: HTT VERSION_CONF timed out\n");
		return false;
	}
	tell("WCN3990: HTT VERSION_CONF %u.%u\n", wcn3990_sta.htt_major, wcn3990_sta.htt_minor);
	if (wcn3990_sta.htt_major != 2 && wcn3990_sta.htt_major != 3) {
		return false;
	}

	uint64_t *ring = (void *)(wcn3990_dma.memory + WCN3990_HTT_RING);
	uint32_t *index = (void *)(wcn3990_dma.memory + WCN3990_HTT_INDEX);
	for (unsigned i = 0; i < WCN3990_HTT_FILL; i++) {
		ring[i] = WCN3990_IOVA + WCN3990_HTT_BUFFERS + i * WCN3990_RX_SIZE;
	}
	*index = WCN3990_HTT_FILL;
	FlushPoC_DcacheRegion((vm_offset_t)ring, WCN3990_HTT_ENTRIES * sizeof(*ring));
	FlushPoC_DcacheRegion((vm_offset_t)index, sizeof(*index));
	/* The whole DMA arena was cleared and cleaned before CE setup. */
	uint8_t command[WCN3990_HTT_RING_CMD_SIZE];
	wcn3990_htt_ring_command(command, WCN3990_IOVA + WCN3990_HTT_INDEX,
	    WCN3990_IOVA + WCN3990_HTT_RING, WCN3990_HTT_ENTRIES, WCN3990_HTT_FILL, WCN3990_RX_SIZE);
	if (!wcn3990_htt_send(command, sizeof(command))) {
		return false;
	}
	tell("WCN3990: HTT RX_RING_CFG sent, entries=%u posted=%u\n", WCN3990_HTT_ENTRIES, WCN3990_HTT_FILL);
	return true;
}

static bool
wcn3990_wmi_command(uint32_t id, const uint8_t *body, unsigned size)
{
	uint8_t frame[WCN3990_TX_STRIDE] = { 0 };
	unsigned length = WCN3990_HTC_HEADER + 4 + size;
	if (length > sizeof(frame) || length > wcn3990_dma.credit_size ||
	    length - WCN3990_HTC_HEADER > wcn3990_dma.wmi_max_message) {
		return false;
	}
	uint64_t deadline = now_us() + 2000000;
	while (wcn3990_dma.wmi_credits == 0) {
		if (!wcn3990_station_poll()) {
			return false;
		}
		if (wcn3990_dma.wmi_credits != 0) {
			break;
		}
		if (now_us() >= deadline) {
			tell("WCN3990: no HTC WMI credit for command %#x\n", id);
			return false;
		}
		sleep_ms(2);
	}
	if (!wcn3990_transport_live()) {
		return false;
	}
	wcn3990_wmi_put32(frame, wcn3990_dma.wmi_endpoint | 1u << 8 | (length - WCN3990_HTC_HEADER) << 16);
	frame[5] = wcn3990_dma.wmi_seq++;
	wcn3990_wmi_put32(frame + WCN3990_HTC_HEADER, id);
	memcpy(frame + WCN3990_HTC_HEADER + 4, body, size);
	if (!wcn3990_ce_send(1, frame, length)) {
		return false;
	}
	wcn3990_dma.wmi_credits--;
	return true;
}

static bool
wcn3990_mac_address(uint8_t address[6])
{
	DTEntry node;
	const void *value;
	unsigned size;
	if (wcn3990_unicast(wcn3990_dma.ready_mac)) {
		memcpy(address, wcn3990_dma.ready_mac, 6);
		tell("WCN3990: station MAC from WMI READY\n");
		return true;
	}
	if (SecureDTLookupEntry(NULL, "/arm-io/wlan", &node) == kSuccess &&
	    SecureDTGetProperty(node, "local-mac-address", &value, &size) == kSuccess &&
	    size == 6 && wcn3990_unicast(value)) {
		memcpy(address, value, 6);
		tell("WCN3990: station MAC from the WLAN device tree node\n");
		return true;
	}
	if (SecureDTLookupEntry(NULL, "/", &node) == kSuccess &&
	    SecureDTGetProperty(node, "serial-number", &value, &size) == kSuccess && size > 0) {
		unsigned length = (unsigned)strnlen(value, size);
		if (length != 0) {
			wcn3990_serial_mac(address, value, length);
			tell("WCN3990: derived local station MAC from board serial\n");
			return true;
		}
	}
	if (SecureDTLookupEntry(NULL, "/chosen", &node) == kSuccess &&
	    SecureDTGetProperty(node, "unique-chip-id", &value, &size) == kSuccess && size == sizeof(uint64_t)) {
		uint64_t ecid;
		memcpy(&ecid, value, sizeof(ecid));
		if (ecid != 0) {
			wcn3990_serial_mac(address, value, size);
			tell("WCN3990: derived local station MAC from ECID\n");
			return true;
		}
	}
	tell("WCN3990: no valid WLAN MAC or stable board identity\n");
	return false;
}

static struct hakios_net_link wcn3990_net = {
	.name = "WCN3990",
	.unit = 0,
	.wireless = true,
};

static bool
wcn3990_station_setup(void)
{
	uint8_t vdev[24] = { 0 }, param[16] = { 0 };
	uint8_t channels[WCN3990_CHANNEL_LIST_SIZE];

	if (!wcn3990_mac_address(wcn3990_net.address)) {
		return false;
	}
	uint8_t *p = wcn3990_put_tlv(vdev, WMI_TAG_VDEV_CREATE, sizeof(vdev) - 4);
	wcn3990_wmi_put32(p, WCN3990_SCAN_VDEV);
	wcn3990_wmi_put32(p + 4, 2); /* STA */
	memcpy(p + 12, wcn3990_net.address, 6);
	if (!wcn3990_wmi_command(WCN3990_WMI_VDEV_CREATE, vdev, sizeof(vdev))) {
		return false;
	}
	tell("WCN3990: WMI VDEV_CREATE sent for STA %u\n", WCN3990_SCAN_VDEV);

	p = wcn3990_put_tlv(param, WMI_TAG_PDEV_PARAM, sizeof(param) - 4);
	wcn3990_wmi_put32(p + 4, 37); /* ANI_ENABLE */
	wcn3990_wmi_put32(p + 8, 1);
	if (!wcn3990_wmi_command(WCN3990_WMI_PDEV_PARAM, param, sizeof(param))) {
		return false;
	}
	wcn3990_wmi_put32(p + 4, 44); /* IDLE_PS_CONFIG */
	wcn3990_wmi_put32(p + 8, 0);
	if (!wcn3990_wmi_command(WCN3990_WMI_PDEV_PARAM, param, sizeof(param))) {
		return false;
	}
	wcn3990_channel_list(channels);
	if (!wcn3990_wmi_command(WCN3990_WMI_SCAN_CHAN_LIST, channels, sizeof(channels))) {
		return false;
	}
	tell("WCN3990: WMI PDEV params and %u passive channels sent\n", (unsigned)WCN3990_SCAN_CHANNELS);
	os_atomic_store(&wcn3990_sta.phase, HAKIOS_STA_IDLE, release);
	return true;
}

static bool
wcn3990_scan_wait(uint64_t deadline)
{
	while (!wcn3990_sta.finished && now_us() < deadline) {
		if (!wcn3990_station_poll()) {
			return false;
		}
		if (!wcn3990_sta.finished) {
			sleep_ms(2);
		}
	}
	return wcn3990_sta.finished;
}

static void
wcn3990_scan_log(void)
{
	for (unsigned i = 0; i < wcn3990_sta.count; i++) {
		const struct hakios_sta_bss *bss = &wcn3990_sta.bss[i];
		char ssid[33];
		for (unsigned j = 0; j < bss->ssid_length; j++) {
			uint8_t c = bss->ssid[j];
			ssid[j] = c >= 32 && c <= 126 ? (char)c : '.';
		}
		ssid[bss->ssid_length] = 0;
		unsigned frequency = bss->frequency;
		unsigned channel = frequency < 3000 ? (frequency - 2407) / 5 : (frequency - 5000) / 5;
		tell("WCN3990: scan found SSID=\"%s\" BSSID=%02x:%02x:%02x:%02x:%02x:%02x channel=%u (%u MHz) RSSI=%d dBm\n",
		    bss->ssid_length ? ssid : "<hidden>", bss->bssid[0], bss->bssid[1], bss->bssid[2], bss->bssid[3],
		    bss->bssid[4], bss->bssid[5], channel, frequency, bss->rssi);
	}
}

static int
wcn3990_scan_locked(const struct hakios_sta_scan *request)
{
	uint8_t command[WCN3990_SCAN_CMD_SIZE];
	wcn3990_sta.count = 0;

	if (!wcn3990_transport_live() || wcn3990_sta.scan_blocked ||
	    os_atomic_load(&wcn3990_sta.phase, acquire) == HAKIOS_STA_OFF) {
		return ENETDOWN;
	}
	if (request->frequency_count > sizeof(request->frequencies) / sizeof(request->frequencies[0]) ||
	    request->ssid_length > sizeof(request->ssid)) {
		return EINVAL;
	}
	/* Drain traffic and any old scan events before assigning the next scan ID. */
	if (!wcn3990_station_poll()) {
		return EIO;
	}
	wcn3990_sta.id = 0xa000 | ((wcn3990_sta.id + 1) & 0xfff);
	wcn3990_sta.wmi_rx = wcn3990_sta.mgmt_rx = wcn3990_sta.event = wcn3990_sta.reason = 0;
	wcn3990_sta.channels_2g = wcn3990_sta.channels_5g = 0;
	wcn3990_sta.finished = false;
	wcn3990_sta.request = request;
	os_atomic_store(&wcn3990_sta.phase, HAKIOS_STA_SCANNING, release);

	unsigned dwell = request->dwell_ms != 0 ? MAX(110, MIN(160, request->dwell_ms)) : 130;
	/* The firmware asserted in NAN availability on a 5 GHz-only rescan.
	 * Use the boot scan's channel list and filter the results in software.
	 */
	unsigned size = wcn3990_start_scan(command, wcn3990_sta.id, wcn3990_scan_frequencies,
	    WCN3990_SCAN_CHANNELS, dwell);
	bool sent = wcn3990_wmi_command(WCN3990_WMI_START_SCAN, command, size);
	int error = EIO;
	enum hakios_sta_phase phase = HAKIOS_STA_IDLE;
	if (sent) {
		tell("WCN3990: WMI START_SCAN id=%#x channels=%u passive dwell=%u ms\n", wcn3990_sta.id, (unsigned)WCN3990_SCAN_CHANNELS, dwell);
		if (wcn3990_scan_wait(now_us() + 1000ull * (WCN3990_SCAN_MAX_MS + 1000))) {
			error = wcn3990_sta.event == WCN3990_SCAN_COMPLETED && wcn3990_sta.reason == 0 ? 0 : EIO;
		} else {
			uint8_t stop[20] = { 0 };
			uint8_t *p = wcn3990_put_tlv(stop, WMI_TAG_STOP_SCAN, sizeof(stop) - 4);
			wcn3990_wmi_put32(p, WCN3990_SCAN_REQUESTOR);
			wcn3990_wmi_put32(p + 4, wcn3990_sta.id);
			wcn3990_wmi_put32(p + 12, WCN3990_SCAN_VDEV);
			error = ETIMEDOUT;
			if (!wcn3990_wmi_command(WCN3990_WMI_STOP_SCAN, stop, sizeof(stop)) ||
			    !wcn3990_scan_wait(now_us() + 1000000)) {
				tell("WCN3990: scan stop unconfirmed, station disabled until reboot\n");
				wcn3990_sta.scan_blocked = true;
				phase = HAKIOS_STA_OFF;
			}
		}
	}
	wcn3990_sta.request = NULL;
	os_atomic_store(&wcn3990_sta.phase, phase, release);
	wcn3990_scan_log();
	tell("WCN3990: scan done status=%d BSS=%u management=%u WMI=%u channel visits 2G=%u 5G=%u\n",
	    error, wcn3990_sta.count, wcn3990_sta.mgmt_rx, wcn3990_sta.wmi_rx,
	    wcn3990_sta.channels_2g, wcn3990_sta.channels_5g);
	if (error != 0) {
		wcn3990_sta.count = 0;
	}
	return error;
}

static bool
wcn3990_boot_scan(void)
{
	static const struct hakios_sta_scan all = { 0 };
	if (wcn3990_scan_locked(&all) != 0) {
		return false;
	}
	wcn3990_sta.boot_scan_us = now_us();
	return true;
}

static int
wcn3990_station_scan(const struct hakios_sta_scan *request)
{
	lck_mtx_lock(&dsp_lock);
	uint64_t boot = wcn3990_sta.boot_scan_us;
	wcn3990_sta.boot_scan_us = 0;
	int error = 0;
	if (boot != 0 && now_us() - boot < 5000000 && request->frequency_count == 0 &&
	    request->ssid_length == 0 && request->dwell_ms == 0 && wcn3990_transport_live() &&
	    os_atomic_load(&wcn3990_sta.phase, acquire) == HAKIOS_STA_IDLE) {
		unsigned age = (unsigned)((now_us() - boot) / 1000);
		for (unsigned i = 0; i < wcn3990_sta.count; i++) {
			wcn3990_sta.bss[i].age_ms = age;
		}
		tell("WCN3990: publishing %u boot scan results to Apple80211\n", wcn3990_sta.count);
	} else {
		error = wcn3990_scan_locked(request);
	}
	lck_mtx_unlock(&dsp_lock);
	return error;
}

static void
wcn3990_station_heard(void (*each)(const struct hakios_sta_bss *, void *), void *context)
{
	for (unsigned i = 0; i < wcn3990_sta.count; i++) {
		each(&wcn3990_sta.bss[i], context);
	}
}

static int
wcn3990_station_power(bool on)
{
	/* Scan-only backend. Off prevents scans and the STA has no operating BSS. */
	lck_mtx_lock(&dsp_lock);
	int error = on && (!wcn3990_transport_live() || !wcn3990_sta.published || wcn3990_sta.scan_blocked) ? ENXIO : 0;
	if (error == 0) {
		os_atomic_store(&wcn3990_sta.phase, on ? HAKIOS_STA_IDLE : HAKIOS_STA_OFF, release);
	}
	static int last_result = -1;
	if (error == 0 || error != last_result) {
		tell("WCN3990: station power %s result=%d\n", on ? "on" : "off", error);
	}
	last_result = error;
	lck_mtx_unlock(&dsp_lock);
	return error;
}

static int
wcn3990_vdev_wait(void)
{
	uint64_t deadline = now_us() + 2000000;
	while (wcn3990_sta.vdev_wait != 0 && now_us() < deadline) {
		if (!wcn3990_station_poll()) {
			return EIO;
		}
		if (wcn3990_sta.vdev_wait != 0) {
			sleep_ms(2);
		}
	}
	return wcn3990_sta.vdev_wait == 0 ? 0 : ETIMEDOUT;
}

/* Hardware milestone before authentication and HTT data. Carrier remains down. */
static int
wcn3990_join_probe(const struct hakios_sta_bss *bss)
{
	uint8_t start[WCN3990_VDEV_START_SIZE], stop[WCN3990_VDEV_STOP_SIZE];
	wcn3990_vdev_start(start, bss);
	wcn3990_vdev_stop(stop);
	if (!wcn3990_station_poll()) {
		return EIO;
	}
	wcn3990_sta.vdev_wait = WCN3990_WMI_VDEV_START_RESPONSE;
	if (!wcn3990_wmi_command(WCN3990_WMI_VDEV_START, start, sizeof(start))) {
		wcn3990_sta.vdev_wait = 0;
		return EIO;
	}
	tell("WCN3990: join probe VDEV_START on %u MHz\n", bss->frequency);
	int error = wcn3990_vdev_wait();
	if (error == 0) {
		tell("WCN3990: join probe VDEV_START firmware status=%u\n", wcn3990_sta.vdev_status);
		if (wcn3990_sta.vdev_status != 0) {
			return EIO;
		}
	}
	/* A missing start response does not establish that the firmware left the vdev stopped. */
	wcn3990_sta.vdev_wait = WCN3990_WMI_VDEV_STOPPED;
	if (!wcn3990_wmi_command(WCN3990_WMI_VDEV_STOP, stop, sizeof(stop)) || wcn3990_vdev_wait() != 0) {
		wcn3990_sta.vdev_wait = 0;
		wcn3990_sta.scan_blocked = true;
		os_atomic_store(&wcn3990_sta.phase, HAKIOS_STA_OFF, release);
		tell("WCN3990: join probe VDEV_STOP unconfirmed, station disabled until reboot\n");
		return EIO;
	}
	tell("WCN3990: join probe VDEV_STOP confirmed, start error=%d\n", error);
	return error != 0 ? error : EOPNOTSUPP;
}

static int
wcn3990_station_join(const struct hakios_sta_join *request)
{
	uint32_t probe = 0;
	if (!PE_parse_boot_argn("wifi_join_probe", &probe, sizeof(probe)) || probe != 1) {
		return EOPNOTSUPP;
	}
	if (!wcn3990_join_valid(request)) {
		return EINVAL;
	}
	lck_mtx_lock(&dsp_lock);
	int error = ENETDOWN;
	if (wcn3990_transport_live() && !wcn3990_sta.scan_blocked &&
	    os_atomic_load(&wcn3990_sta.phase, acquire) == HAKIOS_STA_IDLE) {
		const struct hakios_sta_bss *bss = wcn3990_join_bss(wcn3990_sta.bss, wcn3990_sta.count, request);
		error = 0;
		if (bss == NULL) {
			struct hakios_sta_scan scan = { .ssid_length = request->ssid_length, .passive = true };
			memcpy(scan.ssid, request->ssid, request->ssid_length);
			error = wcn3990_scan_locked(&scan);
			bss = wcn3990_join_bss(wcn3990_sta.bss, wcn3990_sta.count, request);
		}
		if (error == 0) {
			error = bss == NULL ? ENOENT : wcn3990_join_probe(bss);
		}
	}
	lck_mtx_unlock(&dsp_lock);
	return error;
}

static int
wcn3990_station_leave(void)
{
	return 0;
}

static void
wcn3990_station_state(struct hakios_sta_state *state)
{
	memset(state, 0, sizeof(*state));
	state->phase = os_atomic_load(&wcn3990_gone, acquire) || os_atomic_load(&wcn3990_wlan_pd_lost, acquire) ?
	    HAKIOS_STA_OFF : os_atomic_load(&wcn3990_sta.phase, acquire);
}

static unsigned
wcn3990_station_channels(struct hakios_sta_channel *channels, unsigned most)
{
	unsigned count = MIN(most, WCN3990_SCAN_CHANNELS);
	for (unsigned i = 0; i < count; i++) {
		channels[i] = (struct hakios_sta_channel){ wcn3990_scan_frequencies[i], HAKIOS_STA_CHANNEL_PASSIVE };
	}
	return count;
}

static bool
wcn3990_station_tx(__unused mbuf_t packet, __unused size_t length)
{
	return false;
}

static unsigned
wcn3990_station_idle_poll(void)
{
	if (lck_mtx_try_lock(&dsp_lock)) {
		if (wcn3990_sta.published && !wcn3990_sta.scan_blocked && wcn3990_transport_live() &&
		    !wcn3990_station_poll()) {
			wcn3990_sta.scan_blocked = true;
			os_atomic_store(&wcn3990_sta.phase, HAKIOS_STA_OFF, release);
		}
		lck_mtx_unlock(&dsp_lock);
	}
	return 0;
}

static struct hakios_sta_ops wcn3990_station_ops = {
	.power = wcn3990_station_power,
	.scan = wcn3990_station_scan,
	.heard = wcn3990_station_heard,
	.join = wcn3990_station_join,
	.leave = wcn3990_station_leave,
	.state = wcn3990_station_state,
	.channels = wcn3990_station_channels,
};

/* Attach outside dsp_lock: registry and station callbacks can call back into the driver. */
static bool
wcn3990_station_publish(void)
{
	if (hakios_sta_present()) {
		tell("WCN3990: another Wi-Fi station owns the station interface\n");
		return false;
	}
	memcpy(wcn3990_station_ops.address, wcn3990_net.address, 6);
	wcn3990_net.transmit = wcn3990_station_tx;
	wcn3990_net.poll = wcn3990_station_idle_poll;
	hakios_sta_attach(&wcn3990_station_ops);
	if (!hakios_sta_present()) {
		return false;
	}
	lck_mtx_lock(&dsp_lock);
	wcn3990_sta.published = wcn3990_transport_live();
	bool live = wcn3990_sta.published;
	lck_mtx_unlock(&dsp_lock);
	if (!live || !hakios_net_attach(&wcn3990_net)) {
		hakios_sta_attach(NULL);
		lck_mtx_lock(&dsp_lock);
		wcn3990_sta.published = false;
		lck_mtx_unlock(&dsp_lock);
		return false;
	}
	tell("WCN3990: en0 scan station attached\n");
	const struct hakios_sta_scan all = { 0 };
	int error = hakios_sta_ask_scan(&all);
	if (error != 0) {
		tell("WCN3990: initial Apple80211 cache scan queue returned %d\n", error);
	}
	return true;
}
