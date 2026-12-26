/*
 * /dev/hakios-touch: touch samples on their way from whoever produces them to the
 * program that turns them into HID events for the window server.
 *
 * Darwin expects touches from Apple's multitouch driver through IOHIDFamily; neither exists
 * here. Instead a producer -- a kernel driver for a real touch controller or for an emulated
 * pointer, or a user program replaying a script -- posts samples, and code of ours running
 * inside backboardd reads them and synthesizes the events. Both sides use the same record.
 *
 *   write(): one or more records (time is ignored; the kernel stamps them)
 *   read():  blocks until there is at least one record, returns as many whole ones as fit
 */
#ifndef _SYS_HAKIOS_INPUT_H_
#define _SYS_HAKIOS_INPUT_H_

#include <stdint.h>

#define HAKIOS_TOUCH_DEVICE    "/dev/hakios-touch"

#define HAKIOS_TOUCH_DOWN      1       /* a finger has landed */
#define HAKIOS_TOUCH_MOVE      2
#define HAKIOS_TOUCH_UP        3       /* it has lifted (x, y: where it was last) */
#define HAKIOS_BUTTON_DOWN     4       /* a hardware button; `finger` says which (HAKIOS_BUTTON_*), x and y are 0 */
#define HAKIOS_BUTTON_UP       5
#define HAKIOS_COVER_STATE     6       /* kernel only: finger is 1 for closed, 0 for open */
#define HAKIOS_KEY_DOWN        7       /* hardware keyboard: finger = HID usage page, x = HID usage ID */
#define HAKIOS_KEY_UP          8
#define HAKIOS_MOUSE_MOVE      9       /* hardware mouse: finger = button mask, x/y = delta + 32768 */
#define HAKIOS_MOUSE_SCROLL    10      /* hardware mouse wheel: finger = button mask, x/y = scroll + 32768 */
#define HAKIOS_DEVICE_STATE    11      /* hardware HID attach/detach: finger = HAKIOS_DEV_*, x = 1 attached / 0 detached */
#define HAKIOS_PEN_DOWN        12      /* an active pen's tip: x, y as a finger's; finger = HAKIOS_PEN_PACK() */
#define HAKIOS_PEN_MOVE        13
#define HAKIOS_PEN_UP          14
#define HAKIOS_MOUSE_DELTA_BIAS 32768u

/* A pen's pressure (0..4095) and how it leans towards the right and the bottom edge, in degrees (-128..127). */
#define HAKIOS_PEN_PACK(pressure, tilt_x, tilt_y) (((uint32_t)(pressure) & 0xfffu) | \
	((uint32_t)((tilt_x) + 128) & 0xffu) << 12 | ((uint32_t)((tilt_y) + 128) & 0xffu) << 20)
#define HAKIOS_PEN_PRESSURE(v) ((v) & 0xfffu)
#define HAKIOS_PEN_TILT_X(v)   ((int)((v) >> 12 & 0xffu) - 128)
#define HAKIOS_PEN_TILT_Y(v)   ((int)((v) >> 20 & 0xffu) - 128)

/* Device IDs for HAKIOS_DEVICE_STATE (kept disjoint from HAKIOS_BUTTON_* 1..4 for older userland compatibility). */
#define HAKIOS_DEV_KEYBOARD    101
#define HAKIOS_DEV_MOUSE       102

#define HAKIOS_BUTTON_LOCK     1       /* the side button */
#define HAKIOS_BUTTON_VOLUME_UP 2
#define HAKIOS_BUTTON_VOLUME_DOWN 3
#define HAKIOS_BUTTON_HOME     4

struct hakios_touch {
	uint64_t time;                  /* mach_absolute_time() when the sample was posted */
	uint32_t type;                  /* HAKIOS_TOUCH_* or HAKIOS_BUTTON_DOWN/UP */
	uint32_t finger;                /* which finger, from 0 (or which button) */
	uint32_t x, y;                  /* position on the display, 0 = left/top edge, 65535 = right/bottom edge */
};
/* (posted by the kernel, read by the Darwin side, built apart: its size changes in both or not at all) */
_Static_assert(sizeof(struct hakios_touch) == 24, "a touch sample is 24 bytes");

#ifdef KERNEL
/* For drivers; not from interrupt context. */
void hakios_touch_post(uint32_t type, uint32_t finger, uint32_t x, uint32_t y);
void hakios_drivers_init(void);         /* every driver started, in order: bsd_init() calls it (bsd/dev/board/drivers.c) */
void hakios_input_init(void);          /* /dev/hakios-touch */
void hakios_rpmh_lock(void);          /* APPS DRV2/TCS0 transaction; thread context only */
void hakios_rpmh_unlock(void);
void hakios_nt36523_init(void);         /* touchscreen=1: flash-less Novatek NT36523 */
void hakios_buttons_init(void);        /* boot-arg buttons=1: the phone's power and volume keys */
int hakios_orientation_advance(void);  /* advance the manual orientation and return the new value */
void hakios_hall_init(void);           /* hall=1 sleep_key=1: nabu's magnetic cover */
void hakios_ufs_init(void);           /* ufs=2 to xnuloader: the phone's storage, read only, through the loader (ufs_shared_pa=) */
void hakios_ufs_report(const char *when); /* where reading the storage has spent its time so far */
bool hakios_ufs_dev(dev_t dev);           /* one of the storage's devices */
int hakios_ufs_read_partition(const char *name, uint64_t offset, uint8_t *dst, uint64_t len, uint64_t *bytes); /* for drivers */
int hakios_ufs_read_partition_exact(const char *name, uint64_t offset, uint8_t *dst, uint64_t len, uint64_t *bytes);
void hakios_battery_init(void);        /* boot-arg battery=1: Qualcomm UEFI charger state shared by xnuloader */
int hakios_battery_temperature(void);  /* the battery's temperature in C, -273 while it is not known */
/* one transfer at a time through the PMIC arbiter for this system (bsd/dev/board/buttons.c) */
void hakios_spmi_lock(void);
void hakios_spmi_unlock(void);
/*
 * How the battery is, as the audio DSP's battery manager says (bsd/dev/board/adsp.c, with adsp=1):
 * handed to bsd/dev/board/battery.c, which keeps it for the sysctls kern.hakios.battery_* and
 * passes it on to iokit/Kernel/BoardBattery.cpp, the power source that Darwin reads. The structure
 * is repeated there (this header is not seen from iokit/), and `size` tells whether the two agree.
 */
struct hakios_battery_state {
	uint32_t size;                  /* sizeof(struct hakios_battery_state) */
	int32_t percent_hundredths;     /* the charge, 0..10000 */
	int32_t voltage_uv;
	int32_t current_ua;             /* more than 0 while the battery takes charge */
	int32_t temperature_hundredths; /* of a degree Celsius */
	int32_t present;                /* 1 if there is a battery */
	int32_t external;               /* 1 if a charger or a computer is on the USB port */
	int32_t status;                 /* Linux's POWER_SUPPLY_STATUS_*: 1 charging, 2 discharging, 3 not charging, 4 full */
	int32_t charge_uah, full_uah, design_uah, cycles;      /* 0 when not known (yet) */
	int32_t usb_type;               /* Linux's POWER_SUPPLY_USB_TYPE_*: 1 a computer's port, 2 a charger, ... */
	int32_t usb_voltage_uv, usb_current_ua;                 /* what the port gives */
};
void hakios_battery_report(const struct hakios_battery_state *state);
void hakios_net_init(void);            /* en0, if there is something to carry its frames: sys/board/net.h */
void hakios_cpufreq_init(void);        /* boot-arg cpufreq=1: the phone's processor at full speed */
void hakios_ddr_init(bool with_cpufreq); /* boot-arg ddr=: the memory's bandwidth, asked of RPMh (bsd/dev/board/ddr.c) */
void hakios_ddr_quiesce(void);         /* ... and given back on the way to the loader */
void hakios_cpuload_start(void);        /* boot-arg cpuload=MS: how busy each core is, to the loader's log (bsd/dev/board/bench.c) */
void hakios_membench(void);             /* boot-arg membench=: how fast the cores get at memory */
void hakios_adreno_init(void);         /* boot-arg adreno=N: the first N steps of waking the phone's GPU */
void hakios_adreno_quiesce(void);      /* on the way back to the loader: the GPU block stopped, out of our memory */
void hakios_adreno_stop(void);         /* before that, where the ending is no panic's: the GPU given back in order */
void hakios_adreno_minute(void);       /* once a minute: a line about how warm the GPU is, if it is in use */
void hakios_adsp_init(void);           /* boot-arg adsp=1: the phone's audio DSP started and linked; adsp_step=N: the first N steps */
void hakios_mpss_init(void);           /* boot-arg modem=1: the phone's modem started and linked */
int hakios_wifi_tell(const char *format, ...) __printflike(1, 2);     /* ... one that is said even with wifi=1 */
const uint8_t *hakios_wifi_file(const char *name, uint64_t *size);     /* fw/ file from the firmware image */

/*
 * The GPU kept on (boot-arg adreno_keep=1), for iokit/Kernel/BoardGPU.cpp: see "the GPU kept on"
 * in bsd/dev/board/adreno.c. One caller at a time.
 */
bool hakios_gpu_ready(void);
bool hakios_gpu_parameter(uint32_t which, uint64_t *value);
uint64_t hakios_gpu_address(uint64_t size);
void hakios_gpu_address_free(uint64_t address, uint64_t size);
void hakios_gpu_space(uint64_t *used, uint32_t *live, uint64_t *largest, unsigned *holes, unsigned *most,
    uint64_t *lost, uint32_t *refused);
extern uint32_t gpu_va;                 /* boot-arg gpu_va: 0 as before, 1 describe the addresses, 2 also guard them */
bool hakios_gpu_map(uint64_t address, uint64_t phys, bool read_only);
void hakios_gpu_mapped(void);
void hakios_gpu_unmap(uint64_t address, uint64_t size);
void hakios_gpu_to_memory(void *start, uint64_t size);
uint32_t hakios_gpu_submit(const uint64_t *addresses, const uint32_t *words, uint32_t count);
bool hakios_gpu_done(uint32_t fence);
uint32_t hakios_gpu_last(void);
void hakios_gpu_worked(uint64_t *microseconds, uint32_t *submissions, uint32_t by[7]);
void hakios_gpu_report(const char *why);
bool hakios_gpu_recover(void);
void hakios_gpu_stop(void);
#endif

#endif /* _SYS_HAKIOS_INPUT_H_ */
