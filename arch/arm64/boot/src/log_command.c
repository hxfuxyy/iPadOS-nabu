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
	const char *data = staged_data;
	uint64_t len = staged_len, sent = 0;
	if (fb_reply_data(len) != 12) return 1;
	while (sent < len) {
		uint64_t chunk = len - sent > USB_CHUNK ? USB_CHUNK : len - sent;
		int64_t written = usb_tx((const uint8_t *)data + sent, chunk);
		if (written <= 0 || (uint64_t)written > chunk) return 1;
		sent += (uint64_t)written;
	}
	fb_reply("OKAY", "");
	return 1;
}
