/*
 * The SoC's own pins (Qualcomm's "TLMM"): a configuration register and a level register for each.
 * What the part drivers that drive pins each had a copy of. Where the pins are comes from the SoC
 * file's pins { } (hakios_board()->pins.tlmm); which pin a part is on is the part driver's.
 *
 * The file that includes this one has rd() and wr() (board/mmio.h), and says where it has the pins
 * mapped before it includes this:
 *
 *   static vm_offset_t tlmm;                   (= ml_io_map(hakios_board()->pins.tlmm, TLMM_SIZE) at its start)
 *   #define HAKIOS_TLMM tlmm
 *   #include "tlmm.h"
 *
 * Register layout: Linux drivers/pinctrl/qcom/pinctrl-msm.c and pinctrl-sm8150.c.
 * Tiled controllers supply GPIO offsets and a mapping size in pins { }; older SoCs keep the linear layout.
 */
#ifndef HAKIOS_TLMM_H
#define HAKIOS_TLMM_H

#ifndef HAKIOS_TLMM
#error "say where the pins are mapped: #define HAKIOS_TLMM before including board/tlmm.h"
#endif

#ifdef _HAKIOS_BOARD_H
#define TLMM_SIZE (hakios_board()->pins.size ? hakios_board()->pins.size : 0x100000UL)
#define TLMM_OFFSET(n) (hakios_board()->pins.offsets ? hakios_board()->pins.offsets[(n)] : 0x1000UL * (n))
#else
#define TLMM_OFFSET(n) (0x1000UL * (n))
#define TLMM_SIZE               0x100000UL      /* 256 pins of 0x1000 each */
#endif
#define GPIO_CFG(n)             ((HAKIOS_TLMM) + TLMM_OFFSET(n))        /* [1:0] pull, [5:2] function, [8:6] drive, [9] output */
#define GPIO_IO(n)              ((HAKIOS_TLMM) + TLMM_OFFSET(n) + 4)    /* bit 0 in, bit 1 out */
#define PULL_NONE               0
#define PULL_DOWN               1
#define PULL_KEEPER             2
#define PULL_UP                 3
/* the fields of a pin's configuration, for a driver that puts one together itself */
#define CFG_PULL_UP             PULL_UP
#define CFG_FUNCTION(f)         ((uint32_t)(f) << 2)
#define CFG_DRIVE_MA(ma)        ((uint32_t)((ma) / 2 - 1) << 6)
#define CFG_OUTPUT              (1u << 9)
#define CFG_GPIO_MASK           0x3ffu
#define CFG_EGPIO_PRESENT       (1u << 11)       /* SM8150: read-only, pad can be routed to an island */
#define CFG_EGPIO_ENABLE        (1u << 12)       /* SM8150: route the pad to chip TLMM */
#define IO_PAD                  (1u << 0)
#define IO_LATCH                (1u << 1)

/* Add to the config write mask when claiming an SM8150 pin from its island. */
static inline uint32_t
sm8150_gpio_ownership(uint32_t cfg)
{
	return cfg & CFG_EGPIO_PRESENT ? CFG_EGPIO_ENABLE : 0;
}

/* `function' 0 is a plain GPIO, the others are the SoC's own uses of the pin; `ma' the drive strength, 2 to 16 in twos */
static inline void __attribute__((unused))
gpio_configure(unsigned pin, unsigned function, unsigned pull, unsigned ma, bool output)
{
	wr(GPIO_CFG(pin), pull | CFG_FUNCTION(function) | CFG_DRIVE_MA(ma) | (output ? CFG_OUTPUT : 0));
}

static inline void __attribute__((unused))
gpio_set(unsigned pin, bool high)
{
	wr(GPIO_IO(pin), high ? 2 : 0);
}

static inline bool __attribute__((unused))
gpio_get(unsigned pin)
{
	return rd(GPIO_IO(pin)) & 1;
}

/*
 * A pin's interrupt detection, latched in its status register without being sent on to the interrupt
 * controller ("raw status"): for a driver that polls and must not miss a pulse shorter than its period.
 * Fields as in Linux pinctrl-msm.c's defaults (intr_cfg at +8, intr_status at +0xc; detection of two bits).
 */
#define GPIO_INTR_CFG(n)        ((HAKIOS_TLMM) + TLMM_OFFSET(n) + 8)
#define GPIO_INTR_STATUS(n)     ((HAKIOS_TLMM) + TLMM_OFFSET(n) + 0xc)
#define INTR_POLARITY_HIGH      (1u << 1)
#define INTR_DETECT_FALLING     (2u << 2)
#define INTR_RAW_STATUS_EN      (1u << 4)

/* latch falling edges of the pin from now on (its interrupt to the GIC stays off) */
static inline void __attribute__((unused))
gpio_latch_falling(unsigned pin)
{
	wr(GPIO_INTR_CFG(pin), INTR_DETECT_FALLING | INTR_POLARITY_HIGH | INTR_RAW_STATUS_EN);
	wr(GPIO_INTR_STATUS(pin), 0);
}

/* whether an edge was latched since the last look; the latch is cleared */
static inline bool __attribute__((unused))
gpio_latched(unsigned pin)
{
	if ((rd(GPIO_INTR_STATUS(pin)) & 1) == 0) {
		return false;
	}
	wr(GPIO_INTR_STATUS(pin), 0);
	return true;
}

/* a plain output at that level */
static inline void __attribute__((unused))
gpio_output(unsigned pin, bool high, unsigned pull, unsigned ma)
{
	gpio_set(pin, high);            /* the level first, so that the pin never drives the wrong one */
	gpio_configure(pin, 0, pull, ma, true);
}

#endif /* HAKIOS_TLMM_H */
