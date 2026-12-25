/* Part of the loader (included by loader.c, not compiled alone): the kernel loaded, given its device tree and boot arguments, and run. */
/* The UART's node, by which /defaults names it as the console's ("serial-device"): any number no other node has */
#define UART_PHANDLE    0x75617274u
/*
 * Random bytes: the firmware's generator where it has one, mixed in any case with the counter, read
 * anew for every eight bytes (its low bits differ from run to run by when the firmware got here).
 */
static void
entropy(uint8_t *out, unsigned length)
{
	static const efi_guid rng_guid = EFI_RNG_PROTOCOL_GUID;
	efi_rng *rng = NULL;
	uint64_t state = READ_SYSREG(CNTVCT_EL0);

	if (EFI_ERROR(BS->locate_protocol(&rng_guid, NULL, (void **)&rng)) || rng == NULL ||
	    EFI_ERROR(rng->get_rng(rng, NULL, length, out))) {
		memset(out, 0, length);
	}
	for (unsigned i = 0; i < length; i++) {
		if (i % 8 == 0) {
			state ^= READ_SYSREG(CNTVCT_EL0) << 17;
			state = unit_next(&state);
		}
		out[i] ^= (uint8_t)(state >> (8 * (i % 8)));
	}
}

/*
 * Load and run the kernel from the payload. Returns when the kernel comes
 * back (panic, checkpoint, early exception); the combined log is staged and
 * written to the log partition. Returns 0 if the kernel could not be started.
 */
static int
run_kernel(int have_checkpoint, uint64_t checkpoint)
{
	static uint8_t map_buf[65536];
	uint64_t map_size, map_key, desc_size;
	uint32_t desc_ver;
	struct payload_info pi;

	if (usbhost_kernel_owns) {
		return 0;
	}
	if (!parse_payload(&pi, 1) || pi.kernel == NULL) {
		print("no kernel in payload\n");
		return 0;
	}
	if (!have_checkpoint) {
		checkpoint = pi.checkpoint;
	}
	const uint8_t *kernel = pi.kernel;
	const struct mach_header_64 *mh = (const struct mach_header_64 *)kernel;
	if (mh->magic != MH_MAGIC_64) {
		print("kernel is not a 64-bit Mach-O\n");
		return 0;
	}

	uint64_t vm_lo = ~0ULL, vm_hi = 0, entry_va = 0;
	const struct load_command *lc = (const struct load_command *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const void *)((const uint8_t *)lc + lc->cmdsize)) {
		if (lc->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *sg = (const void *)lc;
			if (sg->vmsize == 0) {
				continue;
			}
			if (sg->vmaddr < vm_lo) {
				vm_lo = sg->vmaddr;
			}
			if (sg->vmaddr + sg->vmsize > vm_hi) {
				vm_hi = sg->vmaddr + sg->vmsize;
			}
		} else if (lc->cmd == LC_UNIXTHREAD) {
			entry_va = ((const uint64_t *)((const uint8_t *)lc + 16))[32];
		}
	}
	print("kernel va %x..%x entry %x\n", vm_lo, vm_hi, entry_va);
	if (vm_lo < KERNEL_VIRT_BASE + KERNEL_LINK_OFFSET || entry_va == 0) {
		print("unexpected kernel layout\n");
		return 0;
	}

	if (!pull_start(pull_boot_enabled(pi.cmdline))) print("pull: allocation failed; USB export disabled\n");
	if (!choose_window(&pi)) {
		return 0;
	}

	uint64_t phys_base = win_base;
	uint64_t slide = phys_base - KERNEL_VIRT_BASE;
	uint64_t kern_lo = vm_lo + slide, kern_hi = (vm_hi + slide + PAGE_SIZE_MAX - 1) & ~(PAGE_SIZE_MAX - 1);

	uint64_t rd_pa = kern_hi;
	uint64_t rd_size = (pi.ramdisk_size + PAGE_SIZE_MAX - 1) & ~(PAGE_SIZE_MAX - 1);
	int rd_resident = 0;

	uint64_t rd1_pa = 0, rd1_size = 0;

	if (pi.resident_rd != 0) {
		resident_rd_size = pi.resident_rd;
	}
	if (resident_rd_size != 0) {
		uint64_t res_pa = phys_base + RESIDENT_RD_OFFSET;
		uint64_t res_size = (resident_rd_size + PAGE_SIZE_MAX - 1) & ~(PAGE_SIZE_MAX - 1);

		if (kern_hi + rd_size > res_pa) {
			print("kernel and ramdisk overlap the resident image\n");
			return 0;
		}
		if (rd_size == 0) {
			rd_pa = res_pa;
			rd_size = res_size;
			rd_resident = 1;
		} else {
			rd1_pa = res_pa;
			rd1_size = res_size;
		}
	}

	uint64_t dt_pa = rd1_size != 0 ? rd1_pa + rd1_size : rd_pa + rd_size;
	uint64_t dt_max = 0x10000;
	uint64_t ba_pa = dt_pa + dt_max;
	uint64_t top = ba_pa + PAGE_SIZE_MAX;

	if (win_size <= TAIL_RESERVE + 0x4000000ULL || phys_base > ~0ULL - win_size ||
	    top < phys_base || top > RAMLOG_BASE - 0x4000000ULL) {
		print("not enough contiguous RAM\n");
		return 0;
	}

	lc = (const struct load_command *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const void *)((const uint8_t *)lc + lc->cmdsize)) {
		const struct segment_command_64 *sg = (const void *)lc;
		if (lc->cmd != LC_SEGMENT_64 || sg->vmsize == 0) {
			continue;
		}
		memset((void *)(sg->vmaddr + slide), 0, sg->vmsize);
		memcpy((void *)(sg->vmaddr + slide), kernel + sg->fileoff, sg->filesize);
	}
	print("kernel loaded at pa %x..%x\n", kern_lo, kern_hi);
	kernel_pac_setup(kernel, mh, slide);
	if (rd_resident) {
		print("resident ramdisk at pa %x size %x\n", rd_pa, rd_size);
	} else if (rd_size != 0) {
		memset((void *)rd_pa, 0, rd_size);
		memcpy((void *)rd_pa, pi.ramdisk, pi.ramdisk_size);
		print("ramdisk at pa %x size %x\n", rd_pa, rd_size);
	}
	if (rd1_size != 0) {
		print("resident image at pa %x size %x: it is the root (md0), the payload ramdisk is md1\n", rd1_pa, rd1_size);
	}

	/* "bootcpu=N" among the kernel's arguments: run it on core N (see run_on_other_cpu) */
	uint64_t this_mpidr = READ_SYSREG(MPIDR_EL1) & 0xFFFFFF, kernel_mpidr = this_mpidr;
	/* "cpus=N" or "cpumask=M" there too: the kernel may have more cores than the one it starts on */
	int more_cores = 0, battery_requested = 0, ufs_requested = 0;
	/* "torch=N" (not 0) there too: the phone's flashlight is the kernel's (bsd/dev/board/torch.c) */
	int torch_requested = 0;
	/* "cam=5" there too: the phone's wide camera is Darwin's (bsd/dev/board/camera.c) */
	int camera_requested = 0;
	int bluetooth_requested = 0;

	gamut_p3 = 0;

	block_data_requested = block_data_auto = block_hfs_requested = 0;
	block_data_identity[0] = 0;
	block_data_part = -1;
	block_write_requested = 0;
	block_write_part = -1;
	for (const char *c = pi.cmdline; *c; c++) {
		if (starts_with(c, "bootcpu=") && (c == pi.cmdline || c[-1] == ' ') && c[8] >= '0' && c[8] <= '7') {
			kernel_mpidr = (uint64_t)(c[8] - '0') << PLAT->core_shift;
		}
		more_cores |= (starts_with(c, "cpus=") || starts_with(c, "cpumask=")) && (c == pi.cmdline || c[-1] == ' ');
		battery_requested |= starts_with(c, "battery=1") && (c == pi.cmdline || c[-1] == ' ') &&
		    (c[9] == 0 || c[9] == ' ');
		torch_requested |= (starts_with(c, "torch=") && (c == pi.cmdline || c[-1] == ' ') && c[6] >= '1' && c[6] <= '9') ||
		    (starts_with(c, "camera=3") && (c == pi.cmdline || c[-1] == ' ') && (c[8] == 0 || c[8] == ' '));
		camera_requested |= starts_with(c, "cam=5") && (c == pi.cmdline || c[-1] == ' ') && (c[5] == 0 || c[5] == ' ');
		if ((c == pi.cmdline || c[-1] == ' ') && starts_with(c, "bluetooth=")) {
			bluetooth_requested = c[10] == '1' && (!c[11] || c[11] == ' ');
		}
		gamut_p3 |= starts_with(c, "gamut=p3") && (c == pi.cmdline || c[-1] == ' ');
		if (starts_with(c, "ufs=") && (c == pi.cmdline || c[-1] == ' ') && c[4] >= '1' && c[4] <= '2' &&
		    (c[5] == 0 || c[5] == ' ')) {
			ufs_requested = c[4] - '0';
		}
		block_probe_requested |= starts_with(c, "ufs_probe=1") && (c == pi.cmdline || c[-1] == ' ');
		if (c == pi.cmdline || c[-1] == ' ') {
			if (starts_with(c, "dsudata=")) {
				block_data_auto = starts_with(c, "dsudata=auto") && (!c[12] || c[12] == ' ');
				block_data_requested = block_data_auto ||
				    (c[8] == '1' && (!c[9] || c[9] == ' '));
			}
			if (starts_with(c, "hfs="))
				block_hfs_requested = c[4] == '1' && (!c[5] || c[5] == ' ');
		}
		if ((c == pi.cmdline || c[-1] == ' ') && starts_with(c, "dsudata_id=")) {
			unsigned n = 0;
			while (n < 65 && c[11 + n] && c[11 + n] != ' ')
				n++;
			if (n == 64) {
				memcpy(block_data_identity, c + 11, 64);
				block_data_identity[64] = 0;
			}
		}
		block_write_requested |= starts_with(c, "ufs_write=1") && (c == pi.cmdline || c[-1] == ' ') &&
		    (c[11] == 0 || c[11] == ' ');
		hc_requested |= starts_with(c, "ufs_native=") && (c == pi.cmdline || c[-1] == ' ') && c[11] >= '1' &&
		    c[11] <= '9';
	}
	if (ufs_requested >= 2 && kernel_mpidr == this_mpidr && checkpoint != CHECKPOINT_SELFTEST) {
		print("ufs: resident block service needs a separate kernel core\n");
		return 0;
	}
	uint64_t dma_base = low_dma, dma_size = LOW_DMA_SIZE;
	if (ufs_requested >= 2) {
		uint64_t at;

		if (low_dma != 0) {
			at = (low_dma + LOW_DMA_SIZE - BLOCK_BUFFER_SIZE) & ~(PAGE_SIZE_MAX - 1);
		} else if (block_dma_buffer != NULL) {
			at = (uint64_t)(uintptr_t)block_dma_buffer;
		} else {
			at = LOW32_LIMIT - 1;
			if (EFI_ERROR(BS->allocate_pages(AllocateMaxAddress, EfiLoaderData,
			    (BLOCK_BUFFER_SIZE + PAGE_SIZE_MAX - 4096) >> 12, &at))) {
				print("ufs: cannot reserve a block service buffer below 4 GiB\n");
				return 0;
			}
			at = (at + PAGE_SIZE_MAX - 1) & ~(PAGE_SIZE_MAX - 1);
		}
		block_dma_buffer = (uint8_t *)(uintptr_t)at;
		if (low_dma == 0) {
			dma_base = at;
			dma_size = BLOCK_BUFFER_SIZE;
		}
	}
	if (battery_requested) {
		charger_start();
	}
	if (ufs_requested >= 2) {
		hc_init();              /* (ufs_native=: UEFI's transfer list kept, before anything reads) */
	}
	if (ufs_requested == 1) {
		ufs_survey();           /* (ufs=1 only: with the block service its 30 KB would fill the log before the run) */
	}
	block_enabled = 0;
	if (ufs_requested >= 2) {
		block_start();
	}
	if (checkpoint == CHECKPOINT_SELFTEST) {
		kernel_mpidr = this_mpidr;
	}

	const struct kernel_live *kernel_live = NULL;
	uint64_t kernel_budget = 0;
	for (uint64_t *q = (uint64_t *)kern_lo; q < (uint64_t *)kern_hi; q++) {
		if (*q == KERNEL_LIVE_MAGIC) {
			kernel_live = (const struct kernel_live *)q;
			break;
		}
	}
	for (const char *c = pi.cmdline; *c; c++) {
		if (starts_with(c, "loader_return_after=")) {
			for (c += 20; *c >= '0' && *c <= '9'; c++) {
				kernel_budget = kernel_budget * 10 + (uint64_t)(*c - '0');
			}
			break;
		}
	}

	int want_usbnet = usbnet_boot_enabled(pi.cmdline);
	usbnet_prepare(want_usbnet && USB != NULL &&
	    kernel_mpidr != this_mpidr && kernel_live != NULL);
	usbhost_handoff_prepare(kernel_mpidr != this_mpidr && kernel_live != NULL);
	if (usbnet_enabled) {
		print("usbnet: shared rings at %x\n", (uint64_t)(uintptr_t)net_shared);
	} else if (want_usbnet) {
		print("usbnet: requires resident USB and bootcpu on another core\n");
	}
	if (usbhost_handoff != NULL) {
		print("usbhost: handoff page at %x (loader_usb=%d)\n",
		    (uint64_t)(uintptr_t)usbhost_handoff, (uint64_t)usbhost_handoff->loader_usb.value);
	}
	mtp_shared = NULL;
	if (USB != NULL && kernel_mpidr != this_mpidr && kernel_live != NULL) {
		mtp_prepare();
	}
	if (mtp_shared != NULL) {
		print("mtp: shared streams at %x\n", (uint64_t)(uintptr_t)mtp_shared);
	}

	for (uint64_t *q = (uint64_t *)kern_lo; q < (uint64_t *)kern_hi; q++) {
		if (*q == 0x545352444C554E58ULL ) {
			q[1] = kernel_mpidr != this_mpidr ? (uint64_t)(uintptr_t)&other_cpu_return_stub :
			    (uint64_t)(uintptr_t)&loader_return_stub;
			q[2] = checkpoint;
			q[3] = slide;
			print("return slot patched at %x, checkpoint %d\n", (uint64_t)(uintptr_t)q, checkpoint);
			break;
		}
	}

	struct boot_args *ba = (struct boot_args *)ba_pa;
	memset(ba, 0, PAGE_SIZE_MAX);
	ba->revision = 2;
	ba->version = 2;
	ba->virtBase = KERNEL_VIRT_BASE;
	ba->physBase = phys_base;
	ba->memSize = win_size - TAIL_RESERVE;
	ba->memSizeActual = win_size - TAIL_RESERVE;
	ba->topOfKernelData = top;

	if (SCREEN.base != 0) {
		int verbose = 0;
		for (const char *c = pi.cmdline; *c; c++) {
			verbose |= starts_with(c, "-v") && (c[2] == ' ' || c[2] == 0) && (c == pi.cmdline || c[-1] == ' ');
		}
		ba->video.v_baseAddr = SCREEN.base;
		ba->video.v_display = verbose ? 0 : 1;
		ba->video.v_rowBytes = SCREEN.stride;
		ba->video.v_width = SCREEN.width;
		ba->video.v_height = SCREEN.height;
		ba->video.v_depth = 32;
	}

	/*
	 * serial=3 sends the console to the UART. Where there is none it would
	 * only silence the screen; and a "serial=" in the payload's own
	 * arguments must win, which means ours must not come first.
	 */
	int own_serial = 0;
	for (const char *c = pi.cmdline; *c; c++) {
		own_serial |= starts_with(c, "serial=");
	}
	const char *base_cmdline = (PLAT->uart != 0 && !own_serial) ? "debug=0x8 serial=3 " : "debug=0x8 ";
	uint32_t n = 0;
	for (const char *c = base_cmdline; *c && n < BOOT_LINE_LENGTH - 1; c++) {
		ba->commandLine[n++] = *c;
	}
	if (dma_base != 0) {
		char text[48] = "lowdma=0x";
		int k = 9;
		for (int shift = 28; shift >= 0; shift -= 4) {
			text[k++] = "0123456789abcdef"[(dma_base >> shift) & 0xF];
		}

		for (const char *m = " lowdma_mb="; *m; m++) {
			text[k++] = *m;
		}
		if ((dma_size >> 20) >= 100) {
			text[k++] = (char)('0' + (dma_size >> 20) / 100);
		}
		text[k++] = (char)('0' + (dma_size >> 20) / 10 % 10);
		text[k++] = (char)('0' + (dma_size >> 20) % 10);
		text[k++] = ' ';
		text[k] = 0;
		for (const char *c = text; *c && n < BOOT_LINE_LENGTH - 1; c++) {
			ba->commandLine[n++] = *c;
		}
	}
	/* one processor unless the payload asks for more (of two "cpus=" the kernel takes the first) */
	if (!more_cores) {
		for (const char *c = "cpus=1 "; *c && n < BOOT_LINE_LENGTH - 1; c++) {
			ba->commandLine[n++] = *c;
		}
	}

	int own_root = 0;
	for (const char *c = pi.cmdline; *c; c++) {
		own_root |= starts_with(c, "rd=") && (c == pi.cmdline || c[-1] == ' ');
	}
	if (rd_size != 0 && !own_root) {
		for (const char *c = "rd=md0 "; *c && n < BOOT_LINE_LENGTH - 1; c++) {
			ba->commandLine[n++] = *c;
		}
	}
	if (wdt_armed) {
		for (const char *c = "hv_wdt_pet=1 "; *c && n < BOOT_LINE_LENGTH - 1; c++) {
			ba->commandLine[n++] = *c;
		}
	}
	if (block_enabled) {
		static const char prefix[] = "ufs_shared_pa=0x";
		static const char hex[] = "0123456789abcdef";
		uint64_t address = (uint64_t)(uintptr_t)&block_shared;

		for (const char *c = prefix; *c && n < BOOT_LINE_LENGTH - 1; c++) {
			ba->commandLine[n++] = *c;
		}
		for (int shift = 60; shift >= 0 && n < BOOT_LINE_LENGTH - 1; shift -= 4) {
			ba->commandLine[n++] = hex[(address >> shift) & 0xf];
		}
		if (n < BOOT_LINE_LENGTH - 1) ba->commandLine[n++] = ' ';
		if (block_shared.storage_backend && n + sizeof("dsudata=1 ") <= BOOT_LINE_LENGTH) {
			memcpy(ba->commandLine + n, "dsudata=1 ", sizeof("dsudata=1 ") - 1);
			n += sizeof("dsudata=1 ") - 1;
		}
	}
	if (pull_enabled) {
		static const char prefix[] = "pull_shared_pa=0x";
		static const char hex[] = "0123456789abcdef";
		uint64_t address = (uint64_t)(uintptr_t)pull_shared;
		for (const char *c = prefix; *c && n < BOOT_LINE_LENGTH - 1; c++) ba->commandLine[n++] = *c;
		for (int shift = 60; shift >= 0 && n < BOOT_LINE_LENGTH - 1; shift -= 4)
			ba->commandLine[n++] = hex[(address >> shift) & 15];
		if (n < BOOT_LINE_LENGTH - 1) ba->commandLine[n++] = ' ';
	}
	if (battery_requested) {
		static const char prefix[] = "battery_shared_pa=0x";
		static const char hex[] = "0123456789abcdef";
		uint64_t address = (uint64_t)(uintptr_t)&charger_shared;

		for (const char *c = prefix; *c && n < BOOT_LINE_LENGTH - 1; c++) {
			ba->commandLine[n++] = *c;
		}
		for (int shift = 60; shift >= 0 && n < BOOT_LINE_LENGTH - 1; shift -= 4) {
			ba->commandLine[n++] = hex[(address >> shift) & 0xf];
		}
		if (n < BOOT_LINE_LENGTH - 1) ba->commandLine[n++] = ' ';
	}
	/*
	 * The payload's arguments, token by token, leaving out what only this loader reads (dsudata_id=, a
	 * 75-byte capability; loader_return_after=) and exact repeats: XNU's line is BOOT_LINE_LENGTH (608)
	 * bytes, and a full feature set overflowed it, cutting the last arguments off.
	 */
	for (const char *c = pi.cmdline; *c && n < BOOT_LINE_LENGTH - 1;) {
		while (*c == ' ') c++;
		const char *e = c;
		while (*e && *e != ' ') e++;
		uint32_t len = (uint32_t)(e - c);
		const char *arg = c;
		int skip = len == 0 || starts_with(c, "dsudata_id=") || starts_with(c, "loader_return_after=");
		if (starts_with(c, "dsudata=")) {
			skip |= block_enabled && block_shared.storage_backend;
			arg = block_data_requested ? "dsudata=1" : "dsudata=0";
			len = 9;
		}
		for (uint32_t i = 0; !skip && i + len <= n; i++) {
			if ((i == 0 || ba->commandLine[i - 1] == ' ') &&
			    (i + len == n || ba->commandLine[i + len] == ' ') &&
			    memcmp(ba->commandLine + i, arg, len) == 0) {
				skip = 1;
			}
		}
		if (!skip && n + len + 1 < BOOT_LINE_LENGTH) {
			if (n && ba->commandLine[n - 1] != ' ') ba->commandLine[n++] = ' ';
			memcpy(ba->commandLine + n, arg, len);
			n += len;
		}
		c = e;
	}

	const struct platform *plat = PLAT;
	struct dt_writer w = { .base = (uint8_t *)dt_pa, .cur = (uint8_t *)dt_pa, .depth = 0 };
	uint64_t cntfrq = READ_SYSREG(CNTFRQ_EL0);
	uint64_t ranges[3] = { 0, plat->io_base, plat->io_size };
	uint64_t reg2[2];

	uint8_t seed[256];
	struct unit_identity unit;
	uint64_t unit_seed = 0;
	int unit_given = unit_seed_from_args(pi.cmdline, &unit_seed);

	entropy(seed, sizeof(seed));
	if (!unit_given) {
		entropy((uint8_t *)&unit_seed, sizeof(unit_seed));
	}
	/* An Apple Account is tied to this identity: the tablet's own, the same with every image and after every update. */
	if (str_eq(plat->name, "nabu") && nabu_unit_seed_valid) {
		unit_seed = nabu_unit_seed;
		unit_given = 1;
	}
	unit_from_seed(unit_seed, &unit);
	int nabu_bluetooth = bluetooth_requested && str_eq(plat->name, "nabu");
	if (nabu_bluetooth && nabu_bt_seed_valid) {
		uint64_t bt_seed = nabu_bt_seed;
		unit_address(&bt_seed, unit.bluetooth_address);
	}
	print("identity: serial number %s, ECID %x%s\n", unit.serial, unit.ecid,
	    unit_given ? "" : " (a random one: another device at every boot; identity= keeps one, tools/identity.py)");

	dt_begin(&w, "device-tree");

	dt_identity(&w, id_root.props, id_root.count, id_root.data);
	dt_prop_str(&w, "platform-name", id_platform);

	int is_t8030 = str_eq(id_platform, "t8030");
	dt_prop_padded(&w, "serial-number", unit.serial, 32);
	dt_prop_padded(&w, "mlb-serial-number", unit.mlb, 32);
	dt_prop_padded(&w, "model-number", is_t8030 ? "MK2K3" : "MQAC2", 32);
	dt_prop_padded(&w, "region-info", "LL/A", 32);
	dt_prop_padded(&w, "regulatory-model-number", is_t8030 ? "A2602" : "A1865", 32);
	dt_prop_u32(&w, "#address-cells", 2);
	dt_prop_u32(&w, "#size-cells", 2);

	if (ramlog_active_pa || ramlog_probe_pa != RAMLOG_BASE) {
		lastlog_load_range(win_base, win_size);
	}
	dt_begin(&w, "chosen");
	if (usbnet_enabled) dt_prop_u64(&w, "usbnet-shared-pa", (uint64_t)(uintptr_t)net_shared);
	if (usbhost_handoff != NULL) dt_prop_u64(&w, "usbhost-handoff-pa", (uint64_t)(uintptr_t)usbhost_handoff);
	if (mtp_shared != NULL) dt_prop_u64(&w, "mtp-shared-pa", (uint64_t)(uintptr_t)mtp_shared);
	if (lastlog_len != 0) {
		dt_prop_u64(&w, "lastlog-pa", (uint64_t)(uintptr_t)lastlog_buf);
		dt_prop_u64(&w, "lastlog-size", lastlog_len);
	}
	if (lastpanic_len != 0) {
		dt_prop_u64(&w, "lastpanic-pa", (uint64_t)(uintptr_t)lastpanic_buf);
		dt_prop_u64(&w, "lastpanic-size", lastpanic_len);
	}
	dt_prop_u64(&w, "ramlog-pa", RAMLOG_BASE);
	dt_prop_u64(&w, "ramlog-size", HK_RAMLOG_SIZE);
	dt_prop(&w, "random-seed", seed, sizeof(seed));
	dt_prop_u64(&w, "dram-base", phys_base);
	dt_prop_u64(&w, "dram-size", win_size);
	if (str_eq(plat->name, "nabu") && !pi.forced_base) {
		claim_extra_ram();
	}
	if (str_eq(plat->name, "nabu") && !pi.forced_base && extra_ram_count != 0) {
		dt_prop(&w, HK_NABU_RAM_PROPERTY, extra_ram, extra_ram_count * sizeof(extra_ram[0]));
	}
	if (str_eq(plat->name, "nabu")) {
		uint64_t extra = pi.forced_base ? 0 : extra_ram_size();
		print("ram: XNU handoff %x bytes (%x additional)\n", ba->memSize + extra, extra);
	}
	dt_prop_u32(&w, "debug-enabled", 1);

	dt_prop_u32(&w, "display-scale", id_screen_scale);
	{
		uint32_t size[2] = { id_screen_width, id_screen_height };

		if (plat->screen_width != 0 && plat->screen_height != 0) {
			size[0] = plat->screen_width;
			size[1] = plat->screen_height;
		}
		dt_prop(&w, "display-size", size, sizeof(size));
	}
	dt_prop_u32(&w, "display-rotation", 0);

	dt_prop_str(&w, "psci-method", plat->psci_hvc ? "hvc" : "smc");

	dt_prop_str(&w, "darwin-board", plat->name);
	if (str_eq(plat->name, "nabu")) {
		print("identity: About serial source: %s\n", nabu_serial_source ? nabu_serial_source : "unavailable");
		if (nabu_serial_source) {
			dt_prop_str(&w, "hakios,about-serial", nabu_serial);
		}
	}

	if (g_probe_keys_pa != 0) {
		dt_prop_u64(&w, "hakios,secondary-entry", (uint64_t)(uintptr_t)&secondary_cpu_entry);
	}

	uint64_t epoch = firmware_epoch();
	if (epoch != 0) {
		dt_prop_u64(&w, "boot-epoch", epoch);
	}
	/*
	 * More of what iBoot reports. MobileGestalt builds the UDID from the serial number, chip ID and
	 * the two addresses; with one missing it asks its helper for factory data, is refused and waits
	 * forever (and lsd with it). Values come from unit.c: the seed of identity=, or a random one.
	 */
	static const uint8_t no_behavior[16];
	dt_prop_u64(&w, "unique-chip-id", unit.ecid);
	dt_prop_u32(&w, "chip-id", is_t8030 ? 0x8030 : 0x8015);
	dt_prop_u32(&w, "board-id", is_t8030 ? 0x02 : 0x06);
	dt_prop(&w, "mac-address-wifi0", unit.wifi_address, sizeof(unit.wifi_address));
	dt_prop(&w, "mac-address-bluetooth0", unit.bluetooth_address, sizeof(unit.bluetooth_address));
	dt_prop(&w, "boot-manifest-hash", unit.manifest_hash, sizeof(unit.manifest_hash));
	dt_prop_str(&w, "crypto-hash-method", "sha2-384");
	dt_prop(&w, "software-behavior", no_behavior, sizeof(no_behavior));
	dt_prop_str(&w, "firmware-version", "iBoot-8422.100.650");
	dt_prop_u32(&w, "certificate-production-status", 1);
	dt_prop_u32(&w, "certificate-security-mode", 1);
	dt_prop_u32(&w, "effective-production-status-ap", 1);
	dt_prop_u32(&w, "effective-security-mode-ap", 1);
	dt_prop_u32(&w, "secure-boot", 1);
	dt_prop_u32(&w, "production-cert", 1);
	dt_prop_u32(&w, "development-cert", 0);
	dt_prop_u32(&w, "embedded-panic-log-size", PANIC_LOG_SIZE);

	static uint8_t nvram_image[NVRAM_BANK_SIZE];
	build_nvram_image(nvram_image);
	dt_prop_u32(&w, "nvram-bank-size", NVRAM_BANK_SIZE);
	dt_prop_u32(&w, "nvram-bank-count", 1);
	dt_prop_u32(&w, "nvram-current-bank", 0);
	dt_prop(&w, "nvram-proxy-data", nvram_image, sizeof(nvram_image));
	dt_begin(&w, "memory-map");

	if (rd_size != 0 || rd1_size != 0) {
		uint64_t first[2] = { rd1_size != 0 ? rd1_pa : rd_pa, rd1_size != 0 ? rd1_size : rd_size };
		dt_prop(&w, "RAMDisk", first, sizeof(first));
	}
	if (rd_size != 0 && rd1_size != 0) {
		uint64_t second[2] = { rd_pa, rd_size };
		dt_prop(&w, "RAMDisk1", second, sizeof(second));
	}
	dt_end(&w);
	dt_begin(&w, "manifest-properties");
	dt_end(&w);
	if (more_cores && plat->timeout_scale != 0) {
		dt_begin(&w, "machine-timeouts");
		dt_prop_u32(&w, "global-scale", plat->timeout_scale);
		dt_end(&w);
	}
	dt_end(&w);

	dt_begin(&w, "defaults");
	dt_prop_u32(&w, "kern.vm_compressor", 2);
	if (plat->uart != 0) {
		dt_prop_u32(&w, "serial-device", UART_PHANDLE);
	}
	dt_end(&w);

	dt_begin(&w, "product");
	dt_identity(&w, id_product.props, id_product.count, id_product.data);
	if (id_acoustic != 0xffffffffu) {
		dt_begin(&w, "audio");
		dt_prop_u32(&w, "acoustic-id", id_acoustic);
		dt_end(&w);
		print("identity: /product/audio acoustic-id %d\n", (uint64_t)id_acoustic);
	}

	if (!str_eq(id_haptics.props[0].name, "hakios-placeholder")) {
		dt_begin(&w, "haptics");
		dt_identity(&w, id_haptics.props, id_haptics.count, id_haptics.data);
		dt_end(&w);
	}
	/*
	 * and of its camera what is here: with torch=N the flash (MobileGestalt's camera-flash; without
	 * it Control Center has no flashlight); with cam=5 the node itself, for a camera there is (with it
	 * MobileGestalt's video-camera). The rest of the iPhone's camera is not here, nor said to be.
	 */
	if (torch_requested || camera_requested) {
		dt_begin(&w, "camera");
		if (torch_requested) {
			dt_prop_u32(&w, "flash", 1);
		}
		dt_end(&w);
	}
	dt_end(&w);

	dt_begin(&w, "buttons");
	dt_prop_u32(&w, "home-button-type", 2);
	dt_prop_u32(&w, "opposed-power-vol-buttons", 1);
	dt_end(&w);

	dt_begin(&w, "options");
	dt_end(&w);

	uint64_t pram_reg[2] = { PANIC_LOG_BASE, PANIC_LOG_SIZE };
	memset((void *)PANIC_LOG_BASE, 0, PANIC_LOG_SIZE);
	flush_dcache(PANIC_LOG_BASE, PANIC_LOG_BASE + PANIC_LOG_SIZE);
	dt_begin(&w, "pram");
	dt_prop(&w, "reg", pram_reg, sizeof(pram_reg));
	dt_end(&w);

	/*
	 * The processors, boot core first. With "cpus=N" the kernel starts the next N-1 of this list
	 * itself (PSCI CPU_ON); "cpumask=M" picks by position, bit 0 being the first. Order matters: after
	 * the boot core come the nearest numbers (on the phone the kernel boots on core 7: then 6, 5, 4,
	 * then 3, 2, 1). Only cores that are off are listed, not the loader's watching core or any the
	 * firmware runs.
	 */
	usb_worker_mpidr = UINT64_MAX;
	if (USB != NULL && kernel_mpidr != this_mpidr && kernel_live != NULL) {
		for (int core = 0; core < plat->cores; core++) {
			uint64_t candidate = (uint64_t)core << plat->core_shift;
			if (candidate != this_mpidr && candidate != kernel_mpidr &&
			    psci_call(PSCI_AFFINITY_INFO, candidate, 0, 0) == 1) {
				usb_worker_mpidr = candidate;
				break;
			}
		}
		if (usb_worker_mpidr == UINT64_MAX) {
			print("usb: no isolated gadget core available\n");
			return 0;
		}
	}
	uint64_t cpu_mpidr[8] = { kernel_mpidr };
	int cpu_count = 1, boot_core = (int)(kernel_mpidr >> plat->core_shift);

	if (more_cores) {
		for (int distance = 1; distance < plat->cores; distance++) {
			for (int side = 0; side < 2; side++) {
				int core = side == 0 ? boot_core + distance : boot_core - distance;
				uint64_t mpidr = (uint64_t)core << plat->core_shift;
				int64_t state;

				if (core < 0 || core >= plat->cores || mpidr == this_mpidr || mpidr == usb_worker_mpidr) {
					continue;
				}
				state = psci_call(PSCI_AFFINITY_INFO, mpidr, 0, 0);
				if (state == 1 || state == PSCI_NOT_SUPPORTED) {
					cpu_mpidr[cpu_count++] = mpidr;
				} else if (state >= 0) {
					print("core %x is not off (the firmware says %d): not the kernel's to take\n", mpidr, (uint64_t)state);
				}
			}
		}
		print("cores for the kernel, in the order it takes them:");
		for (int i = 0; i < cpu_count; i++) {
			print(" %x", cpu_mpidr[i]);
		}
		print("\n");
	}

	dt_begin(&w, "cpus");
	for (int i = 0; i < cpu_count; i++) {
		char name[5] = { 'c', 'p', 'u', (char)('0' + i), 0 };

		dt_begin(&w, name);
		dt_prop_str(&w, "device_type", "cpu");
		dt_prop_str(&w, "state", i == 0 ? "running" : "waiting");
		dt_prop_u32(&w, "reg", (uint32_t)cpu_mpidr[i]);
		dt_prop_u32(&w, "cpu-id", (uint32_t)i);
		dt_prop_u64(&w, "timebase-frequency", cntfrq);
		dt_prop_u64(&w, "fixed-frequency", cntfrq);
		dt_prop_u64(&w, "clock-frequency", 1800000000ULL);
		dt_prop_u64(&w, "bus-frequency", 100000000ULL);
		dt_prop_u64(&w, "memory-frequency", 100000000ULL);
		dt_prop_u64(&w, "peripheral-frequency", 24000000ULL);
		if (plat->small_cores & (1u << ((cpu_mpidr[i] >> plat->core_shift) & 31))) {
			dt_prop_u32(&w, "small-core", 1);
		}
		dt_end(&w);
	}
	dt_end(&w);

	dt_begin(&w, "arm-io");
	dt_prop_str(&w, "device_type", plat->name);
	dt_prop(&w, "ranges", ranges, sizeof(ranges));
	dt_prop_u32(&w, "#address-cells", 2);
	dt_prop_u32(&w, "#size-cells", 2);
	if (nabu_bluetooth) {
		dt_begin(&w, "bluetooth");
		dt_prop(&w, "local-mac-address", unit.bluetooth_address, sizeof(unit.bluetooth_address));
		dt_prop_u32(&w, "transport-encoding", 3);
		dt_prop_u32(&w, "transport-speed", 115200);
		dt_end(&w);
	}
	/*
	 * With cam=5, where MobileGestalt looks for the cameras (IODeviceTree:/arm-io/isp, its still-camera and
	 * rear-facing-camera, by which SpringBoard shows Camera.app): the iPhone's ISP node, of its
	 * properties only the camera at the back. Neither a compatible nor a device_type: no driver matches it.
	 */
	if (camera_requested) {
		dt_begin(&w, "isp");
		dt_prop_u32(&w, "camera-rear", 1);
		dt_end(&w);
	}
	dt_begin(&w, "gic");
	dt_prop_str(&w, "device_type", "interrupt-controller");
	dt_prop_str(&w, "compatible", "arm,gic-v3");
	uint64_t gic_reg[4] = { plat->gic_dist - plat->io_base, 0x10000, plat->gic_redist - plat->io_base,
	    plat->gic_redist_size ? plat->gic_redist_size : 0x100000 };
	dt_prop(&w, "reg", gic_reg, sizeof(gic_reg));
	if (plat->timer_ppi != 0) {
		dt_prop_u32(&w, "virtual-timer-intid", plat->timer_ppi);
	}
	if (plat->gic_redist_stride != 0) {
		dt_prop_u64(&w, "redistributor-stride", plat->gic_redist_stride);
	}
	dt_end(&w);
	if (plat->uart != 0) {
		dt_begin(&w, "uart0");
		dt_prop_str(&w, "device_type", "uart");
		dt_prop_str(&w, "compatible", "arm,pl011");
		dt_prop_u32(&w, "AAPL,phandle", UART_PHANDLE);
		reg2[0] = plat->uart - plat->io_base;
		reg2[1] = 0x1000;
		dt_prop(&w, "reg", reg2, sizeof(reg2));
		dt_prop_u32(&w, "boot-console", 1);
		dt_end(&w);
	}
	dt_end(&w);

	dt_end(&w);

	uint32_t dt_len = (uint32_t)(w.cur - w.base);
	ba->deviceTreeP = dt_pa - slide;
	ba->deviceTreeLength = dt_len;
	print("device tree %x len %x, boot_args %x, top %x\n", dt_pa, (uint64_t)dt_len, ba_pa, top);
	print("cmdline: %s\n", ba->commandLine);
	if (kernel_mpidr != this_mpidr) {
		print("the kernel will run on core %x (this is core %x)\n", kernel_mpidr, this_mpidr);
	}
	print("jumping to %x\n", entry_va + slide);
	flush_log();
	ramlog_prepare_boot(RAMLOG_BASE, epoch);
	if (usb_worker_mpidr != UINT64_MAX) (void)log_partition();

	wdt_set_ms(60000);

	if (loader_save_ctx() == 0) {
		map_size = sizeof(map_buf);
		if (!EFI_ERROR(BS->get_memory_map(&map_size, map_buf, &map_key, &desc_size, &desc_ver))) {
			for (uint64_t off = 0; off < map_size; off += desc_size) {
				efi_memory_descriptor *d = (efi_memory_descriptor *)(map_buf + off);

				if ((d->type >= 1 && d->type <= 6) || d->type == 9 || d->type == 10) {
					clean_outside_window(d->phys_start, d->phys_start + (d->pages << 12));
				}
			}
		}
		uint64_t sp_now = (uint64_t)(uintptr_t)__builtin_frame_address(0);
		clean_dcache(sp_now - 0x2000, sp_now + 0x2000);
		flush_dcache(phys_base, top);
		if (checkpoint == CHECKPOINT_SELFTEST) {
			jump_to_kernel((uint64_t)(uintptr_t)&loader_return_stub, 0);
		}
		if (kernel_mpidr != this_mpidr) {
			int64_t status = run_on_other_cpu(kernel_mpidr, entry_va + slide, ba_pa, kernel_live, slide, kernel_budget, !pi.usb_mode);

			wdt_set_ms(WDT_BITE_MS);
			if (status != 0) {
				hc_take_back("the kernel did not start");
				print("core %x did not start: PSCI error %d\n", kernel_mpidr, (uint64_t)-status);
				set_result("no-such-core", (uint64_t)-status, 0);
				write_logs(NULL, 0);
				return 1;
			}
		} else {
			jump_to_kernel(entry_va + slide, ba_pa);
		}
	}

	wdt_set_ms(WDT_BITE_MS);
	hc_take_back("the kernel came back");
	if (hc_known) {
		flush_dcache((uint64_t)(uintptr_t)&block_shared.kernel_native,
		    (uint64_t)(uintptr_t)&block_shared.kernel_native + sizeof(block_shared.kernel_native));
		print("ufs: the kernel put its own list in %d times and took it out %d times\n",
		    (uint64_t)block_shared.kernel_native.switched_in, (uint64_t)block_shared.kernel_native.switched_out);
	}
	if (block_write_requested) {
		print("ufs: %d writes into darwin, %d bytes, read back the same; %d refused\n", block_writes,
		    block_write_bytes, block_writes_refused);
	}

	int secondary_running = 0;
	for (int i = 1; i < cpu_count; i++) {
		int64_t state = psci_call(PSCI_AFFINITY_INFO, cpu_mpidr[i], 0, 0);

		if (state != 1 && state != PSCI_NOT_SUPPORTED) {
			secondary_running = 1;
			print("THE KERNEL LEFT CORE %x RUNNING (the firmware says %d): restart before running another\n", cpu_mpidr[i],
			    (uint64_t)state);
		}
	}
	recording_data = NULL;
	recording_len = 0;
	if (kernel_live != NULL && kernel_live->recording != 0 && checkpoint != CHECKPOINT_SELFTEST) {
		const uint64_t *recording = (const uint64_t *)(kernel_live->recording + slide);

		if (recording[0] != 0 && recording[1] > 24 && recording[1] <= (1ULL << 30)) {
			recording_data = (const char *)recording[0];
			recording_len = recording[1];
			print("the kernel left a screen recording: %d bytes at %x\n", recording_len, recording[0]);
		}
	}
	sound_data = NULL;
	sound_len = 0;
	if (kernel_live != NULL && kernel_live->magic2 == KERNEL_LIVE_MAGIC2 && kernel_live->sound != 0 &&
	    checkpoint != CHECKPOINT_SELFTEST) {
		const uint64_t *sound = (const uint64_t *)(kernel_live->sound + slide);

		if (sound[0] != 0 && sound[1] > 24 && sound[1] <= (1ULL << 30)) {
			sound_data = (const char *)sound[0];
			sound_len = sound[1];
			print("the kernel left a sound recording: %d bytes at %x\n", sound_len, sound[0]);
		}
	}
	const char *klog = (const char *)loader_ctx[CTX_LOG_PA];
	uint64_t klog_len = loader_ctx[CTX_LOG_LEN];
	uint64_t reason = loader_ctx[CTX_REASON];
	uint64_t log_pa = (uint64_t)(uintptr_t)klog;
	if (log_pa < kern_lo || log_pa >= kern_hi || klog_len > kern_hi - log_pa || klog_len > sizeof(out_buf)) {
		klog = NULL;
		klog_len = 0;
	}
	if (checkpoint == CHECKPOINT_SELFTEST) {
		print("return-path self test passed\n");
		set_result("selftest-ok", 0, 0);
		klog = NULL;
		klog_len = 0;
	} else {
		print("kernel returned: log at %x, %d bytes\n", (uint64_t)(uintptr_t)klog, klog_len);
		if (reason == 2) {
			print("STOPPED AT CHECKPOINT %d\n", loader_ctx[CTX_ESR]);
			set_result("checkpoint", loader_ctx[CTX_ESR], 0);
		} else if (reason == 1) {
			print("EARLY KERNEL EXCEPTION: esr=%x elr=%x far=%x lr=%x sp=%x\n", loader_ctx[CTX_ESR], loader_ctx[CTX_ELR],
			    loader_ctx[CTX_FAR], loader_ctx[CTX_LR], loader_ctx[CTX_KSP]);
			print("  (pa-va slide %x: subtract it from physical addresses to symbolicate)\n", slide);
			set_result("early-exception", 0, loader_ctx[CTX_ELR]);
			klog_len = klog_len > HK_LIVE_LOG_SIZE ? 0 : klog_len;
		} else {
			if (loader_ctx[CTX_ESR] == 1 || loader_ctx[CTX_ESR] == 2) {
				print("the kernel ended with a Darwin %s\n", loader_ctx[CTX_ESR] == 2 ? "restart" : "shutdown");
			}
			set_result("returned", klog_len, 0);
		}
	}
	ramlog_finish_from_loader(klog, klog_len, reason == 1);
	write_logs(klog, klog_len);
	int reboot_requested = __atomic_load_n(&reboot_after_return, __ATOMIC_ACQUIRE);
	if (reason == 0 && (reboot_requested || loader_ctx[CTX_ESR] == 1 || loader_ctx[CTX_ESR] == 2)) {
		uint64_t end = loader_ctx[CTX_ESR];
		int shutdown = !reboot_requested && end == 1;
		reboot_after_return = 0;
		ST->rt->reset_system(shutdown ? 2 : 0, 0, 0, NULL);
	}
	if (usbhost_handoff != NULL) {
		uintptr_t req = (uintptr_t)&usbhost_handoff->kernel_req;
		flush_dcache(req, req + sizeof(usbhost_handoff->kernel_req));
		if (!secondary_running && usbhost_handoff->kernel_req.value == HK_USB0_OWNER_LOADER) {
			usbhost_handoff_reclaim();
		}
	}
	return 1;
}
