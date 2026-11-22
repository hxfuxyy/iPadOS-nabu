/* Bounded SMCCC transport for GPU PAS. No kernel dependencies: host tests inject SMC/time. */
#ifndef HAKIOS_SCM_RETRY_H
#define HAKIOS_SCM_RETRY_H
#include <stdbool.h>
#include "scm.h"

#define SCM_BUSY (-12) /* raw Qualcomm status, before Linux's errno remapping */
#define SCM_WAITQ_SLEEP 2
#define SCM_WAITQ_RESUME SCM_CALL(0x24, 2)
#define SCM_WAITQ_GET_CTX SCM_CALL(0x24, 3)
#define SCM_RETRY_LIMIT 256u
#define SCM_TIMEOUT_US 2000000ull

struct scm_registers { uint64_t x[8]; };
struct scm_transport {
	void (*invoke)(struct scm_registers *); /* one instruction, with before/after trace */
	uint64_t (*time_us)(void);
	void (*sleep_ms)(uint32_t);
};
struct scm_budget { uint64_t start; unsigned calls; };

/* x6 is Qualcomm's continuation token; x1..x5 remain the request, not the result. */
static inline int
scm_quirk(const struct scm_transport *io, const struct scm_registers *request,
    struct scm_registers *result, struct scm_budget *budget)
{
	uint64_t function = request->x[0], token = 0;
	for (;;) {
		if (budget->calls >= SCM_RETRY_LIMIT || io->time_us() - budget->start >= SCM_TIMEOUT_US) {
			return SCM_GAVE_UP;
		}
		*result = *request;
		result->x[0] = function;
		result->x[6] = token;
		budget->calls++;
		io->invoke(result);
		if (io->time_us() - budget->start >= SCM_TIMEOUT_US) { return SCM_GAVE_UP; }
		if ((int32_t)result->x[0] != SCM_INTERRUPTED) { return 0; }
		function = SCM_INTERRUPTED;
		token = result->x[6];
	}
}

static inline int
scm_call_bounded(const struct scm_transport *io, const struct scm_registers *request,
    struct scm_registers *result)
{
	struct scm_registers active = *request;
	struct scm_budget budget = { .start = io->time_us() };
	unsigned busy = 0;
	for (;;) {
		int error = scm_quirk(io, &active, result, &budget);
		if (error) { return error; }
		int32_t status = (int32_t)result->x[0];
		if (status == SCM_BUSY) {
			if (busy++ == 20) { return SCM_GAVE_UP; }
			io->sleep_ms(30);
			continue; /* retry this request, never x0=-12 or a stale x6 */
		}
		if (status != SCM_WAITQ_SLEEP) { return status; }
		uint32_t queue = (uint32_t)result->x[1], context = (uint32_t)result->x[2];
		/* No SCM IRQ consumer in bring-up: poll the same GET_WQ_CTX used by Linux's IRQ
		 * handler. Resume only after a matching wake event, never immediately on SLEEP.
		 * Unknown contexts/flags fail closed; the common budget also bounds event draining. */
		struct scm_registers poll = { .x = { SCM_FAST | SCM_64 | SCM_SIP | SCM_WAITQ_GET_CTX } };
		for (;;) {
			io->sleep_ms(30);
			error = scm_quirk(io, &poll, result, &budget);
			if (error) { return error; }
			status = (int32_t)result->x[0];
			if (status == SCM_BUSY) { continue; }
			if (status) { return -1001; }
			if ((uint32_t)result->x[1] != queue ||
			    (result->x[2] != 1 && result->x[2] != 2)) { return -1001; }
			break;
		}
		/* WAITQ resume is always SMC64, including an original SMC32 request. */
		active = (struct scm_registers){ .x = { SCM_64 | SCM_SIP | SCM_WAITQ_RESUME, 1, context } };
		busy = 0;
	}
}
#endif
