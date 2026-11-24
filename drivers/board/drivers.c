/*
 * Where the kernel's drivers are started: one list, in the order they start.
 *
 * bsd_init() calls hakios_drivers_init() once, when /dev is there.
 */
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/board/audio.h>
#include <sys/board/input.h>

#include "board.h"
#include "log.h"

extern void hakios_usbnet_init(void);
extern void hakios_bt_uart_init(void);
extern void hakios_slpi_init(void);
extern void hakios_venus_init(void);
extern void hakios_usbhost_init(void);
extern void hakios_scmi_perf_init(void);
extern void hakios_prof_start(void);
extern void hakios_backlight_init(void);
extern void hakios_thermal_init(void);

static void
touch_controller_init(void)
{
	uint32_t asked = 0;

	if (hakios_board_has(HAKIOS_HAS_TOUCH_NT36523)) {
		hakios_nt36523_init();
	} else if (PE_parse_boot_argn("touchscreen", &asked, sizeof(asked)) && asked != 0) {
		hakios_say("touch: touchscreen=1, but this board's board.dts lists no touch controller\n");
	}
}

void
hakios_drivers_init(void)
{
	hakios_input_init();
	hakios_board_init();

	hakios_scmi_perf_init();
	hakios_cpufreq_init();

	touch_controller_init();
	hakios_prof_start();
	hakios_buttons_init();
	hakios_battery_init();
	hakios_ufs_init();
	hakios_venus_init();
	hakios_net_init();
	hakios_usbnet_init();
	hakios_usbhost_init();
	hakios_adreno_init();
	hakios_backlight_init();
	hakios_hall_init();
	hakios_thermal_init();

	hakios_adsp_init();
	hakios_slpi_init();
	hakios_mpss_init();

	hakios_audio_init();
	hakios_speaker_init();
	hakios_camera_init();
	hakios_bt_uart_init();
}
