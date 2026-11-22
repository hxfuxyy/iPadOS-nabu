/* WCN3990 WMI-TLV boot messages, following ath10k wmi-tlv and hw.h. */
#define WCN3990_WMI_SERVICE_READY 1u
#define WCN3990_WMI_READY         2u
#define WCN3990_WMI_INIT          1u
#define WCN3990_WMI_VDEVS         4u
#define WCN3990_WMI_PEERS         33u
#define WCN3990_WMI_MEM_REQS      16u
#define WCN3990_WMI_MEM_CHUNK     20u
#define WCN3990_WMI_MEM_ALIGN     4096u
#define WCN3990_WMI_CONFIG_WORDS  44u
#define WCN3990_WMI_INIT_FIXED    (WCN3990_HTC_HEADER + 4 + 4 + 28 + 4 + 4 * WCN3990_WMI_CONFIG_WORDS + 4)
#define WCN3990_WMI_INIT_MAX      (WCN3990_WMI_INIT_FIXED + WCN3990_WMI_MEM_REQS * WCN3990_WMI_MEM_CHUNK)

enum {
	WMI_ARRAY_UINT32 = 16, WMI_ARRAY_STRUCT = 18,
	WMI_TAG_SERVICE_READY = 32, WMI_TAG_MEM_REQ = 34, WMI_TAG_READY = 35,
	WMI_TAG_INIT = 74, WMI_TAG_RESOURCE_CONFIG = 75, WMI_TAG_MEM_CHUNK = 76,
};

struct wcn3990_wmi_service {
	uint32_t build, abi_revision;
	const uint8_t *mem;
	unsigned mem_size, count;
	bool full_reorder;
};

static uint32_t
wcn3990_le32(const uint8_t *bytes)
{
	return wcn3990_le16(bytes) | (uint32_t)wcn3990_le16(bytes + 2) << 16;
}

static void
wcn3990_wmi_put32(uint8_t *bytes, uint32_t value)
{
	for (unsigned i = 0; i < 4; i++) {
		bytes[i] = (uint8_t)(value >> (8 * i));
	}
}

static const uint32_t wcn3990_wmi_abi[] = { 0x01000000, 53, 0x5f414351, 0x4c4d, 0, 0 };

static bool
wcn3990_wmi_service_parse(const uint8_t *data, unsigned size, struct wcn3990_wmi_service *service)
{
	bool fixed = false, bitmap = false;

	memset(service, 0, sizeof(*service));
	while (size >= 4) {
		unsigned len = wcn3990_le16(data), tag = wcn3990_le16(data + 2);
		const uint8_t *value = data + 4;

		if (len > size - 4) {
			return false;
		}
		if (tag == WMI_TAG_SERVICE_READY) {
			if (fixed || len < 76) {
				return false;
			}
			for (unsigned i = 0; i < sizeof(wcn3990_wmi_abi) / sizeof(wcn3990_wmi_abi[0]); i++) {
				if (i != 1 && wcn3990_le32(value + 4 + i * 4) != wcn3990_wmi_abi[i]) {
					return false;
				}
			}
			service->build = wcn3990_le32(value);
			service->abi_revision = wcn3990_le32(value + 8);
			service->count = wcn3990_le32(value + 72);
			fixed = true;
		} else if (tag == WMI_ARRAY_UINT32 && !bitmap) {
			/* RX_FULL_REORDER is service 65, with four service bits per dword. */
			const unsigned bit = 65, offset = bit / 4 * 4;
			service->full_reorder = len >= offset + 4 &&
			    (wcn3990_le32(value + offset) & (1u << (bit % 4))) != 0;
			bitmap = true;
		} else if (tag == WMI_ARRAY_STRUCT && service->mem == NULL) {
			service->mem = value;
			service->mem_size = len;
		}
		data += 4 + len;
		size -= 4 + len;
	}
	return size == 0 && fixed && service->count <= WCN3990_WMI_MEM_REQS &&
	    service->mem_size == service->count * WCN3990_WMI_MEM_CHUNK;
}

/* The caller supplies a zeroed DMA window reserved solely for WMI host memory. */
static unsigned
wcn3990_wmi_init_frame(uint8_t frame[WCN3990_WMI_INIT_MAX], uint8_t endpoint,
    const struct wcn3990_wmi_service *service, uint32_t iova, unsigned arena, unsigned *used)
{
	uint32_t resources[WCN3990_WMI_CONFIG_WORDS] = {
		[0] = WCN3990_WMI_VDEVS, [1] = WCN3990_WMI_PEERS,
		[4] = 2, [5] = 2 * WCN3990_WMI_PEERS, [6] = 16, /* keys, TIDs, AST skid */
		[7] = 7, [8] = 7, /* TX/RX chain masks */
		[9] = 100, [10] = 100, [11] = 100, [12] = 40, /* RX priorities */
		[13] = 1, [14] = 4, /* native Wi-Fi decap, pending scans */
		[15] = WCN3990_WMI_VDEVS, [16] = WCN3990_WMI_VDEVS, [17] = 8,
		[21] = 1024, [22] = 2, /* TX debug log, WDS entries */
		[27] = 2, [28] = 1056, [29] = 2, /* GTK offload, MSDUs, fragments */
		[30] = 1, [31] = 32, [32] = 2, [33] = 5, [34] = 22, [35] = 6,
		[37] = 1, [38] = 1,
	};
	unsigned length = WCN3990_WMI_INIT_FIXED + service->count * WCN3990_WMI_MEM_CHUNK;
	uint8_t *p;

	if (service->count > WCN3990_WMI_MEM_REQS || arena > UINT32_MAX - iova ||
	    (iova & (WCN3990_WMI_MEM_ALIGN - 1)) != 0) {
		return 0;
	}
	if (service->full_reorder) {
		resources[2] = resources[3] = WCN3990_WMI_VDEVS;
	}
	memset(frame, 0, length);
	/* HTC length excludes its header. TX bit 0 requests a credit update. */
	wcn3990_wmi_put32(frame, endpoint | (1u << 8) | (length - WCN3990_HTC_HEADER) << 16);
	p = frame + WCN3990_HTC_HEADER;
	wcn3990_wmi_put32(p, WCN3990_WMI_INIT);
	wcn3990_wmi_put32(p + 4, (WMI_TAG_INIT << 16) | 28);
	for (unsigned i = 0; i < sizeof(wcn3990_wmi_abi) / sizeof(wcn3990_wmi_abi[0]); i++) {
		wcn3990_wmi_put32(p + 8 + i * 4, wcn3990_wmi_abi[i]);
	}
	wcn3990_wmi_put32(p + 32, service->count);
	wcn3990_wmi_put32(p + 36, (WMI_TAG_RESOURCE_CONFIG << 16) | sizeof(resources));
	p += 40;
	for (unsigned i = 0; i < WCN3990_WMI_CONFIG_WORDS; i++) {
		wcn3990_wmi_put32(p + i * 4, resources[i]);
	}
	p += sizeof(resources);
	wcn3990_wmi_put32(p, (WMI_ARRAY_STRUCT << 16) | (service->count * WCN3990_WMI_MEM_CHUNK));
	p += 4;

	unsigned offset = 0;
	for (unsigned i = 0; i < service->count; i++, p += WCN3990_WMI_MEM_CHUNK) {
		const uint8_t *req = service->mem + i * WCN3990_WMI_MEM_CHUNK;
		uint32_t unit = wcn3990_le32(req + 8), flags = wcn3990_le32(req + 12);
		uint32_t count = wcn3990_le32(req + 16);

		if (flags & 6) {
			count = WCN3990_WMI_PEERS + 1;
		} else if (flags & 1) {
			count = WCN3990_WMI_VDEVS + 1;
		}
		if (wcn3990_le16(req) != 16 || wcn3990_le16(req + 2) != WMI_TAG_MEM_REQ ||
		    flags > 7 || unit == 0 || unit > UINT32_MAX - 3 || count == 0) {
			return 0;
		}
		unit = (unit + 3) & ~3u;
		uint64_t aligned = ((uint64_t)offset + WCN3990_WMI_MEM_ALIGN - 1) & ~(uint64_t)(WCN3990_WMI_MEM_ALIGN - 1);
		if (aligned > arena || count > (arena - aligned) / unit) {
			return 0;
		}
		offset = (unsigned)aligned;

		uint32_t bytes = count * unit;
		wcn3990_wmi_put32(p, (WMI_TAG_MEM_CHUNK << 16) | 16);
		wcn3990_wmi_put32(p + 4, wcn3990_le32(req + 4));
		wcn3990_wmi_put32(p + 8, iova + offset);
		wcn3990_wmi_put32(p + 12, bytes);
		offset += bytes;
	}
	*used = offset;
	return length;
}

static bool
wcn3990_wmi_ready_parse(const uint8_t *data, unsigned size, uint8_t mac[6], uint32_t *revision, uint32_t *status)
{
	const uint8_t *ready = NULL;

	while (size >= 4) {
		unsigned len = wcn3990_le16(data), tag = wcn3990_le16(data + 2);

		if (len > size - 4) {
			return false;
		}
		if (tag == WMI_TAG_READY) {
			if (len < 36 || ready != NULL) {
				return false;
			}
			ready = data + 4;
		}
		data += 4 + len;
		size -= 4 + len;
	}
	if (size != 0 || ready == NULL) {
		return false;
	}
	memcpy(mac, ready + 24, 6);
	*revision = wcn3990_le32(ready + 4);
	*status = wcn3990_le32(ready + 32);
	return true;
}
