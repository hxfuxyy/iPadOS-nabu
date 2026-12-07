/*
 * Flash-less Novatek NT36523 on GENI SPI, feeding /dev/hakios-touch.
 * Protocol: Linux nt36xxx.c, nt36xxx_fw_update.c and nt36xxx_mem_map.h.
 * Register layouts: Linux gcc-sm8150.c, pinctrl-sm8150.c and spi-geni-qcom.c.
 * The panel must already supply power and have completed its reset sequence.
 * Firmware is private board data; tools/mk-nt36523-fw.py makes its build header.
 * All page selection, download and report reads run on one polling thread.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/systm.h>

static vm_offset_t tlmm, gcc, se;
#define HAKIOS_MMIO_SYNC
#include "kernel.h"
#include "board.h"
#include "display_power.h"
#include "mmio.h"
#include "time.h"
#include "log.h"
#define printf hakios_say
#include "nt36523_fw.h"

static char sleep_event;
static void
nt36523_sleep_ms(uint32_t ms)
{
    assert_wait_timeout((event_t)&sleep_event, THREAD_UNINT, ms, NSEC_PER_MSEC);
    thread_block(THREAD_CONTINUE_NULL);
}

static void
nt36523_sleep_us(uint32_t us)
{
    assert_wait_timeout((event_t)&sleep_event, THREAD_UNINT, us, NSEC_PER_USEC);
    thread_block(THREAD_CONTINUE_NULL);
}
#define HAKIOS_TLMM tlmm
#include "tlmm.h"
#define WIRED (&hakios_board()->touch)
/* ---- clocks (GCC) -------------------------------------------------------------------------------- */

#define GCC_PHYS                (hakios_board()->clocks.gcc)
#define GCC_SIZE                0x60000UL
#define GCC_VOTE                (gcc + WIRED->vote_register)
/* the clocks of the touch controller's serial engine (SE) and of its group (QUP): which bits and offsets is the board's */
#define VOTE_QUP_CORE_2X        (WIRED->vote[0] < 32 ? 1u << WIRED->vote[0] : 0)
#define VOTE_QUP_CORE           (WIRED->vote[1] < 32 ? 1u << WIRED->vote[1] : 0)
#define VOTE_QUP_M_AHB          (WIRED->vote[2] < 32 ? 1u << WIRED->vote[2] : 0)
#define VOTE_QUP_S_AHB          (WIRED->vote[3] < 32 ? 1u << WIRED->vote[3] : 0)
#define VOTE_SE                 (WIRED->vote[4] < 32 ? 1u << WIRED->vote[4] : 0)
#define GCC_QUP_M_AHB_CBCR      (gcc + WIRED->m_ahb_clock)
#define GCC_QUP_S_AHB_CBCR      (gcc + WIRED->s_ahb_clock)
#define GCC_SE_CBCR             (gcc + WIRED->se_clock)
/* the engine's rate generator follows its clock, at the same distances for every engine */
#define GCC_SE_CMD              (gcc + WIRED->se_clock + 0x04)
#define GCC_SE_CFG              (gcc + WIRED->se_clock + 0x08)
#define GCC_SE_DFSR             (gcc + WIRED->se_clock + 0x18)
#define GCC_SE_PERF_CFG(l)      (gcc + WIRED->se_clock + 0x20 + 4 * (l))
#define GCC_SE_PERF_M(l)        (gcc + WIRED->se_clock + 0x60 + 4 * (l))
#define GCC_SE_PERF_N(l)        (gcc + WIRED->se_clock + 0xa0 + 4 * (l))
#define CLOCK_OFF               (1u << 31)
#define XO_HZ                   19200000

static uint32_t se_source_hz, se_clock_select;

/* clk-branch.c skips the halt bit for an AHB branch in hardware gated mode:
 * it may report OFF while idle, even after our GCC vote was accepted.
 */
static bool
nt36523_ahb_clock_ready(uint32_t status)
{
	return !(status & CLOCK_OFF) || (status & (1u << 1));
}

#define GENI_SPI_NAME           "nt36523"
#include "geni_spi.h"

static bool
clocks_on(uint32_t target_hz)
{
	wr(GCC_VOTE, rd(GCC_VOTE) | VOTE_QUP_CORE_2X | VOTE_QUP_CORE | VOTE_QUP_M_AHB | VOTE_QUP_S_AHB);
	if (rd(GCC_SE_DFSR) & 1) {
		for (uint32_t level = 0; level < 8; level++) {
			uint32_t hz = rcg_rate(rd(GCC_SE_PERF_CFG(level)), rd(GCC_SE_PERF_M(level)),
			    rd(GCC_SE_PERF_N(level)));

			if (hz >= target_hz && (se_source_hz == 0 || hz < se_source_hz)) {
				se_source_hz = hz;
				se_clock_select = level;
			}
		}
		if (se_source_hz == 0) {
			printf("nt36523: no usable preset clock rate\n");
			return false;
		}
	} else {
		wr(GCC_SE_CFG, (rd(GCC_SE_CFG) & ~0x371fu) | 1);
		wr(GCC_SE_CMD, rd(GCC_SE_CMD) | 1);
		for (int i = 0; i < 500 && (rd(GCC_SE_CMD) & 1); i++) {
			sleep_us(10);
		}
		if (rd(GCC_SE_CMD) & 1) {
			printf("nt36523: the serial engine's clock does not take its configuration (%#x)\n", rd(GCC_SE_CMD));
			return false;
		}
		se_source_hz = XO_HZ;
		se_clock_select = 0;
	}
	wr(GCC_VOTE, rd(GCC_VOTE) | VOTE_SE);
	const uint32_t votes = VOTE_QUP_CORE_2X | VOTE_QUP_CORE | VOTE_QUP_M_AHB | VOTE_QUP_S_AHB | VOTE_SE;
	if ((rd(GCC_VOTE) & votes) != votes) {
		printf("nt36523: GCC clock votes not accepted (%#x)\n", rd(GCC_VOTE));
		return false;
	}
	for (int i = 0; i < 1000; i++) {
		if (nt36523_ahb_clock_ready(rd(GCC_QUP_M_AHB_CBCR)) &&
		    nt36523_ahb_clock_ready(rd(GCC_QUP_S_AHB_CBCR)) && !(rd(GCC_SE_CBCR) & CLOCK_OFF)) {
			return true;
		}
		sleep_us(10);
	}
	printf("nt36523: clocks stay off: %#x %#x %#x\n", rd(GCC_QUP_M_AHB_CBCR), rd(GCC_QUP_S_AHB_CBCR),
	    rd(GCC_SE_CBCR));
	return false;
}

#define NT_EVENT 0x2fe00
#define NT_CHUNK 0xfc00
#define NT_PARTS 256
static bool (*spi_transfer)(const uint8_t *, uint8_t *, uint32_t) = geni_transfer;
static uint8_t nt_tx[NT_CHUNK + 2], nt_rx[NT_CHUNK + 2];
static uint32_t max_x, max_y, flip;
static struct { bool down; uint32_t x, y; } contact[10];
struct nt_part { uint32_t bin, address, size, crc; };
static struct nt_part parts[NT_PARTS];
static unsigned part_count;
static bool cascade;

static uint32_t
nt_le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Transport errors get the same five attempts as Linux's CTP_SPI helpers. */
static bool
nt_transfer(const uint8_t *tx, uint8_t *rx, uint32_t length)
{
    for (unsigned i = 0; i < 5; i++) {
        if (spi_transfer(tx, rx, length)) { return true; }
    }
    return false;
}

static bool
nt_page(uint32_t address)
{
    uint8_t page[3] = { 0xff, address >> 15, address >> 7 };
    return nt_transfer(page, NULL, sizeof(page));
}

static bool
nt_write(uint32_t address, const uint8_t *data, uint32_t length)
{
    if (!length || length > NT_CHUNK || !nt_page(address)) { return false; }
    nt_tx[0] = (address & 0x7f) | 0x80;
    memcpy(nt_tx + 1, data, length);
    return nt_transfer(nt_tx, NULL, length + 1);
}

static bool
nt_byte(uint32_t address, uint8_t value)
{
    return nt_write(address, &value, 1);
}

static bool
nt_read(uint32_t address, uint8_t *data, uint32_t length)
{
    if (!length || length > 0x7fe || !nt_page(address)) { return false; }
    memset(nt_tx, 0, length + 2);
    nt_tx[0] = address & 0x7f;
    if (!nt_transfer(nt_tx, nt_rx, length + 2)) { return false; }
    memcpy(data, nt_rx + 2, length);
    return true;
}

static bool
nt_boot_reset(void)
{
    if (!nt_byte(WIRED->reset_address, 0x69)) { return false; }
    nt36523_sleep_ms(5);
    return !WIRED->fast_read_address || nt_byte(WIRED->fast_read_address, 0);
}

static bool
nt_identify(void)
{
    static const uint32_t addresses[] = { 0x3f004, 0x1f64e };
    uint8_t id[6];
    if (!nt_byte(0x7fff80, 0x5a)) { return false; }
    nt36523_sleep_ms(1);
    nt36523_sleep_ms(10);
    for (unsigned a = 0; a < 2; a++) {
        for (unsigned i = 0; i < 5; i++) {
            if (nt_boot_reset() && nt_read(addresses[a], id, sizeof(id)) &&
                id[3] == 0x23 && id[4] == 0x65 && id[5] == 3) { return true; }
            nt36523_sleep_ms(10);
        }
    }
    printf("nt36523: no matching chip ID\n");
    return false;
}

static bool
nt_part_valid(const struct nt_part *p, uint32_t length, bool crc_bank)
{
    if (p->size == 0) { return true; }
    return p->bin < length && p->size < length - p->bin &&
           p->address < 0x800000 && p->size < 0x800000 - p->address &&
           (!crc_bank || p->size <= 0x1ffff);
}

static bool
nt_descriptor(const uint8_t *fw, uint32_t length, uint32_t offset)
{
    if (offset > length || length - offset < 16 || part_count >= NT_PARTS) { return false; }
    struct nt_part p = { nt_le32(fw + offset + 8), nt_le32(fw + offset),
                        nt_le32(fw + offset + 4), nt_le32(fw + offset + 12) };
    if (!nt_part_valid(&p, length, false)) { return false; }
    parts[part_count++] = p;
    return true;
}

/* Validate everything before the download's first reset or SRAM write, including the encoded size's last byte.
 * Cascade's next-header descriptor is at E-16, rather than a recursively parsed second header.
 */
static bool
nt_parse(const uint8_t *fw, uint32_t length)
{
    uint32_t end = 0, header, limit, pos = 0x30;
    bool found_header = false;
    part_count = 0;
    if (length < 0x1000) { return false; }
    for (uint32_t sector = length / 0x1000; sector; sector--) {
        uint32_t e = sector * 0x1000;
        if (!memcmp(fw + e - 3, "NVT", 3) || !memcmp(fw + e - 3, "MOD", 3)) { end = e; break; }
    }
    if (!end || (unsigned)fw[end - 0x1000] + fw[end - 0xfff] != 255) { return false; }
    header = nt_le32(fw);
    cascade = (fw[0x20] & 2) != 0;
    if (header < 0x30 || header > length) { return false; }
    for (unsigned i = 0; i < 2; i++) {
        const uint8_t *p = fw + i * 12;
        parts[i] = (struct nt_part){ nt_le32(p), nt_le32(p + 4), nt_le32(p + 8), nt_le32(fw + 0x18 + i * 4) };
        if (!nt_part_valid(&parts[i], length, true) || parts[i].address > 0xffffff) { return false; }
    }
    part_count = 2;
    limit = cascade ? header / 2 : header;
    unsigned count = limit > 0x30 ? (limit - 0x30 + 15) / 16 : 0;
    if (cascade) { count++; }
    if (count > NT_PARTS - 2) { return false; }
    for (unsigned i = 0; i < count; i++) {
        if (!found_header) { pos = 0x30 + 16 * i; }
        else if (cascade) { pos = header - 16; }
        if (!nt_descriptor(fw, length, pos)) { return false; }
        const struct nt_part *p = &parts[part_count - 1];
        if (p->bin < header && p->size) { found_header = true; }
    }
    unsigned overlays = (fw[0x28] & 0x10) ? fw[0x28] & 15 : 0;
    for (unsigned i = 0; i < overlays; i++) {
        if (parts[1].bin > length || i * 16 > length - parts[1].bin ||
            !nt_descriptor(fw, length, parts[1].bin + i * 16)) { return false; }
    }
    return true;
}

static bool
nt_crc_bank(unsigned bank)
{
    const struct nt_part *p = &parts[bank];
    uint8_t a[3] = { p->address, p->address >> 8, p->address >> 16 };
    uint8_t s[3] = { p->size, p->size >> 8, (p->size >> 16) & 1 };
    uint8_t c[4] = { p->crc, p->crc >> 8, p->crc >> 16, p->crc >> 24 };
    return nt_write(bank ? 0x3f12c : 0x3f128, a, 3) &&
           nt_write(bank ? 0x3f130 : 0x3f118, s, 3) && nt_write(0x3f100 + bank * 4, c, 4);
}

static bool
nt_reset_state(uint8_t target)
{
    uint8_t state[5];
    unsigned tries = target == 0xa0 ? 11 : 51;
    for (unsigned i = 0; i < tries; i++) {
        if (!nt_read(NT_EVENT + 0x60, state, sizeof(state))) { return false; }
        if (state[0] >= target && state[0] <= 0xaf) { return true; }
        if (i + 1 < tries) { nt36523_sleep_ms(10); }
    }
    return false;
}

static bool
nt_download(const uint8_t *fw, uint32_t length)
{
    if (!nt_parse(fw, length)) { printf("nt36523: invalid firmware\n"); return false; }
    for (unsigned attempt = 0; attempt < 3; attempt++) {
        bool ok = nt_boot_reset() && nt_crc_bank(0) && nt_crc_bank(1);
        if (ok && cascade) { ok = nt_byte(0x3f7e8, 0x69); }
        for (unsigned i = 0; ok && i < part_count; i++) {
            const struct nt_part *p = &parts[i];
            if (!p->size) { continue; }
            uint32_t remaining = p->size + 1, offset = 0;
            while (ok && remaining) {
                uint32_t n = remaining < NT_CHUNK ? remaining : NT_CHUNK;
                ok = nt_write(p->address + offset, fw + p->bin + offset, n);
                offset += n;
                remaining -= n;
            }
        }
        if (ok && cascade) {
            uint8_t busy = 1;
            for (unsigned i = 0; i < 200; i++) {
                if (!nt_read(0x3f7f1, &busy, 1)) { ok = false; break; }
                if (!busy) { break; }
                nt36523_sleep_ms(1);
            }
            ok &= busy == 0;
        }
        uint8_t crc;
        if (ok && nt_read(0x3f30e, &crc, 1) && nt_byte(0x3f30e, crc | 0x80) &&
            nt_byte(NT_EVENT + 0x60, 0) && nt_byte(NT_EVENT + 0x50, 0xae) && nt_byte(0x3f10d, 1)) {
            nt36523_sleep_ms(5);
            if (nt_reset_state(0xa0)) { return true; }
        }
    }
    printf("nt36523: firmware download failed after three attempts\n");
    return false;
}

static bool
nt_fw_info(void)
{
    uint8_t info[38], project[2];
    for (unsigned i = 0; i < 4; i++) {
        if (!nt_read(NT_EVENT + 0x78, info, sizeof(info))) { continue; }
        if ((unsigned)info[0] + info[1] != 255) { continue; }
        max_x = (uint32_t)info[4] << 8 | info[5];
        max_y = (uint32_t)info[6] << 8 | info[7];
        if (!max_x || !max_y || max_x > 4095 || max_y > 4095) { return false; }
        if (!nt_read(NT_EVENT + 0x9a, project, 2) || !nt_page(NT_EVENT)) { return false; }
        printf("nt36523: firmware %#x type %#x, project %#x, range %ux%u\n",
            info[0], info[13], project[0] | project[1] << 8, max_x, max_y);
        return true;
    }
    printf("nt36523: invalid firmware information\n");
    return false;
}

static bool
nt_active_contacts(void)
{
    for (unsigned i = 0; i < 10; i++) {
        if (contact[i].down) { return true; }
    }
    return false;
}

static void
nt_release(void)
{
    for (unsigned i = 0; i < 10; i++) {
        if (contact[i].down) { hakios_touch_post(HAKIOS_TOUCH_UP, i, contact[i].x, contact[i].y); }
        contact[i].down = false;
    }
}

#ifdef HAKIOS_MMIO_TEST
void hakios_touch_activity(void) __attribute__((weak));
#else
void hakios_touch_activity(void);
#endif

static void
nt_touch_activity(void)
{
#ifdef HAKIOS_MMIO_TEST
    if (hakios_touch_activity == NULL) { return; }
#endif
    hakios_touch_activity();
}

/* A valid frame supplies the whole active set. Corrupt frames leave the previous set untouched. */
static bool
nt_report(const uint8_t *d)
{
    uint8_t sum = 0;
    uint16_t active = 0;
    bool boosted = false;
    for (unsigned i = 0; i < 65; i++) { sum += d[i]; }
    if (sum) { return false; }
    for (unsigned i = 0; i < 10; i++) {
        const uint8_t *r = d + i * 6;
        unsigned id = r[0] >> 3, status = r[0] & 7;
        if (!id || id > 10 || (status != 1 && status != 2)) { continue; }
        uint32_t x = (uint32_t)r[1] << 4 | r[3] >> 4, y = (uint32_t)r[2] << 4 | (r[3] & 15);
        if (x > max_x || y > max_y) { continue; }
        id--;
        if (active & (1u << id)) { continue; }
        active |= 1u << id;
        x = x * 65535 / max_x;
        y = y * 65535 / max_y;
        if (flip & 1) { x = 65535 - x; }
        if (flip & 2) { y = 65535 - y; }
        if (!contact[id].down) {
            if (!boosted) { nt_touch_activity(); boosted = true; }
            hakios_touch_post(HAKIOS_TOUCH_DOWN, id, x, y);
        } else if (contact[id].x != x || contact[id].y != y) {
            if (!boosted) { nt_touch_activity(); boosted = true; }
            hakios_touch_post(HAKIOS_TOUCH_MOVE, id, x, y);
        }
        contact[id].down = true;
        contact[id].x = x; contact[id].y = y;
    }
    for (unsigned i = 0; i < 10; i++) {
        if (contact[i].down && !(active & (1u << i))) {
            if (!boosted) { nt_touch_activity(); boosted = true; }
            hakios_touch_post(HAKIOS_TOUCH_UP, i, contact[i].x, contact[i].y);
            contact[i].down = false;
        }
    }
    return true;
}

/* Recovery markers precede the checksum in Linux's IRQ handler. */
static unsigned
nt_recovery(const uint8_t *d)
{
    bool esd = true, watchdog = true;
    for (unsigned i = 0; i < 6; i++) {
        esd &= d[i] == 0x77;
        watchdog &= d[i] == 0xfd || d[i] == 0xfe;
    }
    return esd ? 1 : watchdog ? 2 : 0;
}

static bool
nt_start(void)
{
    return nt_download(nt36523_fw, NT36523_FW_LENGTH) && nt_reset_state(0xa3) && nt_fw_info();
}

static uint32_t
nt_poll_interval_us(void)
{
    return nt_active_contacts() ? 1000 : 4000;
}

static bool
nt_game_mode(void)
{
    static const uint8_t command[2] = { 0x7a, 1 };
    nt36523_sleep_ms(35);
    return nt_write(NT_EVENT + 0x50, command, sizeof(command));
}

static bool
nt_ready(void)
{
    if (!nt_start()) { return false; }
    if (!nt_game_mode()) { printf("nt36523: game mode not accepted\n"); }
    return true;
}

static void
nt_thread(__unused void *parameter, __unused wait_result_t result)
{
    unsigned failures = 0, watchdog = 0, recoveries = 0, good_frames = 0, bad_frames = 0, idle_polls = 0;
    tlmm = ml_io_map(hakios_board()->pins.tlmm, TLMM_SIZE);
    gcc = ml_io_map(hakios_board()->clocks.gcc, GCC_SIZE);
    se = ml_io_map(WIRED->serial_engine, 0x4000);
    if (!tlmm || !gcc || !se || !clocks_on(WIRED->spi_hz)) { goto done; }
    const char *problem = geni_spi_init(WIRED->spi_hz);
    if (problem) { printf("nt36523: %s\n", problem); goto done; }
    unsigned pins[4] = { WIRED->data_in, WIRED->data_out, WIRED->clock, WIRED->chip_select };
    for (unsigned i = 0; i < 4; i++) { gpio_configure(pins[i], WIRED->bus_function[i], PULL_NONE, 6, false); }
    gpio_configure(WIRED->interrupt, 0, PULL_DOWN, 16, false);
    if (!nt_identify() || !nt_ready()) { goto done; }
    printf("nt36523: ten contacts, polling every %u us, game mode\n", nt_poll_interval_us());

    gpio_latch_falling(WIRED->interrupt);
    for (;;) {
        uint8_t d[65];
        if (hakios_display_dark()) {
            nt_release();
            hakios_display_wait_wake();
            gpio_latch_falling(WIRED->interrupt);
            idle_polls = 0;
            uint8_t st = 0;
            if (!nt_read(NT_EVENT + 0x60, &st, 1) || st < 0xa3 || st > 0xaf) {
                printf("nt36523: wake state %#x: starting the controller again\n", st);
                if (!nt_ready()) { break; }
                gpio_latch_falling(WIRED->interrupt);
                watchdog = failures = good_frames = bad_frames = 0;
            }
        }
        if (!gpio_latched(WIRED->interrupt) && gpio_get(WIRED->interrupt)) {
            if (++idle_polls >= 500) {
                idle_polls = 0;
                uint8_t st = 0;
                if (!nt_read(NT_EVENT + 0x60, &st, 1) || st < 0xa3 || st > 0xaf) {
                    printf("nt36523: idle state %#x: starting the controller again\n", st);
                    nt_release();
                    if (recoveries++ >= 3 || !nt_ready()) { break; }
                    gpio_latch_falling(WIRED->interrupt);
                    watchdog = failures = good_frames = bad_frames = 0;
                }
            }
            nt36523_sleep_us(nt_poll_interval_us());
            continue;
        }
        idle_polls = 0;
        bool ok = nt_read(NT_EVENT, d, sizeof(d));
        unsigned recovery = ok ? nt_recovery(d) : 0;
        watchdog = recovery == 2 ? watchdog + 1 : 0;
        bool reported = (!recovery && ok) ? nt_report(d) : false;
        if (!recovery && ok) {
            bad_frames = reported ? 0 : bad_frames + 1;
        }
        if (recovery == 1 || watchdog > 10 || bad_frames >= 25 || (!ok && ++failures >= 125)) {
            if (recoveries < 4) {
                printf("nt36523: %s: starting the controller again\n", recovery == 1 ? "its recovery frame" :
                    watchdog > 10 ? "its watchdog frames" : bad_frames >= 25 ? "bad checksums" : "the bus fails");
            }
            nt_release();
            if (recoveries++ >= 3 || !nt_ready()) { break; }
            gpio_latch_falling(WIRED->interrupt);
            watchdog = failures = good_frames = bad_frames = 0;
        } else if (!recovery && ok && reported) {
            failures = 0;
            if (recoveries > 0 && ++good_frames >= 50) {
                recoveries = 0;
                good_frames = 0;
            }
        }
        nt36523_sleep_us(nt_poll_interval_us());
    }
done:
    nt_release();
    printf("nt36523: touchscreen stopped\n");
    thread_terminate(current_thread());
}

void
hakios_nt36523_init(void)
{
    uint32_t enabled = 0;
    thread_t thread;
    /* boot-arg touchscreen=1 downloads firmware and posts contacts; touchscreen=2 only describes wiring. */
    if (!PE_parse_boot_argn("touchscreen", &enabled, sizeof(enabled)) || !enabled ||
        !hakios_board_has(HAKIOS_HAS_TOUCH_NT36523)) { return; }
    if (enabled == 2) {
        printf("nt36523: SPI %#x, IRQ gpio%u, software reset %#x, %u Hz; panel supplies power\n",
            WIRED->serial_engine, WIRED->interrupt, WIRED->reset_address, WIRED->spi_hz);
        return;
    }
    if (enabled != 1) { return; }
    if (!NT36523_FW_LENGTH) { printf("nt36523: no firmware; see tools/mk-nt36523-fw.py\n"); return; }
    if (!hakios_board()->pins.tlmm || !hakios_board()->clocks.gcc || !WIRED->serial_engine ||
        !WIRED->reset_address || !WIRED->spi_hz || WIRED->spi_hz > 9600000) {
        printf("nt36523: disabled: incomplete board wiring\n"); return;
    }
    /* touch_flip=N: bit 0 mirrors X, bit 1 mirrors Y in the controller coordinate space. */
    PE_parse_boot_argn("touch_flip", &flip, sizeof(flip));
    if (kernel_thread_start(nt_thread, NULL, &thread) == KERN_SUCCESS) { thread_deallocate(thread); }
    else { printf("nt36523: cannot start touchscreen thread\n"); }
}
