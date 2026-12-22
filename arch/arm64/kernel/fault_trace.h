#ifndef HAKIOS_FAULT_TRACE_H
#define HAKIOS_FAULT_TRACE_H

#include <stdbool.h>
#include <string.h>

#define HK_FAULT_TRACE_LIMIT 16U

static inline bool
hk_fault_trace_claim(unsigned *count)
{
	unsigned seen = __atomic_load_n(count, __ATOMIC_RELAXED);

	while (seen < HK_FAULT_TRACE_LIMIT) {
		if (__atomic_compare_exchange_n(count, &seen, seen + 1, false,
		    __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
			return true;
		}
	}
	return false;
}

static inline bool
hk_fault_trace_wanted(const char *name, bool near_null, unsigned *osu_count, unsigned *other_count)
{
	if (name != NULL && strcmp(name, "osu.iOS") == 0) {
		return hk_fault_trace_claim(osu_count);
	}
	return near_null && hk_fault_trace_claim(other_count);
}

#endif
