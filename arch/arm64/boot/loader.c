/*
 * XNU loader: a UEFI application that plays the role of iBoot for an
 * open-source arm64 XNU kernel on non-Apple hardware.
 *
 *   - finds the "XNUP" payload in RAM (placed there by the boot shim on the
 *     tablet) and the Mach-O kernel inside it
 *   - picks a block of free RAM to be XNU's [physBase, physBase + memSize)
 *   - copies the Mach-O segments there, builds an Apple-format device tree
 *     and a boot_args structure behind the kernel
 *   - exits boot services, turns the MMU off and jumps to the kernel entry
 */
#include "efi.h"
/* who Darwin shall think we are: from the iPhone's own device tree (mkidentity.py). LOADER_IDENTITY (build.sh) names
 * another such header, for a Darwin whose files are another iPhone's */
#ifdef LOADER_IDENTITY
#include LOADER_IDENTITY
#else
#include "identity.h"
#endif

/*
 * The loader is one compilation unit: the parts below are included here, in this order, and are not
 * compiled alone. Each is a topic; a part may use what the parts before it define. arch/arm64/boot/README.md
 * says what each is for.
 */
#include "src/conventions.h"
#include "src/xnu.h"
#include "src/base.c"
#include "src/console.c"
#include "src/ramlog.h"
#include "src/logstore.c"
#include "src/identity.c"
#include "src/devicetree.c"
#include "src/platform.h"
#include "src/return.c"
#include "src/othercore.c"
#include "src/charger.c"
#include "src/ufs_survey.c"       /* ufs=1: what the phone's storage holds, read only */
#include "src/ab_slot.h"
#include "src/ab_slot.c"
#include "src/block_page.h"
#include "src/ufs_block.c"        /* ufs=2: the kernel reads the phone's storage through the loader: the page's place, the controller, the firmware's tables */
#include "src/own_partition.c"
#include "src/partition_named.c"
#include "src/dsu_extents.c"
#include "src/dsu_place.c"
#include "src/dsu_legacy.c"
#include "src/dsu_active.c"
#include "src/dsu_write.c"
#include "src/dsu_hfs_format.c"
#include "src/ufs_service.c"      /* ufs=2, the service itself: the storage's units and partitions listed, the kernel's requests answered */
#include "src/charger_start.c"
#include "src/usb_worker.c"
#include "src/othercore_start.c"
#include "src/watchdog.c"
#include "src/exception.c"
#include "src/payload.c"
#include "src/esp_payload.c"
#include "src/nvram.c"
#include "src/unit.c"
#include "src/android_identity.c"
#include "src/window.c"
#include "src/pac.c"
#include "src/pull.c"             /* pull=1: resident USB export mailbox and buffer */
#include "src/usb.c"
#include "src/usbhost_handoff.c"
#include "src/mtp.c"              /* the MTP interface's bulk streams, served by XNU's MTP daemon */
#include "src/usbnet.c"           /* usbnet=1: resident Ethernet rings and USB commands */
#include "src/run.c"

#include "src/dsu.c"
#include "src/download.c"
#include "src/pull_command.c"
#include "src/log_command.c"
#include "src/commands.c"
#include "src/smb5.c"             /* the charger's currents while the system is off */
#include "src/panel_light.c"      /* the LCD's light while the system is off */
#include "src/offmode.c"
#include "src/bootmenu.c"          /* the menu when HakiOS starts */
#include "src/start.c"

efi_status EFIAPI
efi_main(efi_handle image, efi_system_table *st)
{
	static const efi_guid gop_guid = EFI_GOP_GUID;
	struct payload_info pi;
	int preloaded = (payload_at != PAYLOAD_BASE);
	charger_live_poll = !preloaded;

	ST = st;
	BS = st->bs;
	IMAGE = image;
	screen_quiet = 1;

	BS->set_watchdog_timer(0, 0, 0, NULL);
	print("== XNULOADER v3 ==\n");
	print("CurrentEL=%x MIDR=%x MMFR0=%x CNTFRQ=%d image=%x\n", READ_SYSREG(CurrentEL) >> 2, READ_SYSREG(MIDR_EL1),
	    READ_SYSREG(ID_AA64MMFR0_EL1), READ_SYSREG(CNTFRQ_EL0), (uint64_t)(uintptr_t)&__ImageBase);

	if (!preloaded) {
		struct ab_slot_result ab_res;
		enum ab_slot_status ab_st = ab_slot_restore_if_oneshot(BS, &ab_res);

		boot_ab_restored = ab_st == AB_SLOT_RESTORED;
		if (ab_st == AB_SLOT_RESTORED) {
			print("ab_slot: restored slot %s (deactivated %s, boot_lun=%d)\n",
			    ab_res.restored_slot == 0 ? "_a" : "_b",
			    ab_res.deactivated_slot == 0 ? "_a" : "_b",
			    (uint64_t)ab_res.boot_lun);
		} else if (ab_st < 0) {
			print("ab_slot: not restored: %d\n", (uint64_t)(int64_t)ab_st);
		}
	}

	PLAT = NULL;
	if (EFI_ERROR(BS->locate_protocol(&gop_guid, NULL, (void **)&GOP)) || GOP == NULL ||
	    GOP->mode == NULL || GOP->mode->info == NULL || GOP->mode->fb_base == 0) {
		screen_quiet = 0;
		print("Nabu display is unavailable\n");
		return EFI_ERROR_BIT | 3;
	}
	SCREEN.base = GOP->mode->fb_base;
	SCREEN.width = GOP->mode->info->width;
	SCREEN.height = GOP->mode->info->height;
	SCREEN.stride = GOP->mode->info->pixels_per_scanline * 4;
	for (unsigned i = 0; i < sizeof(platforms) / sizeof(platforms[0]); i++) {
		if (platforms[i]->fb_base == SCREEN.base) {
			PLAT = platforms[i];
			break;
		}
	}
	if (PLAT == NULL || !str_eq(PLAT->name, "nabu")) {
		screen_quiet = 0;
		print("Unsupported framebuffer at %x\n", SCREEN.base);
		return EFI_ERROR_BIT | 3;
	}
	int menu_requested = boot_menu_requested();
	screen_quiet = 0;
	print("display %d x %d at %x\n", (uint64_t)SCREEN.width, (uint64_t)SCREEN.height, SCREEN.base);
	print("platform %s\n", PLAT->name);
	if (str_eq(PLAT->name, "nabu")) {
		nabu_read_serial(preloaded);
	}

	if (preloaded) {
		print("payload preloaded at %x\n", payload_at);
	} else if (PLAT->payload_area != 0 && PLAT->payload_area != PAYLOAD_BASE) {
		uint64_t at = PLAT->payload_area;
		efi_status s = BS->allocate_pages(AllocateAddress, EfiLoaderData, PAYLOAD_MAX_SIZE >> 12, &at);

		if (EFI_ERROR(s)) {
			print("payload area %x claim failed: %x\n", at, s);
		} else {
			struct payload_header *ph = (struct payload_header *)PAYLOAD_BASE;
			uint64_t size = sizeof(*ph) + (uint64_t)ph->size;

			if (ph->magic != PAYLOAD_MAGIC || size > PAYLOAD_MAX_SIZE) {
				print("payload move refused: magic %x size %x\n", (uint64_t)ph->magic, size);
				s = BS->free_pages(at, PAYLOAD_MAX_SIZE >> 12);
				if (EFI_ERROR(s)) {
					print("payload area %x release failed: %x\n", at, s);
				}
			} else {
				memcpy((void *)at, ph, (size + 15) & ~15ULL);
				payload_at = at;
				print("payload moved to %x\n", payload_at);
			}
		}
	}

	install_exception_hook();
	wdt_arm();

	int have_payload = parse_payload(&pi, 0);
	if (!have_payload && !preloaded && esp_load_payload()) {
		have_payload = parse_payload(&pi, 0);
	}
	if (have_payload) {
		start_payload(&pi, menu_requested);
	}
	reboot();
	return 0;
}
