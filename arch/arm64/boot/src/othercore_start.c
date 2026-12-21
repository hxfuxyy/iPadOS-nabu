/* Part of the loader (included by loader.c, not compiled alone): the kernel on another core: started through the firmware's power interface, watched. */
static uint64_t kernel_stop_at;

static void
queue_kernel_stop(int reboot)
{
	if (reboot) __atomic_store_n(&reboot_after_return, 1, __ATOMIC_RELEASE);
	uint64_t deadline = READ_SYSREG(CNTVCT_EL0) + READ_SYSREG(CNTFRQ_EL0) / 4;
	uint64_t idle = 0;
	__atomic_compare_exchange_n(&kernel_stop_at, &idle, deadline, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
}

static void
request_kernel_stop(const struct kernel_live *live)
{
	uint64_t *stop = (uint64_t *)(uintptr_t)&live->stop;
	flush_dcache((uintptr_t)stop, (uintptr_t)stop + sizeof(*stop));
	__atomic_store_n(stop, 1, __ATOMIC_RELEASE);
	clean_dcache((uintptr_t)stop, (uintptr_t)stop + sizeof(*stop));
}

/* For the record: how much the kernel on the other core has logged so far, and the end of it. */
static void
note_kernel_progress(const struct kernel_live *live, uint64_t slide, uint64_t seconds)
{
	const char *log;
	uint32_t len, from;

	if (live == NULL) {
		print("%d s\n", seconds);
		return;
	}
	log = (const char *)(live->log + slide);

	flush_dcache(live->log_len + slide, live->log_len + slide + 4);
	len = *(volatile uint32_t *)(live->log_len + slide);
	if (len > live->log_head + live->log_ring) {
		len = 0;
	}
	from = len > 240 ? len - 240 : 0;
	flush_dcache((uint64_t)(uintptr_t)log + from, (uint64_t)(uintptr_t)log + len);
	flush_dcache((uint64_t)(uintptr_t)&live->crumb, (uint64_t)(uintptr_t)&live->crumb + 8);
	print("%d s: the kernel has logged %d bytes, heartbeat %d, crumb %d; the last of it:\n", seconds, (uint64_t)len,
	    live->heartbeat, *(volatile uint64_t *)&live->crumb);
	for (uint32_t i = from; i < len; i++) {
		put_char(log[i] >= 0x20 && log[i] < 0x7f ? log[i] : log[i] == '\n' ? '\n' : '.');
	}
	print("\n");
}

/*
 * Run the kernel on the core with that MPIDR and wait until it returns. Returns 0 when it has come
 * back (the caller continues as after loader_return_stub), a negative number if the firmware
 * refused to start the core. `live` is where the kernel shows signs of life,
 * if anywhere; `budget` is how many seconds it said it will run. With `stop_at_budget`, send the
 * kernel an orderly stop request before the watchdog grace period.
 */
static int64_t
run_on_other_cpu(uint64_t mpidr, uint64_t entry, uint64_t boot_args_pa, const struct kernel_live *live, uint64_t slide,
    uint64_t budget, int stop_at_budget)
{
	uint64_t started, last_pet, last_battery, last_beat_at, last_beat = 0, noted = 0, last_snapshot;
	uint64_t usb_progress = 0, usb_progress_at, usb_stalled_at = 0, usb_stalled_request = 0;
	int64_t status;
	int arrived = 0, watching_only = 0, start_noted = 0, silence_noted = 0;

	reboot_after_return = 0;
	kernel_stop_at = 0;
	running_live = live;
	running_slide = slide;
	other_cpu_start.entry = entry;
	other_cpu_start.boot_args = boot_args_pa;
	other_cpu_start.probe_keys_pa = g_probe_keys_pa;
	other_cpu_probe_key0 = other_cpu_probe_key1 = other_cpu_probe_autia = 0;
	other_cpu_stage = 0;
	other_cpu_done = 0;
	psci_by_hvc = PLAT->psci_hvc;

	clean_dcache((uint64_t)(uintptr_t)&other_cpu_probe_key0, (uint64_t)(uintptr_t)&other_cpu_probe_key0 + 8);
	clean_dcache((uint64_t)(uintptr_t)&other_cpu_probe_key1, (uint64_t)(uintptr_t)&other_cpu_probe_key1 + 8);
	clean_dcache((uint64_t)(uintptr_t)&other_cpu_probe_autia, (uint64_t)(uintptr_t)&other_cpu_probe_autia + 8);
	clean_dcache((uint64_t)(uintptr_t)&other_cpu_start, (uint64_t)(uintptr_t)&other_cpu_start + sizeof(other_cpu_start));
	clean_dcache((uint64_t)(uintptr_t)&other_cpu_stage, (uint64_t)(uintptr_t)&other_cpu_stage + 8);
	clean_dcache((uint64_t)(uintptr_t)&other_cpu_done, (uint64_t)(uintptr_t)&other_cpu_done + 8);
	clean_dcache((uint64_t)(uintptr_t)&psci_by_hvc, (uint64_t)(uintptr_t)&psci_by_hvc + 8);
	clean_dcache((uint64_t)(uintptr_t)&other_cpu_entry, (uint64_t)(uintptr_t)&other_cpu_entry + 0x1000);
	for (int k = 0; k < 8; k++) {
		secondary_probe[k] = 0;
	}
	clean_dcache((uint64_t)(uintptr_t)secondary_probe, (uint64_t)(uintptr_t)secondary_probe + sizeof(secondary_probe));

	clean_dcache((uint64_t)(uintptr_t)&secondary_cpu_entry, (uint64_t)(uintptr_t)&secondary_cpu_entry + 0x100);
	clean_dcache((uint64_t)(uintptr_t)&g_probe_keys_pa, (uint64_t)(uintptr_t)&g_probe_keys_pa + 8);
	clean_dcache((uint64_t)(uintptr_t)loader_ctx, (uint64_t)(uintptr_t)loader_ctx + 64);
	clean_dcache((uint64_t)(uintptr_t)loader_ctx, (uint64_t)(uintptr_t)loader_ctx + sizeof(loader_ctx));

	if (usb_worker_mpidr != UINT64_MAX) screen_quiet = 1;
	if (!usb_worker_start()) {
		usb_worker_join();
		running_live = NULL;
		return -1;
	}
	status = psci_call(PSCI_CPU_ON, mpidr, (uint64_t)(uintptr_t)&other_cpu_entry, (uint64_t)(uintptr_t)&other_cpu_start);

	started = last_pet = last_battery = last_beat_at = last_snapshot = usb_progress_at = READ_SYSREG(CNTVCT_EL0);
	print("core %x: the firmware answers %d to the request to start it\n", mpidr, (uint64_t)status);
	if (PLAT->log_other_cpu && usb_worker_mpidr == UINT64_MAX) {
		flush_log();
	}
	while (status == 0) {
		if (!watching_only && seconds_since(started) >= noted + 2) {
			noted = seconds_since(started);
			if (PLAT->log_other_cpu && usb_worker_mpidr == UINT64_MAX) {
				if (!arrived) {
					print("%d s: the core has not arrived\n", noted);
				} else {
					note_kernel_progress(live, slide, noted);
				}
				flush_log();
			}
		}

		if (!watching_only && seconds_since(started) >= NOTE_SECONDS) {
			watching_only = 1;
		}

		flush_dcache((uint64_t)(uintptr_t)&other_cpu_done, (uint64_t)(uintptr_t)&other_cpu_done + 8);
		if (other_cpu_done) {
			flush_dcache((uint64_t)(uintptr_t)&loader_ctx[CTX_LOG_PA], (uint64_t)(uintptr_t)&loader_ctx[CTX_KSP + 1]);
			break;
		}
		uint64_t stop_at = __atomic_load_n(&kernel_stop_at, __ATOMIC_ACQUIRE);
		if (live != NULL && stop_at != 0 && READ_SYSREG(CNTVCT_EL0) >= stop_at) {
			request_kernel_stop(live);
			__atomic_store_n(&kernel_stop_at, 0, __ATOMIC_RELEASE);
		}
		if (block_enabled) {
			block_poll();
		}
		if (usb_worker_mpidr != UINT64_MAX) {
			uint64_t progress = __atomic_load_n(&usb_worker_progress, __ATOMIC_RELAXED);
			if (progress != usb_progress) {
				if (usb_stalled_at != 0) {
					print("usb: isolated gadget resumed; UFS answered %d\n",
					    (uint64_t)block_shared.answer.answered);
					usb_stalled_at = 0;
				}
				usb_progress = progress;
				usb_progress_at = READ_SYSREG(CNTVCT_EL0);
			} else if (usb_stalled_at == 0 && seconds_since(usb_progress_at) >= 5) {
				usb_stalled_at = READ_SYSREG(CNTVCT_EL0);
				usb_stalled_request = block_shared.answer.answered;
				print("usb: isolated gadget stalled; UFS answered %d\n",
				    (uint64_t)block_shared.answer.answered);
				flush_dcache((uintptr_t)usb_worker_fault, (uintptr_t)usb_worker_fault + sizeof(usb_worker_fault));
				if (__atomic_load_n(&usb_worker_fault[3], __ATOMIC_ACQUIRE)) {
					print("usb: gadget core exception ESR=%x ELR=%x FAR=%x\n",
					    usb_worker_fault[0], usb_worker_fault[1], usb_worker_fault[2]);
				}
			}
			if (usb_stalled_at != 0 && usb_stalled_request != UINT64_MAX &&
			    block_shared.answer.answered != usb_stalled_request) {
				print("ufs: answered request %d while gadget stalled\n",
				    (uint64_t)block_shared.answer.answered);
				usb_stalled_request = UINT64_MAX;
			}
		}
		if (!arrived) {
			flush_dcache((uint64_t)(uintptr_t)&other_cpu_stage, (uint64_t)(uintptr_t)&other_cpu_stage + 8);
			arrived = other_cpu_stage != 0;
			if (!arrived && !start_noted && seconds_since(started) >= START_SECONDS) {
				start_noted = 1;
				print("core %x: still waiting for kernel entry\n", mpidr);
			}
		}
		if (arrived && stop_at_budget && budget != 0 && live != NULL && seconds_since(started) >= budget) {
			request_kernel_stop(live);
			stop_at_budget = 0;
		}

		if (wdt_armed && seconds_since(last_pet) >= 5 &&
		    (budget == 0 || seconds_since(started) < budget + 60) &&
		    (!arrived || live == NULL || seconds_since(last_beat_at) < SILENCE_SECONDS)) {
			wdt_pet();
			last_pet = READ_SYSREG(CNTVCT_EL0);
		}

		if (charger_enabled && charger_live_poll && seconds_since(last_battery) >= 5 && hc_list_is_uefis()) {
			charger_poll();
			last_battery = READ_SYSREG(CNTVCT_EL0);
		}
		if (arrived && live != NULL) {
			if (live->heartbeat != last_beat) {
				last_beat = live->heartbeat;
				last_beat_at = READ_SYSREG(CNTVCT_EL0);
			} else if (!silence_noted && seconds_since(last_beat_at) >= SILENCE_SECONDS) {
				silence_noted = 1;
				print("core %x: kernel heartbeat silent; UFS service continues\n", mpidr);
			}
		}
		if (arrived && live != NULL &&
		    seconds_since(started) >= 90u &&
		    seconds_since(last_snapshot) >= 60u &&
		    (!block_enabled || block_shared.ask.request == block_shared.answer.answered)) {
			log_snapshot(live, slide);
			last_snapshot = READ_SYSREG(CNTVCT_EL0);
		}
		if (block_enabled) {
			for (int k = 0; k < 64; k++) {
				block_poll();
				for (volatile int i = 0; i < 300; i++) {
				}
			}
		} else {
			for (volatile int i = 0; i < 20000; i++) {
			}
		}
	}
	usb_worker_join();
	running_live = NULL;
	running_slide = 0;

	flush_dcache((uint64_t)(uintptr_t)&other_cpu_probe_key0, (uint64_t)(uintptr_t)&other_cpu_probe_key0 + 8);
	flush_dcache((uint64_t)(uintptr_t)&other_cpu_probe_key1, (uint64_t)(uintptr_t)&other_cpu_probe_key1 + 8);
	flush_dcache((uint64_t)(uintptr_t)&other_cpu_probe_autia, (uint64_t)(uintptr_t)&other_cpu_probe_autia + 8);
	print("pac: CORE200-PROBEv6 pacib_zero=%x pacib_real=%x pacia_zero=%x (fault lr 1aac2370073e3604)\n",
	    other_cpu_probe_key0, other_cpu_probe_key1, other_cpu_probe_autia);
	return status;
}
