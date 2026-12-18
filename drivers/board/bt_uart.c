/*
 * Qualcomm Bluetooth on a QUP GENI UART: power, the UART, H4 identification and, a level further, the controller
 * handed to Darwin (board/bt_host.c: bluetoothd's service, nodes, Skywalk channel and kernel control), H4
 * packets either way through the UART. Before it is handed over it is given the firmware bluetooth { } names, the
 * phone's own patch and configuration (board/bt_qca.h); without them it runs what its ROM has.
 * Wiring and resource names come from bluetooth { } and the SoC file. Register layouts and HCI
 * framing: Linux drivers/tty/serial/qcom_geni_serial.c, drivers/soc/qcom/qcom-geni-se.c,
 * drivers/pinctrl/qcom/pinctrl-spmi-gpio.c and drivers/bluetooth/btqca.{c,h}.
 * Inspect before powering; refuse a non-UART SE, a busy engine, or an unsupported PMIC arbiter.
 */
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <sys/board/bt.h>
#include <sys/board/input.h>
#include <sys/errno.h>

#include "kernel.h"
#include "board.h"
#include "mmio.h"
#include "time.h"
#include "log.h"
#include "cmd_db.h"
#include "spmi.h"
#include "bt_hci.h"
#include "bt_qca.h"

/* Set when the Bluetooth bring-up thread has finished (either way): Wi-Fi waits for it before
 * re-voting the shared WCN3990 rails and RF clocks (they disturbed BT's firmware download). */
int hakios_bt_bringup_done;

static vm_offset_t se, gcc, tlmm, wrapper, db, rsc_base, enable_read, enable_write;
static bool returning, enable_changed, uart_changed, pins_changed, rcg_changed;
static uint32_t added_votes, rf_clock, saved_rcg[5], saved_pins[5], saved_enable_cfg, saved_enable_io;
static struct bt_supply {
	const char *name;
	unsigned mv;
	uint32_t address;
} supplies[9];
static unsigned supply_count, rails_added;
static const char *rf_clock_name;
static uint32_t uart_rate = 7372800;
static uint32_t saved_clock_select;
static unsigned uart_baud = 115200;
static uint8_t local_address[6];
enum {
	CHEROKEE_OPER_BAUD = 3000000,
	CHEROKEE_OPER_CLOCK = 96000000,
	DFS_LEVELS = 8,
	HCI_IBS_WAKE_ACK = 0xfc,
	HCI_IBS_WAKE_IND = 0xfd,
	HCI_IBS_SLEEP_IND = 0xfe,
	BT_DARK_POLL_US = 25000,
	BT_DARK_IBS_POLL_US = 250000,
};

#include "display_power.h"
static LCK_GRP_DECLARE(bt_uart_lck_grp, "board-bt-uart");
static LCK_MTX_DECLARE(bt_uart_tx_lock, &bt_uart_lck_grp);
static bool rf_added;
static bool ibs_asleep;
static uint32_t ibs_wake_acks;
#define W (&hakios_board()->bluetooth)
#define HAKIOS_TLMM tlmm
#include "tlmm.h"

/* RPMh's shared polling helper must spin, never sleep, when the other cores have been stopped. */
static void
bt_wait_us(uint32_t us)
{
	if (returning) {
		spin_us(us);
	} else {
		sleep_us(us);
	}
}
#define sleep_us bt_wait_us
#include "rpmh.h"
#undef sleep_us

#define SE(r) (se + (r))
#define RCG(r) (gcc + W->clock_source + (r))
#define VOTE (gcc + W->vote_register)
#define START (1u << 27)
#define UART_LOOPBACK_RX_TX (1u << 0)
#define UART_LOOPBACK_CTS_RTS (1u << 1)
#define UART_RFR_OPEN (1u << 7)
#define UART_MANUAL_RFR (1u << 31)
#define UART_RFR_NOT_READY (1u << 1)
#define UART_CTS_MASK (1u << 1)
#define S_ACTIVE (1u << 12)
#define M_DONE 1u
#define M_ERRORS 0x3300002eu
#define M_CANCELLED (1u << 4)
#define M_ABORTED (1u << 5)
#define S_ERRORS 0x3300002eu

static bool
rpmh_write(const uint32_t *address, const uint32_t *data, unsigned count)
{
	const char *problem;

	if (!returning) {
		hakios_rpmh_lock();
	}
	problem = hakios_rpmh_send_rsc(rsc_base, hakios_board()->rpmh.tcs_offset, address, data, count);
	if (!returning) {
		hakios_rpmh_unlock();
	}
	if (problem) {
		hakios_say("bt-uart: RPMh: %s\n", problem);
	}
	return problem == NULL;
}

static bool
pmic_write(uint8_t reg, uint8_t value)
{
	const char *problem;

	if (!returning) {
		hakios_spmi_lock();
	}
	problem = hakios_spmi_write(enable_write, reg, value);
	if (!returning) {
		hakios_spmi_unlock();
	}
	if (problem) {
		hakios_say("bt-uart: enable GPIO write %#x: %s\n", reg, problem);
	}
	return problem == NULL;
}

static bool
nabu_cherokee(void)
{
	return W->wcn3990 && !strcmp(hakios_board()->name, "nabu");
}

/* Every supply is resolved and type-checked before the first regulator vote. */
static bool
resources(void)
{
	const struct cmd_db_header *header = (const struct cmd_db_header *)db;
	uint32_t size = hakios_board()->rpmh.cmd_db_size;

	if (size < sizeof(*header) || !hakios_cmd_db_valid(header)) {
		hakios_say("bt-uart: invalid command database\n");
		return false;
	}
	supply_count = 0;

	bool nabu = nabu_cherokee();
	if (nabu) {
		supplies[supply_count++] = (struct bt_supply){ "ldoa1", 752, 0 };
	}
	for (unsigned i = 0; i < W->supply_count; i++) {
		if (!nabu || strcmp(W->supplies[i], "ldoa1")) {
			supplies[supply_count++] = (struct bt_supply){ W->supplies[i], W->supply_mv[i], 0 };
		}
	}
	for (unsigned i = 0; i < supply_count; i++) {
		struct bt_supply *s = &supplies[i];

		s->address = hakios_cmd_db_address(header, size, s->name);
		hakios_say("bt-uart: resource %s at %#x\n", s->name, s->address);
		if (((s->address >> 16) & 15) != CMD_DB_VRM) {
			hakios_say("bt-uart: resource is not VRM; stopping\n");
			return false;
		}
	}

	rf_clock_name = W->rf_clock ? W->rf_clock : nabu ? "rfclka2" : NULL;
	rf_clock = 0;
	if (rf_clock_name) {
		rf_clock = hakios_cmd_db_address(header, size, rf_clock_name);
		if (!rf_clock && !W->rf_clock) {
			hakios_say("bt-uart: RF clock %s absent from command database; proceeding without a clock vote\n",
			    rf_clock_name);
		} else if (((rf_clock >> 16) & 15) != CMD_DB_VRM) {
			hakios_say("bt-uart: RF clock %s at %#x: resource is not VRM; stopping\n", rf_clock_name, rf_clock);
			return false;
		}
	}
	return true;
}

static bool
clock_ready(unsigned index)
{
	uint32_t status = rd(gcc + W->clocks[index]);

	return !(status & (1u << 31)) ||
	       (index == 1 && nabu_cherokee() && (status & (1u << 1)) &&
	       W->votes[3] < 32 && (rd(VOTE) & (1u << W->votes[3])));
}

/* Verify all three branches before reading the UART engine. */
static bool
engine_clocked(void)
{
	for (unsigned i = 0; i < 3; i++) {
		if (!clock_ready(i)) {
			return false;
		}
	}
	return true;
}

static bool engine_looked_at;

/* The engine's own registers, read only while it is clocked (a read of a block whose clock is off can hang the bus):
 * a UART's, at rest */
static bool
engine_ready(void)
{
	uint32_t revision = rd(SE(0x68));

	engine_looked_at = true;
	hakios_say("bt-uart: GENI_FW_REVISION_RO %#x (protocol %u), QUP HW version %#x\n",
	    revision, (revision >> 8) & 0xff, rd(wrapper + 4));
	if (((revision >> 8) & 0xff) != 2) {
		hakios_say("bt-uart: SE protocol is not UART (2); stopping\n");
		return false;
	}
	if ((rd(SE(0x40)) & 0x1001) || (rd(SE(0x64)) & 1) || (rd(SE(0x800)) & 0xfffffff)) {
		hakios_say("bt-uart: SE busy, TX FIFO not empty or FIFO interface disabled; stopping\n");
		return false;
	}
	return true;
}

static bool
inspect(void)
{
	struct hakios_spmi arb = { 0 };
	bool mapped = W->enable_ppid && hakios_spmi_map(&arb);
	static const uint8_t regs[] = { 0x05, 0x40, 0x41, 0x42, 0x44, 0x45, 0x46 };

	hakios_say("bt-uart: %sSE %#llx wrapper %#llx\n", nabu_cherokee() ? "QUPv3 wrapper 2 S3 (SE13), " : "",
	    (unsigned long long)W->serial_engine, (unsigned long long)W->wrapper);
	hakios_say("bt-uart: GCC votes %#x, halt %#x %#x %#x; RCG cmd %#x cfg %#x\n", rd(VOTE),
	    rd(gcc + W->clocks[0]), rd(gcc + W->clocks[1]), rd(gcc + W->clocks[2]), rd(RCG(0)), rd(RCG(4)));
	for (unsigned i = 0; i < (W->sw_ctrl >= 0 ? 5u : 4u); i++) {
		unsigned pin = i == 4 ? W->sw_ctrl : W->uart_pins[i];

		saved_pins[i] = rd(GPIO_CFG(pin));
		hakios_say("bt-uart: gpio%u initial cfg %#x function %u level %u\n",
		    pin, saved_pins[i], (saved_pins[i] >> 2) & 15, gpio_get(pin));
	}
	if (!engine_clocked()) {
		hakios_say("bt-uart: the serial engine's clocks are off: its registers are read once they are on, not before\n");
	} else if (!engine_ready()) {
		return false;
	}
	if (W->enable_gpio >= 0) {
		saved_enable_cfg = rd(GPIO_CFG(W->enable_gpio));
		saved_enable_io = rd(GPIO_IO(W->enable_gpio));
		hakios_say("bt-uart: BT_EN gpio%d cfg %#x level %u\n",
		    W->enable_gpio, saved_enable_cfg, saved_enable_io & 1);
		return resources();
	}
	if (!W->enable_ppid) {
		return resources();
	}
	if (!mapped) {
		hakios_say("bt-uart: unsupported SPMI arbiter version %#x; stopping\n", arb.version);
		return false;
	}
	for (unsigned n = 0; n < arb.channels; n++) {
		if (SPMI_ID_OF(hakios_spmi_channel_map(&arb, n)) == W->enable_ppid &&
		    hakios_spmi_channel_owner(&arb, n) == arb.system) {
			enable_read = hakios_spmi_observer(&arb, n);
			enable_write = hakios_spmi_map_write(n);
			break;
		}
	}
	if (!enable_read || !enable_write) {
		hakios_say("bt-uart: no owned enable GPIO channel for PPID %#x\n", W->enable_ppid);
		return false;
	}
	for (unsigned i = 0; i < sizeof(regs); i++) {
		uint8_t value = 0;
		const char *problem;

		hakios_spmi_lock();
		problem = hakios_spmi_read(enable_read, regs[i], &value, 1);
		hakios_spmi_unlock();
		if (problem) {
			hakios_say("bt-uart: enable GPIO read: %s\n", problem);
			return false;
		}
		hakios_say("bt-uart: enable GPIO reg %#x = %#x\n", regs[i], value);

		if (i == 0 && (value < 0x10 || value > 0x13)) {
			hakios_say("bt-uart: enable GPIO is not LV/MV; stopping\n");
			return false;
		}
	}
	return resources();
}

static vm_offset_t
pmic_observer(const struct hakios_spmi *arb, uint16_t ppid)
{
	for (unsigned n = 0; ppid && n < arb->channels; n++) {
		if (SPMI_ID_OF(hakios_spmi_channel_map(arb, n)) == ppid) {
			return hakios_spmi_observer(arb, n);
		}
	}
	return 0;
}

static void
nabu_s4a_state(const struct hakios_spmi *arb)
{
	const uint16_t ppid = 0x11d;
	vm_offset_t observer = pmic_observer(arb, ppid);
	uint8_t type[2] = { 0 }, status, control[8];
	const char *error = "no observer channel";

	if (observer) {
		hakios_spmi_lock();
		error = hakios_spmi_read(observer, 4, type, sizeof(type));
		if (!error && (type[0] != 3 || type[1] != 0x0a)) {
			error = "unexpected peripheral type";
		}
		if (!error) {
			error = hakios_spmi_read(observer, 8, &status, 1);
		}
		if (!error) {
			error = hakios_spmi_read(observer, 0x40, control, sizeof(control));
		}
		hakios_spmi_unlock();
	}
	if (error) {
		hakios_say("bt-uart: S4A fixed 1800 mV rail, PPID %#x readback unavailable (%s, type %#x/%#x)\n",
		    ppid, error, type[0], type[1]);
		return;
	}
	unsigned mv = control[0] | control[1] << 8;
	hakios_say("bt-uart: S4A fixed 1800 mV rail, PPID %#x set %u mV status %#x enable %#x (%s)\n",
	    ppid, mv, status, control[6], (status & control[6] & 0x80) && mv == 1800 ? "in regulation" : "unexpected state");
}

static bool
cherokee_rails_ready(void)
{
	static const struct { const char *name; uint16_t ppid; } ldos[] = {
		{ "ldoa1", 0x140 }, { "ldoa7", 0x146 }, { "ldoc2", 0x541 }, { "ldoc11", 0x54a },
	};
	struct hakios_spmi arb = { 0 };
	bool ready = true;

	if (!hakios_spmi_map(&arb)) {
		hakios_say("bt-uart: PMIC arbiter unavailable; S4A and LDO states unknown\n");
		return true;
	}
	nabu_s4a_state(&arb);
	for (unsigned i = 0; i < supply_count; i++) {
		const struct bt_supply *s = &supplies[i];
		uint16_t ppid = 0;
		vm_offset_t observer = 0;
		uint8_t type[2], status, control[8];
		const char *error = "no observer channel";
		unsigned mv = 0;
		bool regulated = false;

		for (unsigned n = 0; n < sizeof(ldos) / sizeof(ldos[0]); n++) {
			if (!strcmp(s->name, ldos[n].name)) {
				ppid = ldos[n].ppid;
				break;
			}
		}
		observer = pmic_observer(&arb, ppid);
		if (observer) {
			hakios_spmi_lock();
			error = hakios_spmi_read(observer, 4, type, sizeof(type));
			hakios_spmi_unlock();
			if (!error && (type[0] != 4 ||
			    (type[1] != 0x42 && type[1] != 0x6b && type[1] != 0x6c && type[1] != 0x73 && type[1] != 0x7d))) {
				hakios_say("bt-uart: supply %s PPID %#x readback unavailable (type %#x subtype %#x)\n",
				    s->name, ppid, type[0], type[1]);
				continue;
			}
		}
		for (unsigned tries = 0; !error && tries < 20; tries++) {
			hakios_spmi_lock();
			error = hakios_spmi_read(observer, 8, &status, 1);
			if (!error) {
				error = hakios_spmi_read(observer, 0x40, control, sizeof(control));
			}
			hakios_spmi_unlock();
			if (error) {
				break;
			}
			mv = control[0] | control[1] << 8;
			regulated = (status & control[6] & 0x80) && mv == s->mv;
			if (regulated) {
				break;
			}
			sleep_ms(1);
		}
		if (error) {
			hakios_say("bt-uart: supply %s PPID %#x readback unavailable (%s)\n", s->name, ppid, error);
			continue;
		}
		hakios_say("bt-uart: supply %s PPID %#x %u mV status %#x enable %#x (%s)\n",
		    s->name, ppid, mv, status, control[6], regulated ? "in regulation" : "not ready");
		ready &= regulated;
	}
	return ready;
}

static bool
power_on(void)
{
	for (unsigned i = 0; i < supply_count; i++) {
		const struct bt_supply *s = &supplies[i];
		uint32_t address[] = { s->address, s->address + 4, s->address + 8 };
		uint32_t value[] = { s->mv, 1, 7 };

		rails_added = i + 1;
		if (!rpmh_write(address, value, (s->name[0] == 'L' || !strncmp(s->name, "ldo", 3)) ? 3 : 2)) {
			hakios_say("bt-uart: supply %s enable vote failed\n", s->name);
			return false;
		}
		hakios_say("bt-uart: supply %s %u mV enable vote acknowledged\n", s->name, s->mv);
	}
	if (rf_clock) {
		uint32_t address = rf_clock + 4, value = 1;

		rf_added = true;
		if (!rpmh_write(&address, &value, 1)) {
			hakios_say("bt-uart: RF clock %s enable vote failed\n", rf_clock_name);
			return false;
		}
		hakios_say("bt-uart: RF clock %s enable vote acknowledged (RPMh %#x)\n", rf_clock_name, address);
	}
	sleep_ms(5);

	if (W->enable_gpio < 0 && !W->enable_ppid) {
		if (nabu_cherokee() && !cherokee_rails_ready()) {
			return false;
		}
	} else {
		enable_changed = true;
		hakios_say("bt-uart: BT_EN low for 10 ms\n");
		if (W->enable_gpio >= 0) {
			const char *soc = hakios_board()->soc;
			uint32_t ownership = soc && !strcmp(soc, "sm8150") ? sm8150_gpio_ownership(saved_enable_cfg) : 0;
			uint32_t cfg = (saved_enable_cfg & ~CFG_GPIO_MASK) | ownership | PULL_DOWN | CFG_OUTPUT;
			gpio_set(W->enable_gpio, false);
			wr(GPIO_CFG(W->enable_gpio), cfg);
			uint32_t mask = CFG_GPIO_MASK | ownership;
			if ((rd(GPIO_CFG(W->enable_gpio)) & mask) != (cfg & mask)) {
				hakios_say("bt-uart: BT_EN gpio%d output configuration failed\n", W->enable_gpio);
				return false;
			}
		} else if (!pmic_write(0x44, 0) || !pmic_write(0x40, 1) || !pmic_write(0x46, 0x80)) {
			return false;
		}
		sleep_ms(10);
		if (nabu_cherokee() && !cherokee_rails_ready()) {
			return false;
		}
		if (W->enable_gpio >= 0) {
			gpio_set(W->enable_gpio, true);
		} else if (!pmic_write(0x44, 0x80)) {
			return false;
		}
		if (W->enable_gpio < 0) {
			hakios_say("bt-uart: BT_EN high\n");
		}
	}
	if (W->sw_ctrl >= 0) {
		pins_changed = true;
		gpio_configure(W->sw_ctrl, 0, PULL_NONE, 2, false);
		for (unsigned i = 0; i < 200 && !gpio_get(W->sw_ctrl); i++) {
			sleep_ms(1);
		}
		hakios_say("bt-uart: sw-ctrl %s after wait (200 ms maximum)\n", gpio_get(W->sw_ctrl) ? "high" : "low");
	}
	sleep_ms(100);
	if (W->enable_gpio >= 0) {
		uint32_t state = rd(GPIO_IO(W->enable_gpio));
		hakios_say("bt-uart: BT_EN gpio%d cfg=%#x latch=%u pad=%u after settling\n",
		    W->enable_gpio, rd(GPIO_CFG(W->enable_gpio)), !!(state & IO_LATCH), !!(state & IO_PAD));
		if (!(state & IO_LATCH) || (W->wcn3990 && !(state & IO_PAD))) {
			return false;
		}
	}
	return true;
}

static bool
wait_clear(vm_offset_t address, uint32_t mask, unsigned tries)
{
	for (unsigned i = 0; i < tries; i++) {
		if (!(rd(address) & mask)) {
			return true;
		}
		bt_wait_us(10);
	}
	return false;
}

static unsigned
dfs_clock_rate(unsigned index)
{
	uint32_t cfg = rd(RCG(0x1c + 4 * index));
	uint64_t rate;

	switch ((cfg >> 8) & 7) {
	case 0: rate = 19200000; break;
	case 1: rate = 600000000; break;
	case 6: rate = 300000000; break;
	default: return 0;
	}
	unsigned hid = cfg & 31;
	unsigned divisor = hid ? hid + 1 : 2;
	unsigned mode = (cfg >> 12) & 3;

	rate *= 2;
	if (mode == 2) {
		unsigned m = rd(RCG(0x5c + 4 * index)) & 0xffff;
		unsigned n = ((~rd(RCG(0x9c + 4 * index))) & 0xffff) + m;

		if (!m || n > 0xffff) {
			return 0;
		}
		rate *= m;
		divisor *= n;
	} else if (mode != 0) {
		return 0;
	}
	return rate % divisor == 0 ? (unsigned)(rate / divisor) : 0;
}

static bool
clocks_on(void)
{
	uint32_t mask = 0;

	for (unsigned i = 0; i < 5; i++) {
		if (W->votes[i] < 32) {
			mask |= 1u << W->votes[i];
		}
	}
	added_votes = mask & ~rd(VOTE);
	wr(VOTE, rd(VOTE) | mask);
	for (unsigned i = 0; i < 3; i++) {
		unsigned tries = 1000;
		while (!clock_ready(i) && --tries != 0) {
			bt_wait_us(10);
		}
		if (tries == 0) {
			hakios_say("bt-uart: GCC clock %u stays off (CBCR %#x votes %#x)\n",
			    i, rd(gcc + W->clocks[i]), rd(VOTE));
			return false;
		}
	}

	if ((W->qca6390 || W->wcn3990) && (rd(RCG(0x14)) & 1)) {
		uint32_t cfg = rd(RCG(0x1c));
		unsigned rate = dfs_clock_rate(0);

		if ((cfg & 31) == 0 || (cfg & 0x3700) != 0x2600 || !rate || rate % 3686400 != 0) {
			hakios_say("bt-uart: unsupported DFS level 0 (cfg %#x, source %u Hz)\n", cfg, rate);
			return false;
		}
		uart_rate = rate;
		hakios_say("bt-uart: GCC clocks on, DFS level 0 source %u Hz\n", uart_rate);
		return true;
	}
	if (!wait_clear(RCG(0), 1, 500)) {
		hakios_say("bt-uart: RCG already busy\n");
		return false;
	}
	for (unsigned i = 0; i < 5; i++) {
		saved_rcg[i] = rd(RCG(4 * i));
	}
	rcg_changed = true;

	wr(RCG(8), 384);
	wr(RCG(12), (~(15625u - 384)) & 0xffff);
	wr(RCG(16), (~15625u) & 0xffff);
	wr(RCG(4), 1 | (6 << 8) | (2 << 12));
	wr(RCG(0), rd(RCG(0)) | 1);
	if (!wait_clear(RCG(0), 1, 500)) {
		hakios_say("bt-uart: RCG update timed out\n");
		return false;
	}
	hakios_say("bt-uart: GCC clocks on, SE source 7372800 Hz\n");
	return true;
}

static bool
uart_pins_on(void)
{
	static const char *const signal[] = { "CTS", "RTS", "TX", "RX" };

	pins_changed = true;
	for (unsigned i = 0; i < 4; i++) {
		unsigned pin = W->uart_pins[i];
		unsigned pull = PULL_NONE;

		if ((W->qca6390 || W->wcn3990) && i == 1) {
			pull = PULL_DOWN;
		} else if ((W->qca6390 || W->wcn3990) && i == 2) {
			pull = PULL_UP;
		}
		uint32_t mask = CFG_GPIO_MASK;
		uint32_t cfg = CFG_FUNCTION(W->uart_function) | pull;
		if (nabu_cherokee()) {
			uint32_t ownership = sm8150_gpio_ownership(saved_pins[i]);
			cfg |= ownership;
			mask |= ownership;
		}
		wr(GPIO_CFG(pin), (saved_pins[i] & ~mask) | cfg);
		uint32_t actual = rd(GPIO_CFG(pin));
		hakios_say("bt-uart: active gpio%u %s cfg %#x function %u\n", pin, signal[i], actual, (actual >> 2) & 15);
		if ((actual & mask) != cfg) {
			hakios_say("bt-uart: gpio%u UART pin configuration failed (expected masked cfg %#x)\n", pin, cfg);
			return false;
		}
	}
	return true;
}

static void
uart_flow(bool flow)
{
	wr(SE(0x25c), flow ? 0 : UART_CTS_MASK);
	if (W->wcn3990 && !flow) {
		wr(SE(0x2ac), UART_MANUAL_RFR);
		bt_wait_us(10);
		wr(SE(0x2ac), UART_MANUAL_RFR | UART_RFR_NOT_READY);
	} else {
		wr(SE(0x2ac), 0);
	}
}

static bool
uart_configure(unsigned sampling, bool flow, unsigned baud, uint32_t loopback, bool hold_rts, unsigned clock_index,
    bool start_rx)
{
	uint32_t depth = (rd(SE(0xe24)) >> 16) & 0x3f;
	unsigned div = uart_rate / (baud * sampling);

	if (div == 0 || div > 0xfff || uart_rate % (baud * sampling) != 0) {
		return false;
	}

	if (depth < 4 || ((rd(SE(0xe24)) >> 24) & 0x3f) != 32) {
		hakios_say("bt-uart: unsupported TX FIFO geometry %#x\n", rd(SE(0xe24)));
		return false;
	}
	uint32_t rx_depth = (rd(SE(0xe28)) >> 16) & 0x3f;

	if (rx_depth < 4) {
		hakios_say("bt-uart: unsupported RX FIFO geometry\n");
		return false;
	}
	if (!uart_changed && !rcg_changed) {
		saved_clock_select = rd(SE(0x7c));
	}
	uart_changed = true;
	wr(SE(0xe18), 0);
	wr(SE(0x618), 0xffffffff);
	wr(SE(0x648), 0xffffffff);
	wr(SE(0xc44), 0xffffffff);
	wr(SE(0xd44), 0xffffffff);
	wr(SE(0x28), rd(SE(0x28)) | 0x7f);
	wr(SE(0xe30), rd(SE(0xe30)) | 0xf);
	wr(SE(0x24), 0x7f);
	wr(SE(0x20), 1);
	wr(SE(0x258), rd(SE(0x258)) & ~1u);
	wr(SE(0x810), rx_depth - 3);
	wr(SE(0x814), rx_depth - 2);
	wr(SE(0x80c), 0);
	wr(SE(0xe1c), 0xf);
	wr(SE(0x614), 0x7fc0007f);
	wr(SE(0x644), 0x7fc0007f);
	wr(SE(0x22c), loopback);
	if (hold_rts) {
		wr(SE(0x25c), 0);
	} else {
		uart_flow(flow);
	}
	wr(SE(0x268), 8);
	wr(SE(0x26c), 0);
	wr(SE(0x280), 0);
	wr(SE(0x28c), 8);
	wr(SE(0x294), 160);
	wr(SE(0x2a4), 0);
	wr(SE(0x2a8), 0);

	wr(SE(0x260), 0x0004380e);
	wr(SE(0x264), 0x000c3e0e);
	wr(SE(0x284), 0x0004380e);
	wr(SE(0x288), 0x000c3e0e);
	wr(SE(0x254), 0);
	wr(SE(0x7c), clock_index);
	wr(SE(0x48), (div << 4) | 1);
	wr(SE(0x4c), (div << 4) | 1);
	if (start_rx) {
		wr(SE(0x630), START | (W->wcn3990 && flow ? UART_RFR_OPEN : 0));
	}
	uart_baud = baud;
	hakios_say("bt-uart: UART %u 8N1, %s, sampling %u divider %u%s\n", baud, flow ? "CTS/RTS" : "no flow control",
	    sampling, div, start_rx ? ", RX started" : ", TX only");
	return true;
}

static bool
uart_init(unsigned sampling, bool flow, unsigned baud, uint32_t loopback)
{
	return uart_configure(sampling, flow, baud, loopback, false, 0, true);
}

static bool
uart_init_tx(unsigned sampling, bool flow, unsigned baud, uint32_t loopback)
{
	return uart_configure(sampling, flow, baud, loopback, false, 0, false);
}

/*
 * A transmit that went wrong part way (the FIFO stayed full, an error, no done): the engine's command cancelled, or
 * aborted when it will not cancel, and its interrupts taken, so that the next command starts on an engine at rest --
 * not on one still busy with this one, whose words would go out as the rest of it. false.
 */
static bool
transmit_failed(void)
{
	wr(SE(0x604), 1u << 2);
	for (unsigned i = 0; i < 100 && !(rd(SE(0x610)) & M_CANCELLED); i++) {
		sleep_us(10);
	}
	if (!(rd(SE(0x610)) & M_CANCELLED)) {
		wr(SE(0x604), 1u << 1);
		for (unsigned i = 0; i < 100 && !(rd(SE(0x610)) & M_ABORTED); i++) {
			sleep_us(10);
		}
	}
	wr(SE(0x618), 0xffffffff);
	return false;
}

static bool
transmit_observed(const uint8_t *bytes, unsigned length, bool *tx_low)
{
	uint32_t depth = (rd(SE(0xe24)) >> 16) & 0x3f;

	wr(SE(0x618), 0xffffffff);
	wr(SE(0x270), length);
	wr(SE(0x600), START);

	const unsigned step = uart_baud == CHEROKEE_OPER_BAUD ? 10 : 100;
	for (unsigned i = 0; i < length; i += 4) {
		uint32_t word = 0;

		for (unsigned j = 0; j < 4 && i + j < length; j++) {
			word |= (uint32_t)bytes[i + j] << (8 * j);
		}
		if ((rd(SE(0x800)) & 0xfffffff) >= depth) {
			uint64_t fifo_deadline = now_us() + 500000;
			for (unsigned tries = 0; (rd(SE(0x800)) & 0xfffffff) >= depth; tries++) {
				if (tries >= 100000 || now_us() >= fifo_deadline) {
					hakios_say("bt-uart: TX FIFO stays full\n");
					return transmit_failed();
				}
				sleep_us(step);
			}
		}
		wr(SE(0x700), word);
	}
	if (tx_low != NULL) {
		for (unsigned i = 0; i < 100; i++) {
			if (!gpio_get(W->uart_pins[2])) {
				*tx_low = true;
				break;
			}
			spin_us(2);
		}
	}

	uint64_t done_deadline = now_us() + 500000 + (uint64_t)length * (uart_baud == CHEROKEE_OPER_BAUD ? 50 : 200);
	for (unsigned i = 0; i < 200000; i++) {
		uint32_t status = rd(SE(0x610));

		if (status & M_ERRORS) {
			hakios_say("bt-uart: TX error %#x\n", status);
			return transmit_failed();
		}
		if (status & M_DONE) {
			wr(SE(0x618), status);
			return true;
		}
		if (now_us() >= done_deadline) {
			break;
		}
		sleep_us(step);
	}
	hakios_say("bt-uart: TX timed out\n");
	return transmit_failed();
}

static bool
transmit(const uint8_t *bytes, unsigned length)
{
	return transmit_observed(bytes, length, NULL);
}

static bool
cherokee_pulse(uint8_t pulse, unsigned baud)
{
	bool idle_high = gpio_get(W->uart_pins[2]), tx_low = false;

	for (unsigned i = 0; i < 5; i++) {
		sleep_ms(1);
		idle_high &= gpio_get(W->uart_pins[2]);
	}
	hakios_say("bt-uart: gpio%u TX idle %s during 5 ms guard, CTS bypassed, RFR manual %#x, RFR_N=%u\n",
	    W->uart_pins[2], idle_high ? "high" : "low observed", rd(SE(0x2ac)), gpio_get(W->uart_pins[1]));
	if (!transmit_observed(&pulse, 1, &tx_low)) {
		return false;
	}
	bool idle_after = gpio_get(W->uart_pins[2]);
	uart_flow(true);
	hakios_say("bt-uart: Cherokee power-%s pulse %#x at %u baud, gpio%u TX low sampled=%u idle after=%u\n",
	    pulse == 0xc0 ? "off" : "on", pulse, baud, W->uart_pins[2], tx_low, idle_after);
	return true;
}

/* Keep unused bytes of a FIFO word, including when two H4 events share that word. */
static uint32_t rx_word;
static unsigned rx_left;
static bool uart_handed_off;
static int controller_send(const uint8_t *h4, unsigned length);

/*
 * A byte from the controller: one the FIFO's last word still holds whatever the time, else one that comes before
 * DEADLINE. (The deadline is the wait's measure: a count of tries was, and gave up after half a second whatever the
 * deadline said. The tries left are a backstop for a clock that does not move.)
 */
static bool
receive_byte_poll(uint8_t *byte, uint64_t deadline, unsigned poll_us)
{
	static unsigned said;

	for (unsigned tries = 0; tries < 1000000; tries++) {
		uint32_t irq;

		if (rx_left) {
			*byte = (uint8_t)rx_word;
			rx_word >>= 8;
			rx_left--;
			return true;
		}
		irq = rd(SE(0x640));

		if (irq) {
			wr(SE(0x648), irq);
			if (irq & S_ERRORS) {
				hakios_say("bt-uart: RX error %#x\n", irq);
				return false;
			}
		}
		if (!rx_left) {
			uint32_t status = rd(SE(0x804)), words = status & 0x1ffffff;

			if (words) {
				rx_left = 4;
				if (words == 1 && (status & (1u << 31))) {
					unsigned valid = (status >> 28) & 7;

					if (valid > 4) {
						(void)rd(SE(0x780));
						rx_left = 0;
						if (said++ < 4) {
							hakios_say("bt-uart: the RX FIFO's last word said to hold %u bytes of 4: thrown away\n",
							    valid);
						}
						continue;
					}
					rx_left = valid ? valid : 4;
				}
				rx_word = rd(SE(0x780));
				continue;
			}
		}
		if (now_us() >= deadline) {
			return false;
		}
		if (poll_us >= 1000 && hakios_audio_busy()) {
			poll_us = 200;
		}
		if (poll_us >= 1000 && hakios_audio_idle_dark()) {
			hakios_audio_idle_sleep_ms(poll_us / 1000);
		} else {
			sleep_us(poll_us);
		}
	}
	return false;
}

static bool
receive_byte(uint8_t *byte, uint64_t deadline)
{
	return receive_byte_poll(byte, deadline, uart_baud == CHEROKEE_OPER_BAUD ? 10 : 100);
}

static bool
receive_type_poll(uint8_t *type, uint64_t deadline, unsigned poll_us)
{
	static bool sleep_logged;

	for (unsigned i = 0; i < 32 && receive_byte_poll(type, deadline, poll_us); i++) {
		if (!W->wcn3990 || (*type != HCI_IBS_SLEEP_IND && *type != HCI_IBS_WAKE_IND && *type != HCI_IBS_WAKE_ACK)) {
			return true;
		}
		if (*type == HCI_IBS_WAKE_IND) {
			static const uint8_t wake_ack = HCI_IBS_WAKE_ACK;

			__atomic_store_n(&ibs_asleep, false, __ATOMIC_RELEASE);
			bool sent = uart_handed_off ? controller_send(&wake_ack, sizeof(wake_ack)) == 0 :
			    transmit(&wake_ack, sizeof(wake_ack));

			if (!sent) {
				hakios_say("bt-uart: Qualcomm IBS wake acknowledgement failed\n");
				return false;
			}
		} else if (*type == HCI_IBS_WAKE_ACK) {
			__atomic_store_n(&ibs_asleep, false, __ATOMIC_RELEASE);
			__atomic_fetch_add(&ibs_wake_acks, 1, __ATOMIC_RELEASE);
		} else if (*type == HCI_IBS_SLEEP_IND) {
			__atomic_store_n(&ibs_asleep, true, __ATOMIC_RELEASE);
			if (!sleep_logged) {
				sleep_logged = true;
				hakios_say("bt-uart: Qualcomm IBS sleep indication\n");
			}
		}
	}
	return false;
}

static bool
receive_type(uint8_t *type, uint64_t deadline)
{
	return receive_type_poll(type, deadline, uart_baud == CHEROKEE_OPER_BAUD ? 10 : 100);
}

/* What the engine and its lines say, for a log read afterwards. */
static void
uart_state(const char *when)
{
	hakios_say("bt-uart: %s: M_IRQ %#x S_IRQ %#x TX FIFO %#x RX FIFO %#x status %#x; RCG cfg %#x m %#x n %#x d %#x; "
	    "lines CTS %u RFR %u TX %u RX %u\n", when, rd(SE(0x610)), rd(SE(0x640)), rd(SE(0x800)), rd(SE(0x804)),
	    rd(SE(0x40)), rd(RCG(4)), rd(RCG(8)), rd(RCG(12)), rd(RCG(16)), gpio_get(W->uart_pins[0]),
	    gpio_get(W->uart_pins[1]), gpio_get(W->uart_pins[2]), gpio_get(W->uart_pins[3]));
}

/* Stop the read command and empty the receive FIFO, so the next configuration starts clean. */
static bool
wait_rx_idle(unsigned tries)
{
	for (unsigned i = 0; i < tries; i++) {
		for (unsigned n = 0; n < 64 && (rd(SE(0x804)) & 0x1ffffff); n++) {
			(void)rd(SE(0x780));
		}
		if (!(rd(SE(0x40)) & S_ACTIVE)) {
			return true;
		}
		bt_wait_us(10);
	}
	return !(rd(SE(0x40)) & S_ACTIVE);
}

static bool
uart_stop_rx(void)
{
	if (rd(SE(0x40)) & S_ACTIVE) {
		wr(SE(0x634), 1u << 2);
		if (!wait_rx_idle(2000)) {
			wr(SE(0x634), 1u << 1);
			if (!wait_rx_idle(2000)) {
				hakios_say("bt-uart: RX cancel and abort timed out\n");
				return false;
			}
			wr(SE(0x20), 1);
			hakios_say("bt-uart: RX abort completed after cancel timeout\n");
		}
	}
	for (unsigned i = 0; i < 64 && (rd(SE(0x804)) & 0x1ffffff); i++) {
		(void)rd(SE(0x780));
	}
	wr(SE(0x648), 0xffffffff);
	rx_word = 0;
	rx_left = 0;
	return true;
}

/* The engine's own loopback. Restart the receiver for the legacy H4 probe. */
static bool
uart_loopback(bool required)
{
	static const uint8_t probe[] = { 0x55, 0xa5, 0x0f, 0xf0, 0x3c };
	uint8_t back[sizeof(probe)];
	uint64_t deadline;
	unsigned got = 0;

	if (transmit(probe, sizeof(probe))) {
		deadline = now_us() + 100000;
		while (got < sizeof(probe) && receive_byte(&back[got], deadline)) {
			got++;
		}
	}
	bool same = got == sizeof(probe) && !memcmp(back, probe, sizeof(probe));

	hakios_say("bt-uart: loopback: %u of %u bytes back%s\n", got, (unsigned)sizeof(probe),
	    same ? ", the same" : "");
	bool stopped = uart_stop_rx();
	wr(SE(0x22c), 0);
	if (!stopped) {
		return false;
	}
	if (required) {
		if (!same) {
			uart_state("GENI TX/RX loopback failed before BT_EN");
		}
		return same;
	}
	wr(SE(0x2ac), 0);
	wr(SE(0x630), START);
	return true;
}

static bool
nabu_uart_loopback(unsigned sampling)
{
	unsigned tx_pin = W->uart_pins[2];
	uint32_t ownership = sm8150_gpio_ownership(saved_pins[2]);
	uint32_t mask = CFG_GPIO_MASK | ownership, cfg = ownership | PULL_UP;

	pins_changed = true;
	wr(GPIO_CFG(tx_pin), (saved_pins[2] & ~mask) | cfg);
	if ((rd(GPIO_CFG(tx_pin)) & mask) != cfg) {
		hakios_say("bt-uart: could not isolate gpio%u TX for GENI loopback\n", tx_pin);
		return false;
	}
	hakios_say("bt-uart: testing GENI TX/RX loopback with gpio%u TX isolated, four LSB-first bytes per FIFO word\n", tx_pin);
	return uart_init(sampling, false, 115200, UART_LOOPBACK_RX_TX) && uart_loopback(true);
}

static uint32_t
little32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t controller_rom;
static uint32_t controller_product, controller_soc;

static uint16_t
cherokee_patch_rom(void)
{
	if (controller_soc == 0x40010224 && controller_rom == 0x1001) {
		return 0x0201;
	}
	return controller_rom;
}

static bool
version_event(const uint8_t *event, unsigned length)
{
	unsigned offset;

	if (length >= 21 && event[1] == 0x0e && event[4] == 0 && event[5] == 0xfc &&
	    event[6] == 0 && event[7] == 0x19 && event[8] >= 12) {
		offset = 9;
	} else if (length >= 18 && event[1] == 0xff && event[3] == 0 && event[4] == 0x19 && event[5] >= 12) {
		offset = 6;
	} else if (length >= 5 && event[1] == 0xff && event[3] == 0 && (event[4] == 2 || event[4] == 0x19)) {
		offset = 5;
	} else if (length >= 7 && event[1] == 0x0e && event[4] == 0 && event[5] == 0xfc && event[6] == 0) {
		offset = 7;
	} else {
		return false;
	}
	if (length < offset + 12) {
		hakios_say("bt-uart: version response too short (%u bytes)\n", length);
		return false;
	}
	const uint8_t *p = event + offset;

	hakios_say("bt-uart: product id %#x, patch version %#x, ROM version %#x, SoC id %#x\n",
	    little32(p), p[4] | p[5] << 8, p[6] | p[7] << 8, little32(p + 8));
	if (W->qca6390 && (little32(p) != 0x10 || (p[6] | p[7] << 8) != 0x0200 || little32(p + 8) != 0x400a0200)) {
		hakios_say("bt-uart: controller is not Hastings 2.0; refusing ht firmware\n");
		return false;
	}
	controller_product = little32(p);
	controller_rom = p[6] | p[7] << 8;
	controller_soc = little32(p + 8);
	return true;
}

/* One H4 event from the controller by DEADLINE, into EVENT (258 bytes), logged when SAID: its length; 0 when none
 * came in time; -1 when what came is not an event. */
static int
receive_event(uint8_t *event, uint64_t deadline, bool said)
{
	unsigned length = 3;

	for (unsigned i = 0; i < length; i++) {
		if (!(i == 0 ? receive_type(&event[i], deadline) : receive_byte(&event[i], deadline))) {
			return 0;
		}
		if (i == 0 && event[0] != 4) {
			hakios_say("bt-uart: unexpected H4 packet type %#x\n", event[0]);
			return -1;
		}
		if (i == 2) {
			length += event[2];
		}
	}

	for (unsigned i = 0; said && i < length; i += 16) {
		char line[16 * 3 + 1];
		unsigned at = 0;

		for (unsigned j = i; j < length && j < i + 16; j++) {
			at += (unsigned)snprintf(line + at, sizeof(line) - at, "%02x ", event[j]);
		}
		hakios_say("bt-uart: H4 event +%u: %s\n", i, line);
	}
	return (int)length;
}

static bool
wait_event(bool version)
{
	uint8_t event[258];
	uint64_t deadline = now_us() + 500000;
	static const uint8_t reset[] = { 4, 0x0e, 4, 1, 3, 0x0c, 0 };

	for (unsigned n = 0; n < 32; n++) {
		int length = receive_event(event, deadline, true);

		if (length < 0) {
			return false;
		}
		if (length == 0) {
			break;
		}
		if (version ? version_event(event, (unsigned)length) : ((unsigned)length == sizeof(reset) && !memcmp(event, reset, sizeof(reset)))) {
			return true;
		}
	}
	hakios_say("bt-uart: %s response timed out (500 ms/event budget)\n", version ? "getver" : "reset");
	return false;
}

/* ---- the firmware: the patch to the controller's ROM and its configuration (board/bt_qca.h) ------------------- */

extern const uint8_t *hakios_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);

/* The controller's answer to segment NUMBER: true when it took it. Other events before it are passed over (at most
 * 16, within 2 s: a segment of the patch is written into the controller's RAM before it answers). */
static bool
wait_segment(uint32_t number)
{
	uint8_t event[258];
	uint64_t deadline = now_us() + 2000000;

	for (unsigned n = 0; n < 16; n++) {
		int length = receive_event(event, deadline, false), answer;

		if (length <= 0) {
			break;
		}

		if (W->qca6390 && (length < 8 || event[1] != 0x0e || event[7] != BT_QCA_TLV_REQUEST)) {
			continue;
		}
		if ((answer = bt_qca_segment_answer(event, (unsigned)length)) != 0) {
			if (answer < 0) {
				hakios_say("bt-uart: segment %u refused (status %#x)\n", number, event[1] == 0xff ? event[5] : event[6]);
			}
			return answer > 0;
		}
	}
	hakios_say("bt-uart: segment %u: no answer within 2 s\n", number);
	return false;
}

/* Only edit the H4 copy. The RAM disk and its firmware bytes stay read-only. */
static void
prepare_nvm_segment(uint8_t *payload, uint32_t start, unsigned length, const struct bt_qca_nvm *nvm,
    const uint8_t *address)
{
	for (unsigned i = 0; i < length; i++) {
		uint32_t at = start + i;

		if (nvm->baud && at == nvm->baud) {
			payload[i] = 0;
		}
		if (W->wcn3990 && nvm->hci && at == nvm->hci) {
			payload[i] &= ~0x80u;
		}
		if (nvm->sleep && (at == nvm->sleep || (W->qca6390 && at == nvm->sleep + 1))) {
			payload[i] &= ~1u;
		}
		if (address && nvm->address && at >= nvm->address && at - nvm->address < 6) {
			payload[i] = address[5 - (at - nvm->address)];
		}
	}
}

static void
bluetooth_address(uint8_t address[6])
{
	static const struct { const char *path, *key; } properties[] = {
		{ "/chosen", "mac-address-bluetooth0" }, { "/arm-io/bluetooth", "local-mac-address" },
	};
	DTEntry entry;
	const void *value;
	unsigned size;

	for (unsigned i = 0; i < sizeof(properties) / sizeof(properties[0]); i++) {
		if (SecureDTLookupEntry(NULL, properties[i].path, &entry) == kSuccess &&
		    SecureDTGetProperty(entry, properties[i].key, &value, &size) == kSuccess && size == 6) {
			const uint8_t *mac = value;

			if (!(mac[0] & 1) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) {
				memcpy(address, mac, 6);
				return;
			}
		}
	}
	if (SecureDTLookupEntry(NULL, "/", &entry) == kSuccess &&
	    SecureDTGetProperty(entry, "serial-number", &value, &size) == kSuccess &&
	    size > 0 && ((const uint8_t *)value)[0] != 0) {
		const uint8_t *serial = value;
		uint64_t hash = 14695981039346656037ull;

		for (unsigned i = 0; i < size && serial[i] != 0; i++) {
			hash = (hash ^ serial[i]) * 1099511628211ull;
		}
		for (unsigned i = 0; i < 6; i++) {
			address[i] = (uint8_t)(hash >> (8 * i));
		}
		address[0] = (address[0] & 0xfc) | 2;
		hakios_say("bt-uart: derived Bluetooth address from board serial\n");
	}
}

/* The file NAME of the board's firmware directory sent to the controller, in segments: true when all were taken */
static bool
download(const char *name, bool nvm)
{
	const char *directory = W->firmware != NULL ? W->firmware : "fw";
	uint64_t size = 0;
	const uint8_t *data = hakios_image_file(directory, name, &size, NULL);
	static uint8_t command[BT_QCA_COMMAND_MOST];
	struct bt_qca_file f;
	struct bt_qca_nvm settings = { 0 };
	const uint8_t *address = NULL;
	uint32_t count;

	if (data == NULL) {
		hakios_say("bt-uart: no /%s/%s in the RAM disks: the controller's firmware is taken from the phone's own "
		    "vendor/firmware (bluetooth { } names it)\n", directory, name);
		return false;
	}
	f = bt_qca_identify(data, size > 0x1000000u ? 0 : (uint32_t)size);
	if (f.kind == BT_QCA_NOT_ONE) {
		hakios_say("bt-uart: /%s/%s (%llu bytes) is neither a TLV file nor an ELF one\n", directory, name, (unsigned long long)size);
		return false;
	}
	if (nvm ? f.kind != BT_QCA_NVM : (f.kind != BT_QCA_PATCH && (W->qca6390 || f.kind != BT_QCA_ELF))) {
		hakios_say("bt-uart: /%s/%s is the wrong firmware type\n", directory, name);
		return false;
	}
	if (W->wcn3990 && !nvm && (f.kind != BT_QCA_PATCH || f.product != controller_product ||
	    f.rom_build != cherokee_patch_rom())) {
		hakios_say("bt-uart: patch product or ROM does not match the controller\n");
		return false;
	}
	if ((W->qca6390 || W->wcn3990) && nvm) {
		if (!bt_qca_nvm_offsets(data, (uint32_t)size, &settings)) {
			hakios_say("bt-uart: malformed Qualcomm NVM tags\n");
			return false;
		}
		if (W->wcn3990) {
			if (data[0] != 4 || settings.hci == 0) {
				hakios_say("bt-uart: Cherokee NVM missing its UART settings\n");
				return false;
			}
			if (cherokee_patch_rom() < 0x0300)
				settings.baud++;
		}
		if (local_address[0] | local_address[1] | local_address[2] | local_address[3] | local_address[4] | local_address[5]) {
			address = local_address;
		}
	}
	count = bt_qca_segments((uint32_t)size);
	hakios_say("bt-uart: sending /%s/%s: %s, %llu bytes in %u segments (download mode %u, product %#x, ROM build %#x, "
	    "patch %#x)\n", directory, name, f.kind == BT_QCA_PATCH ? "a TLV patch" : f.kind == BT_QCA_NVM ? "a TLV configuration" :
	    "an ELF patch", (unsigned long long)size, count, f.mode, f.product, f.rom_build, f.patch_version);
	for (uint32_t i = 0; i < count; i++) {
		unsigned n = bt_qca_segment(command, sizeof(command), data, (uint32_t)size, i);

		if ((W->qca6390 || W->wcn3990) && nvm && n >= 6) {
			prepare_nvm_segment(command + 6, i * BT_QCA_SEGMENT, n - 6, &settings, address);
		}
		if (n == 0 || !transmit(command, n)) {
			hakios_say("bt-uart: segment %u of /%s/%s not sent\n", i, directory, name);
			return false;
		}
		if (bt_qca_answered(f.mode, (uint32_t)size, i) && !wait_segment(i)) {
			return false;
		}
	}
	hakios_say("bt-uart: /%s/%s taken\n", directory, name);
	return true;
}

/* The patch, then the configuration, then HCI_Reset, after which the controller runs what it was given */
static bool
firmware(void)
{
	static const uint8_t reset[] = { 1, 3, 0x0c, 0 };

	const char *patch = W->rampatch, *nvm = W->nvm;
	char cr_patch[24], cr_nvm[24];

	if (W->wcn3990) {
		uint16_t rom = cherokee_patch_rom();
		unsigned version = ((rom >> 4) & 0xf0) | (rom & 0xf);
		if (controller_product != 0xa || version == 0) {
			hakios_say("bt-uart: controller does not report a Cherokee ROM\n");
			return false;
		}
		snprintf(cr_patch, sizeof(cr_patch), "crbtfw%02x.tlv", version);
		snprintf(cr_nvm, sizeof(cr_nvm), "crnv%02x%s.bin", version, controller_soc == 0x40014320 ? "u" : "");
		hakios_say("bt-uart: Cherokee ROM %#x uses patch build %#x, %s and %s\n", controller_rom, rom, cr_patch, cr_nvm);
		patch = cr_patch;
		nvm = cr_nvm;
	}
	if (!download(patch, false)) {
		return false;
	}
	if (W->qca6390 || W->wcn3990) {
		sleep_ms(10);
	}
	if (nvm != NULL && !download(nvm, true)) {
		return false;
	}
	if (W->qca6390) {
		static const uint8_t getver[] = { 1, 0, 0xfc, 1, 0x19 };

		if (!transmit(getver, sizeof(getver)) || !wait_event(true)) {
			return false;
		}
	}
	hakios_say("bt-uart: sending HCI_Reset after the firmware\n");
	if (!transmit(reset, sizeof(reset)) || !wait_event(false)) {
		return false;
	}
	if (W->qca6390) {
		sleep_ms(100);
	}
	return true;
}

/* Linux qca_set_speed holds RTS inactive while the old-rate command drains
 * and the controller changes rate. Arm RX at the new rate before releasing RTS. */
static bool
cherokee_operating_speed(unsigned sampling)
{
	static const uint8_t set_rate[] = { 1, 0x48, 0xfc, 1, 0x0e };
	static const uint8_t read_version[] = { 1, 1, 0x10, 0 };
	uint8_t event[258];
	unsigned clock = CHEROKEE_OPER_CLOCK;
	unsigned index = 0;

	if (!rcg_changed) {
		static const char options_arg[] = "bt_quirks";
		uint32_t options = BT_Q_DEFAULT;

		PE_parse_boot_argn(options_arg, &options, sizeof(options));
		if (!(options & BT_Q_DFS_3MBAUD)) {
			hakios_say("bt-uart: using 115200 baud with the firmware-owned DFS clock\n");
			return true;
		}
		unsigned target = CHEROKEE_OPER_BAUD * sampling;

		clock = 0;
		for (unsigned i = 0; i < DFS_LEVELS; i++) {
			unsigned rate = dfs_clock_rate(i);

			hakios_say("bt-uart: DFS level %u source %u Hz\n", i, rate);
			if (rate >= target && rate <= CHEROKEE_OPER_CLOCK && rate % target == 0 &&
			    (!clock || rate < clock)) {
				clock = rate;
				index = i;
			}
		}
		if (!clock) {
			hakios_say("bt-uart: no compatible DFS clock for %u baud; keeping %u baud\n",
			    CHEROKEE_OPER_BAUD, uart_baud);
			return true;
		}
		hakios_say("bt-uart: selected DFS level %u source %u Hz for %u baud\n", index, clock,
		    CHEROKEE_OPER_BAUD);
	}
	uart_flow(false);
	hakios_say("bt-uart: sending Qualcomm baud command at %u for %u baud\n", uart_baud, CHEROKEE_OPER_BAUD);
	if (!transmit(set_rate, sizeof(set_rate))) {
		return false;
	}
	sleep_ms(5);
	if (!uart_stop_rx()) {
		return false;
	}
	if (rcg_changed) {
		wr(RCG(8), 8);
		wr(RCG(12), (~(25u - 8)) & 0xffff);
		wr(RCG(16), (~25u) & 0xffff);
		wr(RCG(0), rd(RCG(0)) | 1);
		if (!wait_clear(RCG(0), 1, 500)) {
			hakios_say("bt-uart: 96 MHz RCG update timed out\n");
			return false;
		}
	}
	uart_rate = clock;
	if (!uart_configure(sampling, true, CHEROKEE_OPER_BAUD, 0, true, index, true)) {
		return false;
	}
	if (!rcg_changed) {
		unsigned tries = 500;
		while ((rd(RCG(0x14)) & 0x1f) != ((index << 1) | 1)) {
			if (--tries == 0) {
				hakios_say("bt-uart: GCC did not activate DFS level %u\n", index);
				return false;
			}
			bt_wait_us(1);
		}
	}
	wr(SE(0x2ac), 0);

	if (!transmit(read_version, sizeof(read_version))) {
		return false;
	}
	uint64_t deadline = now_us() + 500000;

	for (unsigned i = 0; i < 32; i++) {
		int length = receive_event(event, deadline, true);

		if (length <= 0) {
			break;
		}
		if (length == 15 && event[1] == 0x0e && event[3] != 0 &&
		    event[4] == 1 && event[5] == 0x10 && event[6] == 0) {
			hakios_say("bt-uart: HCI Read Local Version verified %u baud\n", uart_baud);
			return true;
		}
	}
	hakios_say("bt-uart: no successful HCI Read Local Version at %u baud\n", uart_baud);
	return false;
}

/* Shared rollback: locks and sleeping are bypassed only at loader return. */
static void
bt_cleanup(void)
{
	bool restore_enable = enable_changed && W->enable_gpio >= 0;

	__atomic_store_n(&ibs_asleep, false, __ATOMIC_RELEASE);

	if (enable_changed) {
		if (W->enable_gpio >= 0) {
			gpio_set(W->enable_gpio, false);
		} else {
			(void)pmic_write(0x44, 0);
		}
		enable_changed = false;
		hakios_say("bt-uart: BT_EN low at quiesce\n");
	}
	if (uart_changed) {
		wr(SE(0x604), 2);
		wr(SE(0x634), 2);
		if (!wait_clear(SE(0x40), 0x1001, 1000)) {
			hakios_say("bt-uart: UART abort timed out at cleanup\n");
		}
		wr(SE(0x614), 0);
		wr(SE(0x644), 0);
		wr(SE(0xe1c), 0);
		wr(SE(0x48), 0);
		wr(SE(0x4c), 0);
		if (!rcg_changed) {
			wr(SE(0x7c), saved_clock_select);
		}
		uart_changed = false;
	}
	if (rcg_changed) {
		for (unsigned i = 1; i < 5; i++) {
			wr(RCG(4 * i), saved_rcg[i]);
		}
		wr(RCG(0), saved_rcg[0] | 1);
		if (!wait_clear(RCG(0), 1, 500)) {
			hakios_say("bt-uart: RCG restore timed out at cleanup\n");
		}
		rcg_changed = false;
	}
	if (pins_changed) {
		for (unsigned i = 0; i < (W->sw_ctrl >= 0 ? 5u : 4u); i++) {
			wr(GPIO_CFG(i == 4 ? W->sw_ctrl : W->uart_pins[i]), saved_pins[i]);
		}
		pins_changed = false;
	}
	if (added_votes) {
		hakios_say("bt-uart: dropping GCC votes %#x\n", added_votes);
		wr(VOTE, rd(VOTE) & ~added_votes);
		added_votes = 0;
	}
	if (rf_added) {
		uint32_t address = rf_clock + 4, zero = 0;

		hakios_say("bt-uart: RF clock %s vote off\n", rf_clock_name);
		(void)rpmh_write(&address, &zero, 1);
		rf_added = false;
	}
	while (rails_added) {
		const struct bt_supply *s = &supplies[--rails_added];
		uint32_t address = s->address + 4, zero = 0;

		hakios_say("bt-uart: supply %s enable vote off\n", s->name);
		(void)rpmh_write(&address, &zero, 1);
	}
	if (restore_enable) {
		wr(GPIO_IO(W->enable_gpio), saved_enable_io & IO_LATCH);
		wr(GPIO_CFG(W->enable_gpio), saved_enable_cfg);
	}
}

/* Handoff to Darwin over the H4 transport. */

/*
 * Once a packet has gone out in part, the controller takes what comes next for the rest of it: its framing is lost, and
 * nothing more is sent to it (Bluetooth stops until a restart) rather than commands it would read wrong.
 */
static bool tx_lost;

static int
controller_send(const uint8_t *h4, unsigned length)
{
	lck_mtx_lock(&bt_uart_tx_lock);
	if (tx_lost) {
		lck_mtx_unlock(&bt_uart_tx_lock);
		return EIO;
	}
	bool is_ibs = W->wcn3990 && length == 1 && (h4[0] == HCI_IBS_WAKE_ACK || h4[0] == HCI_IBS_WAKE_IND);
	if (W->wcn3990 && !is_ibs && __atomic_load_n(&ibs_asleep, __ATOMIC_ACQUIRE)) {
		static const uint8_t wake_ind = HCI_IBS_WAKE_IND;
		uint64_t deadline = now_us() + 50000;

		for (unsigned attempt = 0; attempt < 3 && __atomic_load_n(&ibs_asleep, __ATOMIC_ACQUIRE); attempt++) {
			uint32_t acks = __atomic_load_n(&ibs_wake_acks, __ATOMIC_ACQUIRE);

			if (!transmit(&wake_ind, sizeof(wake_ind))) {
				tx_lost = true;
				lck_mtx_unlock(&bt_uart_tx_lock);
				hakios_say("bt-uart: Qualcomm IBS wake indication failed\n");
				return EIO;
			}
			lck_mtx_unlock(&bt_uart_tx_lock);
			uint64_t retry_at = now_us() + 15000;
			if (retry_at > deadline) {
				retry_at = deadline;
			}
			while (__atomic_load_n(&ibs_wake_acks, __ATOMIC_ACQUIRE) == acks &&
			    __atomic_load_n(&ibs_asleep, __ATOMIC_ACQUIRE) && now_us() < retry_at) {
				sleep_us(50);
			}
			lck_mtx_lock(&bt_uart_tx_lock);
			if (tx_lost) {
				lck_mtx_unlock(&bt_uart_tx_lock);
				return EIO;
			}
			if (__atomic_load_n(&ibs_wake_acks, __ATOMIC_ACQUIRE) != acks || now_us() >= deadline) {
				break;
			}
		}
		__atomic_store_n(&ibs_asleep, false, __ATOMIC_RELEASE);
	}
	if (!transmit(h4, length)) {
		tx_lost = true;
		lck_mtx_unlock(&bt_uart_tx_lock);
		hakios_say("bt-uart: a packet of %u bytes went out in part, or not at all: the controller is out of step with "
		    "what would follow, and is sent nothing more\n", length);
		return EIO;
	}
	lck_mtx_unlock(&bt_uart_tx_lock);
	return 0;
}

/*
 * Out of step with the controller: what is left of the FIFO's word and what comes until the line has been quiet for
 * 5 ms is thrown away, so that the next byte read is, as like as not, the start of a packet -- for 50 ms at most: a
 * controller that does not pause (a scan's reports back to back) would otherwise keep bluetoothd's packets waiting for
 * seconds, and the next look tries again. -1.
 */
static int
out_of_step(void)
{
	unsigned dropped = rx_left;
	uint64_t until = now_us() + 50000;
	uint8_t byte;

	rx_left = 0;
	while (dropped < 65536 && now_us() < until && receive_byte(&byte, now_us() + 5000 < until ? now_us() + 5000 : until)) {
		dropped++;
	}
	hakios_say("bt-uart: %u more bytes thrown away to be in step again\n", dropped);
	return -1;
}

/* A whole H4 packet from the controller: its type within WAIT_MS, the rest within 200 ms of it; -1: out of step */
static int
controller_receive(uint8_t *h4, unsigned room, unsigned wait_ms)
{
	static bool dark_said;
	uint64_t deadline = now_us() + wait_ms * 1000ull;
	unsigned have = 0, length = 0, header, poll_us = uart_baud == CHEROKEE_OPER_BAUD ? 200 : 100;

	if (poll_us == 200 && wait_ms > 1 && hakios_audio_idle_dark()) {
		poll_us = __atomic_load_n(&ibs_asleep, __ATOMIC_ACQUIRE) ? BT_DARK_IBS_POLL_US : BT_DARK_POLL_US;
		if (!dark_said) {
			dark_said = true;
			hakios_say("sleep_key: bt-uart idle RX poll %u us while dark (lit: 200 us)\n", poll_us);
		}
	}
	if (room < 5 || !receive_type_poll(&h4[0], deadline, poll_us)) {
		return 0;
	}
	have = 1;

	header = h4[0] == BT_H4_EVENT ? 3 : h4[0] == BT_H4_SCO ? 4 : h4[0] == BT_H4_ACL || h4[0] == BT_H4_ISO ? 5 : 0;
	if (header == 0) {
		hakios_say("bt-uart: a byte %#x from the controller where a packet was to begin: out of step\n", h4[0]);
		return out_of_step();
	}
	deadline = now_us() + 200000;
	while (have < header || have < (length = bt_h4_length(h4, have))) {
		if (length > room) {
			hakios_say("bt-uart: a packet of %u bytes from the controller, room for %u: out of step\n", length, room);
			return out_of_step();
		}
		if (!receive_byte(&h4[have], deadline)) {
			hakios_say("bt-uart: a packet from the controller cut short after %u bytes\n", have);
			return out_of_step();
		}
		have++;
	}
	if (W->wcn3990 && bt_qca_diagnostic_acl(h4, have)) {
		static bool diagnostic_logged;

		if (!diagnostic_logged) {
			diagnostic_logged = true;
			hakios_say("bt-uart: filtering Qualcomm diagnostic ACL frames\n");
		}
		return 0;
	}
	return (int)have;
}

static struct board_bt_controller qualcomm_uart = {
	.name = "the Qualcomm controller on the UART", .send = controller_send, .receive = controller_receive,
};

void
hakios_bt_uart_quiesce(void)
{
	returning = true;
	bt_cleanup();
	returning = false;
}

/* boot-arg bluetooth=1: load firmware and publish the Darwin H4 transport; absent or zero: off. */
static int
bt_mode(void)
{
	int mode = 0;

	if (PE_parse_boot_argn("bluetooth", &mode, sizeof(mode))) {
		return mode == 1 ? 2 : 0;
	}
	/* bt=-1 inspects. On other Qualcomm boards, bt=1 identifies and bt=2 hands off to Darwin. */
	PE_parse_boot_argn("bt", &mode, sizeof(mode));
	if (mode > 0 && hakios_board() != NULL && (W->qca6390 || W->wcn3990)) {
		return 0;
	}
	return mode;
}

static void
bt_thread(__unused void *arg, __unused wait_result_t result)
{
	const struct hakios_board *b = hakios_board();
	int mode = bt_mode(), fw = 1;
	unsigned sampling = 0;
	static const uint8_t reset[] = { 1, 3, 0x0c, 0 };
	static const uint8_t getver[] = { 1, 0, 0xfc, 1, 0x19 };

	if (!W->qca6390 && !W->wcn3990) {
		/* bt_fw=0 runs the controller from ROM on other Qualcomm boards. */
		PE_parse_boot_argn("bt_fw", &fw, sizeof(fw));
	}
	se = ml_io_map(W->serial_engine, 0x4000);
	wrapper = ml_io_map(W->wrapper, 0x1000);
	gcc = ml_io_map(b->clocks.gcc, 0x60000);
	tlmm = ml_io_map(b->pins.tlmm, TLMM_SIZE);
	db = ml_io_map_wcomb(b->rpmh.cmd_db, b->rpmh.cmd_db_size);
	rsc_base = ml_io_map(b->rpmh.rsc, 0x10000);
	if (!se || !wrapper || !gcc || !tlmm || !db || !rsc_base) {
		hakios_say("bt-uart: mapping failed\n");
		goto done;
	}
	if (!inspect() || mode == -1) {
		goto done;
	}
	if (!clocks_on() || (!engine_looked_at && !engine_ready())) {
		goto failed;
	}
	if (W->wcn3990) {
		sampling = rd(wrapper + 4) >= 0x20050000 ? 16 : 32;

		if (nabu_cherokee()) {
			if (!nabu_uart_loopback(sampling) || !uart_init_tx(sampling, false, 2400, 0) || !uart_pins_on() || !power_on()) {
				goto failed;
			}
		} else if (!power_on() || !uart_pins_on() || !uart_init_tx(sampling, false, 2400, 0)) {
			goto failed;
		}
		hakios_say("bt-uart: Cherokee UART power pulses (2400 then 115200 baud)\n");
		if (!cherokee_pulse(0xc0, 2400)) {
			goto failed;
		}
		sleep_ms(10);
		if (!uart_init_tx(sampling, false, 115200, 0) || !cherokee_pulse(0xfc, 115200)) {
			goto failed;
		}
		sleep_ms(100);
		if (!uart_stop_rx() || !uart_init(sampling, true, 115200, 0)) {
			goto failed;
		}
		hakios_say("bt-uart: Cherokee RX armed with RFR open\n");
		hakios_say("bt-uart: CTS_N=%u RFR_N=%u (0 = asserted)\n",
		    gpio_get(W->uart_pins[0]), gpio_get(W->uart_pins[1]));
		hakios_say("bt-uart: sending Qualcomm EDL_PATCH_GETVER\n");
		if (!transmit(getver, sizeof(getver)) || !wait_event(true)) {
			uart_state("no answer after Cherokee power pulses");
			goto failed;
		}
		hakios_say("bt-uart: Cherokee GETVER reply received\n");
	} else {
		static const struct { unsigned sampling; bool flow; } ways[] = { { 16, true }, { 16, false }, { 32, true }, { 32, false } };
		bool answered = false;
		bool version_first = W->qca6390;

		if (!power_on() || !uart_pins_on()) {
			goto failed;
		}
		hakios_say("bt-uart: QUP HW version %#x\n", rd(wrapper + 4));
		for (unsigned w = 0; w < sizeof(ways) / sizeof(ways[0]) && !answered; w++) {
			if (w > 0 && !uart_stop_rx()) {
				goto failed;
			}
			if (!uart_init(ways[w].sampling, ways[w].flow, 115200, UART_LOOPBACK_RX_TX | UART_LOOPBACK_CTS_RTS)) {
				goto failed;
			}
			uart_state("after setup");
			if (!uart_loopback(false)) {
				goto failed;
			}
			hakios_say("bt-uart: sending %s\n", version_first ? "Qualcomm EDL_PATCH_GETVER" : "HCI_Reset");
			answered = version_first ? transmit(getver, sizeof(getver)) && wait_event(true) :
			    transmit(reset, sizeof(reset)) && wait_event(false);
			uart_state(answered ? "answered" : "no answer");
		}
		if (!answered) {
			goto failed;
		}
	}
	if (!W->qca6390 && !W->wcn3990) {
		hakios_say("bt-uart: sending Qualcomm EDL_PATCH_GETVER\n");
		if (!transmit(getver, sizeof(getver)) || !wait_event(true)) {
			goto failed;
		}
	}
	if (mode == 2 && W->qca6390 && (W->rampatch == NULL || W->nvm == NULL)) {
		hakios_say("bt-uart: QCA6390 needs both rampatch and NVM\n");
		goto failed;
	}
	if (mode == 2 && (W->rampatch != NULL || W->wcn3990) && fw) {
		bluetooth_address(local_address);
		if (!firmware()) {
			hakios_say("bt-uart: the firmware was not taken\n");
			goto failed;
		}
		hakios_say("bt-uart: identification complete; the firmware taken\n");
		if (nabu_cherokee() && !cherokee_operating_speed(sampling)) {
			goto failed;
		}
		qualcomm_uart.firmware_loaded = nabu_cherokee();
	} else {
		qualcomm_uart.firmware_loaded = false;
		hakios_say("bt-uart: identification complete; no firmware downloaded%s\n", mode != 2 ? "" : W->rampatch == NULL ?
		    " (bluetooth { } names none: the controller runs its ROM)" : " (bt_fw=0)");
		if (mode == 2) {
			bluetooth_address(local_address);
		}
	}
	if (mode == 2) {
		memcpy(qualcomm_uart.address, local_address, sizeof(local_address));
		qualcomm_uart.baud = uart_baud;
		qualcomm_uart.chip_id = controller_soc;
		uart_handed_off = true;
		int error = board_bt_start(&qualcomm_uart);

		if (error != 0) {
			uart_handed_off = false;
			hakios_say("bt-uart: not handed to Darwin (%d)\n", error);
			goto failed;
		}
		hakios_say("bt-uart: the controller is Darwin's from here on\n");
	}
	goto done;
 failed:
	hakios_say("bt-uart: bring-up stopped; powering down\n");
	bt_cleanup();
 done:
	hakios_say("bt-uart: done\n");
	__atomic_store_n(&hakios_bt_bringup_done, 1, __ATOMIC_RELEASE);
	thread_terminate(current_thread());
}

void
hakios_bt_uart_init(void)
{
	int mode = bt_mode();
	thread_t thread;

	if (mode != -1 && mode != 1 && mode != 2) {
		return;
	}
	if (!hakios_board_has(HAKIOS_HAS_BLUETOOTH_WCN_UART)) {
		hakios_say("bt-uart: board.dts lists no \"bluetooth-wcn-uart\" feature\n");
		return;
	}
	const struct hakios_board *b = hakios_board();

	if (!W->serial_engine || !W->wrapper || !W->supply_count || W->supply_count > 8 ||
	    (!W->wcn3990 && !W->enable_ppid && W->enable_gpio < 0) || !b->clocks.gcc || !b->pins.tlmm || !b->rpmh.rsc || !b->rpmh.cmd_db || (W->enable_ppid && !b->spmi.channels)) {
		hakios_say("bt-uart: incomplete bluetooth { }, clocks { }, pins { }, rpmh { } or spmi { }\n");
		return;
	}
	if (kernel_thread_start(bt_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}
