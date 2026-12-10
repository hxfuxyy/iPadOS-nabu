/* Part of the loader (included by loader.c, not compiled alone): the commands taken over USB. */
static void
fb_command(char *cmd)
{
	int busy = running_live != NULL;

	host_last_cmd = READ_SYSREG(CNTVCT_EL0);
	if (!starts_with(cmd, "download:") && !starts_with(cmd, "getvar:"))
		dsu_hfs_pending = 0;

	{
		if (busy && (starts_with(cmd, "oem ramdisk") || starts_with(cmd, "download:") || starts_with(cmd, "oem run") ||
		    starts_with(cmd, "oem selftest") || starts_with(cmd, "oem hang") || starts_with(cmd, "oem recording") ||
		    starts_with(cmd, "oem sound") || starts_with(cmd, "oem clearscreen") || starts_with(cmd, "oem memmap"))) {
			fb_reply("FAIL", "a kernel is running (oem stop ends it)");
		} else if (starts_with(cmd, "oem stop")) {
			if (busy) {
				((struct kernel_live *)(uintptr_t)running_live)->stop = 1;
			}
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "getvar:")) {
			const char *var = cmd + 7;
			if (str_eq(var, "product")) {
				fb_reply("OKAY", "xnuloader");
			} else if (str_eq(var, "board")) {
				fb_reply("OKAY", PLAT ? PLAT->name : "");
			} else if (str_eq(var, "version")) {
				fb_reply("OKAY", "0.5");
			} else if (str_eq(var, "max-download-size")) {
				fb_reply("OKAY", download_to_ramdisk ? "0xffffffff" : "0x03f00000");
			} else if (str_eq(var, "result")) {
				fb_reply("OKAY", last_result);
			} else if (str_eq(var, "screen") && SCREEN.base != 0) {
				char geom[40], *o = geom;
				uint64_t v[3] = { SCREEN.width, SCREEN.height, SCREEN.stride };
				for (int k = 0; k < 3; k++) {
					char digits[20];
					int nd = 0;
					uint64_t x = v[k];
					do {
						digits[nd++] = (char)('0' + x % 10);
						x /= 10;
					} while (x);
					if (k) {
						*o++ = ' ';
					}
					while (nd) {
						*o++ = digits[--nd];
					}
				}
				*o = 0;
				fb_reply("OKAY", geom);
			} else {
				fb_reply("OKAY", "");
			}
		} else if (starts_with(cmd, "oem read ") && !busy) {
			char name[40];
			unsigned k = 0;
			const char *c = cmd + 9;
			uint64_t off, len;
			efi_block_io *bio;

			while (*c != 0 && *c != ' ' && k + 1 < sizeof(name)) {
				name[k++] = *c++;
			}
			name[k] = 0;
			while (*c == ' ') {
				c++;
			}
			off = parse_number(c, 16);
			while (*c != 0 && *c != ' ') {
				c++;
			}
			while (*c == ' ') {
				c++;
			}
			len = parse_number(c, 16);
			bio = partition_named(name);

			if (bio == NULL || len == 0 || len > sizeof(out_buf) || off % bio->media->block_size ||
			    len % bio->media->block_size || off > (bio->media->last_block + 1) * bio->media->block_size ||
			    len > (bio->media->last_block + 1) * bio->media->block_size - off ||
			    EFI_ERROR(bio->read_blocks(bio, bio->media->media_id, off / bio->media->block_size, len, out_buf))) {
				fb_reply("FAIL", "no such partition, or out of it");
				return;
			}
			staged_data = out_buf;
			staged_len = len;
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem dsu") && !busy) {
			dsu_command(cmd);
		} else if (starts_with(cmd, "oem ramdisk crc") && !busy) {
			static uint32_t table[256];
			const uint8_t *base = (const uint8_t *)(win_base + RESIDENT_RD_OFFSET);

			if (table[1] == 0) {
				for (uint32_t i = 0; i < 256; i++) {
					uint32_t c = i;

					for (int k = 0; k < 8; k++) {
						c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
					}
					table[i] = c;
				}
			}
			log_len = 0;
			print("ramdisk crc: %d bytes at %x\n", resident_rd_size, win_base + RESIDENT_RD_OFFSET);
			for (uint64_t at = 0; at < resident_rd_size; at += RAMDISK_CRC_CHUNK) {
				uint64_t n = resident_rd_size - at < RAMDISK_CRC_CHUNK ? resident_rd_size - at : RAMDISK_CRC_CHUNK;
				uint32_t c = 0xffffffffu;

				for (uint64_t i = 0; i < n; i++) {
					c = table[(c ^ base[at + i]) & 0xff] ^ (c >> 8);
				}
				print("ramdisk crc %d: %x\n", at / RAMDISK_CRC_CHUNK, (uint64_t)~c);
			}
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem ramdisk patch ") && !busy) {
			uint64_t at = parse_number(cmd + 18, 16);

			if (resident_rd_size == 0 || at >= resident_rd_size) {
				fb_reply("FAIL", "no resident image there");
				return;
			}
			download_ramdisk_patch = at;
			download_to_ramdisk = 2;
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem ramdisk")) {
			struct payload_info pi;

			if (starts_with(cmd, "oem ramdisk none")) {
				resident_rd_size = 0;
				download_to_ramdisk = 0;
				download_ramdisk_append = 0;
				fb_reply("OKAY", "");
				return;
			}

			download_ramdisk_append = starts_with(cmd, "oem ramdisk append");
			if (!download_ramdisk_append) {
				parse_payload(&pi, 0);
				log_len = 0;
			}
			if ((!download_ramdisk_append && !choose_window(&pi)) || win_size <= RESIDENT_RD_OFFSET + RESIDENT_RD_RESERVE) {
				fb_reply("FAIL", "no memory window");
				return;
			}
			download_to_ramdisk = 1;
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "download:")) {
			uint64_t total = parse_number(cmd + 9, 16), got = 0, before, limit;
			uint8_t *dest = (uint8_t *)payload_at;
			int to_ramdisk = download_to_ramdisk, install_hfs = dsu_hfs_pending;
			dsu_hfs_pending = 0;
			const char *no_room = download_room(to_ramdisk, download_ramdisk_append, download_ramdisk_patch, resident_rd_size,
			    win_size, &before, &limit);

			download_to_ramdisk = 0;
			download_ramdisk_append = 0;
			if (no_room != NULL) {
				fb_reply("FAIL", no_room);
				return;
			}
			if (to_ramdisk) {
				dest = (uint8_t *)(win_base + RESIDENT_RD_OFFSET + before);
			}
			if (to_ramdisk == 1) {
				resident_rd_size = before;
			}
			if (total == 0 || total > limit) {
				fb_reply("FAIL", "bad size");
				return;
			}
			fb_reply_data(total);
			while (got < total) {
				uint64_t want = total - got > USB_CHUNK ? USB_CHUNK : total - got;
				int64_t r = usb_rx(usb_rx_buf, want);
				if (r <= 0) {
					break;
				}
				memcpy(dest + got, usb_rx_buf, (size_t)r);
				got += (uint64_t)r;
			}
			if (got == total && install_hfs) {
				if (to_ramdisk || !dsu_hfs_install(dest, total)) {
					fb_reply("FAIL", "HFS+ package refused or write failed (oem log)");
					return;
				}
				fb_reply("OKAY", "");
				return;
			}
			if (got == total && dsu_patch_data != NULL && !to_ramdisk) {
				efi_block_io *data = dsu_patch_data;

				dsu_patch_data = NULL;
				if (!dsu_write(data, dsu_patch_offset, dest, total)) {
					fb_reply("FAIL", "patch not written (oem log)");
					return;
				}
				if (resident_rd_size >= dsu_patch_offset + total) {
					memcpy((uint8_t *)(win_base + RESIDENT_RD_OFFSET + dsu_patch_offset), dest, total);
				}
				fb_reply("OKAY", "");
				return;
			}
			if (got == total) {
				if (to_ramdisk == 1) {
					resident_rd_size = before + total;
				}
				fb_reply("OKAY", "");
			} else {
				fb_reply("FAIL", "short download");
			}
		} else if (starts_with(cmd, "upload")) {
			uint64_t sent = 0;
			fb_reply_data(staged_len);
			while (sent < staged_len) {
				uint64_t chunk = staged_len - sent > USB_CHUNK ? USB_CHUNK : staged_len - sent;
				if (usb_tx((const uint8_t *)staged_data + sent, chunk) < 0) {
					break;
				}
				sent += chunk;
			}
			fb_reply("OKAY", "");
		} else if (str_eq(cmd, "oem pull") || starts_with(cmd, "oem pull ")) {
			pull_command(cmd, busy);
		} else if (starts_with(cmd, "oem net-")) {
			usbnet_command(cmd, busy);
		} else if (starts_with(cmd, "oem screenshot")) {
			if (SCREEN.base == 0) {
				fb_reply("FAIL", "no display");
				return;
			}
			staged_data = (const char *)(uintptr_t)SCREEN.base;
			staged_len = (uint64_t)SCREEN.stride * SCREEN.height;

			for (uint64_t at = SCREEN.base & ~63ULL; at < SCREEN.base + staged_len; at += 64) {
				__asm__ volatile ("dc civac, %0" : : "r" (at) : "memory");
			}
			__asm__ volatile ("dsb sy" : : : "memory");
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem recording")) {
			if (recording_data == NULL) {
				fb_reply("FAIL", "no recording");
				return;
			}
			staged_data = recording_data;
			staged_len = recording_len;
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem sound")) {
			if (sound_data == NULL) {
				fb_reply("FAIL", "no sound recording");
				return;
			}
			staged_data = sound_data;
			staged_len = sound_len;
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem clearscreen")) {
			if (SCREEN.base != 0) {
				memset((void *)(uintptr_t)SCREEN.base, 0, (size_t)SCREEN.stride * SCREEN.height);
			}
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem run") || starts_with(cmd, "oem selftest")) {
			int selftest = starts_with(cmd, "oem selftest");
			const char *arg = cmd + 7;
			while (*arg == ' ') {
				arg++;
			}
			int have_cp = selftest || (*arg >= '0' && *arg <= '9');
			uint64_t cp = selftest ? CHECKPOINT_SELFTEST : parse_number(arg, 10);

			set_result("running", cp, 0);
			fb_reply("OKAY", "");
			log_len = 0;
			kernel_part_len = 0;
			print("== XNULOADER run (usb) ==\n");
			if (!run_kernel(have_cp, cp)) {
				set_result("not-started", 0, 0);
				compose_logs(NULL, 0);
			}
		} else if (starts_with(cmd, "oem hang")) {
			fb_reply("OKAY", "watchdog test: not petting any more");
			for (;;) {
			}
		} else if (starts_with(cmd, "oem ufs") && !busy) {
			log_len = 0;
			ufs_survey();
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem memmap")) {
			print_memory_map();
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "oem log")) {
			if (busy) {
				compose_live_log(running_live, running_slide);
			} else {
				compose_logs(NULL, 0);
			}
			fb_reply("OKAY", "");
		} else if (starts_with(cmd, "reboot") || starts_with(cmd, "oem reboot")) {
			if (busy) {
				reboot_after_return = 1;
				((struct kernel_live *)(uintptr_t)running_live)->stop = 1;
				fb_reply("OKAY", "reboot queued until the kernel returns");
			} else {
				fb_reply("OKAY", "");
				BS->stall(200000);
				ST->rt->reset_system(0 , 0, 0, NULL);
			}
		} else {
			fb_reply("FAIL", "unknown command");
		}
	}
}

/*
 * A kernel is running on another core and this one watches it: see whether the host has said
 * something meanwhile, without waiting for it to. This is how a run can be asked to end, and
 * the screen and the log be had while it lasts.
 * Return true while USB Ethernet owns the bulk endpoints so the watcher polls without its usual pause.
 */
#define USB_ARM_GRACE_SECONDS   3
#define USB_REARM_SECONDS       30

static void
usb_drop_rx(void)
{
	if (usb_rx_queued) {
		usb_rx_queued = 0;
		usb_abort(USB_EP_OUT, 0);
	}
}

static void
usb_watch_cable(void)
{
	static int cable = -1;
	static uint64_t cable_in_at;
	uint32_t flags = charger_shared.flags;
	int present;

	if (!charger_enabled || !(flags & LOADER_BATTERY_VALID)) {
		return;
	}
	present = (flags & LOADER_BATTERY_CHARGER_PRESENT) != 0;
	if (cable >= 0 && present != cable) {
		usbnet_cancel();
		if (!present) {
			usb_drop_rx();
			usb_connected = 0;
			print("usb: cable out\n");
		} else if (usb_restart()) {
			cable_in_at = READ_SYSREG(CNTVCT_EL0);
			print("usb: cable in, re-armed\n");
		} else {
			print("usb: cable in, controller restart FAILED\n");
		}
	}
	cable = present;
	if (present && !usb_connected && cable_in_at != 0 && seconds_since(cable_in_at) >= USB_ARM_GRACE_SECONDS) {
		cable_in_at = 0;
		usb_connected = 1;
		print("usb: no connect event %d s after cable in; arming anyway\n", (uint64_t)USB_ARM_GRACE_SECONDS);
	}
}

static int
usb_poll_command(void)
{
	static uint64_t armed_at, retry_at;
	static uint32_t rearms;
	uint32_t msg = UsbDeviceEventNoEvent;
	uint64_t size = 0, n;
	usb_device_event_data data;
	char cmd[128];

	if (USB == NULL) {
		return 0;
	}
	usb_watch_cable();
	if (net_phase != NET_IDLE) {
		usbnet_poll_session();
		return net_phase != NET_IDLE;
	}
	if (usb_rx_queued && seconds_since(armed_at) >= USB_REARM_SECONDS) {
		usb_drop_rx();
		if (++rearms <= 4 || rearms % 64 == 0) {
			print("usb: command endpoint idle %d s, re-armed (%d)\n", (uint64_t)USB_REARM_SECONDS, (uint64_t)rearms);
		}
	}
	if (!usb_rx_queued && usb_connected && READ_SYSREG(CNTVCT_EL0) >= retry_at) {
		efi_status s = USB->send(USB_EP_OUT, 511, usb_rx_buf);

		if (!EFI_ERROR(s)) {
			usb_rx_queued = 1;
			armed_at = READ_SYSREG(CNTVCT_EL0);
		} else {
			static efi_status said;

			if (s != said) {
				said = s;
				print("usb: arming the command endpoint failed %x; aborting it\n", s);
			}
			usb_abort(USB_EP_OUT, 0);
			retry_at = READ_SYSREG(CNTVCT_EL0) + READ_SYSREG(CNTFRQ_EL0);
		}
	}
	USB->handle_event(&msg, &size, &data);
	if (msg == UsbDeviceEventDeviceStateChange) {
		usb_drop_rx();
		usb_connected = (data.device_state == UsbDeviceStateConnected);
		print("usb: %s (event)\n", usb_connected ? "connected" : "disconnected");
		return 0;
	}
	if (msg != UsbDeviceEventTransferNotification || data.transfer.endpoint_index != USB_EP_OUT ||
	    data.transfer.status == UsbDeviceTransferStatusActive) {
		return 0;
	}
	usb_rx_queued = 0;
	if (data.transfer.status != UsbDeviceTransferStatusCompleteOK || data.transfer.bytes_completed == 0) {
		return 0;
	}
	n = data.transfer.bytes_completed < sizeof(cmd) - 1 ? data.transfer.bytes_completed : sizeof(cmd) - 1;
	memcpy(cmd, usb_rx_buf, (size_t)n);
	cmd[n] = 0;
	fb_command(cmd);
	return net_phase != NET_IDLE;
}

static void
usb_command_loop(void)
{
	screen_quiet = 1;
	for (;;) {
		char cmd[128];
		int64_t n;

		if (!usb_connected) {
			usb_wait(0xff);
			continue;
		}
		n = usb_rx(usb_rx_buf, 511);
		if (n <= 0) {
			continue;
		}
		if (n > (int64_t)sizeof(cmd) - 1) {
			n = sizeof(cmd) - 1;
		}
		memcpy(cmd, usb_rx_buf, (size_t)n);
		cmd[n] = 0;
		fb_command(cmd);
	}
}
