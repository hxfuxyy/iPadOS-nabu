/* Part of the loader (included by loader.c, not compiled alone): struct platform: what the loader needs to know of a machine; includes the generated platforms.h. */
/* ------------------------------------------------------------------------ */
/* Platform description                                                     */

struct platform {
	const char *name;
	uint64_t io_base, io_size;
	uint64_t gic_dist, gic_redist;
	uint32_t timer_ppi;
	uint64_t gic_redist_size;
	uint64_t gic_redist_stride;
	uint64_t uart;
	uint64_t ufs;
	uint64_t usb;
	struct {
		uint64_t core, cnfg, observer, channels;
		uint32_t ee;
	} spmi;
	int psci_hvc;
	int log_other_cpu;
	int uefi_charger;
	int cores;
	int core_shift;
	uint32_t timeout_scale;
	uint32_t small_cores;
	uint64_t payload_area;
	uint32_t screen_width, screen_height;
	uint64_t fb_base;
	/*
	 * The one partition of the phone's storage a write may reach, named "darwin": the port's own. Its
	 * GPT entry as it was when the port was set up (the board file's storage { }); last_lba 0: the
	 * board names none, and nothing is ever written.
	 */
	struct {
		efi_guid type, unique;
		uint64_t first_lba, last_lba;
		uint64_t write_first;
	} own;
};

/*
 * The boards the loader knows: platform_NAME for each, and platforms[], the ones told apart by the
 * framebuffer base their UEFI reports.
 * Generated from the repository's devices/NAME/board.dts (loader { }) and soc.dtsi (platform { }) by
 * tools/boards.py gen.
 * The board's name goes to the kernel as /chosen/darwin-board, where the kernel finds its own row
 * (bsd/dev/board/board.c).
 */
#include "platforms.h"
