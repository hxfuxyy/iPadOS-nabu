static int
fb_log_command(const char *cmd, int busy)
{
	if (starts_with(cmd, "oem log")) {
		if (busy) compose_live_log(running_live, running_slide);
		else compose_logs(NULL, 0);
		fb_reply("OKAY", "");
		return 1;
	}
	if (!starts_with(cmd, "upload")) return 0;
	uint64_t sent = 0;
	if (fb_reply_data(staged_len) < 0) return 1;
	while (sent < staged_len) {
		uint64_t chunk = staged_len - sent > USB_CHUNK ? USB_CHUNK : staged_len - sent;
		if (usb_tx((const uint8_t *)staged_data + sent, chunk) < 0) return 1;
		sent += chunk;
	}
	fb_reply("OKAY", "");
	return 1;
}
