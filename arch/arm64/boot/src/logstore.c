/* Part of the loader (included by loader.c, not compiled alone): the log kept across runs: a raw write to a partition (phone only). */
/* ------------------------------------------------------------------------ */
/* Log persistence: raw write to a GPT partition (phone only)               */

/* Standalone RAM boots keep diagnostics in RAM, even if logdump exists. */
static int logs_ram_only, logs_no_disk;

static efi_block_io *
find_log_partition(void)
{
	static const efi_guid part_guid = EFI_PARTITION_INFO_GUID;
	static const efi_guid blk_guid = EFI_BLOCK_IO_GUID;
	static const char16 want[] = LOG_PARTITION;
	efi_handle *handles;
	uint64_t count;

	if (EFI_ERROR(BS->locate_handle_buffer(ByProtocol, &part_guid, NULL, &count, &handles))) {
		return NULL;
	}
	for (uint64_t i = 0; i < count; i++) {
		efi_partition_info *info;
		efi_block_io *bio;
		int match = 1;

		if (EFI_ERROR(BS->handle_protocol(handles[i], &part_guid, (void **)&info)) || info->type != 2) {
			continue;
		}
		for (unsigned k = 0; k < sizeof(want) / sizeof(want[0]); k++) {
			if (info->name[k] != want[k]) {
				match = 0;
				break;
			}
		}
		if (match && !EFI_ERROR(BS->handle_protocol(handles[i], &blk_guid, (void **)&bio))) {
			return bio;
		}
	}
	return NULL;
}

/*
 * The "staged" buffer holds the loader log followed by the kernel log of the
 * last run. It is what gets written to the log partition and what the host
 * fetches over USB (fastboot get_staged).
 */
static char out_buf[HK_RAMLOG_SIZE] __attribute__((aligned(4096)));
static char logdump_buf[HK_RAMLOG_SIZE] __attribute__((aligned(0x2000)));
/* the storage's reads for the kernel land here (block_poll); also where the log is read back */
#define BLOCK_BUFFER_SIZE  (4u << 20)
_Static_assert(sizeof(out_buf) <= BLOCK_BUFFER_SIZE, "log readback");
_Static_assert(HK_LIVE_LOG_SIZE + sizeof(log_buf) + 8192 <= sizeof(out_buf), "returned log");
static uint8_t block_buffer[BLOCK_BUFFER_SIZE] __attribute__((aligned(0x2000)));
static const char *staged_data = out_buf;
static uint64_t staged_len;
/*
 * Where the last run's kernel log is in out_buf, from its separator to its end marker. It stays
 * after the loader's own log until the next run begins, so a log composed again ("oem log", a
 * partition write) still includes the kernel's part.
 */
static uint64_t kernel_part_at, kernel_part_len;

static void
compose_logs(const char *klog, uint64_t klog_len)
{
	static const char sep[] = "\n== KERNEL LOG ==\n", end[] = "\n== END OF LOG ==\n";
	uint64_t n = log_len;

	staged_data = out_buf;
	if (klog == NULL && kernel_part_len != 0 && n + kernel_part_len <= sizeof(out_buf)) {
		memmove(out_buf + n, out_buf + kernel_part_at, kernel_part_len);
		kernel_part_at = n;
		memcpy(out_buf, log_buf, log_len);
		n += kernel_part_len;
		memset(out_buf + n, 0, sizeof(out_buf) - n);
		staged_len = n;
		return;
	}
	memset(out_buf, 0, sizeof(out_buf));
	memcpy(out_buf, log_buf, log_len);
	kernel_part_len = 0;
	if (klog != NULL) {
		if (klog_len > sizeof(out_buf) - n - 8192) {
			klog_len = sizeof(out_buf) - n - 8192;
		}
		kernel_part_at = n;
		memcpy(out_buf + n, sep, sizeof(sep) - 1);
		n += sizeof(sep) - 1;
		memcpy(out_buf + n, klog, klog_len);
		n += klog_len;
		memcpy(out_buf + n, end, sizeof(end) - 1);
		n += sizeof(end) - 1;
		kernel_part_len = n - kernel_part_at;
	}
	staged_len = n;
}

static int hc_list_is_uefis(void);
static int hc_log_skips;
static void hc_print_state(const char *when);
static void hc_take_back(const char *when);

static uint64_t
logdump_hash(const char *buf, uint64_t len)
{
	uint64_t hash = 14695981039346656037ULL;
	for (uint64_t i = 0; i < len; i++) hash = (hash ^ (uint8_t)buf[i]) * 1099511628211ULL;
	return hash;
}

static uint64_t
logdump_prepare_data(const char *data, uint64_t data_len, uint64_t bs, uint64_t last_block)
{
	static const char truncated[] = "\n[... logdump partition capacity exceeded ...]\n";
	if (bs < 24 || bs > sizeof(logdump_buf)) return 0;
	uint64_t capacity = sizeof(logdump_buf) / bs;
	if (last_block < capacity - 1) capacity = last_block + 1;
	capacity *= bs;
	if (capacity <= 25 + 2 * sizeof(truncated)) return 0;
	uint64_t n = data_len;
	if (n > capacity - 25) {
		n = capacity - 25;
		uint64_t head = n / 2;
		if (head > HK_RAMLOG_HEAD_SIZE) head = HK_RAMLOG_HEAD_SIZE;
		uint64_t tail = n - head - (sizeof(truncated) - 1);
		memcpy(logdump_buf, data, head);
		memcpy(logdump_buf + head, truncated, sizeof(truncated) - 1);
		memcpy(logdump_buf + n - tail, data + data_len - tail, tail);
	} else {
		memcpy(logdump_buf, data, n);
	}
	uint64_t len = (n + 25 + bs - 1) / bs * bs;
	memset(logdump_buf + n, 0, len - n);
	uint64_t hash = logdump_hash((const char *)logdump_buf, n);
	memcpy(logdump_buf + len - 24, "HKLOGLEN", 8);
	memcpy(logdump_buf + len - 16, &hash, 8);
	memcpy(logdump_buf + len - 8, &n, 8);
	return len;
}

static uint64_t
logdump_prepare(uint64_t bs, uint64_t last_block)
{
	return logdump_prepare_data(out_buf, staged_len, bs, last_block);
}

static uint64_t
logdump_length(const char *buf, uint64_t size, uint64_t bs)
{
	if (bs >= 24 && bs <= size) {
		for (uint64_t end = bs; end <= size; end += bs) {
			if (memcmp(buf + end - 24, "HKLOGLEN", 8)) continue;
			uint64_t n, hash;
			memcpy(&n, buf + end - 8, 8);
			memcpy(&hash, buf + end - 16, 8);
			if (n < end - 24 && end - 24 - n <= bs && !buf[n] && logdump_hash(buf, n) == hash) return n;
		}
	}
	uint64_t n = 0;
	while (n + 1 < size && buf[n]) n++;
	return n;
}

static void
write_logs(const char *klog, uint64_t klog_len)
{
	efi_block_io *bio = logs_no_disk || (logs_ram_only && klog == NULL) ? NULL : find_log_partition();

	compose_logs(klog, klog_len);
	if (bio == NULL) {
		if (klog != NULL) {
			print("\n== KERNEL LOG ==\n");
			for (uint64_t i = 0; i < klog_len; i++) {
				put_char(klog[i]);
			}
			print("\n== END OF LOG ==\n");
		}
		return;
	}
	uint64_t len = logdump_prepare(bio->media->block_size, bio->media->last_block);
	if (!len) return;
	efi_status ws, rs = 0;
	int same = 0;

	if (!hc_list_is_uefis()) {
		if (hc_log_skips++ < 2) {
			hc_print_state("log not written");
			print("log: NOT WRITTEN to logdump: UEFI's transfer list is not the one in the controller\n");
		}
		compose_logs(klog, klog_len);
		return;
	}
	clean_dcache((uint64_t)(uintptr_t)logdump_buf, (uint64_t)(uintptr_t)logdump_buf + len);
	ws = bio->write_blocks(bio, bio->media->media_id, 0, len, logdump_buf);

	if (!EFI_ERROR(ws)) {
		if (bio->flush_blocks != NULL) {
			bio->flush_blocks(bio);
		}

		if (len <= sizeof(block_buffer)) {
			flush_dcache((uint64_t)(uintptr_t)block_buffer, (uint64_t)(uintptr_t)block_buffer + len);
			rs = bio->read_blocks(bio, bio->media->media_id, 0, len, block_buffer);
			flush_dcache((uint64_t)(uintptr_t)block_buffer, (uint64_t)(uintptr_t)block_buffer + len);
			same = !EFI_ERROR(rs) && memcmp(block_buffer, logdump_buf, len) == 0;
		}
	}
	print("log: %d bytes written to logdump (%x), read back %s (%x)\n", len, ws,
	    EFI_ERROR(ws) ? "not tried" : same ? "the same" : "DIFFERENT", rs);
	compose_logs(klog, klog_len);
}

static void
flush_log(void)
{
	write_logs(NULL, 0);
}

#define LASTLOG_SIZE   HK_RAMLOG_SIZE
#define LASTPANIC_SIZE (128u << 10)

static char lastlog_buf[LASTLOG_SIZE] __attribute__((aligned(4096)));
static uint64_t lastlog_len;
static char lastpanic_buf[LASTPANIC_SIZE] __attribute__((aligned(4096)));
static uint64_t lastpanic_len;
static uint32_t last_boot_seq;
static uint64_t ramlog_active_pa;
static uint64_t ramlog_probe_pa;
static uint32_t ramlog_loader_len;

_Static_assert(RAMLOG_RESERVE == HK_RAMLOG_SIZE, "ramlog reservation");

static int find_window_range(uint64_t *base_out, uint64_t *size_out);

static efi_block_io *
log_partition(void)
{
	static efi_block_io *bio;
	static int looked;

	if (!looked) {
		looked = 1;
		bio = find_log_partition();
	}
	return bio;
}

static void
extract_panic_from_text(const char *buf, uint64_t len)
{
	static const char *const markers[] = { "\n== PANIC ==\n", "\n--- panic buffer ---\n", "\n== EARLY PANIC: ", "\n== PANIC: " };

	if (lastpanic_len != 0 || buf == NULL || len == 0) {
		return;
	}
	for (unsigned m = 0; m < sizeof(markers) / sizeof(markers[0]); m++) {
		const char *needle = markers[m];
		uint64_t nlen = 0;

		while (needle[nlen] != 0) {
			nlen++;
		}
		if (len < nlen) {
			continue;
		}
		for (uint64_t i = 0; i + nlen <= len; i++) {
			if (memcmp(buf + i, needle, nlen) == 0) {
				uint64_t start = i + 1;
				uint64_t take = len - start;
				if (take >= sizeof(lastpanic_buf)) {
					take = sizeof(lastpanic_buf) - 1;
				}
				memcpy(lastpanic_buf, buf + start, take);
				lastpanic_buf[take] = 0;
				lastpanic_len = take;
				return;
			}
		}
	}
}

static void
ramlog_prepare_boot(uint64_t pa, uint64_t epoch)
{
	ramlog_active_pa = pa;
	hk_ramlog_init((void *)(uintptr_t)pa, hk_ramlog_next_seq(last_boot_seq), epoch);
	hk_ramlog_append_bytes((void *)(uintptr_t)pa, log_buf, log_len);
	ramlog_loader_len = ((struct hakios_ramlog_header *)(uintptr_t)pa)->head_len;
	flush_dcache(pa, pa + HK_RAMLOG_SIZE);
}

static void
ramlog_finish_from_loader(const char *klog, uint64_t klog_len, int is_fault)
{
	if (ramlog_active_pa == 0) {
		return;
	}
	struct hakios_ramlog_header *h = (struct hakios_ramlog_header *)(uintptr_t)ramlog_active_pa;
	flush_dcache(ramlog_active_pa, ramlog_active_pa + HK_RAMLOG_SIZE);
	if (!hk_ramlog_valid(h)) {
		return;
	}
	if (klog != NULL && klog_len != 0 && h->ring_len == 0 && h->head_len == ramlog_loader_len) {
		static const char sep[] = "\n== KERNEL LOG ==\n";
		hk_ramlog_append_bytes((void *)(uintptr_t)ramlog_active_pa, sep, sizeof(sep) - 1);
		hk_ramlog_append_bytes((void *)(uintptr_t)ramlog_active_pa, klog, klog_len);
	}
	if (is_fault) {
		h->flags |= HK_RAMLOG_FLAG_PANIC;
		if (h->panic_len == 0 && klog != NULL && klog_len != 0) {
			uint64_t tail = klog_len > HK_RAMLOG_PANIC_SIZE ? klog_len - HK_RAMLOG_PANIC_SIZE : 0;
			hk_ramlog_record_panic((void *)(uintptr_t)ramlog_active_pa, klog + tail, klog_len - tail);
		}
	}
	clean_dcache(ramlog_active_pa, ramlog_active_pa + HK_RAMLOG_SIZE);
}

static void
lastlog_load_range(uint64_t probe_base, uint64_t probe_size)
{
	lastlog_len = 0;
	lastpanic_len = 0;
	last_boot_seq = 0;
	if (probe_size > TAIL_RESERVE && probe_base <= ~0ULL - probe_size) {
		uint64_t ramlog_pa = probe_base + probe_size - TAIL_RESERVE;
		uint64_t pram_pa = probe_base + probe_size - PANIC_LOG_RESERVE;
		const struct hakios_ramlog_header *h = (const struct hakios_ramlog_header *)(uintptr_t)ramlog_pa;

		ramlog_probe_pa = ramlog_pa;
		flush_dcache(ramlog_pa, ramlog_pa + HK_RAMLOG_SIZE);
		uint64_t recovered_pa = ramlog_pa;
		if (!hk_ramlog_valid(h)) {
			const struct hakios_ramlog_header *old = (const void *)(uintptr_t)(pram_pa - HK_RAMLOG_V1_SIZE);
			uint32_t old_ring = HK_RAMLOG_RING_SIZE - (HK_RAMLOG_SIZE - HK_RAMLOG_V1_SIZE);
			if (hk_ramlog_header_valid_for(old, 1, old_ring) && (old->head_len || old->ring_len || old->panic_len)) {
				h = old;
				recovered_pa = pram_pa - HK_RAMLOG_V1_SIZE;
			}
		}
		if (hk_ramlog_valid(h) || recovered_pa != ramlog_pa) {
			last_boot_seq = h->boot_seq;
			lastlog_len = hk_ramlog_extract_log((const void *)(uintptr_t)recovered_pa, lastlog_buf, sizeof(lastlog_buf));
			lastpanic_len = hk_ramlog_extract_panic((const void *)(uintptr_t)recovered_pa, lastpanic_buf, sizeof(lastpanic_buf));
			print("log: recovered %d bytes from ramlog (seq=%d flags=%x panic=%d)\n",
			    lastlog_len, (uint64_t)last_boot_seq, (uint64_t)h->flags, lastpanic_len);
		}
		flush_dcache(pram_pa, pram_pa + PANIC_LOG_SIZE);
		if (lastpanic_len == 0) {
			lastpanic_len = hk_pram_extract_panic((const void *)(uintptr_t)pram_pa, PANIC_LOG_SIZE, lastpanic_buf, sizeof(lastpanic_buf));
			if (lastpanic_len != 0) {
				print("log: recovered %d bytes panic log from pram\n", lastpanic_len);
				if (lastlog_len == 0) {
					uint64_t n = hk_ramlog_put_str(lastlog_buf, 0, sizeof(lastlog_buf), "== PANIC LOG (pram) ==\n");
					n = hk_ramlog_copy_bytes(lastlog_buf, n, sizeof(lastlog_buf), lastpanic_buf, lastpanic_len);
					lastlog_buf[n] = 0;
					lastlog_len = n;
				}
			}
		}
	}
	if (lastlog_len == 0 && !ramlog_active_pa) {
		efi_block_io *bio = log_partition();
		if (bio != NULL && bio->media->block_size != 0) {
			uint64_t size = (bio->media->last_block + 1) * bio->media->block_size;
			if (size > LASTLOG_SIZE) size = LASTLOG_SIZE;
			size -= size % bio->media->block_size;
			if (size != 0 && !EFI_ERROR(bio->read_blocks(bio, bio->media->media_id, 0, size, lastlog_buf))) {
				lastlog_len = logdump_length(lastlog_buf, size, bio->media->block_size);
				lastlog_buf[lastlog_len] = 0;
				print("log: the last run's log, %d bytes, kept (logdump)\n", lastlog_len);
			}
		}
	}
	if (lastlog_len != 0) {
		extract_panic_from_text(lastlog_buf, lastlog_len);
		clean_dcache((uint64_t)(uintptr_t)lastlog_buf, (uint64_t)(uintptr_t)lastlog_buf + lastlog_len + 1);
	}
	if (lastpanic_len != 0) {
		clean_dcache((uint64_t)(uintptr_t)lastpanic_buf, (uint64_t)(uintptr_t)lastpanic_buf + lastpanic_len + 1);
	}
}

static void
lastlog_load(void)
{
	uint64_t base = 0, size = 0;
	find_window_range(&base, &size);
	lastlog_load_range(base, size);
}
