#ifndef HAKIOS_ARM64_RAM_H
#define HAKIOS_ARM64_RAM_H

#include "../../bsd/sys/board/nabu_ram.h"

extern struct hk_ram_range hakios_ram_ranges[HK_NABU_RAM_MAX];
extern unsigned int hakios_ram_count;
extern uint64_t hakios_ram_bytes;
extern uint64_t hakios_ram_primary_start, hakios_ram_primary_end;
extern uint64_t hakios_ram_start, hakios_ram_end;

#endif
