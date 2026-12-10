/* Startup policy, shared by the real entry point and the host test. */
static void
start_payload(const struct payload_info *pi)
{
	int usb_ready, stay = 0;

	logs_ram_only = pi->autoboot;
	lastlog_load();
	usb_ready = pi->usb_mode && usb_start();
	offmode_prepare_charging();
	if (pi->autoboot && offmode_wanted()) {
		offmode_charge(usb_ready);
	} else if (pi->autoboot) {
		switch (boot_menu(usb_ready)) {
		case BOOT_MENU_CHARGE:
			offmode_charge(usb_ready);
			break;
		case BOOT_MENU_FASTBOOT:
			stay = usb_ready;
			break;
		case BOOT_MENU_OFF:
			offmode_power_off();
			break;
		default:
			break;
		}
	}
	if (pi->autoboot) {
		smb5_apsd_kick(usb_ready && usb_connected);
	}

	if (!stay && (!usb_ready || pi->autoboot)) {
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
