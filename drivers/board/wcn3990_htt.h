/* WCN3990 uses the 64-bit HTT RX ring command and v2 RX descriptors. */
#define WCN3990_HTT_RING_CMD_SIZE 48u

static inline void
wcn3990_htt_ring_command(uint8_t out[WCN3990_HTT_RING_CMD_SIZE], uint32_t index, uint32_t ring,
    uint16_t entries, uint16_t fill, uint16_t buffer_size)
{
	/* Offsets in dwords, in HTT order. */
	const uint8_t offsets[] = { 74, 90, 27, 37, 4, 26, 7, 12, 1, 2 };
	memset(out, 0, WCN3990_HTT_RING_CMD_SIZE);
	out[0] = 2; /* RX_RING_CFG */
	out[1] = 1; /* a single ring */
	wcn3990_wmi_put32(out + 4, index);
	wcn3990_wmi_put32(out + 12, ring);
	wcn3990_wmi_put32(out + 20, (uint32_t)entries | (uint32_t)buffer_size << 16);
	/* Descriptor fields only. Scan management frames come over WMI. */
	wcn3990_wmi_put32(out + 24, 0x03ffu | (uint32_t)fill << 16);
	for (unsigned i = 0; i < sizeof(offsets); i++) {
		out[28 + i * 2] = offsets[i];
	}
}
