/* A640 firmware validation and stream ownership without hardware or private firmware. */
#include "fakekernel.h"
#include "board/adreno_a640.h"
#include "board/scm_retry.h"

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); failures++; } } while (0)
static uint8_t image[512];
static uint32_t count;
static void
segment(unsigned i, uint32_t address, uint32_t file, uint32_t memory, uint32_t flags)
{
	struct elf_segment s = { .type = MDT_LOAD, .paddr = address, .file_size = file, .memory_size = memory, .flags = flags };
	memcpy(image + 52 + i * 32, &s, sizeof(s));
}
static uint64_t
metadata(unsigned n)
{
	memset(image, 0, sizeof(image));
	memcpy(image, "\177ELF\1\1\1", 7);
	image[28] = 52; image[40] = 52; image[42] = 32; image[44] = n;
	count = n;
	segment(1, 0, 64, 64, 2u << 24);
	segment(2, 0x5000, 0x7b0, 0x7b0, 1u << 27);
	return 52 + n * 32 + 64;
}
static bool
valid(uint64_t size, struct a640_zap_layout *l)
{
	return adreno_a640_zap_layout(image, size, sizeof(image), l);
}
static void
zap_layout(void)
{
	struct a640_zap_layout l;
	uint64_t size = metadata(3);
	CHECK(valid(size, &l) && l.count == 3 && l.base == 0x5000 && l.span == 0x1000 && l.relocate);
	size = metadata(4); segment(3, 0x6000, 16, 0x1000, 1u << 27);
	CHECK(valid(size, &l) && l.span == 0x2000);
	segment(3, 0x6000, 0, 0x1000, 1u << 27);
	CHECK(valid(size, &l));
	segment(3, 0x6000, 0x1001, 0x1000, 1u << 27); CHECK(!valid(size, &l));
	segment(3, 0x5700, 0x10, 0x100, 1u << 27); CHECK(!valid(size, &l));
	segment(3, 0x7000, 0, 1, 1u << 27); CHECK(!valid(size, &l));
	segment(3, 0xfffffff0, 0, 32, 1u << 27); CHECK(!valid(size, &l));
	size = metadata(3); segment(2, A640_ZAP_MEMORY, 0x10, 0x2000, 0);
	CHECK(valid(size, &l) && !l.relocate && l.base == A640_ZAP_MEMORY && l.span == 0x2000);
	segment(2, A640_ZAP_MEMORY - 1, 1, 1, 0); CHECK(!valid(size, &l));
	segment(2, A640_ZAP_MEMORY + 0x1000, 1, 0x1001, 0); CHECK(!valid(size, &l));
	size = metadata(3); segment(2, 0, 0, 0, 0); CHECK(!valid(size, &l));
}
static void
zap_bad_metadata(void)
{
	struct a640_zap_layout l;
	uint64_t size = metadata(3);
	CHECK(!adreno_a640_zap_layout(NULL, 0, sizeof(image), &l));
	for (unsigned n = 0; n < 52 + 3 * 32; n++) { CHECK(!valid(n, &l)); }
	CHECK(!valid(size - 1, &l) && !valid(size + 1, &l));
	image[44] = 255; CHECK(!valid(size, &l));
	metadata(3); image[4] = 2; CHECK(!valid(size, &l));
	metadata(3); image[5] = 2; CHECK(!valid(size, &l));
	metadata(3); image[28] = 60; CHECK(!valid(size, &l));
	metadata(3); image[42] = 24; CHECK(!valid(size, &l));
	metadata(3); image[40] = 40; CHECK(!valid(size, &l));
	metadata(3); segment(1, 0, 64, 64, 0); CHECK(!valid(size, &l));
	CHECK(count == 3);
}
static void
sqe_versions(void)
{
	uint32_t fw[4] = { 0, 0x190, 0, 0 };
	CHECK(adreno_a630_sqe_valid((uint8_t *)fw, sizeof(fw)));
	fw[1] = 0x18f; CHECK(!adreno_a630_sqe_valid((uint8_t *)fw, sizeof(fw)));
	fw[1] = 0x16ee19a; fw[3] = 0x1190001; CHECK(adreno_a630_sqe_valid((uint8_t *)fw, sizeof(fw)));
	fw[1] = 0x12a; fw[3] = 0; CHECK(!adreno_a630_sqe_valid((uint8_t *)fw, sizeof(fw)));
	fw[3] = 1; CHECK(adreno_a630_sqe_valid((uint8_t *)fw, sizeof(fw)));
	CHECK(!adreno_a630_sqe_valid(NULL, 0));
	for (unsigned n = 0; n < sizeof(fw); n++) { CHECK(!adreno_a630_sqe_valid((uint8_t *)fw, n)); }
	CHECK(!adreno_a630_sqe_valid((uint8_t *)fw, 0x40004));
}
static void
stream_ownership(void)
{
	uint32_t smr[6] = { 0x84000005, 0, 0x84000002, 0, 0, 0 };
	uint32_t s2cr[6] = { 1, 0, 2, 0, 0, 0 };
	CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == 1);
	smr[1] = 0x84010000; CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == 1);
	smr[3] = smr[1]; CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == ~0u);
	smr[3] = 0; smr[1] = 0x84000000; CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == ~0u);
	smr[1] = 0x84010001; CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == ~0u);
	smr[1] = 0; smr[2] = 0x84010002; s2cr[2] = 0; CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == ~0u);
	s2cr[2] = 2; smr[2] = 0x84030000; CHECK(adreno_a640_core_match(smr, s2cr, 6, 0, 0) == ~0u);
	CHECK(adreno_a640_core_match(smr, s2cr, 0, 0, 0) == ~0u);
}
/* Script the actual retry engine; assert each register image sent to firmware. */
static struct scm_registers sent[300], replies[300];
static unsigned sent_count, reply_count, sleeps;
static uint64_t fake_us, invocation_us;
static void
fake_smc(struct scm_registers *r)
{
	CHECK(sent_count < 300);
	sent[sent_count] = *r;
	*r = replies[sent_count < reply_count ? sent_count : reply_count - 1];
	sent_count++;
	fake_us += invocation_us;
}
static uint64_t fake_time(void) { return fake_us; }
static void fake_sleep(uint32_t ms) { sleeps++; fake_us += (uint64_t)ms * 1000; }
static void
retry_reset(void)
{
	memset(sent, 0, sizeof(sent)); memset(replies, 0, sizeof(replies));
	sent_count = reply_count = sleeps = 0; fake_us = invocation_us = 0;
}
static struct scm_registers request = { .x = { SCM_64 | SCM_SIP | SCM_PAS_INIT_IMAGE, SCM_VALUE_AND_BUFFER, 13, 0x90000000 } };
static struct scm_registers result;
static int retry_run(void)
{
	const struct scm_transport io = { fake_smc, fake_time, fake_sleep };
	return scm_call_bounded(&io, &request, &result);
}
static void
scm_resumes(void)
{
	retry_reset(); reply_count = 4;
	replies[0].x[0] = SCM_INTERRUPTED; replies[0].x[6] = 0x1234;
	replies[1].x[0] = SCM_INTERRUPTED; replies[1].x[6] = 0x5678;
	replies[2].x[0] = (uint64_t)SCM_BUSY;
	replies[3].x[1] = 0xabc; replies[3].x[2] = 0xdef; replies[3].x[3] = 0x123;
	CHECK(retry_run() == 0 && sent_count == 4 && sleeps == 1);
	CHECK(sent[1].x[0] == 1 && sent[1].x[6] == 0x1234);
	CHECK(sent[2].x[0] == 1 && sent[2].x[6] == 0x5678);
	CHECK(sent[1].x[1] == request.x[1] && sent[2].x[3] == request.x[3]);
	CHECK(sent[3].x[0] == request.x[0] && sent[3].x[6] == 0);
	CHECK(result.x[1] == 0xabc && result.x[2] == 0xdef && result.x[3] == 0x123);
	retry_reset(); reply_count = 1; replies[0].x[0] = 0xfffffffd;
	CHECK(retry_run() == -3 && sent_count == 1);
}
static void
scm_waitq(void)
{
	retry_reset(); reply_count = 6;
	replies[0].x[0] = SCM_WAITQ_SLEEP; replies[0].x[1] = 0; replies[0].x[2] = 0x42;
	replies[1].x[0] = SCM_INTERRUPTED; replies[1].x[6] = 0x987;
	replies[2].x[1] = 0; replies[2].x[2] = 1;
	replies[3].x[0] = SCM_INTERRUPTED; replies[3].x[6] = 0xabc;
	replies[4].x[0] = SCM_BUSY;
	CHECK(retry_run() == 0 && sent_count == 6);
	CHECK(sent[1].x[0] == (SCM_FAST | SCM_64 | SCM_SIP | SCM_WAITQ_GET_CTX));
	CHECK(sent[2].x[0] == 1 && sent[2].x[6] == 0x987);
	CHECK(sent[3].x[0] == (SCM_64 | SCM_SIP | SCM_WAITQ_RESUME));
	CHECK(sent[3].x[1] == 1 && sent[3].x[2] == 0x42 && sent[3].x[3] == 0);
	CHECK(sent[4].x[0] == 1 && sent[4].x[6] == 0xabc);
	CHECK(sent[5].x[0] == sent[3].x[0] && sent[5].x[2] == 0x42 && sent[5].x[6] == 0);
	retry_reset(); reply_count = 2;
	replies[0].x[0] = SCM_WAITQ_SLEEP; replies[0].x[2] = 0x42;
	replies[1].x[1] = 5; replies[1].x[2] = 1;
	CHECK(retry_run() == -1001 && sent_count == 2);
}
static void
scm_limits(void)
{
	retry_reset(); reply_count = 1; replies[0].x[0] = SCM_INTERRUPTED;
	CHECK(retry_run() == SCM_GAVE_UP && sent_count == SCM_RETRY_LIMIT);
	retry_reset(); reply_count = 1; replies[0].x[0] = (uint64_t)SCM_BUSY;
	CHECK(retry_run() == SCM_GAVE_UP && sent_count == 21 && sleeps == 20);
	retry_reset(); reply_count = 1; replies[0].x[0] = SCM_INTERRUPTED; invocation_us = 1000000;
	CHECK(retry_run() == SCM_GAVE_UP && sent_count == 2);
	retry_reset(); reply_count = 2;
	replies[0].x[0] = SCM_WAITQ_SLEEP; replies[1].x[0] = (uint64_t)SCM_BUSY;
	CHECK(retry_run() == SCM_GAVE_UP && sent_count < SCM_RETRY_LIMIT);
	retry_reset(); reply_count = 1; invocation_us = SCM_TIMEOUT_US;
	CHECK(retry_run() == SCM_GAVE_UP && sent_count == 1);
}
static void
dcvs_policy(void)
{
	const uint32_t speeds[7] = { 0, 257000, 345000, 427000, 499000, 585000, 675000 };
	uint32_t down = 0;
	bool reset = false;
	const uint64_t ticks_6ms = 6000ull * 192 / 10;
	const uint64_t ticks_2ms = 2000ull * 192 / 10;
	const uint64_t ticks_5ms = 5000ull * 192 / 10;

	CHECK(adreno_dcvs_next_level(4, 6, speeds, 16000000ull, ticks_6ms, ticks_6ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 6 && reset && down == 0);
	CHECK(adreno_dcvs_next_level(4, 6, speeds, 16000000ull, ticks_2ms, ticks_2ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 4 && !reset);
	CHECK(adreno_dcvs_next_level(4, 6, speeds, 16000000ull, ticks_2ms * 7, ticks_2ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 6 && reset && down == 0);
	CHECK(adreno_dcvs_next_level(4, 6, speeds, 8000000ull, ticks_2ms * 3, ticks_2ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 4 && !reset);
	CHECK(adreno_dcvs_next_level(6, 6, speeds, 100000000ull, ticks_2ms, ticks_2ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 6 && reset && down == 1);
	CHECK(adreno_dcvs_next_level(6, 6, speeds, 100000000ull, ticks_2ms, ticks_2ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 6 && reset && down == 2);
	CHECK(adreno_dcvs_next_level(6, 6, speeds, 100000000ull, ticks_2ms, ticks_2ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 5 && reset && down == 0);
	CHECK(adreno_dcvs_next_level(5, 6, speeds, 100000000ull, ticks_2ms, ticks_5ms, ADRENO_DCVS_FRAME_NS, &down, &reset) == 6 && reset && down == 0);
	CHECK(adreno_dcvs_next_level(1, 6, speeds, 100000000ull, ticks_5ms, ticks_5ms, ADRENO_DCVS_CALM_FRAME_NS, &down, &reset) == 1 && reset);
	down = 2;
	CHECK(adreno_dcvs_next_level(6, 4, speeds, 10000000ull, 0, 0, ADRENO_DCVS_FRAME_NS, &down, &reset) == 4 && reset && down == 0);
}
int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } tests[] = {
		{ "scm_resumes", scm_resumes }, { "scm_waitq", scm_waitq }, { "scm_limits", scm_limits },
		{ "zap_layout", zap_layout }, { "zap_bad_metadata", zap_bad_metadata },
		{ "sqe_versions", sqe_versions }, { "stream_ownership", stream_ownership },
		{ "dcvs_policy", dcvs_policy },
	};
	if (argc < 2) { for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) { puts(tests[i].name); } return 0; }
	for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (!strcmp(argv[1], tests[i].name)) { tests[i].run(); fprintf(stderr, "%s: %s\n", argv[1], failures ? "FAILED" : "ok"); return !!failures; }
	}
	return 2;
}
