/* Part of the loader (included by loader.c, not compiled alone): the kernel's memory: the firmware's map and the block chosen from it. */
/* ------------------------------------------------------------------------ */
/* Running the kernel                                                       */

#include "../../../../include/board/nabu_ram.h"

static efi_gop *GOP;
/* The display handed to the kernel: the firmware's, or one we set up ourselves. base 0 = none. */
static struct {
	uint64_t base;
	uint32_t width, height, stride;
} SCREEN;
static uint64_t win_base, win_size;
static int window_forced;
static struct hk_ram_range extra_ram[HK_NABU_RAM_MAX];
static unsigned int extra_ram_count;
static int extra_ram_claimed;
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
	hi &= ~(BASE_ALIGN - 1);
	if (hi <= lo) {
		return;
	}
	lo = (lo + BASE_ALIGN - 1) & ~(BASE_ALIGN - 1);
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

static struct hk_ram_range free_runs[65536 / sizeof(efi_memory_descriptor)];

static int
read_free_descriptors(void)
{
	static _Alignas(efi_memory_descriptor) uint8_t map_buf[65536];
	uint64_t map_size = sizeof(map_buf), map_key, desc_size;
	uint32_t desc_ver;
	unsigned int nruns = 0;

	if (EFI_ERROR(BS->get_memory_map(&map_size, map_buf, &map_key, &desc_size, &desc_ver)) ||
	    desc_size < sizeof(efi_memory_descriptor) || desc_size % _Alignof(efi_memory_descriptor) ||
	    map_size > sizeof(map_buf) || map_size % desc_size) {
		print("GetMemoryMap failed\n");
		return -1;
	}
	/* Collect EfiConventionalMemory descriptors sorted by address, retaining boundaries for AllocateAddress. */
	for (uint64_t off = 0; off < map_size; off += desc_size) {
		efi_memory_descriptor *d = (efi_memory_descriptor *)(map_buf + off);
		if (d->type != EfiConventionalMemory || d->pages == 0 || (d->attribute >> 63) != 0 ||
		    d->pages > (UINT64_MAX - d->phys_start) >> 12) {
			continue;
		}
		uint64_t lo = d->phys_start, hi = d->phys_start + (d->pages << 12);
		if (hi <= lo || d->pages > (~0ULL - lo) >> 12) {
			continue;
		}
		uint32_t pos = nruns++;
		while (pos > 0 && free_runs[pos - 1].start > lo) {
			free_runs[pos] = free_runs[pos - 1];
			pos--;
		}
		free_runs[pos].start = lo;
		free_runs[pos].end = hi;
	}
	return (int)nruns;
}

static struct hk_ram_range
next_free_run(int *index, int nruns)
{
	struct hk_ram_range run = free_runs[(*index)++];
	while (*index < nruns && free_runs[*index].start <= run.end) {
		if (free_runs[*index].end > run.end) {
			run.end = free_runs[*index].end;
		}
		(*index)++;
	}
	return run;
}

static int
read_free_runs(void)
{
	int nruns = read_free_descriptors();
	if (nruns < 0) {
		return -1;
	}
	int merged = 0;
	for (int i = 0; i < nruns;) {
		free_runs[merged++] = next_free_run(&i, nruns);
	}
	return merged;
}

static int
select_window_range(int nruns, int merge, uint64_t *base_out, uint64_t *size_out)
{
	struct window_choice ch = {0, 0, 0, 0};
	uint64_t best_base, best_size;
	uint64_t pay_lo = payload_at, pay_hi = payload_at + PAYLOAD_MAX_SIZE;

	if (nruns < 0) {
		return -1;
	}
	for (int i = 0; i < nruns;) {
		struct hk_ram_range run = merge ? next_free_run(&i, nruns) : free_runs[i++];
		uint64_t lo = run.start, hi = run.end;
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

static int
find_window_range(uint64_t *base_out, uint64_t *size_out)
{
	return select_window_range(read_free_descriptors(), 1, base_out, size_out);
}

/* Alignment, payload exclusion and MAX_MEM_SIZE can leave a merged choice in one descriptor. */
static int
crosses_descriptor_boundary(int nruns, uint64_t base, uint64_t size)
{
	int crosses = 0;
	for (int i = 0; i < nruns; i++) {
		if (free_runs[i].start <= base && free_runs[i].end >= base + size) {
			return 0;
		}
		if (i && free_runs[i - 1].end == free_runs[i].start &&
		    base < free_runs[i].start && free_runs[i].start < base + size) {
			crosses = 1;
		}
	}
	return crosses;
}

static void
clean_outside_primary(uint64_t start, uint64_t end)
{
	uint64_t limit = win_base + win_size;
	if (start < win_base) clean_dcache(start, end < win_base ? end : win_base);
	if (end > limit) clean_dcache(start > limit ? start : limit, end);
}

static void
clean_outside_window(uint64_t start, uint64_t end)
{
	for (unsigned int i = 0; i < extra_ram_count && start < end; i++) {
		struct hk_ram_range range = extra_ram[i];
		if (range.end <= start || range.start >= end) {
			continue;
		}
		if (start < range.start) {
			clean_outside_primary(start, range.start);
		}
		start = range.end;
	}
	if (start < end) {
		clean_outside_primary(start, end);
	}
}

static int
choose_window(const struct payload_info *pi)
{
	uint64_t best_base = 0, best_size = 0;

	if (win_size != 0) {
		return 1;
	}
	print_memory_map();
	int nruns = read_free_descriptors();
	int found = select_window_range(nruns, 1, &best_base, &best_size);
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
	/* Aloha can reject a contiguous claim across adjacent free descriptors. */
	if (s == (EFI_ERROR_BIT | 14) /* EFI_NOT_FOUND */ && !pi->forced_base &&
	    crosses_descriptor_boundary(nruns, best_base, best_size)) {
		uint64_t base, size;
		if (select_window_range(nruns, 0, &base, &size) > 0) {
			best_base = base;
			best_size = size;
			claim = best_base;
			s = BS->allocate_pages(AllocateAddress, EfiLoaderData, best_size >> 12, &claim);
		}
	}
	if (EFI_ERROR(s)) {
		print("phys window %x size %x, claim status %x\n", best_base, best_size, s);
		return 0;
	}
	window_forced = pi->forced_base != 0;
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

static void
remember_extra_range(struct hk_ram_range *largest, uint64_t start, uint64_t end)
{
	if (start >= end) {
		return;
	}
	start = (start + PAGE_SIZE_MAX - 1) & ~(PAGE_SIZE_MAX - 1);
	end &= ~(PAGE_SIZE_MAX - 1);
	if (start >= end) {
		return;
	}
	for (unsigned int i = 0; i < HK_NABU_RAM_MAX; i++) {
		if (end - start > largest[i].end - largest[i].start) {
			struct hk_ram_range displaced = largest[i];
			largest[i] = (struct hk_ram_range){start, end};
			start = displaced.start;
			end = displaced.end;
		}
	}
}

static void
claim_extra_ram(void)
{
	if (extra_ram_claimed || window_forced) {
		return;
	}
	int nruns = read_free_runs();
	if (nruns < 0) {
		return;
	}
	extra_ram_claimed = 1;

	const struct hk_ram_range banks[] = {
		{ HK_NABU_LOW_START, HK_NABU_LOW_END },
		{ HK_NABU_HIGH_START, HK_NABU_HIGH_END },
	};
	struct hk_ram_range protected[] = {
		{ payload_at, payload_at + PAYLOAD_MAX_SIZE },
		{ win_base, win_base + win_size },
		{ low_dma, low_dma ? low_dma + LOW_DMA_SIZE : 0 },
	};
	for (unsigned int i = 1; i < sizeof(protected) / sizeof(protected[0]); i++) {
		struct hk_ram_range range = protected[i];
		unsigned int pos = i;
		while (pos > 0 && protected[pos - 1].start > range.start) {
			protected[pos] = protected[pos - 1];
			pos--;
		}
		protected[pos] = range;
	}

	struct hk_ram_range largest[HK_NABU_RAM_MAX] = {0};
	for (unsigned int bank = 0; bank < sizeof(banks) / sizeof(banks[0]); bank++) {
		for (int i = 0; i < nruns; i++) {
			uint64_t start = free_runs[i].start > banks[bank].start ? free_runs[i].start : banks[bank].start;
			uint64_t end = free_runs[i].end < banks[bank].end ? free_runs[i].end : banks[bank].end;
			for (unsigned int j = 0; j < sizeof(protected) / sizeof(protected[0]) && start < end; j++) {
				if (protected[j].end <= start || protected[j].start >= end) {
					continue;
				}
				remember_extra_range(largest, start, protected[j].start);
				start = protected[j].end;
			}
			remember_extra_range(largest, start, end);
		}
	}

	uint64_t refused = 0;
	for (unsigned int i = 0; i < HK_NABU_RAM_MAX && largest[i].end != 0; i++) {
		uint64_t at = largest[i].start;
		uint64_t size = largest[i].end - at;
		if (EFI_ERROR(BS->allocate_pages(AllocateAddress, EfiLoaderData, size >> 12, &at))) {
			refused++;
			continue;
		}
		unsigned int pos = extra_ram_count++;
		while (pos > 0 && extra_ram[pos - 1].start > largest[i].start) {
			extra_ram[pos] = extra_ram[pos - 1];
			pos--;
		}
		extra_ram[pos] = largest[i];
	}
	if (refused != 0) {
		print("ram: EFI refused %d additional ranges\n", refused);
	}
}

static uint64_t
extra_ram_size(void)
{
	uint64_t size = 0;
	for (unsigned int i = 0; i < extra_ram_count; i++) {
		size += extra_ram[i].end - extra_ram[i].start;
	}
	return size;
}
