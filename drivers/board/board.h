/*
 * The board this kernel runs on, as data.
 *
 * One kernel serves every board. Which one it is, the loader says (/chosen/darwin-board); what that
 * board has and where, the repository's devices/NAME/board.dts and soc.dtsi say, and
 * tools/boards.py turns them into the table of board_table.h. A driver asks here instead of
 * carrying its own list of phones:
 *
 *	const struct hakios_board *board = hakios_board();
 *
 *	if (!hakios_board_has(HAKIOS_HAS_CPUFREQ_EPSS)) {
 *		return;                 // this board has no such thing (or is not known at all)
 *	}
 *	base = ml_io_map(board->cpufreq.epss, board->cpufreq.epss_domain_size);
 *
 * A board that is not in the table (a new port's first boots, a loader that names none) gets NULL and
 * no feature: nothing of a phone is touched on a machine that was not described. Adding a device is a
 * directory under devices/ (Documentation/porting.md), not a change to the drivers.
 *
 * Compiled by the host tests as well (workbench/), so nothing of the kernel's is included here.
 */
#ifndef _HAKIOS_BOARD_H
#define _HAKIOS_BOARD_H

#include <stdbool.h>
#include <stdint.h>

/*
 * What a board can have a driver started for. The names in board.dts's `features` are these in
 * lower case with dashes ("cpufreq-epss"); tools/boards.py reads this list, so a new one is added
 * here and nowhere else.
 */
enum {
	HAKIOS_HAS_CPUFREQ_OSM = 1u << 20,      /* CPU frequency through Qualcomm OSM (cpufreq-hw v1) */
	HAKIOS_HAS_CPUFREQ_EPSS = 1u << 0,      /* CPU frequency through Qualcomm's EPSS (bsd/dev/board/cpufreq.c) */
	HAKIOS_HAS_DDR_RPMH     = 1u << 1,      /* memory bandwidth votes through RPMh (board/ddr.c) */
	HAKIOS_HAS_BATTERY_UEFI = 1u << 2,      /* the battery as the firmware reports it to the loader (board/battery.c) */
	HAKIOS_HAS_BUTTONS_PMIC = 1u << 3,      /* power and volume keys on the PMIC, through the SPMI arbiter (board/buttons.c) */
	HAKIOS_HAS_ADSP         = 1u << 4,      /* the audio DSP: sound, and the battery manager behind it (board/adsp.c) */
	HAKIOS_HAS_DISPLAY_SCAN = 1u << 13,     /* a command-mode panel whose readout is followed on the DSI interface's
	                                         * counters, for frames without tearing (board/adreno.c, fb_scan) */
	HAKIOS_HAS_GPU_A640     = 1u << 21,     /* Adreno 640: staged GMU/GX bring-up only */
	HAKIOS_HAS_GPU_A660     = 1u << 14,     /* an Adreno of the A660 family behind a GMU; what differs from one to
	                                         * the next is the board's gpu { } (board/adreno.c, gpu=1) */
	/*
	 * Drivers of one part, wired the way one phone has it (the pins, the bus, the chip): a board lists
	 * one only if it has that part wired that way. Asked for on any other board, the driver says so and
	 * does nothing, rather than write to another phone's pins.
	 */
	HAKIOS_HAS_BLUETOOTH_WCN_UART = 1u << 17, /* Qualcomm Bluetooth over a GENI UART (board/bt_uart.c) */
	HAKIOS_HAS_TOUCH_NT36523 = 1u << 19,   /* flash-less Novatek NT36523 on SPI (board/nt36523.c) */
	HAKIOS_HAS_SPEAKER_CS35L41 = 1u << 22, /* four CS35L41s on quaternary MI2S */
};

/* how the panel's light is set (bsd/dev/board/backlight.c) */
enum {
	HAKIOS_BACKLIGHT_NONE = 0,
	HAKIOS_BACKLIGHT_DCS  = 1,
	HAKIOS_BACKLIGHT_KTZ8866 = 3,
	HAKIOS_BACKLIGHT_SOFT = 2,
};

enum {
	HAKIOS_CHARGE_PUMP_NONE    = 0,
	HAKIOS_CHARGE_PUMP_BQ25970 = 1,
	HAKIOS_CHARGE_PUMP_LN8000  = 2,
};

/* how a camera sensor's supply is switched (board: sensor@N { } vana, vdig, vio) */
enum {
	HAKIOS_SUPPLY_NONE = 0,
	HAKIOS_SUPPLY_LDO  = 1,
	HAKIOS_SUPPLY_GPIO = 2,
};

#define HAKIOS_CPU_GROUPS       4
#define HAKIOS_TSENS_MAX        8
#define HAKIOS_CAMERA_CLOCKS    8

struct hakios_board {
	const char *name;
	const char *description;
	const char *soc;
	uint32_t features;

	/* PCIe RC0 resources (soc pcie0 {}, board qca6390 {}), no DMA at levels 1-3. */
	struct {
		uint32_t windows[16];
		uint32_t gdsc, phy_status, phy_status_bit, phy_power_down, phy_version;
		uint32_t dma[8];
		uint32_t wlan_en, clkreq, ep_latency_ms;
		const char *supplies[2];
		uint32_t supply_mv[2];
	} qca6390;

	/* the clocks the display block's registers need (soc: clocks { }) */
	struct {
		uint32_t gcc, gcc_disp_ahb_cbcr;
		uint32_t dispcc, dispcc_mdss_gdscr, dispcc_mdss_ahb_cbcr;
		uint32_t dispcc_mdss_pclk0_cbcr, dispcc_mdss_mdp_cbcr;  /* only looked at (display_probe=1); 0: not known */
	} clocks;

	/* the display controller (soc: display { }) */
	struct {
		uint32_t intf;
		uint32_t mdss;
	} display;

	/* the panel's light (board: backlight { }; soc: display { }) */
	struct {
		uint8_t type;
		uint8_t video_mode;
		uint8_t bytes;
		uint8_t lsb_first;
		uint32_t dsi;
		uint32_t raw_min, raw_max;
		uint32_t raw_restore;
		uint32_t i2c;
		uint8_t address, sda, scl;
	} backlight;

	struct {
		uint8_t type;
		uint32_t i2c;
		uint8_t address, slave_address, alt_address;
		uint8_t sda, scl, interrupt;
	} charge_pump;

	/* the Adreno's blocks (soc: adreno { }); what differs from one phone to the next is gpu { } below */
	struct {
		uint32_t gpu, gmu, gpucc, cx_misc, rscc, smmu, pdc, pdc_seq, smmu_size;
		uint32_t qfprom;
		uint32_t tsens;
	} adreno;

	/* the GPU (board: gpu { }) */
	struct {
		const char *model;
		const char *firmware;
		const char *alt_model;
		uint32_t alt_bins[2];
		uint32_t chip_id, gmem_bytes;
		uint32_t primitive_fifo, hang_cycles, uche_cmdq_config;
		uint32_t speed_fuse, gaming_fuse;
		uint32_t highest_bank_bit;
		uint32_t gcc_debug_gpucc;
		uint8_t zap_must_authenticate;
		uint8_t speed_count, default_speed;
		uint32_t speeds_khz[6], speed_levels[6];
	} gpu;

	/* the PMICs' bus (soc: spmi { }): the blocks of the SPMI arbiter this system reads and writes through */
	struct {
		uint32_t core, cnfg, observer;
		uint32_t channel_map;
		uint32_t channels;
		uint32_t ee;
	} spmi;

	/* the SoC's own pins (soc: pins { }) */
	struct {
		uint32_t tlmm;
		uint32_t size;
		const uint32_t *offsets;
	} pins;

	/* the SMMU that stands between the SoC's devices and memory (soc: smmu { }); the GPU has its own (adreno { }) */
	struct {
		uint32_t apps;
		/* the streams parts' DMA comes in on: ID and mask (the device tree's iommus); 0, 0: not said */
		uint16_t audio_stream[2], wifi_stream[2], camera_stream[2];
	} smmu;

	/* the camera subsystem's blocks (soc: camera { }) */
	struct {
		uint32_t camcc;
		uint32_t ife, csid;
		uint32_t csiphy;
		/* where the clock controller has what the driver switches: offsets in camcc, as Linux's
		 * camcc-CODENAME.c has them (a GDSC's register, a PLL's first, an RCG's command register, a branch's) */
		uint32_t top_gdsc, pll0, pll2;
		/* how the PLLs are configured (camcc-CODENAME.c's cam_cc_pllN_config): PLL0's L, CAL_L, alpha, config
		 * (three words), user (three words); PLL2's L, config (three words), user. And which source of an
		 * RCG each output is: PLL0's even and odd ones, PLL2's early one (the parent maps' positions) */
		uint32_t pll0_config[9], pll2_config[5];
		uint8_t pll0_even_source, pll0_odd_source, pll2_source;
		uint8_t mclk_count, csiphy_count;
		uint32_t mclk_rcg[HAKIOS_CAMERA_CLOCKS], mclk_branch[HAKIOS_CAMERA_CLOCKS];
		uint32_t csiphy_branch[HAKIOS_CAMERA_CLOCKS], csiphy_timer_rcg[HAKIOS_CAMERA_CLOCKS],
		    csiphy_timer_branch[HAKIOS_CAMERA_CLOCKS];
		uint32_t slow_ahb_rcg, camnoc_axi_rcg, cphy_rx_rcg, ife_csid_rcg, ife_rcg;
		uint32_t cpas_ahb_branch, camnoc_axi_branch, ife_csid_branch, ife_cphy_rx_branch, ife_branch;
		/* ... and in the global clock controller (clocks { } gcc): the camera's bus and crystal clocks */
		uint32_t gcc_ahb_branch, gcc_xo_branch, gcc_hf_axi_branch, gcc_sf_axi_branch;
	} camera;

	/* the low-power audio subsystem's blocks the microphones' path goes through (soc: lpass { }) */
	struct {
		uint32_t tx_macro, va_macro;
		uint32_t tx_swr, tx_swr_hctl;
		uint32_t lpi, lpi_slew;
		uint8_t swr_tx_pin_count;
		uint8_t swr_tx_pins[4];
		uint8_t swr_tx_slew[4];
	} lpass;

	/* the way to the SoC's other processors (soc: ipc { }) */
	struct {
		uint32_t aoss;
		uint32_t apcs;
		uint32_t ipcc;
		uint32_t smem, smem_size;
		uint32_t smem_lock;
	} ipc;

	/* RPMh (soc: rpmh { }): the command database the firmware left, and this system's sequencer */
	struct {
		uint32_t cmd_db, cmd_db_size;
		uint32_t rsc, tcs_offset;
		uint8_t tcs_counts[4];
		uint32_t bcm_acv_mask;
		uint16_t ddr_rest;
		uint8_t ddr_default;            /* boot without ddr=: 0 off, 1 look, 2 vote with cpufreq */
	} rpmh;

	/* the keys on the PMICs (board: buttons { }); a peripheral is slave << 8 | the high byte of its registers */
	struct {
		uint16_t pon;
		uint16_t volume_up;
		const char *pon_name, *volume_up_name;
	} buttons;

	/* the vibration motor's chip (board: haptic { }): which of the SoC's pins it is on, and this motor's calibration */
	struct {
		uint8_t sda, scl;
		uint8_t reset;
		uint8_t interrupt;
		uint8_t f0_calibration;
	} haptic;

	/*
	 * The touch controller's wiring (board: touch { }): the serial engine it is on, that engine's clocks in
	 * the clock controller, its pins and its supplies. One driver for a controller, any wiring.
	 */
	struct {
		uint32_t serial_engine;
		uint32_t m_ahb_clock, s_ahb_clock, se_clock;

		uint32_t vote_register;
		uint8_t vote[5];
		uint8_t data_in, data_out, clock, chip_select;
		uint8_t interrupt, reset;
		uint8_t bus_function[4];
		uint32_t reset_address, fast_read_address, spi_hz;
		int16_t analog_enable;
		int16_t vendor_pin[2];
		const char *io_supply, *analog_supply;
		uint32_t max_x, max_y;
	} touch;

	/* Bluetooth H4 wiring (board: bluetooth { }); GCC offsets are explicit, including the RCG. */
	struct {
		uint32_t serial_engine, wrapper;
		uint32_t clocks[3], clock_source, vote_register;
		uint8_t votes[5], uart_pins[4], uart_function;
		int16_t sw_ctrl, enable_gpio;
		uint16_t enable_ppid;
		bool qca6390, wcn3990;
		uint8_t supply_count;
		const char *supplies[8], *rf_clock;
		const char *firmware, *rampatch, *nvm;
		uint16_t supply_mv[8];
	} bluetooth;

	/* the speaker's two amplifiers (board: speaker { }): the I2C bus they share and what tells them apart */
	struct {
		uint8_t sda, scl;
		uint8_t address[2];
		uint8_t interrupt[2];
		uint8_t sound_pin[4];
		uint8_t sound_function;
		uint8_t tdm;
	} speaker;

	struct {
		uint8_t sda, scl, reset;
		uint8_t sound_pin[3], sound_function[3];
	} cs35l41;

	/*
	 * The one partition of the phone's storage a write may reach, the port's own (board: storage { }):
	 * where it begins on the first logical unit, how many blocks of 4096 it has, and the first of them
	 * a write may reach. blocks 0: the board names none, and nothing is ever written. (The loader has
	 * the same from the same file, and the partition's GUIDs besides.)
	 */
	struct {
		uint64_t first_lba, blocks, write_first;
	} storage;

	/* the flashlight's part on the PMIC (board: torch { }); a peripheral as in buttons { } */
	struct {
		uint16_t flash;
		uint16_t temp_alarm;
	} torch;

	/* the audio DSP (board: adsp { }) */
	struct {
		const char *firmware;
		uint32_t memory;
		uint32_t memory_size;
		uint32_t charge_counter_divisor;
	} adsp;

	/* the microphones' codec (board: mic { }) */
	struct {
		uint8_t wired;
		uint8_t codec_reset;
	} mic;

	/* the Wi-Fi radio (board: wifi { }), for the driver's layer under it (board/lx.c) */
	struct {
		uint32_t radio_model;
		uint32_t early_pool_mb;
		uint32_t dsp_memory, dsp_memory_size;
		int16_t pin[3];
		char supply[3][8];
		const char *board_data, *regdb;
	} wifi;

	/* the cameras as the phone has them wired (board: camera { } and its sensor@N { }) */
	struct {
		uint8_t pmic_sda, pmic_scl;
		uint16_t pmic_reset;
		uint8_t sensor_count;
		uint8_t test_sensor;            /* which the driver works on by itself (cam=1..4) */
		uint8_t darwin_sensor, darwin_front;  /* Darwin's back camera (cam=5) and its front one (0xff: none) */
		struct hakios_camera_sensor {
			const char *name;               /* "macro", "wide", ...: what cam_sensor= picks it by */
			const char *chip;
			uint8_t cci, cci_master;
			uint8_t sda, scl;
			uint8_t reset;
			uint8_t mclk, mclk_pin;
			uint8_t csiphy;
			uint8_t focus_motor;
			uint8_t upside_down;
			char focus_supply[8];
			uint16_t focus_mv;
			struct hakios_camera_supply {
				uint8_t kind;
				uint8_t ldo;
				uint16_t mv;
				uint16_t gpio, ramp_us;
			} vana, vdig, vio;
		} sensors[4];
	} cameras;

	/* CPU frequency (soc: cpufreq { }) */
	struct {
		uint32_t osm[HAKIOS_CPU_GROUPS];
		uint32_t epss, epss_domain_size;
		uint8_t domain_cores[HAKIOS_CPU_GROUPS];
	} cpufreq;

	/* an emulator's virtio devices on its MMIO transports (soc: virtio { }) */
	struct {
		uint32_t mmio;
		uint32_t transports;
	} virtio;

	/* CPU performance mailbox (soc: scmi-perf { }). */
	struct {
		uint32_t shmem, mailbox, doorbell;
	} scmi_perf;

	/* temperature (soc: thermal { }; board: thermal { }) */
	struct {
		uint32_t tsens[HAKIOS_TSENS_MAX];
		uint32_t floor_mhz[HAKIOS_CPU_GROUPS];
		int32_t trip_tenths[3];
	} thermal;
};

/* The board this kernel runs on; NULL when the loader named none, or one the table has not got. */
const struct hakios_board *hakios_board(void);

/* Has this board the feature (one HAKIOS_HAS_*)? Never, on a board that is not known. */
bool hakios_board_has(uint32_t feature);

/*
 * The groups of cores with a clock of their own (soc: cpufreq { } domain_cores): how many there are, and
 * which one a core is in, by its number among the cores (0 up; -1 when the board does not say).
 */
unsigned hakios_board_cpu_groups(void);
int hakios_board_cpu_group_of(unsigned core);

/* The table itself (board_table.h), for who wants to list it. */
extern const struct hakios_board hakios_boards[];
extern const unsigned hakios_board_count;
extern const char *const hakios_feature_names[];
extern const unsigned hakios_feature_count;

/* Says in the log which board this is and what it has; called once while the system starts. */
void hakios_board_init(void);

#endif
