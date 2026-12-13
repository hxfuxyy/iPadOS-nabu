/* Part of the loader (included by loader.c, not compiled alone): the log kept across runs: a raw write to a partition (phone only). */
/* ------------------------------------------------------------------------ */
/* Log persistence: raw write to a GPT partition (phone only)               */

/* Standalone RAM boots keep diagnostics in RAM, even if logdump exists. */
static int logs_ram_only;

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
static char out_buf[2 * 1024 * 1024] __attribute__((aligned(4096)));
/* the storage's reads for the kernel land here (block_poll); also where the log is read back */
#define BLOCK_BUFFER_SIZE  (4u << 20)
static uint8_t block_buffer[BLOCK_BUFFER_SIZE] __attribute__((aligned(0x2000)));
static const char *staged_data = out_buf;
static uint64_t staged_len;
/*
 * Where the last run's kernel log is in out_buf, from its separator to its end marker. It stays after the
 * loader's own log until the next run begins: a log composed again ("oem log", a write of the partition)
 * used to be the loader's alone, and a host that asked for the log just after the kernel came back got
 * that and not what the kernel said.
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

static void
write_logs(const char *klog, uint64_t klog_len)
{
	efi_block_io *bio = logs_ram_only ? NULL : find_log_partition();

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
	uint64_t bs = bio->media->block_size;
	if (bs == 0) {
		return;
	}
	uint64_t part_bytes = (bio->media->last_block + 1) * bs;
	uint64_t len = (staged_len + 1 + bs - 1) / bs * bs;
	if (len > sizeof(out_buf)) {
		len = sizeof(out_buf) - (sizeof(out_buf) % bs);
	}
	if (len > part_bytes) {
		len = part_bytes;
	}
	if (len == 0) {
		return;
	}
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
	clean_dcache((uint64_t)(uintptr_t)out_buf, (uint64_t)(uintptr_t)out_buf + len);
	ws = bio->write_blocks(bio, bio->media->media_id, 0, len, out_buf);

	if (!EFI_ERROR(ws)) {
		if (bio->flush_blocks != NULL) {
			bio->flush_blocks(bio);
		}

		if (len <= sizeof(block_buffer)) {
			flush_dcache((uint64_t)(uintptr_t)block_buffer, (uint64_t)(uintptr_t)block_buffer + len);
			rs = bio->read_blocks(bio, bio->media->media_id, 0, len, block_buffer);
			flush_dcache((uint64_t)(uintptr_t)block_buffer, (uint64_t)(uintptr_t)block_buffer + len);
			same = !EFI_ERROR(rs) && memcmp(block_buffer, out_buf, len) == 0;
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

#define LASTLOG_SIZE (2u << 20)

static char lastlog_buf[LASTLOG_SIZE] __attribute__((aligned(4096)));
static uint64_t lastlog_len;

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
lastlog_load(void)
{
	efi_block_io *bio = log_partition();

	lastlog_len = 0;
	if (bio == NULL || bio->media->block_size == 0) return;
	uint64_t size = (bio->media->last_block + 1) * bio->media->block_size;
	if (size > LASTLOG_SIZE) size = LASTLOG_SIZE;
	size -= size % bio->media->block_size;
	if (size == 0 || EFI_ERROR(bio->read_blocks(bio, bio->media->media_id, 0, size, lastlog_buf))) return;
	while (lastlog_len < size && lastlog_buf[lastlog_len] != 0) lastlog_len++;
	if (lastlog_len == size) lastlog_len--;
	lastlog_buf[lastlog_len] = 0;
	clean_dcache((uint64_t)(uintptr_t)lastlog_buf, (uint64_t)(uintptr_t)lastlog_buf + lastlog_len + 1);
	print("log: the last run's log, %d bytes, kept\n", lastlog_len);
}
