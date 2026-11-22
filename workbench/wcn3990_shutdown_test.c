/* Run via wcn3990_services_test.py, which extracts the production exit paths. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define tell printf
#define lck_mtx_lock(lock) ((void)0)
#define lck_mtx_unlock(lock) ((void)0)
enum { SCM_PAS_SHUTDOWN = 1, SCM_ONE_VALUE = 1, IPCC_DISABLE = 0, IPCC_MPSS = 2, IPCC_SMP2P = 3 };
enum { WCN3990_STEPS = 21, WCN3990_OFF = 4 };
static bool wcn3990 = true, dsp_started, leaving, ipa_loaded, rails_asked, stopped_by_its_word, keep;
static bool wcn3990_msa_attempted, wcn3990_mode_attempted, link_runs, pas_ack, mode_ack;
static unsigned step, last_step, new_from, pas_mpss, wcn3990_daemon_qmi, wcn3990_qmi;
static unsigned ce_cleanups, rmtfs_releases, discards, pas_calls, link_stops, qmi_releases, mode_changes;
static const char last_write[] = "host fixture";
static struct { uintptr_t base; } ipcc;
static struct { bool published; } wcn3990_sta;

static void link_stop(void) { link_stops++; link_runs = false; }
static void wcn3990_link_cleanup(void) {}
static bool dsp_ask_to_stop(unsigned ms) { assert(ms == (leaving ? 2000u : 5000u)); return false; }
static int32_t scm(const char *name, uint64_t function, uint64_t args, uint64_t id,
    uint64_t zero1, uint64_t zero2, uint64_t zero3, uint64_t *answer)
{
	assert(name && function == SCM_PAS_SHUTDOWN && args == SCM_ONE_VALUE && id == pas_mpss);
	assert(zero1 == 0 && zero2 == 0 && zero3 == 0);
	pas_calls++;
	*answer = pas_ack ? 0 : 1;
	return 0;
}
static void ipa_firmware_stop(void) { assert(false); }
static bool wcn3990_ce_detach(void) { ce_cleanups++; return true; }
static bool wcn3990_ce_cleanup(void) { ce_cleanups++; return true; }
static bool rmtfs_release(void) { assert(!link_runs); rmtfs_releases++; return true; }
static void rmtfs_discard(void) { discards++; }
static bool rmtfs_share(bool in) { assert(!in); return false; }
static void wr(uintptr_t address, uint32_t value) { assert(address == IPCC_DISABLE && value != 0); }
static void doorbells(void) {}
static void mailbox_send(const char *message) { assert(message); }
static void rails(unsigned level) { assert(level == 0); }
static void qmi_handle_release(unsigned *qmi) { assert(qmi); qmi_releases++; }
static bool wcn3990_set_mode(unsigned mode) { assert(mode == WCN3990_OFF); mode_changes++; return mode_ack; }
static void image_forget(void) {}

static bool pass(void) { return true; }
static bool before_assign_failure(void) { return false; }
static bool assign_pass(void) { wcn3990_msa_attempted = true; return true; }
static bool partial_assign_failure(void) { wcn3990_msa_attempted = true; return false; }
static bool (*const steps[])(void) = { pass, pass, pass, pass, pass, pass, pass, pass, pass, pass };
static bool (*wlan_steps[])(void) = {
	pass, pass, assign_pass, before_assign_failure, pass, pass, pass, pass, pass, pass, pass
};
static bool wcn3990_station_publish(void) { return wcn3990_sta.published = true; }

#include "shutdown.inc"

static void
reset(unsigned requested)
{
	dsp_started = link_runs = pas_ack = mode_ack = true;
	wcn3990_sta.published = false;
	wcn3990_msa_attempted = wcn3990_mode_attempted = leaving = false;
	ce_cleanups = rmtfs_releases = discards = pas_calls = link_stops = qmi_releases = mode_changes = 0;
	last_step = requested;
}

int
main(void)
{
	/* The FW_READY failure leaves the remote cores, services and memory alone. */
	reset(14);
	run_steps();
	assert(step == 13 && new_from == WCN3990_STEPS + 1 && dsp_started && link_runs && wcn3990_msa_attempted);
	assert(pas_calls == 0 && link_stops == 0 && qmi_releases == 0 && mode_changes == 0);
	assert(ce_cleanups == 0 && rmtfs_releases == 0 && discards == 0);

	/* Later PAS success without an SMP2P ACK still preserves the DSP memory. */
	assert(dsp_shutdown("explicit stop") && !dsp_started && !stopped_by_its_word && pas_calls == 1);
	assert(ce_cleanups == 0 && rmtfs_releases == 0 && discards == 0);

	/* An ambiguous SCM failure gets the same treatment, including panic shutdown. */
	reset(13);
	wlan_steps[2] = partial_assign_failure;
	run_steps();
	assert(step == 12 && dsp_started && wcn3990_msa_attempted && pas_calls == 0 && link_stops == 0);
	leaving = true;
	pas_ack = false;
	assert(!dsp_shutdown("panic with PAS failure") && dsp_started && pas_calls == 1);
	pas_ack = true;
	assert(dsp_shutdown("panic with PAS success") && !dsp_started && pas_calls == 2);
	assert(ce_cleanups == 0 && rmtfs_releases == 0 && discards == 0);

	/* Success still stops the diagnostic while keeping memory after assignment. */
	reset(13);
	wlan_steps[2] = assign_pass;
	run_steps();
	assert(step == 13 && !dsp_started && pas_calls == 1 && qmi_releases == 2);
	assert(ce_cleanups == 0 && rmtfs_releases == 0 && discards == 0);

	/* Refusing WLAN_MODE off after mission also keeps the running services. */
	reset(18);
	wcn3990_msa_attempted = wcn3990_mode_attempted = true;
	mode_ack = false;
	assert(!steps_over(18) && dsp_started && link_runs && mode_changes == 1);
	assert(pas_calls == 0 && qmi_releases == 0 && ce_cleanups == 0 && rmtfs_releases == 0);

	/* Pre-assignment failures retain the ordinary shutdown and reclaim path. */
	reset(13);
	wlan_steps[2] = before_assign_failure;
	run_steps();
	assert(step == 12 && !dsp_started && !wcn3990_msa_attempted && pas_calls == 1);
	assert(link_stops == 1 && qmi_releases == 2 && ce_cleanups == 1 && rmtfs_releases != 0 && discards == 1);
	/* Only a fully published scan station keeps the runtime firmware and QMI. */
	reset(WCN3990_STEPS);
	wlan_steps[2] = assign_pass;
	wlan_steps[3] = pass;
	wcn3990_mode_attempted = true;
	run_steps();
	assert(step == WCN3990_STEPS && wcn3990_sta.published && dsp_started && link_runs);
	assert(pas_calls == 0 && qmi_releases == 0 && mode_changes == 0);
	puts("WCN3990 shutdown: failure retention and explicit stop checks passed");
	return 0;
}
