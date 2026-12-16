/* Part of the loader (included by loader.c, not compiled alone): the kernel's memory: the firmware's map and the block chosen from it. */
/* ------------------------------------------------------------------------ */
/* Running the kernel                                                       */

static efi_gop *GOP;
/* The display handed to the kernel: the firmware's, or one we set up ourselves. base 0 = none. */
static struct {
	uint64_t base;
	uint32_t width, height, stride;
} SCREEN;
static uint64_t win_base, win_size;
static uint64_t resident_rd_size;
static uint64_t download_ramdisk_patch;
#define RAMDISK_CRC_CHUNK (256ULL << 20)
static char last_result[64] = "idle";

static void
set_result(const char *what, uint64_t a, uint64_t b)
{
	uint32_t saved = log_len;
	uint32_t start = log_len;
	print("%s %d %x", what, a, b);
	uint32_t n = log_len - start;
	if (n > sizeof(last_result) - 1) {
		n = sizeof(last_result) - 1;
	}
	memcpy(last_result, log_buf + start, n);
	last_result[n] = 0;
	log_len = saved;
}

/* Every range of the firmware's memory map of 1 MB or more, and the total of each type. */
static void
print_memory_map(void)
{
	static _Alignas(efi_memory_descriptor) uint8_t map_buf[65536];
	uint64_t map_size = sizeof(map_buf), map_key, desc_size, totals[16];
	uint32_t desc_ver;

	if (EFI_ERROR(BS->get_memory_map(&map_size, map_buf, &map_key, &desc_size, &desc_ver)) ||
	    desc_size < sizeof(efi_memory_descriptor) || desc_size % _Alignof(efi_memory_descriptor) ||
	    map_size > sizeof(map_buf) || map_size % desc_size) {
		print("GetMemoryMap failed\n");
		return;
	}
	memset(totals, 0, sizeof(totals));
	print("memory map (type 7 = free, 1/2 = loader, 3/4 = boot services, 5/6 = runtime, 0 = reserved):\n");
	for (uint64_t off = 0; off < map_size; off += desc_size) {
		efi_memory_descriptor *d = (efi_memory_descriptor *)(map_buf + off);

		if (d->type < 16) {
			totals[d->type] += d->pages << 12;
		}
		uint64_t start = d->phys_start, end = start + (d->pages << 12);
		if (d->pages >= 256) {
			print("  %x - %x  type %d  %d MB\n", start, end, (uint64_t)d->type,
			    d->pages >> 8);
		} else if (start < 0x140100000ULL && end > 0x13FF00000ULL) {
			print("  %x - %x  type %d  %d KB (gap)\n", start, end, (uint64_t)d->type,
			    d->pages << 2);
		}
	}
	for (int t = 0; t < 16; t++) {
		if (totals[t] != 0) {
			print("  total of type %d: %d MB\n", (uint64_t)t, totals[t] >> 20);
		}
	}
}

#define LOW_DMA_SIZE        0x8000000ULL
static uint64_t low_dma;

#define LOW32_LIMIT         0x100000000ULL
#define MIN_LOW32_DMA_ROOM  0x18000000ULL /* 128 MiB low_dma + >= 256 MiB XNU <4 GiB DMA */
#define MIN_LOW32_WIN_SIZE  0x40000000ULL /* prefer <4 GiB window if at least 1 GiB total */

struct window_choice {
	uint64_t low_base, low_size;
	uint64_t any_base, any_size;
};

static void
consider_window_candidate(uint64_t lo, uint64_t hi, struct window_choice *ch)
{
	lo = (lo + BASE_ALIGN - 1) & ~(BASE_ALIGN - 1);
	hi &= ~(BASE_ALIGN - 1);
	if (hi <= lo) {
		return;
	}
	uint64_t sz = hi - lo;
	if (sz > ch->any_size) {
		ch->any_base = lo;
		ch->any_size = sz;
	}
	if (lo && lo < LOW32_LIMIT) {
		uint64_t low_end = hi < LOW32_LIMIT ? hi : LOW32_LIMIT;
		if (low_end - lo >= MIN_LOW32_DMA_ROOM && sz >= MIN_LOW32_WIN_SIZE + LOW_DMA_SIZE && sz > ch->low_size) {
			ch->low_base = lo;
			ch->low_size = sz;
		}
	}
}

static int
find_window_range(uint64_t *base_out, uint64_t *size_out)
{
	static _Alignas(efi_memory_descriptor) uint8_t map_buf[65536];
	uint64_t map_size = sizeof(map_buf), map_key, desc_size;
	uint32_t desc_ver;
	struct window_choice ch = {0, 0, 0, 0};
	uint64_t best_base = 0, best_size = 0;
	uint64_t pay_lo = payload_at, pay_hi = payload_at + PAYLOAD_MAX_SIZE;
	static struct { uint64_t lo, hi; } runs[sizeof(map_buf) / sizeof(efi_memory_descriptor)];
	uint32_t nruns = 0;

	if (EFI_ERROR(BS->get_memory_map(&map_size, map_buf, &map_key, &desc_size, &desc_ver)) ||
	    desc_size < sizeof(efi_memory_descriptor) || desc_size % _Alignof(efi_memory_descriptor) ||
	    map_size > sizeof(map_buf) || map_size % desc_size) {
		print("GetMemoryMap failed\n");
		return -1;
	}
	/* Collect EfiConventionalMemory descriptors sorted by address and merge adjacent ones. */
	for (uint64_t off = 0; off < map_size; off += desc_size) {
		efi_memory_descriptor *d = (efi_memory_descriptor *)(map_buf + off);
		if (d->type != EfiConventionalMemory || d->pages == 0) {
			continue;
		}
		uint64_t lo = d->phys_start, hi = d->phys_start + (d->pages << 12);
		if (hi <= lo || d->pages > (~0ULL - lo) >> 12) {
			continue;
		}
		uint32_t pos = nruns++;
		while (pos > 0 && runs[pos - 1].lo > lo) {
			runs[pos] = runs[pos - 1];
			pos--;
		}
		runs[pos].lo = lo;
		runs[pos].hi = hi;
	}
	uint32_t merged = 0;
	for (uint32_t i = 0; i < nruns; i++) {
		if (merged > 0 && runs[i].lo <= runs[merged - 1].hi) {
			if (runs[i].hi > runs[merged - 1].hi) {
				runs[merged - 1].hi = runs[i].hi;
			}
		} else {
			runs[merged++] = runs[i];
		}
	}
	for (uint32_t i = 0; i < merged; i++) {
		uint64_t lo = runs[i].lo, hi = runs[i].hi;
		if (lo < pay_hi && hi > pay_lo) {
			if (pay_lo > lo) {
				consider_window_candidate(lo, pay_lo, &ch);
			}
			if (hi > pay_hi) {
				consider_window_candidate(pay_hi, hi, &ch);
			}
		} else {
			consider_window_candidate(lo, hi, &ch);
		}
	}
	/*
	 * Prefer a window that starts below 4 GiB so XNU's 32-bit DMA allocators
	 * (mpss/Wi-Fi, fastrpc/SLPI sensors, xiaomi_kb, camera, fb_flip) have pages < 4 GiB.
	 */
	if (ch.low_size != 0) {
		best_base = ch.low_base;
		best_size = ch.low_size;
	} else {
		best_base = ch.any_base;
		best_size = ch.any_size;
	}
	if (best_size > MAX_MEM_SIZE) {
		best_size = MAX_MEM_SIZE;
	}
	*base_out = best_base;
	*size_out = best_size;
	return best_size != 0 ? 1 : 0;
}

static void
clean_outside_window(uint64_t start, uint64_t end)
{
	uint64_t limit = win_base + win_size;
	if (start < win_base) clean_dcache(start, end < win_base ? end : win_base);
	if (end > limit) clean_dcache(start > limit ? start : limit, end);
}

static int
choose_window(const struct payload_info *pi)
{
	uint64_t best_base = 0, best_size = 0;

	if (win_size != 0) {
		return 1;
	}
	print_memory_map();
	int found = find_window_range(&best_base, &best_size);
	if (found < 0) {
		return 0;
	}
	print("largest free block %x size %x\n", best_base, best_size);
	if (pi->forced_base != 0) {
		best_base = pi->forced_base;
		best_size = MAX_MEM_SIZE;
	}
	if (best_size > MAX_MEM_SIZE) {
		best_size = MAX_MEM_SIZE;
	}
	if (best_size == 0) {
		print("no free range of 32 MB in the firmware's memory map: the kernel has nowhere to run (\"oem memmap\" shows the map)\n");
		return 0;
	}

	uint64_t claim = best_base;
	efi_status s = BS->allocate_pages(AllocateAddress, EfiLoaderData, best_size >> 12, &claim);
	if (EFI_ERROR(s)) {
		print("phys window %x size %x, claim status %x\n", best_base, best_size, s);
		return 0;
	}
	win_base = best_base;
	win_size = best_size;
	if (!pi->forced_base && best_base && best_base <= LOW32_LIMIT - LOW_DMA_SIZE &&
	    best_size >= LOW_DMA_SIZE + MIN_LOW32_WIN_SIZE) {
		low_dma = best_base;
		win_base += LOW_DMA_SIZE;
		win_size -= LOW_DMA_SIZE;
		print("low DMA memory %x\n", low_dma);
	}
	print("phys window %x size %x, claim status %x\n", win_base, win_size, s);
	if (low_dma == 0) {
		uint64_t at = 0xFFFFFFFFULL;
		if (EFI_ERROR(BS->allocate_pages(AllocateMaxAddress, EfiLoaderData, LOW_DMA_SIZE >> 12, &at))) {
			at = 0;
		}
		low_dma = at;
		print("low DMA memory %x\n", low_dma);
	}
	return 1;
}
