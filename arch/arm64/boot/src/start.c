/* Startup policy, shared by the real entry point and the host test. */
static void
start_payload(const struct payload_info *pi)
{
	int usb_ready;

	logs_ram_only = pi->autoboot;
	usb_ready = pi->usb_mode && usb_start();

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
