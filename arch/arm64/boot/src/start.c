/* Startup policy, shared by the real entry point and the host test. */
static void
start_payload(const struct payload_info *pi)
{
	int usb_ready;

	logs_ram_only = pi->autoboot;
	usb_ready = pi->usb_mode && usb_start();
	offmode_prepare_charging();
	if (pi->autoboot && offmode_wanted()) {
		offmode_charge(usb_ready);
	}
	if (pi->autoboot) {
		smb5_apsd_kick(usb_ready && usb_connected);
	}

	if (!usb_ready || pi->autoboot) {
		if (usb_ready) {
			screen_quiet = 1;
			set_result("running", 0, 0);
		}
		if (!run_kernel(0, 0) && usb_ready) {
			set_result("not-started", 0, 0);
			compose_logs(NULL, 0);
		}
	}
	if (usb_ready) {
		flush_log();
		usb_command_loop();
	}
}
