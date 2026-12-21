static uint64_t
compose_live_log_into(const struct kernel_live *live, uint64_t slide, char *buffer, uint64_t capacity)
{
	static const char sep[] = "\n== KERNEL LOG (the kernel is still running) ==\n";
	const char *log = (const char *)(live->log + slide);
	flush_dcache(live->log_len + slide, live->log_len + slide + 4);
	flush_dcache(live->log_ring_at + slide, live->log_ring_at + slide + 4);
	flush_dcache(live->log_wrapped + slide, live->log_wrapped + slide + 1);
	uint32_t len = *(volatile uint32_t *)(live->log_len + slide);
	uint32_t ring_at = *(volatile uint32_t *)(live->log_ring_at + slide);
	int wrapped = *(volatile uint8_t *)(live->log_wrapped + slide);
	uint64_t n, room = capacity - 8192;
	uint64_t extent = live->log_head + live->log_ring;
	if (len > extent) len = extent;
	uint64_t bytes = wrapped && ring_at < live->log_ring ? extent : len;
	flush_dcache((uintptr_t)log, (uintptr_t)log + bytes);

	{
		static int secondary_probe_said;

		flush_dcache((uint64_t)(uintptr_t)secondary_probe, (uint64_t)(uintptr_t)secondary_probe + sizeof(secondary_probe));
		if (secondary_probe[7] == 0x5ec0 && !__atomic_exchange_n(&secondary_probe_said, 1, __ATOMIC_RELAXED)) {
			print("secondary probe: pacib %x ib %x cpacr %x | after fp: cpacr %x pacib %x ib %x | rewritten: pacib %x\n",
			    secondary_probe[0], secondary_probe[1], secondary_probe[2], secondary_probe[3], secondary_probe[4],
			    secondary_probe[5], secondary_probe[6]);
		}
	}
	n = __atomic_load_n(&log_len, __ATOMIC_RELAXED);
	memcpy(buffer, log_buf, n);
#define PUT(from, size) do { \
	uint64_t take = (size); \
	if (n + take > room) { \
	        take = room - n; \
	} \
	memcpy(buffer + n, (from), take); \
	n += take; \
} while (0)
	PUT(sep, sizeof(sep) - 1);
	if (!wrapped || ring_at >= live->log_ring) {
		PUT(log, len);
	} else {
		PUT(log, live->log_head);
		PUT(log + live->log_head + ring_at, live->log_ring - ring_at);
		PUT(log + live->log_head, ring_at);
	}
#undef PUT
	return n;
}

static void
compose_live_log(const struct kernel_live *live, uint64_t slide)
{
	staged_len = compose_live_log_into(live, slide, out_buf, sizeof(out_buf));
	staged_data = out_buf;
}

