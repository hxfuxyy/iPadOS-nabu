/* Included only by adreno.c, after the existing display clock checks.
 * SMMU table writes during discovery require fb_flip_map=1. */
#include "dpu_flip.h"
#define FLIP_MDSS_SIZE 0x70000u
#define FLIP_SMMU_SIZE 0x1000u
static vm_offset_t flip_mdss, flip_smmu;
static uint32_t flip_pipes, flip_ctl, flip_mask, flip_delta[8];
static bool flip_known, flip_tried;
static struct { uint32_t offset, value; } flip_snapshot[256];
static unsigned flip_snapshot_count;
static unsigned flip_snapshot_cursor;
static uint32_t flip_ctl_intf_active;
static uint32_t flip_expected[8];
static uint32_t
flip_watch(uint32_t offset)
{
    uint32_t value = rd(flip_mdss + offset);
    if (flip_snapshot_count < 256) {
        flip_snapshot[flip_snapshot_count].offset = offset;
        flip_snapshot[flip_snapshot_count++].value = value;
    }
    return value;
}
static uint32_t flip_consumed_frame[2];
static bool flip_consumed;

static bool
flip_accessible(void)
{
    static bool said_mapping, said_gcc, said_mdss;
    if (!gcc.base || !dispcc.base) {
        if (!said_mapping) {
            said_mapping = true;
            hakios_tl("fb_flip: display clock mapping unavailable (GCC %d, DISPCC %d)\n", !!gcc.base, !!dispcc.base);
        }
        return false;
    }
    uint32_t upstream = rd(gcc.base + GCC_DISP_AHB_CBCR);
    if (!(upstream & CBCR_ENABLE)) {
        if (!said_gcc) {
            said_gcc = true;
            hakios_tl("fb_flip: GCC DISP AHB disabled (CBCR +%#x = %#x)\n", GCC_DISP_AHB_CBCR, upstream);
        }
        return false;
    }
    uint32_t power = rd(dispcc.base + DISPCC_MDSS_CORE_GDSCR);
    uint32_t clock = rd(dispcc.base + DISPCC_MDSS_AHB_CBCR);
    if (!(power & GDSC_POWER_ON) || (clock & CBCR_OFF)) {
        if (!said_mdss) {
            said_mdss = true;
            hakios_tl("fb_flip: MDSS registers inaccessible (GDSCR +%#x = %#x, AHB CBCR +%#x = %#x)\n",
                DISPCC_MDSS_CORE_GDSCR, power, DISPCC_MDSS_AHB_CBCR, clock);
        }
        return false;
    }
    return true;
}

static uint32_t
flip_stream(void)
{
    uint32_t smr[128], s2cr[128], n = rd(flip_smmu + SMMU_IDR0) & 0xff;
    if (!n || n > 128 || !(rd(flip_smmu + SMMU_IDR0) & (1u << 27))) return DPU_SMMU_UNKNOWN;
    for (unsigned i = 0; i < n; i++) {
        smr[i] = rd(flip_smmu + SMMU_SMR(i));
        s2cr[i] = rd(flip_smmu + SMMU_S2CR(i));
    }
    return dpu_stream(rd(flip_smmu + SMMU_SCR0), smr, s2cr, n);
}

static void
flip_log_smmu(void)
{
    uint32_t idr0 = rd(flip_smmu + SMMU_IDR0);
    hakios_tl("fb_flip: apps SMMU @%#x scr0 %#x idr0 %#x idr1 %#x\n",
        hakios_board()->smmu.apps, rd(flip_smmu + SMMU_SCR0), idr0, rd(flip_smmu + SMMU_IDR1));
    unsigned matches = idr0 & 0xff;
    if (matches <= 128) for (unsigned i = 0; i < matches; i++) {
        uint32_t smr = rd(flip_smmu + SMMU_SMR(i)), mask = (smr >> 16) & 0x7fff;
        if ((smr & 0x80000000u) && !((smr ^ 0x800u) & ~(mask | 0x420u) & 0x7fff))
            hakios_tl("fb_flip: MDP SMMU match %u smr %#x s2cr %#x (type 0 translate, 1 bypass, 2 fault)\n",
                i, smr, rd(flip_smmu + SMMU_S2CR(i)));
    }
}

#include "dpu_flip_smmu.h"

/* Probe once, at boot with display_probe=1 or on the first fb_flip attempt.
 * This identifies the firmware's route, not a hardcoded choice of VIG/DMA. */
static bool
flip_discover(void)
{
    const struct hakios_board *b = hakios_board();
    uint32_t pipes = 0, ctl = 0, mask = 0, controllers = 0, mixers = 0;
    unsigned firmware_mixers = 0, firmware_pipes = 0;
    bool ctl_ok = true, mixer_ok = true, pipe_ok = true, intf_ok = true;
    if (!b || strcmp(b->name, "nabu") || strcmp(b->soc, "sm8150")) {
        hakios_tl("fb_flip: unsupported board (name %s, SoC %s; expected nabu/sm8150)\n",
            b ? b->name : "(none)", b ? b->soc : "(none)");
        return false;
    }
    uint32_t mdss = b->display.mdss, smmu = b->smmu.apps;
    if (!display_layout_known() || !b->clocks.gcc || !mdss || !smmu) {
        hakios_tl("fb_flip: missing display layout (INTF1 %#x, GCC %#x, DISPCC %#x, MDSS %#x, apps SMMU %#x)\n",
            b->display.intf, b->clocks.gcc, b->clocks.dispcc, mdss, smmu);
        return false;
    }
    if (b->display.intf != mdss + DPU_INTF(0)) {
        hakios_tl("fb_flip: unexpected board INTF1 (%#x, expected %#x; INTF2 %#x)\n",
            b->display.intf, mdss + DPU_INTF(0), mdss + DPU_INTF(1));
        return false;
    }
    if (!display_registers_start(true) || !flip_accessible()) return false;
    if (!flip_mdss) flip_mdss = ml_io_map(mdss, FLIP_MDSS_SIZE);
    if (!flip_smmu) flip_smmu = ml_io_map(smmu, FLIP_SMMU_SIZE);
    if (!flip_mdss || !flip_smmu) {
        hakios_tl("fb_flip: MMIO mapping failed (MDSS %#x/%#x mapped %d, apps SMMU %#x/%#x mapped %d)\n",
            mdss, FLIP_MDSS_SIZE, !!flip_mdss, smmu, FLIP_SMMU_SIZE, !!flip_smmu);
        return false;
    }
    flip_snapshot_count = 0;
    uint32_t version = flip_watch(0);
    hakios_tl("fb_flip: MDSS version %#x (base %#x, INTF1 %#x, INTF2 %#x)\n",
        version, mdss, mdss + DPU_INTF(0), mdss + DPU_INTF(1));
    flip_log_smmu();
    bool version_ok = (version >> 28) == 5 && ((version >> 16) & 0xfff) == 0;
    for (unsigned p = 0; p < 8; p++) {
        vm_offset_t s = flip_mdss + dpu_sspp[p];
        hakios_tl("fb_flip: SSPP%u @%#x addr %08x %08x %08x %08x size %#x image %#x xy %#x out %#x/%#x stride %#x format %#x unpack %#x op %#x secure %#x\n",
            p, dpu_sspp[p], rd(s+DPU_ADDR(0)), rd(s+DPU_ADDR(1)), rd(s+DPU_ADDR(2)), rd(s+DPU_ADDR(3)),
            rd(s+DPU_SRC_SIZE), rd(s+DPU_IMG_SIZE), rd(s+DPU_SRC_XY), rd(s+DPU_OUT_SIZE), rd(s+DPU_OUT_XY),
            rd(s+DPU_STRIDE), rd(s+DPU_FORMAT), rd(s+DPU_UNPACK), rd(s+DPU_OP_MODE), rd(s+DPU_SECURE));
    }
    for (unsigned c = 0; c < 6; c++) {
        bool used = false;
        vm_offset_t cb = flip_mdss + dpu_ctl(c);
        (void)flip_watch(dpu_ctl(c) + DPU_CTL_TOP);
        (void)flip_watch(dpu_ctl(c) + DPU_CTL_INTF_ACTIVE);
        hakios_tl("fb_flip: CTL%u top %#x flush %#x intf_active %#x\n", c, rd(cb+DPU_CTL_TOP), rd(cb+DPU_CTL_FLUSH), rd(cb+DPU_CTL_INTF_ACTIVE));
        for (unsigned m = 0; m < 6; m++) {
            uint32_t route = flip_watch(dpu_ctl(c)+dpu_layer(m)), ext = flip_watch(dpu_ctl(c)+DPU_CTL_LAYER_EXT(m));
            uint32_t ext2 = flip_watch(dpu_ctl(c)+0x70+4*m), ext3 = flip_watch(dpu_ctl(c)+0xa0+4*m);
            hakios_tl("fb_flip: CTL%u LM%u route %#x ext %#x/%#x/%#x size %#x\n", c,m,route,ext,ext2,ext3,
                rd(flip_mdss+0x45000+0x1000*m+4));
            if (!route && !ext && !ext2 && !ext3) continue;
            used = true; mixers++;

            bool route_ok = !ext && !ext2 && !ext3 && !(route & ~0x1dfc01ffu);
            bool firmware_mixer = route_ok && c == 0 && m < 2 &&
                route == (0x01000000u | (5u << (3*m)));
            unsigned sources = 0;
            for (unsigned p = 0; p < 6; p++) {
                unsigned stage = dpu_stage(route,p);
                if (!stage) continue;
                if (stage != 1 && !firmware_mixer) route_ok = false;
                pipes |= 1u << p; mask |= dpu_flush(p); sources++;
            }
            uint32_t lm_size = flip_watch(0x45000+0x1000*m+4);
            if (firmware_mixer && lm_size == (2560u<<16 | 800u)) firmware_mixers |= 1u << m;
            else if (firmware_mixer) route_ok = false;
            if (!route_ok || sources != 1 ||
                (lm_size != (2560u<<16 | 800u) && lm_size != (2560u<<16 | 1600u))) {
                mixer_ok = false;
                hakios_tl("fb_flip: CTL%u LM%u rejected (route %#x sources %u size %#x)\n",
                    c, m, route, sources, lm_size);
            }
        }
        if (used) {
            controllers++; ctl = dpu_ctl(c);

            if ((rd(cb+DPU_CTL_TOP) & (1u<<17)) || (rd(cb+DPU_CTL_FLUSH) & mask) ||
                rd(cb+DPU_CTL_INTF_ACTIVE) != 0x6) ctl_ok = false;
        }
    }
    unsigned n = 0, coverage = 0;
    for (unsigned p = 0; p < 8; p++) if (pipes & (1u << p)) {
        vm_offset_t s = flip_mdss + dpu_sspp[p];
        uint32_t a = rd(s+DPU_ADDR(0)), xy = rd(s+DPU_SRC_XY), sz = rd(s+DPU_SRC_SIZE);
        uint32_t fmt = rd(s+DPU_FORMAT);
        flip_delta[p] = a - DPU_BOOT_FB;
        flip_expected[p] = a;
        static const uint32_t offsets[] = {DPU_SRC_SIZE,DPU_IMG_SIZE,DPU_SRC_XY,DPU_OUT_SIZE,DPU_OUT_XY,
            DPU_STRIDE,DPU_FORMAT,DPU_UNPACK,DPU_OP_MODE,DPU_SECURE};
        for (unsigned k=0;k<sizeof(offsets)/sizeof(offsets[0]);k++) (void)flip_watch(dpu_sspp[p]+offsets[k]);
        for (unsigned k=1;k<4;k++) (void)flip_watch(dpu_sspp[p]+DPU_ADDR(k));

        uint32_t image = rd(s+DPU_IMG_SIZE), op = rd(s+DPU_OP_MODE);
        bool firmware_pipe = p < 2 && a == DPU_BOOT_FB && xy == p*800 &&
            sz == (2560u<<16 | 800u) && rd(s+DPU_OUT_XY) == xy &&
            !image && op == 0x80000000u && fmt == 0x237ffu && rd(s+DPU_UNPACK) == 0x03020001u;
        bool planes_ok = !rd(s+DPU_ADDR(1)) && !rd(s+DPU_ADDR(2)) && !rd(s+DPU_ADDR(3));
        if ((a != DPU_BOOT_FB && a != DPU_BOOT_FB+3200) ||
            (!firmware_pipe && (image != (2560u<<16 | 1600u) || op)) ||
            (sz != (2560u<<16 | 800u) && sz != (2560u<<16 | 1600u)) ||
            (xy != 0 && xy != 800) || (a != DPU_BOOT_FB && xy != 0) ||
            rd(s+DPU_OUT_SIZE) != sz || rd(s+DPU_STRIDE) != 6400 ||
            (fmt & ~0x237ffu) || (fmt & 0x6ffu) != 0x6ffu ||
            rd(s+DPU_SECURE) || !planes_ok) {
            pipe_ok = false;
            hakios_tl("fb_flip: SSPP%u rejected (image %#x op %#x planes %s; see register dump)\n",
                p, image, op, planes_ok ? "single" : "multiple");
        }
        if (firmware_pipe) firmware_pipes |= 1u << p;
        unsigned x = xy + flip_delta[p]/4, w = sz & 0xffff;
        if (x == 0 && w == 1600) coverage |= 3;
        else if (x == 0 && w == 800) coverage |= 1;
        else if (x == 800 && w == 800) coverage |= 2;
        else pipe_ok = false;
        n++;
    }
    for (unsigned i = 0; i < 2; i++) {
        vm_offset_t in = flip_mdss + DPU_INTF(i);
        static const uint32_t offsets[] = {0,4,8,0xc,0x1c,0x24,0x3c};
        for (unsigned k=0;k<sizeof(offsets)/sizeof(offsets[0]);k++) (void)flip_watch(DPU_INTF(i)+offsets[k]);
        hakios_tl("fb_flip: INTF%u enable %#x hsync %#x period %#x start %#x end %#x config %#x count_en %#x frame %u line %u status %#x\n",
            i+1,rd(in),rd(in+8),rd(in+0xc),rd(in+0x1c),rd(in+0x24),rd(in+0x4),rd(in+0xa8),rd(in+DPU_FRAME_COUNT),rd(in+DPU_LINE_COUNT),rd(in+0x26c));
        if (rd(in) != 1 || !(rd(in+8)>>16) || !rd(in+0xc)) intf_ok = false;
    }
    if (firmware_mixers || firmware_pipes) {
        if (firmware_mixers != 3 || firmware_pipes != 3 || pipes != 3 || mixers != 2 ||
            controllers != 1 || ctl != dpu_ctl(0)) {
            hakios_tl("fb_flip: incomplete nabu split signature (LM %#x SSPP %#x)\n",
                firmware_mixers, firmware_pipes);
            mixer_ok &= firmware_mixers == 0;
            pipe_ok &= firmware_pipes == 0;
        } else {
            hakios_tl("fb_flip: nabu split signature LM0/LM1 stage 5 SSPP0/SSPP1 image 0 op 0x80000000\n");
        }
    }

    bool valid = version_ok && ctl_ok && mixer_ok && pipe_ok && intf_ok;
    bool layout = valid && coverage == 3 && controllers == 1 && mixers >= 1 && mixers <= 2 && n >= 1 && n <= 2;
    bool proven = flip_smmu_prove(smmu, layout);
    flip_known = layout && proven;
    flip_pipes = pipes; flip_ctl = ctl; flip_mask = mask;
    flip_snapshot_cursor = 0;
    flip_ctl_intf_active = flip_known ? rd(flip_mdss + flip_ctl + DPU_CTL_INTF_ACTIVE) : 0;
    if (!valid)
        hakios_tl("fb_flip: unsupported register checks (1=pass): DPU 5.0=%d CTL=%d mixer=%d SSPP=%d INTF=%d\n",
            version_ok, ctl_ok, mixer_ok, pipe_ok, intf_ok);
    hakios_tl("fb_flip: discovery %s (regs %s, coverage %#x, CTLs %u, CTL @%#x, mixers %u, pipes %#x/%u, flush %#x, MDP SID 0x800/0x420 %s)\n",
        flip_known ? "accepted" : "copy fallback", valid ? "valid" : "unsupported",
        coverage, controllers, ctl, mixers, pipes, n, mask, proven ? (flip_route == DPU_SMMU_BYPASS ? "bypass" : "CB2 identity") : "translation not proven");
    return flip_known;
}

static void
flip_probe(void)
{
    if (!flip_tried) {
        flip_tried = true;
        (void)flip_discover();
    }
}

bool
hakios_display_flip_prepare(void)
{
    static bool said_smmu;
    flip_probe();

    if (!flip_known) return false;
    if (!flip_accessible() && (!display_registers_start(false) || !flip_accessible())) return false;
    if (!flip_smmu_unchanged()) {
        if (!said_smmu) {
            said_smmu = true;
            hakios_tl("fb_flip: prepare refused: MDP SID 0x800/0x420 SMMU configuration changed\n");
            flip_log_smmu();
        }
        return false;
    }
    flip_smmu_save_slots();
    return true;
}

static void
flip_queue_refuse(unsigned bit, const char *why, uint64_t a, uint64_t b, uint64_t c)
{
    static uint32_t logged;
    if (!(logged & (1u << bit))) {
        logged |= 1u << bit;
        hakios_tl("fb_flip: queue refused (%s: %#llx %#llx %#llx)\n",
            why, (unsigned long long)a, (unsigned long long)b, (unsigned long long)c);
    }
}

/* Return false BEFORE any write. Called serially by the framebuffer presenter.
 * All SSPP shadows precede the single CTL flush, so split halves latch together.
 * The only DPU writes are SRC0_ADDR and CTL_FLUSH; never change timings, routing,
 * stride, format, SMMU, CTL_START, interrupts, or the other address planes. */
bool
hakios_display_flip_queue(uint64_t pa)
{
    uint32_t addresses[8];
    if (!flip_known || !flip_accessible()) {
        flip_queue_refuse(0, "inaccessible", flip_known, 0, 0);
        return false;
    }
    if (!flip_smmu_fast()) {
        if (!flip_smmu_unchanged()) {
            flip_queue_refuse(1, "smmu", flip_route, rd(flip_smmu + SMMU_SCR0), flip_smmu_scr0);
            return false;
        }
        flip_smmu_save_slots();
    }
    uint32_t flush = rd(flip_mdss + flip_ctl + DPU_CTL_FLUSH);
    if (flush & flip_mask) {
        flip_queue_refuse(2, "flush", flush, flip_mask, pa);
        return false;
    }
    if (flip_route != DPU_SMMU_BYPASS && pa != DPU_BOOT_FB && !flip_pool_address(pa)) {
        flip_queue_refuse(3, "pool", pa, flip_route, 0);
        return false;
    }
    uint32_t active = rd(flip_mdss + flip_ctl + DPU_CTL_INTF_ACTIVE);
    if (active != flip_ctl_intf_active) {
        flip_queue_refuse(4, "intf_active", active, flip_ctl_intf_active, pa);
        return false;
    }
    if (pa == DPU_BOOT_FB) {
        for (unsigned k = 0; k < flip_snapshot_count; k++) {
            uint32_t v = rd(flip_mdss + flip_snapshot[k].offset);
            if (v != flip_snapshot[k].value) {
                flip_queue_refuse(5, "snapshot", flip_snapshot[k].offset, flip_snapshot[k].value, v);
                return false;
            }
        }
    } else if (flip_snapshot_count) {
        unsigned k = flip_snapshot_cursor;
        flip_snapshot_cursor = k + 1 < flip_snapshot_count ? k + 1 : 0;
        uint32_t v = rd(flip_mdss + flip_snapshot[k].offset);
        if (v != flip_snapshot[k].value) {
            flip_queue_refuse(5, "snapshot", flip_snapshot[k].offset, flip_snapshot[k].value, v);
            return false;
        }
    }
    for (unsigned p = 0; p < 8; p++) if ((flip_pipes & (1u << p)) && !dpu_address(pa, flip_delta[p], &addresses[p])) {
        flip_queue_refuse(6, "address", p, pa, flip_delta[p]);
        return false;
    }
    for (unsigned p = 0; p < 8; p++) if (flip_pipes & (1u << p)) {
        uint32_t cur = rd(flip_mdss + dpu_sspp[p] + DPU_ADDR(0));
        if (cur != flip_expected[p]) {
            flip_queue_refuse(7, "expected", p, flip_expected[p], cur);
            return false;
        }
    }
    for (unsigned i = 0; i < 2; i++) {
        uint32_t en = rd(flip_mdss + DPU_INTF(i));
        if (en != 1) {
            flip_queue_refuse(8, "intf", i, en, pa);
            return false;
        }
    }
    for (unsigned p = 0; p < 8; p++) if (flip_pipes & (1u << p)) {
        wr(flip_mdss + dpu_sspp[p] + DPU_ADDR(0), addresses[p]);
        flip_expected[p] = addresses[p];
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    wr(flip_mdss + flip_ctl + DPU_CTL_FLUSH, flip_mask);
    __asm__ volatile ("dsb sy" ::: "memory");
    flip_consumed = false;
    return true;
}

/* Snapshot each link at the first clear readback. The caller may keep this
 * snapshot across the next queue while waiting for the old front to retire. */
bool
hakios_display_flip_latched(uint32_t frames[2])
{
    if (!flip_accessible()) return false;
    if (!flip_consumed) {
        if (rd(flip_mdss+flip_ctl+DPU_CTL_FLUSH) & flip_mask) return false;
        for (unsigned i=0;i<2;i++) flip_consumed_frame[i]=rd(flip_mdss+DPU_INTF(i)+DPU_FRAME_COUNT);
        flip_consumed = true;
    }
    for (unsigned i=0;i<2;i++) frames[i] = flip_consumed_frame[i];
    return true;
}

bool
hakios_display_flip_retired(const uint32_t frames[2])
{
    if (!flip_accessible()) return false;
    for (unsigned i=0;i<2;i++) if (!dpu_retired(frames[i],rd(flip_mdss+DPU_INTF(i)+DPU_FRAME_COUNT))) return false;
    return true;
}

bool
hakios_display_flip_done(void)
{
    uint32_t frames[2];
    return hakios_display_flip_latched(frames) && hakios_display_flip_retired(frames);
}

static vm_offset_t vsync_intf;
static uint32_t vsync_lines;

/* INTF1 timing engine of the video-mode panel; read-only, no fb_flip needed. */
bool
hakios_display_vsync_start(uint32_t *lines)
{
    const struct hakios_board *b = hakios_board();
    if (!vsync_intf) {
        if (!b || strcmp(b->soc, "sm8150") || !b->display.mdss ||
            b->display.intf != b->display.mdss + DPU_INTF(0) ||
            !display_layout_known() || !display_registers_start(false) || !flip_accessible()) return false;
        vsync_intf = ml_io_map(b->display.mdss + DPU_INTF(0), 0x100);
        if (!vsync_intf) return false;
    }
    if (!flip_accessible() || rd(vsync_intf) != 1) return false;
    vsync_lines = dpu_vsync_lines(rd(vsync_intf + DPU_INTF_HSYNC_CTL), rd(vsync_intf + DPU_INTF_VSYNC_PERIOD));
    *lines = vsync_lines;
    return vsync_lines != 0;
}

/* 1: frame and line of one refresh; 0: at a frame boundary, retry; -1: unavailable. */
int
hakios_display_vsync_sample(uint32_t *frame, uint32_t *line)
{
    if (!vsync_intf || !vsync_lines || !flip_accessible() || rd(vsync_intf) != 1) return -1;
    uint32_t f = rd(vsync_intf + DPU_FRAME_COUNT), l = rd(vsync_intf + DPU_LINE_COUNT);
    if (rd(vsync_intf + DPU_FRAME_COUNT) != f || l < 4 || l + 4 > vsync_lines) return 0;
    *frame = f;
    *line = l;
    return 1;
}
