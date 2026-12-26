/* The real driver against a CS-framed paged SPI model. All firmware here is synthetic. */
#include "fakekernel.h"
#include <assert.h>

static unsigned accesses, mappings, posts;
static struct { uint32_t type, id, x, y; } events[64];
uint32_t hakios_test_rd(vm_offset_t address __unused) { accesses++; return 0; }
void hakios_test_wr(vm_offset_t address __unused, uint32_t value __unused) { accesses++; }
vm_offset_t ml_io_map(vm_offset_t phys, vm_size_t size __unused) { mappings++; return phys; }
void hakios_touch_post(uint32_t type, uint32_t id, uint32_t x, uint32_t y)
{
    assert(posts < 64);
    events[posts].type = type; events[posts].id = id;
    events[posts].x = x; events[posts++].y = y;
}
#pragma GCC diagnostic ignored "-Wformat"
#define KERNEL 1
#define HAKIOS_MMIO_TEST 1
#include "board/board.c"
#include "board/nt36523.c"
#undef printf

static uint8_t memory[0x800000], firmware[0x24000];
static uint32_t page, writes, resets, boots, transfers, fail_transfers;
static unsigned sequence, dma_reads, stuck_boots;
static bool dma_stuck, old_id, corrupt_info;

/* The model checks command/dummy framing and boot ordering independently of the driver helpers. */
static bool
chip_spi(const uint8_t *tx, uint8_t *rx, uint32_t length)
{
    transfers++;
    if (fail_transfers) { fail_transfers--; return false; }
    assert(tx && length >= 2);
    if (tx[0] == 0xff && length == 3) {
        page = (uint32_t)tx[1] << 15 | (uint32_t)tx[2] << 7;
        assert(!rx);
        return true;
    }
    uint32_t address = page | (tx[0] & 0x7f);
    if (tx[0] & 0x80) {
        assert(!rx && address + length - 1 <= sizeof(memory));
        writes++;
        if (address == 0x3f0fe && tx[1] == 0x69) {
            resets++; sequence = 0;
            memory[0x2fe60] = 0;
            memory[0x3f30e] = 0x15;
        }
        if (address == 0x3f310) { assert(tx[1] == 0); sequence = 1; }
        if (address == 0x3f128) { assert(sequence == 1); sequence = 2; }
        if (address == 0x3f104) { assert(sequence == 2); sequence = 3; }
        if (address == 0x3f30e) { assert(sequence == 3 && tx[1] == 0x95); sequence = 4; }
        if (address == 0x2fe60) { assert(sequence == 4 && tx[1] == 0); sequence = 5; }
        if (address == 0x2fe50 && tx[1] != 0x7a && tx[1] != 0x7b) { assert(sequence == 5 && tx[1] == 0xae); sequence = 6; }
        if (address == 0x3f10d) { assert(sequence == 6 && tx[1] == 1); boots++; }
        memcpy(memory + address, tx + 1, length - 1);
        if (address == 0x3f10d) { memory[0x2fe60] = boots <= stuck_boots ? 0 : 0xa3; }
    } else {
        assert(rx && length >= 3 && tx[1] == 0 && address + length - 2 <= sizeof(memory));
        for (unsigned i = 2; i < length; i++) { assert(tx[i] == 0); }
        memset(rx, 0xa5, length);
        memcpy(rx + 2, memory + address, length - 2);
        if (address == 0x3f004 && old_id) { memset(rx + 2, 0, 6); }
        if (address == 0x3f7f1) { dma_reads++; rx[2] = dma_stuck || dma_reads < 3; }
        if (address == 0x2fe78 && corrupt_info) { rx[2] = rx[3] = 0; }
    }
    return true;
}

static void
put32(unsigned offset, uint32_t value)
{
    assert(offset + 4 <= sizeof(firmware));
    for (unsigned i = 0; i < 4; i++) { firmware[offset + i] = value >> (8 * i); }
}

static void
setup(bool cascaded)
{
    board = "nabu";
    spi_transfer = chip_spi;
    memset(memory, 0, sizeof(memory));
    memset(firmware, 0, sizeof(firmware));
    put32(0, 0x80); put32(4, 0x10000); put32(8, 0x10000);
    put32(12, 0x11000); put32(16, 0x30000); put32(20, 0x100);
    put32(24, 0x12345678); put32(28, 0x89abcdef);
    for (unsigned i = 0x80; i < 0x10081; i++) { firmware[i] = i * 7; }
    firmware[0x20] = cascaded ? 2 : 0;
    firmware[0x28] = 0x11;
    put32(0x11000, 0x50000); put32(0x11004, 0x20); put32(0x11008, 0x12000);
    memset(firmware + 0x12000, 0x39, 0x21);
    put32(0x30, 0x51000); put32(0x34, 0x10); put32(0x38, 0x12100);
    put32(0x70, 0x52000); put32(0x74, 0x10); put32(0x78, 0x12200);
    memset(firmware + 0x12100, 0x45, 0x11); memset(firmware + 0x12200, 0x56, 0x11);
    firmware[sizeof(firmware) - 0x1000] = 0x42;
    firmware[sizeof(firmware) - 0xfff] = 0xbd;
    memcpy(firmware + sizeof(firmware) - 3, "NVT", 3);
    memory[0x3f007] = memory[0x1f651] = 0x23;
    memory[0x3f008] = memory[0x1f652] = 0x65;
    memory[0x3f009] = memory[0x1f653] = 3;
    memory[0x2fe78] = 0x42; memory[0x2fe79] = 0xbd;
    memory[0x2fe7c] = 6; memory[0x2fe7d] = 0x40;
    memory[0x2fe7e] = 10; memory[0x2fe7f] = 0;
}

static void
boot_model(void)
{
    setup(false);
    assert(nt_identify());
    assert(nt_download(firmware, sizeof(firmware)));
    assert(nt_reset_state(0xa3) && nt_fw_info());
    assert(max_x == 1600 && max_y == 2560 && page == 0x2fe00);
    assert(!memcmp(memory + 0x10000, firmware + 0x80, 0x10001));
    assert(!memcmp(memory + 0x30000, firmware + 0x11000, 0x101));
    assert(!memcmp(memory + 0x50000, firmware + 0x12000, 0x21));
    assert(memory[0x51010] == 0x45 && memory[0x52010] == 0x56);
    assert(memory[0x3f128] == 0 && memory[0x3f12a] == 1);
    assert(memory[0x3f118] == 0 && memory[0x3f119] == 0 && memory[0x3f11a] == 1);
    assert(nt_le32(memory + 0x3f100) == 0x12345678);
    assert(nt_le32(memory + 0x3f104) == 0x89abcdef);
    assert(boots == 1 && dma_reads == 0);
}

static void
cascade_model(void)
{
    setup(true);
    put32(0x38, 0x20);
    assert(nt_download(firmware, sizeof(firmware)));
    assert(memory[0x3f7e8] == 0x69 && dma_reads == 3 && boots == 1);
    assert(memory[0x52010] == 0x56);
}

static void
retries(void)
{
    setup(false);
    fail_transfers = 4;
    assert(nt_identify());
    stuck_boots = 2;
    assert(nt_download(firmware, sizeof(firmware)) && boots == 3);
    fail_transfers = 5;
    uint8_t v;
    assert(!nt_read(0x2fe60, &v, 1) && fail_transfers == 0);
}

static void
timeout_model(void)
{
    setup(true);
    dma_stuck = true;
    assert(!nt_download(firmware, sizeof(firmware)));
    assert(resets == 3 && dma_reads == 600 && boots == 0);
}

static void
bad_inputs(void)
{
    setup(false);
    firmware[sizeof(firmware) - 1] = 0;
    assert(!nt_download(firmware, sizeof(firmware)) && !writes);
    setup(false); firmware[sizeof(firmware) - 0xfff] = 0;
    assert(!nt_parse(firmware, sizeof(firmware)));
    setup(false); put32(8, 0xffffffff);
    assert(!nt_parse(firmware, sizeof(firmware)));
    setup(false); put32(12, sizeof(firmware) - 0x100);
    assert(!nt_parse(firmware, sizeof(firmware)));
    setup(false); put32(4, 0x7fffff);
    assert(!nt_parse(firmware, sizeof(firmware)));
    setup(false); put32(0, 0xfffffff0);
    assert(!nt_parse(firmware, sizeof(firmware)));
    setup(false); corrupt_info = true;
    assert(!nt_fw_info());
    corrupt_info = false; memory[0x2fe7c] = memory[0x2fe7d] = 0;
    assert(!nt_fw_info());
    assert(!nt_parse(firmware, 4));
    setup(false); old_id = true;
    assert(nt_identify() && resets == 6);
}

static void
checksum(uint8_t *d)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < 64; i++) { sum += d[i]; }
    d[64] = -sum;
}

static void
reports(void)
{
    setup(false); max_x = 1600; max_y = 2560;
    uint8_t d[65] = { 0 };
    d[0] = (7 << 3) | 1; d[1] = 50; d[2] = 80;
    checksum(d);
    assert(nt_report(d) && posts == 1 && events[0].type == HAKIOS_TOUCH_DOWN && events[0].id == 6);
    assert(events[0].x == 32767 && events[0].y == 32767);
    d[1]++; assert(!nt_report(d) && posts == 1 && contact[6].down);
    checksum(d); assert(nt_report(d) && posts == 2 && events[1].type == HAKIOS_TOUCH_MOVE);
    d[0] = 0; checksum(d);
    assert(nt_report(d) && posts == 3 && events[2].type == HAKIOS_TOUCH_UP);
    d[0] = 9; d[1] = 100; d[2] = 160;
    checksum(d); assert(nt_report(d) && events[3].x == 65535 && events[3].y == 65535);
    d[3] = 0x10; checksum(d); assert(nt_report(d) && events[4].type == HAKIOS_TOUCH_UP);
    memset(d, 0x77, 6); assert(nt_recovery(d) == 1);
    memset(d, 0xfd, 6); d[2] = 0xfe; assert(nt_recovery(d) == 2);
    d[0] = 0; assert(nt_recovery(d) == 0);
    memset(d, 0, sizeof(d)); flip = 3; d[0] = (10 << 3) | 2; checksum(d);
    assert(nt_report(d) && events[5].id == 9 && events[5].x == 65535 && events[5].y == 65535);
    nt_release(); assert(events[6].type == HAKIOS_TOUCH_UP);
}

static void
pen_frame(uint8_t *d, uint8_t format, uint32_t x, uint32_t y, uint32_t pressure, uint32_t distance)
{
    uint8_t *p = d + 65, sum = 0;
    memset(p, 0, 14);
    p[0] = format; p[1] = x >> 8; p[2] = x; p[3] = y >> 8; p[4] = y;
    p[5] = pressure >> 8; p[6] = pressure; p[9] = distance >> 8; p[10] = distance;
    for (unsigned i = 0; i < 13; i++) { sum += p[i]; }
    p[13] = -sum;
    checksum(d);
}

static void
pen_as_finger(void)
{
    setup(false); max_x = 1600; max_y = 2560; flip = 0; posts = 0; pen_enabled = 2;
    uint8_t d[79] = { 0 };
    /* a palm lands, then the pen comes near: the palm lifts and stays ignored */
    d[0] = (2 << 3) | 1; d[1] = 50; d[2] = 80;
    memset(d + 65, 0xff, 14); checksum(d);
    assert(nt_frame(d) && posts == 1 && events[0].type == HAKIOS_TOUCH_DOWN && events[0].id == 1);
    pen_frame(d, 1, 1600, 2560, 0, 1);
    assert(nt_frame(d) && posts == 2 && events[1].type == HAKIOS_TOUCH_UP && events[1].id == 1);
    assert(pen.near && !pen.down && nt_poll_interval_us() == 1000);
    /* the tip: twice the fingers' resolution */
    pen_frame(d, 1, 1600, 2560, 700, 0);
    assert(nt_frame(d) && posts == 3 && events[2].type == HAKIOS_TOUCH_DOWN && events[2].id == 9);
    assert(events[2].x == 32767 && events[2].y == 32767);
    assert(nt_frame(d) && posts == 3);
    pen_frame(d, 1, 3200, 5120, 700, 0);
    assert(nt_frame(d) && posts == 4 && events[3].type == HAKIOS_TOUCH_MOVE && events[3].x == 65535 && events[3].y == 65535);
    /* out of range, unknown and corrupt frames change nothing */
    pen_frame(d, 1, 3201, 0, 700, 0); assert(nt_frame(d) && posts == 4 && pen.down);
    pen_frame(d, 0xf0, 0, 0, 0, 0); assert(nt_frame(d) && posts == 4 && pen.down);
    pen_frame(d, 0, 0, 0, 0, 0); assert(nt_frame(d) && posts == 4 && pen.down);
    pen_frame(d, 1, 0, 0, 0, 0); d[64]++; assert(!nt_frame(d) && posts == 4 && pen.down);
    /* a wrong pen checksum is taken, as in Linux */
    pen_frame(d, 1, 3200, 5120, 0, 1); d[78]++;
    assert(nt_frame(d) && posts == 5 && events[4].type == HAKIOS_TOUCH_UP && events[4].id == 9 && pen.near);
    /* gone: the palm that never lifted is still ignored, a new contact is not */
    memset(d + 65, 0xff, 14);
    assert(nt_frame(d) && posts == 5 && !pen.near && muted == 2);
    d[0] = 0; checksum(d); assert(nt_frame(d) && posts == 5 && muted == 0);
    d[0] = (2 << 3) | 1; checksum(d);
    assert(nt_frame(d) && posts == 6 && events[5].type == HAKIOS_TOUCH_DOWN && events[5].id == 1);
    d[0] = 0; checksum(d); assert(nt_frame(d) && posts == 7);
    /* leaving straight from the glass, mirrored; a restart in the middle of a stroke */
    flip = 3; pen_frame(d, 1, 0, 0, 1, 0);
    assert(nt_frame(d) && posts == 8 && events[7].x == 65535 && events[7].y == 65535);
    memset(d + 65, 0xff, 14);
    assert(nt_frame(d) && posts == 9 && events[8].type == HAKIOS_TOUCH_UP);
    pen_frame(d, 1, 0, 0, 1, 0); assert(nt_frame(d) && posts == 10);
    nt_release(); assert(posts == 11 && events[10].type == HAKIOS_TOUCH_UP && !pen.near);
    nt_release(); assert(posts == 11);
    /* touch_pen=0 */
    pen_enabled = 0; assert(nt_frame(d) && posts == 11);
    assert(nt_pen_mode() && memory[0x2fe50] == 0x7b && memory[0x2fe51] == 1);
    pen_enabled = 2; assert(nt_pen_mode() && memory[0x2fe51] == 0);
    flip = 0;
}

static void
pen_reports(void)
{
    setup(false); max_x = 1600; max_y = 2560; flip = 0; posts = 0; pen_enabled = 1;
    uint8_t d[79] = { 0 };
    pen_frame(d, 1, 1600, 2560, 700, 0); d[72] = 25; d[73] = (uint8_t)-7;
    assert(nt_frame(d) && posts == 1 && events[0].type == HAKIOS_PEN_DOWN && events[0].x == 32767);
    assert(HAKIOS_PEN_PRESSURE(events[0].id) == 700 && HAKIOS_PEN_TILT_X(events[0].id) == 25 && HAKIOS_PEN_TILT_Y(events[0].id) == -7);
    assert(nt_frame(d) && posts == 1);
    /* more pressure in the same place is a sample of its own */
    d[70] = 0x10; d[71] = 0;
    assert(nt_frame(d) && posts == 2 && events[1].type == HAKIOS_PEN_MOVE && HAKIOS_PEN_PRESSURE(events[1].id) == 4095);
    memset(d + 65, 0xff, 14);
    assert(nt_frame(d) && posts == 3 && events[2].type == HAKIOS_PEN_UP && HAKIOS_PEN_PRESSURE(events[2].id) == 0);
    assert(events[2].x == 32767 && !pen.down && !pen.near);
    flip = 3; pen_frame(d, 1, 0, 0, 1, 0); d[72] = (uint8_t)-128; d[73] = 127;
    assert(nt_frame(d) && HAKIOS_PEN_TILT_X(events[3].id) == 127 && HAKIOS_PEN_TILT_Y(events[3].id) == -127);
    nt_release(); assert(posts == 5 && events[4].type == HAKIOS_PEN_UP);
    nt_release(); assert(posts == 5);
    flip = 0;
}

static void
polling_and_game(void)
{
    setup(false);
    memset(contact, 0, sizeof(contact));
    assert(nt_poll_interval_us() == 4000);
    contact[3].down = true; assert(nt_poll_interval_us() == 1000);
    contact[3].down = false;
    memset(memory + 0x2fe50, 0, 2);
    assert(nt_game_mode() && memory[0x2fe50] == 0x7a && memory[0x2fe51] == 1);
}

static void
wiring_and_gates(void)
{
    setup(false);
    assert(WIRED->serial_engine == 0xc84000 && WIRED->se_clock == 0x1e274);
    tlmm = 0x3000000;
    assert(GPIO_CFG(23) == 0x3517000 && GPIO_CFG(24) == 0x3518000);
    assert(GPIO_IO(25) == 0x3519004 && GPIO_CFG(26) == 0x351a000);
    assert(GPIO_CFG(39) == 0x3927000 && TLMM_SIZE >= 0xd00000);
    assert(WIRED->bus_function[0] == 3 && WIRED->bus_function[1] == 2);
    gcc = 0x100000;
    assert(GCC_VOTE == 0x152014 && GCC_SE_CMD == 0x11e278);
    assert(VOTE_QUP_CORE_2X == 0 && VOTE_QUP_CORE == 0);
    assert((VOTE_QUP_M_AHB | VOTE_QUP_S_AHB | VOTE_SE) == 0x26);
    boot_args = "touchscreen=2"; hakios_nt36523_init();
    boot_args = "touchscreen=1"; hakios_nt36523_init();
    boot_args = ""; hakios_nt36523_init();
    assert(!mappings && !accesses && !transfers);
    board = "qemu-virt"; looked = false; found = NULL; boot_args = "touchscreen=1"; hakios_nt36523_init();
    assert(!mappings && !accesses);
    board = "phone-cmd"; looked = false; found = NULL; assert(GPIO_CFG(23) == tlmm + 0x17000 && TLMM_SIZE == 0x100000);
}

int
main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } cases[] = {
        { "boot_model", boot_model }, { "cascade_model", cascade_model }, { "retries", retries },
        { "timeout_model", timeout_model }, { "bad_inputs", bad_inputs }, { "reports", reports },
        { "wiring_and_gates", wiring_and_gates }, { "polling_and_game", polling_and_game },
        { "pen_reports", pen_reports }, { "pen_as_finger", pen_as_finger },
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        if (argc == 1) { puts(cases[i].name); }
        else if (!strcmp(argv[1], cases[i].name)) {
            cases[i].run(); fprintf(stderr, "%s ok\n", cases[i].name); return 0;
        }
    }
    return argc == 1 ? 0 : 2;
}
