#include <assert.h>
#include <pthread.h>
#include <stdio.h>

#include "../arch/arm64/kernel/fault_trace.h"

static unsigned osu_count, other_count, claimed;

static void *
claim_faults(void *unused)
{
	(void)unused;
	for (unsigned i = 0; i < 1000; i++) {
		if (hk_fault_trace_wanted("osu.iOS", false, &osu_count, &other_count)) {
			__atomic_fetch_add(&claimed, 1, __ATOMIC_RELAXED);
		}
	}
	return NULL;
}

int
main(void)
{
	pthread_t threads[8];

	assert(!hk_fault_trace_wanted("other", false, &osu_count, &other_count));
	assert(!hk_fault_trace_wanted(NULL, false, &osu_count, &other_count));
	for (unsigned i = 0; i < HK_FAULT_TRACE_LIMIT; i++) {
		assert(hk_fault_trace_wanted("other", true, &osu_count, &other_count));
	}
	assert(!hk_fault_trace_wanted(NULL, true, &osu_count, &other_count));
	assert(osu_count == 0);

	for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]); i++) {
		assert(pthread_create(&threads[i], NULL, claim_faults, NULL) == 0);
	}
	for (unsigned i = 0; i < sizeof(threads) / sizeof(threads[0]); i++) {
		assert(pthread_join(threads[i], NULL) == 0);
	}
	assert(claimed == HK_FAULT_TRACE_LIMIT);
	assert(osu_count == HK_FAULT_TRACE_LIMIT);
	assert(other_count == HK_FAULT_TRACE_LIMIT);
	assert(!hk_fault_trace_wanted("osu.iOS", true, &osu_count, &other_count));

	puts("fault_trace: independent concurrent quotas passed");
	return 0;
}
