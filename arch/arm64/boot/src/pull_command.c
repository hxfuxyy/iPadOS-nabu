/* Included by loader.c, and directly by the host protocol tests. */
static void
pull_command(const char *cmd, int busy)
{
	if (!busy || !pull_enabled) {
		fb_reply("FAIL", "requires running kernel with pull=1");
		return;
	}
	pull_snapshot();
	if (starts_with(cmd, "oem pull request ")) {
		const char *path = cmd + 17;
		unsigned len = 0;
		while (path[len]) len++;
		if (!len || len >= HK_PULL_PATH || path[0] != '/') {
			fb_reply("FAIL", "absolute path required (max 511 bytes)");
			return;
		}
		if ((pull_shared->ask.id && pull_shared->answer.id != pull_shared->ask.id) ||
		    pull_shared->answer.state == HK_PULL_WRITING || pull_shared->ask.id == 0xffffffffu) {
			fb_reply("FAIL", "pull busy (or request ids exhausted)");
			return;
		}
		/* Invalidate an older export before allowing XNU to change its bytes. */
		if (staged_data == (const char *)(uintptr_t)pull_shared->buffer_pa) {
			staged_data = NULL; staged_len = 0;
		}
		memcpy(pull_shared->ask.path, path, len + 1);
		clean_dcache((uint64_t)(uintptr_t)&pull_shared->ask,
		    (uint64_t)(uintptr_t)&pull_shared->ask + sizeof(pull_shared->ask));
		pull_shared->ask.id++;
		clean_dcache((uint64_t)(uintptr_t)&pull_shared->ask,
		    (uint64_t)(uintptr_t)&pull_shared->ask + sizeof(pull_shared->ask));
		fb_reply("OKAY", "requested");
	} else if (str_eq(cmd, "oem pull") || str_eq(cmd, "oem pull stage")) {
		if (!hk_pull_ready(pull_shared)) {
			staged_data = NULL; staged_len = 0;
			fb_reply("FAIL", "pull not ready");
			return;
		}
		staged_data = (const char *)(uintptr_t)pull_shared->buffer_pa;
		staged_len = pull_shared->answer.length;
		flush_dcache(pull_shared->buffer_pa, pull_shared->buffer_pa + staged_len);
		fb_reply("OKAY", "ready");
	} else if (str_eq(cmd, "oem pull status")) {
		const char *state = pull_shared->answer.id != pull_shared->ask.id ? "pending" :
		    pull_shared->answer.state == HK_PULL_ERROR ? "error" :
		    hk_pull_ready(pull_shared) ? "ready" : "pending";
		fb_reply("INFO", state);
		fb_reply("OKAY", "");
	} else fb_reply("FAIL", "pull: request PATH, status, stage");
}
