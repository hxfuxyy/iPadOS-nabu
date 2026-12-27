/*
 * The loader's choice of the kernel's memory (arch/arm64/boot/src/window.c), compiled as it is into a host
 * program and given memory maps a firmware might report. The kernel gets one block of RAM, the
 * largest free one, clear of the payload that sits in memory the firmware calls free; the loader
 * claims it from the firmware, which stays resident. A phone with another memory map is the first
 * thing a port meets: this is where its map can be tried.
 *
 *   loader_window_test SCENARIO      one scenario a process: the window is chosen once
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "efi.h"

#define memset loader_memset
#define memcpy loader_memcpy
#define memcmp loader_memcmp
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"

static char said[8192];
static void
print(const char *format, ...)
{
	snprintf(said + strlen(said), sizeof(said) - strlen(said), "%s", format);
}

#include "src/conventions.h"
#include "src/base.c"
#include "identity_placeholder.h"
#include "src/identity.c"
#include "src/payload.c"
static uint64_t cleaned;
static void
clean_dcache(uint64_t start, uint64_t end)
{
	cleaned += end - start;
}
#include "src/window.c"

#undef memset
#undef memcpy
#undef memcmp

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

#define MB              (1ULL << 20)
#define GB              (1ULL << 30)

/* ---- a firmware -------------------------------------------------------------------------------- */

static struct { uint32_t type; uint64_t from, to, attribute; } ranges[256];
static unsigned range_count, descriptor_size = sizeof(efi_memory_descriptor);
static unsigned maps_asked;
static efi_status map_status, claim_status, low_status, first_claim_status;
static uint64_t extra_refused, low_alloc_at = 0x90000000ULL;
static struct { int how, kind; uint64_t pages, at; } claims[HK_NABU_RAM_MAX + 2];
static unsigned claim_count;

static void
range(uint32_t type, uint64_t from, uint64_t to)
{
	ranges[range_count].type = type;
	ranges[range_count].from = from;
	ranges[range_count++].to = to;
}

static efi_status EFIAPI
get_memory_map(uint64_t *size, void *map, uint64_t *key, uint64_t *desc_size, uint32_t *desc_ver)
{
	maps_asked++;
	if (EFI_ERROR(map_status)) {
		return map_status;
	}
	if (*size < range_count * descriptor_size) {
		return EFI_BUFFER_TOO_SMALL;
	}
	memset(map, 0xff, range_count * descriptor_size);
	for (unsigned i = 0; i < range_count; i++) {
		efi_memory_descriptor d = { .type = ranges[i].type, .phys_start = ranges[i].from, .pages = (ranges[i].to - ranges[i].from) >> 12, .attribute = ranges[i].attribute };

		memcpy((uint8_t *)map + i * descriptor_size, &d, sizeof(d));
	}
	*size = range_count * descriptor_size;
	*desc_size = descriptor_size;
	*desc_ver = 1;
	*key = 7;
	return 0;
}

static efi_status EFIAPI
allocate_pages(int how, int kind, uint64_t pages, uint64_t *at)
{
	if (claim_count < sizeof(claims) / sizeof(claims[0])) {
		claims[claim_count].how = how;
		claims[claim_count].kind = kind;
		claims[claim_count].pages = pages;
		claims[claim_count].at = *at;
	}
	claim_count++;
	if (how == AllocateMaxAddress) {
		if (!EFI_ERROR(low_status)) {
			*at = low_alloc_at;
		}
		return low_status;
	}
	if (claim_count == 1 && first_claim_status) {
		return first_claim_status;
	}
	return *at == extra_refused ? EFI_ERROR_BIT | 14 : claim_status;
}

static efi_boot_services services = { .get_memory_map = get_memory_map, .allocate_pages = allocate_pages };
static struct payload_info payload;

static int
choose(void)
{
	BS = &services;
	return choose_window(&payload);
}

/* what holds for every window that is chosen: whole blocks of 32 MB in one free range, clear of the payload, claimed as it is */
static void
sound(void)
{
	bool inside = false;

	CHECK(win_size != 0 && (win_base & (BASE_ALIGN - 1)) == 0 && (win_size & (BASE_ALIGN - 1)) == 0, "the window %#llx + %#llx is whole blocks of 32 MB",
	    (unsigned long long)win_base, (unsigned long long)win_size);
	CHECK(win_size <= MAX_MEM_SIZE, "no more than the kernel's first page tables cover: %#llx", (unsigned long long)win_size);
	CHECK(win_base + win_size <= payload_at || win_base >= payload_at + PAYLOAD_MAX_SIZE, "the window is clear of the payload");
	for (unsigned i = 0; i < range_count; i++) {
		inside |= ranges[i].type == EfiConventionalMemory && win_base >= ranges[i].from && win_base + win_size <= ranges[i].to;
	}
	CHECK(inside || payload.forced_base != 0, "the window lies in one range the firmware calls free");
	uint64_t prefix = low_dma && low_dma + LOW_DMA_SIZE == win_base ? LOW_DMA_SIZE : 0;
	CHECK(claims[0].how == AllocateAddress && claims[0].kind == EfiLoaderData && claims[0].at == win_base - prefix && claims[0].pages == (win_size + prefix) >> 12,
	    "the firmware was asked for exactly the window: %#llx, %llu pages", (unsigned long long)claims[0].at, (unsigned long long)claims[0].pages);
}

/* ---- scenarios ---------------------------------------------------------------------------------- */

/* a phone of 8 GB: the payload lies in the largest free range, nearer its start -- the window is what follows it */
static void
phone_8gb(void)
{
	range(EfiConventionalMemory, 0x80000000ULL, 0x9fe00000ULL);
	range(0, 0x9fe00000ULL, 0xc0000000ULL);
	range(EfiConventionalMemory, 0xc0000000ULL, 0x27fe00000ULL);
	range(4, 0x27fe00000ULL, 0x280000000ULL);
	CHECK(choose() == 1, "a window is found");
	CHECK(win_base == 0xfc000000ULL && win_size == 0x27e000000ULL - 0xfc000000ULL, "from the payload's end to the last whole 32 MB: %#llx + %#llx",
	    (unsigned long long)win_base, (unsigned long long)win_size);
	sound();
	clean_outside_window(low_dma, win_base + win_size);
	CHECK(cleaned == LOW_DMA_SIZE, "merged descriptor excludes kernel memory");
	clean_outside_window(win_base, win_base + win_size + MB);
	CHECK(cleaned == LOW_DMA_SIZE + MB, "trailing firmware pages cleaned");
	CHECK(claim_count == 1 && low_dma == 0xf4000000ULL, "DMA and window claimed together");
	CHECK(choose() == 1 && maps_asked == 2 && claim_count == 1, "the window is chosen once");
}

/* The board moves the payload into its smaller free block, leaving all 5 GB for the kernel. */
static void
nabu_payload_moved(void)
{
	payload_at = 0xa4000000ULL;
	range(EfiConventionalMemory, 0xa3c00000ULL, 0xbcc00000ULL);
	range(EfiConventionalMemory, 0xc0000000ULL, 0x200000000ULL);
	CHECK(choose() == 1 && win_base == 0xc8000000ULL && win_size == 5 * GB - LOW_DMA_SIZE, "the whole big block: %#llx + %#llx",
	    (unsigned long long)win_base, (unsigned long long)win_size);
	sound();
}

/* the payload nearer the range's end: the window is what precedes it */
static void
payload_near_the_end(void)
{
	range(EfiConventionalMemory, 0x80000000ULL, 0xf8000000ULL);
	CHECK(choose() == 1 && win_base == 0x88000000ULL && win_size == 0x68000000ULL, "up to the payload: %#llx + %#llx", (unsigned long long)win_base,
	    (unsigned long long)win_size);
	sound();
}

/* a free range the payload is not in is taken whole; ends that are not on 32 MB are cut to it */
static void
ends_are_cut(void)
{
	range(EfiConventionalMemory, 0x100001000ULL, 0x17ffff000ULL);
	range(EfiConventionalMemory, 0x40000000ULL, 0x48000000ULL);
	CHECK(choose() == 1 && win_base == 0x102000000ULL && win_size == 0x17e000000ULL - 0x102000000ULL, "%#llx + %#llx", (unsigned long long)win_base,
	    (unsigned long long)win_size);
	sound();
}

/* more RAM than the kernel's first page tables cover: the window is that much, from the range's start */
static void
more_than_the_kernel_takes(void)
{
	range(EfiConventionalMemory, 0x100000000ULL, 0x400000000ULL);
	CHECK(choose() == 1 && win_base == 0x100000000ULL && win_size == MAX_MEM_SIZE, "%#llx + %#llx", (unsigned long long)win_base,
	    (unsigned long long)win_size);
	sound();
}

/* the largest of several, whatever their order; memory that is not free does not count however large */
static void
largest_free_range(void)
{
	range(EfiConventionalMemory, 0x40000000ULL, 0x60000000ULL);
	range(3, 0x100000000ULL, 0x300000000ULL);
	range(EfiConventionalMemory, 0x300000000ULL, 0x340000000ULL);
	range(EfiConventionalMemory, 0x60000000ULL, 0x70000000ULL);
	CHECK(choose() == 1 && win_base == 0x300000000ULL && win_size == 1 * GB, "%#llx + %#llx", (unsigned long long)win_base,
	    (unsigned long long)win_size);
	sound();
}

/* a firmware whose descriptors are longer than the fields known here (they are: the map says how long) */
static void
longer_descriptors(void)
{
	descriptor_size = sizeof(efi_memory_descriptor) + 8;
	range(EfiConventionalMemory, 0x40000000ULL, 0x60000000ULL);
	range(EfiConventionalMemory, 0x100000000ULL, 0x180000000ULL);
	range(EfiConventionalMemory, 0x60000000ULL, 0x70000000ULL);
	CHECK(choose() == 1 && win_base == 0x100000000ULL && win_size == 2 * GB, "%#llx + %#llx", (unsigned long long)win_base,
	    (unsigned long long)win_size);
	sound();
}

/* no free range of 32 MB anywhere: no window, and the kernel is not run */
static void
nothing_free(void)
{
	range(4, 0x80000000ULL, 0x280000000ULL);
	range(EfiConventionalMemory, 0x40001000ULL, 0x41fff000ULL);
	CHECK(choose() == 0 && win_size == 0, "no window: %#llx + %#llx", (unsigned long long)win_base, (unsigned long long)win_size);
	CHECK(claim_count == 0, "the firmware is not asked for a window of nothing");
	CHECK(strstr(said, "no free range of 32 MB") != NULL, "and why is said: %s", said);
}

/* the firmware refuses the claim (the range is not free after all), or has no map: no window */
static void
firmware_says_no(void)
{
	range(EfiConventionalMemory, 0x100000000ULL, 0x180000000ULL);
	claim_status = EFI_ERROR_BIT | 14;
	CHECK(choose() == 0 && win_size == 0, "a claim that is refused is no window");
	CHECK(claim_count == 1, "and no other memory is asked for after it");
	claim_status = 0;
	map_status = EFI_ERROR_BIT | 2;
	CHECK(choose() == 0 && win_size == 0 && strstr(said, "GetMemoryMap failed") != NULL, "nor is there one without a map: %s", said);
	map_status = 0;
	CHECK(choose() == 1 && win_base == 0x100000000ULL, "once both work, there is");
}

/* no memory under 4 GB to be had: the window stands, the kernel is told there is none */
static void
no_low_memory(void)
{
	range(EfiConventionalMemory, 0x100000000ULL, 0x180000000ULL);
	low_status = EFI_ERROR_BIT | 9;
	CHECK(choose() == 1 && win_size == 2 * GB && low_dma == 0, "the window without it: low memory at %#llx", (unsigned long long)low_dma);
	sound();
}

/* "physbase" in the payload (a testing aid): the window is put there, whatever the map says */
static void
forced_base(void)
{
	range(EfiConventionalMemory, 0x100000000ULL, 0x180000000ULL);
	payload.forced_base = 0x200000000ULL;
	CHECK(choose() == 1 && win_base == 0x200000000ULL && win_size == MAX_MEM_SIZE, "%#llx + %#llx", (unsigned long long)win_base,
	    (unsigned long long)win_size);
	sound();
	claim_extra_ram();
	CHECK(extra_ram_count == 0 && claim_count == 2, "forced windows use the original handoff");
}

static void
aloha_map(void)
{
	payload_at = 0xa4000000ULL;
	range(EfiConventionalMemory, 0xc3800000ULL, 0x180000000ULL);
	range(EfiConventionalMemory, 0x180000000ULL, 0x200000000ULL);
}

static void
aloha_retry(void)
{
	aloha_map();
	first_claim_status = EFI_ERROR_BIT | 14;
	CHECK(choose() && claim_count == 2, "retry the refused merged claim once");
	CHECK(claims[0].how == AllocateAddress && claims[0].kind == EfiLoaderData &&
	    claims[0].at == 0xc4000000ULL && claims[0].pages == (0x13c000000ULL >> 12), "merged claim first");
	CHECK(claims[1].how == AllocateAddress && claims[1].kind == EfiLoaderData &&
	    claims[1].at == 0xc4000000ULL && claims[1].pages == (0xbc000000ULL >> 12), "stop at the descriptor boundary");
	CHECK(low_dma == 0xc4000000ULL && win_base == 0xcc000000ULL && win_size == 0xb4000000ULL,
	    "carve DMA from the successful claim");
}

static void
aloha_merged(void)
{
	aloha_map();
	CHECK(choose() && claim_count == 1 && low_dma == 0xc4000000ULL &&
	    win_base == 0xcc000000ULL && win_size == 0x134000000ULL, "keep the full window when accepted");
}

static void
aloha_refused(void)
{
	aloha_map();
	claim_status = EFI_ERROR_BIT | 14;
	CHECK(!choose() && claim_count == 2 && !win_size && !low_dma, "stop after one unsuccessful retry");
}

static void
aloha_other_error(void)
{
	aloha_map();
	first_claim_status = EFI_ERROR_BIT | 9;
	CHECK(!choose() && claim_count == 1, "do not retry out of resources");
}

static void
aloha_forced(void)
{
	aloha_map();
	payload.forced_base = 0xc4000000ULL;
	first_claim_status = EFI_ERROR_BIT | 14;
	CHECK(!choose() && claim_count == 1 && claims[0].pages == (MAX_MEM_SIZE >> 12), "never retry a forced claim");
}

static void
capped_single_descriptor(void)
{
	range(EfiConventionalMemory, 4 * GB, 4 * GB + MAX_MEM_SIZE);
	range(EfiConventionalMemory, 4 * GB + MAX_MEM_SIZE, 16 * GB);
	first_claim_status = EFI_ERROR_BIT | 14;
	CHECK(!choose() && claim_count == 1, "the capped claim ends before the second descriptor");
}

static void
retry_dma_preference(void)
{
	payload_at = 0xa4000000ULL;
	range(EfiConventionalMemory, 4 * GB, 8 * GB);
	range(EfiConventionalMemory, 2 * GB, 4 * GB);
	first_claim_status = EFI_ERROR_BIT | 14;
	CHECK(choose() && claim_count == 2 && claims[1].at == 0xa8000000ULL &&
	    claims[1].pages == (0x58000000ULL >> 12), "prefer low DMA room after excluding the payload");
}

static void
fragmented_map(void)
{
	for (unsigned i = 0; i < 130; ++i)
		range(EfiConventionalMemory, GB + i * MB, GB + i * MB + 4096);
	range(EfiConventionalMemory, 3 * GB, 4 * GB);
	range(EfiConventionalMemory, 2 * GB, 3 * GB);
	range(EfiConventionalMemory, 5 * GB, 8 * GB);
	payload_at = 9 * GB;
	claim_status = EFI_ERROR_BIT | 14;
	CHECK(!choose() && !low_dma && !win_size, "failed claim leaves no DMA reservation");
	claim_status = 0;
	CHECK(choose() && low_dma == 2 * GB && win_base == 2 * GB + LOW_DMA_SIZE &&
	    win_size == 2 * GB - LOW_DMA_SIZE, "prefer merged low range beyond descriptor 128");
}

static void
small_window(void)
{
	range(EfiConventionalMemory, 2 * GB, 3 * GB);
	range(EfiConventionalMemory, 5 * GB, 8 * GB);
	CHECK(choose() && win_base == 5 * GB && win_size == 3 * GB, "keep room for resident image");
}

static void
nabu_extra_latest(void)
{
	payload_at = 0xa4000000ULL;
	range(0, 0x8be00000ULL, 0x8e000000ULL);
	range(4, 0xa0000000ULL, 0xa3c00000ULL);
	range(EfiConventionalMemory, 0xa3c00000ULL, 0xbcc00000ULL);
	range(EfiConventionalMemory, 0xc0000000ULL, 0x1fdeb8000ULL);
	range(1, 0x1fdeb8000ULL, HK_NABU_HIGH_END);
	CHECK(choose() && low_dma == 0xc0000000ULL && win_base == 0xc8000000ULL &&
	    win_size == 0x134000000ULL, "primary claim matches t14e");
	sound();
	claim_extra_ram();
	CHECK(extra_ram_count == 2 && claim_count == 3, "two extra claims");
	CHECK(extra_ram[0].start == 0xa8000000ULL && extra_ram[0].end == 0xbcc00000ULL,
	    "whole lower bank outside the payload");
	CHECK(extra_ram[1].start == 0x1fc000000ULL && extra_ram[1].end == 0x1fdeb8000ULL,
	    "unaligned 32 MiB tail stops at the firmware image");
	CHECK(extra_ram_size() == 0x16ab8000ULL, "total additional bytes");
	CHECK(claims[1].at == extra_ram[0].start && claims[1].pages == (332 * MB >> 12) &&
	    claims[2].at == extra_ram[1].start && claims[2].pages == (0x1eb8000ULL >> 12), "exact EFI page claims");
	CHECK(hk_ram_range_at(extra_ram, extra_ram_count, 0xbcc00000ULL) == NULL &&
	    hk_ram_range_at(extra_ram, extra_ram_count, 0xc0000000ULL) == NULL &&
	    hk_ram_range_at(extra_ram, extra_ram_count, win_base + win_size - TAIL_RESERVE) == NULL &&
	    hk_ram_range_at(extra_ram, extra_ram_count, 0x1fdeb8000ULL) == NULL &&
	    hk_ram_range_at(extra_ram, extra_ram_count, 0x1fdeb4000ULL) == &extra_ram[1],
	    "half-open lookup excludes firmware, DMA and log tail");
	CHECK(hk_ram_range_valid(extra_ram[1], extra_ram[0].end, win_base, win_base + win_size, 0x3fff),
	    "kernel accepts aligned and ordered handoff");
	CHECK(!hk_ram_range_valid(extra_ram[0], extra_ram[1].end, win_base, win_base + win_size, 0x3fff) &&
	    !hk_ram_range_valid((struct hk_ram_range){0xa8001000ULL, 0xa8010000ULL}, 0,
	    win_base, win_base + win_size, 0x3fff) &&
	    !hk_ram_range_valid((struct hk_ram_range){win_base + win_size - TAIL_RESERVE, win_base + win_size}, 0,
	    win_base, win_base + win_size, 0x3fff), "kernel rejects overlap, disorder and wrong alignment");
	clean_outside_window(low_dma, 0x1fdeb8000ULL + MB);
	CHECK(cleaned == LOW_DMA_SIZE + MB, "firmware cache maintenance skips primary and extra RAM");
	claim_extra_ram();
	CHECK(claim_count == 3, "claims survive kernel return");
}

static void
nabu_extra_split(void)
{
	payload_at = 0xa4000000ULL;
	range(EfiConventionalMemory, 0x140008000ULL, 0x1fdebb000ULL);
	range(1, 0x140000000ULL, 0x140008000ULL);
	range(EfiConventionalMemory, 0xc0000000ULL, 0x140000000ULL);
	range(EfiConventionalMemory, 0xa8000000ULL, 0xbcc00000ULL);
	CHECK(choose() && low_dma == 0xc0000000ULL && win_base == 0xc8000000ULL &&
	    win_size == 0x78000000ULL, "low primary remains bootable with a split bank");
	map_status = EFI_ERROR_BIT | 2;
	claim_extra_ram();
	CHECK(extra_ram_count == 0 && claim_count == 1, "no handoff without a fresh map");
	map_status = 0;
	extra_refused = 0xa8000000ULL;
	claim_extra_ram();
	CHECK(extra_ram_count == 1 && claim_count == 3 && extra_ram[0].start == 0x140008000ULL &&
	    extra_ram[0].end == 0x1fdeb8000ULL, "publish only successful claims and round down to a whole page");
	CHECK(hk_ram_range_at(extra_ram, extra_ram_count, 0x140000000ULL) == NULL,
	    "do not publish the split or use it to round a claim outward");
}

static void
nabu_extra_payload_overlap(void)
{
	payload_at = 0xb0000000ULL;
	range(EfiConventionalMemory, 0xa8000000ULL, 0xbcc00000ULL);
	range(EfiConventionalMemory, 0xc0000000ULL, 0x1fc000000ULL);
	range(EfiConventionalMemory, 0xffffffffffffe000ULL, 0xfffffffffffff000ULL);
	CHECK(choose() && win_base == 0xc8000000ULL, "primary outside the relocated payload and high outlier");
	claim_extra_ram();
	CHECK(extra_ram_count == 2 && extra_ram[0].end == payload_at &&
	    extra_ram[1].start == payload_at + PAYLOAD_MAX_SIZE, "subtract a payload even if marked free");
}

static void
nabu_extra_separate_dma(void)
{
	payload_at = 0xa4000000ULL;
	low_alloc_at = 0xac000000ULL;
	range(EfiConventionalMemory, 0xa8000000ULL, 0xbcc00000ULL);
	range(EfiConventionalMemory, 0xc0000000ULL, 0x100000000ULL);
	ranges[range_count - 1].attribute = 1ULL << 63;
	range(EfiConventionalMemory, 0x140000000ULL, 0x1fdeb8000ULL);
	CHECK(choose() && win_base == 0x140000000ULL && low_dma == low_alloc_at,
	    "separately allocated low DMA and high primary");
	sound();
	claim_extra_ram();
	CHECK(extra_ram_count == 3 && claim_count == 5, "three claims around the DMA and primary");
	CHECK(extra_ram[0].start == 0xa8000000ULL && extra_ram[0].end == low_dma &&
	    extra_ram[1].start == low_dma + LOW_DMA_SIZE && extra_ram[1].end == 0xbcc00000ULL,
	    "subtract the separate DMA allocation even from a stale conventional descriptor");
	CHECK(extra_ram[2].start == 0x1fc000000ULL && extra_ram[2].end == 0x1fdeb8000ULL &&
	    hk_ram_range_at(extra_ram, extra_ram_count, 0xc0000000ULL) == NULL,
	    "skip runtime descriptors and retain the high tail");
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } scenarios[] = {
		{ "aloha_retry", aloha_retry }, { "aloha_merged", aloha_merged }, { "aloha_refused", aloha_refused },
		{ "aloha_other_error", aloha_other_error }, { "aloha_forced", aloha_forced },
		{ "capped_single_descriptor", capped_single_descriptor }, { "retry_dma_preference", retry_dma_preference },
		{ "nabu_extra_latest", nabu_extra_latest }, { "nabu_extra_split", nabu_extra_split },
		{ "nabu_extra_payload_overlap", nabu_extra_payload_overlap }, { "nabu_extra_separate_dma", nabu_extra_separate_dma },
		{ "fragmented_map", fragmented_map }, { "small_window", small_window },
		{ "phone_8gb", phone_8gb }, { "nabu_payload_moved", nabu_payload_moved }, { "payload_near_the_end", payload_near_the_end }, { "ends_are_cut", ends_are_cut },
		{ "more_than_the_kernel_takes", more_than_the_kernel_takes }, { "largest_free_range", largest_free_range },
		{ "longer_descriptors", longer_descriptors }, { "nothing_free", nothing_free }, { "firmware_says_no", firmware_says_no },
		{ "no_low_memory", no_low_memory }, { "forced_base", forced_base },
	};

	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			scenarios[i].run();
			fprintf(stderr, "%-30s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
