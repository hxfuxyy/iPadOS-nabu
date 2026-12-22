#ifndef HAKIOS_NABU_RAM_H
#define HAKIOS_NABU_RAM_H

#include <stdint.h>

#define HK_NABU_RAM_PROPERTY "hakios,extra-ram"
#define HK_NABU_RAM_MAX 6
#define HK_NABU_LOW_START 0xa8000000ULL
#define HK_NABU_LOW_END   0xbcc00000ULL
#define HK_NABU_HIGH_START 0xc0000000ULL
#define HK_NABU_HIGH_END   0x200000000ULL

struct hk_ram_range {
	uint64_t start;
	uint64_t end;
};

static inline int
hk_ram_range_in_bank(struct hk_ram_range range)
{
	return range.start < range.end &&
	       ((range.start >= HK_NABU_LOW_START && range.end <= HK_NABU_LOW_END) ||
	       (range.start >= HK_NABU_HIGH_START && range.end <= HK_NABU_HIGH_END));
}

static inline int
hk_ram_range_valid(struct hk_ram_range range, uint64_t previous_end,
    uint64_t primary_start, uint64_t primary_end, uint64_t page_mask)
{
	return hk_ram_range_in_bank(range) && !((range.start | range.end) & page_mask) &&
	       range.start >= previous_end && (range.end <= primary_start || range.start >= primary_end);
}

static inline const struct hk_ram_range *
hk_ram_range_at(const struct hk_ram_range *ranges, unsigned int count, uint64_t pa)
{
	for (unsigned int i = 0; i < count && ranges[i].start <= pa; i++) {
		if (pa < ranges[i].end) {
			return &ranges[i];
		}
	}
	return 0;
}

#endif
