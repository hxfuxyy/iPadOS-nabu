/* Included by dpu_flip_impl.h after its stream and MMIO helpers. */
#include "dpu_smmu_walk.h"

#define FLIP_POOL_MAX 7
static struct { uint64_t pa, bytes; } flip_pool[FLIP_POOL_MAX];
static unsigned flip_pool_count;
static bool flip_pool_invalid;

void
hakios_display_flip_pool_add(uint64_t pa, uint64_t bytes)
{
    if (!pa || (pa & 4095) || (bytes & 4095) || bytes < DPU_FRAME_BYTES ||
        pa >= (1ull << 32) || bytes > (1ull << 32) - pa || flip_pool_count == FLIP_POOL_MAX) {
        flip_pool_invalid = true;
        hakios_tl("fb_flip: invalid pool reservation PA %#llx bytes %#llx\n",
            (unsigned long long)pa, (unsigned long long)bytes);
        return;
    }
    flip_pool[flip_pool_count].pa = pa;
    flip_pool[flip_pool_count++].bytes = bytes;
}

static vm_offset_t flip_gr1, flip_cb;
static struct { uint64_t pa; vm_offset_t va; } flip_tables[8];
static unsigned flip_table_next;
static uint32_t flip_route;
static bool flip_privileged;
static struct flip_context {
    uint64_t ttbr0, ttbr1, mair;
    uint32_t sctlr, tcr, tcr2, cbar, cba2r;
} flip_ctx;
static uint32_t flip_smmu_scr0;
static struct { uint32_t slot, smr, s2cr; } flip_smr_saved[4];
static unsigned flip_smr_saved_count;

static uint64_t
flip_rd64(vm_offset_t address)
{
    uint32_t low = rd(address);
    return low | ((uint64_t)rd(address + 4) << 32);
}

static struct flip_context
flip_read_context(unsigned cb)
{
    struct flip_context ctx;
    ctx.cbar = rd(flip_gr1 + SMMU_CBAR(cb));
    ctx.cba2r = rd(flip_gr1 + SMMU_CBA2R(cb));
    ctx.sctlr = rd(flip_cb + SMMU_CB_SCTLR);
    ctx.tcr = rd(flip_cb + SMMU_CB_TCR);
    ctx.tcr2 = rd(flip_cb + SMMU_CB_TCR2);
    ctx.ttbr0 = flip_rd64(flip_cb + SMMU_CB_TTBR0);
    ctx.ttbr1 = flip_rd64(flip_cb + SMMU_CB_TTBR1);
    ctx.mair = flip_rd64(flip_cb + SMMU_CB_MAIR0);
    return ctx;
}

static bool
flip_smmu_unchanged(void)
{
    if (flip_stream() != flip_route) return false;
    if (flip_route == DPU_SMMU_BYPASS) return true;
    struct flip_context now = flip_read_context(flip_route & 255);
    return now.cbar == flip_ctx.cbar && now.cba2r == flip_ctx.cba2r &&
        now.sctlr == flip_ctx.sctlr && now.tcr == flip_ctx.tcr && now.tcr2 == flip_ctx.tcr2 &&
        now.ttbr0 == flip_ctx.ttbr0 && now.ttbr1 == flip_ctx.ttbr1 && now.mair == flip_ctx.mair;
}

static void
flip_smmu_save_slots(void)
{
    flip_smmu_scr0 = rd(flip_smmu + SMMU_SCR0);
    flip_smr_saved_count = 0;
    unsigned n = rd(flip_smmu + SMMU_IDR0) & 0xff;
    if (!n || n > 128) return;
    for (unsigned i = 0; i < n && flip_smr_saved_count < 4; i++) {
        uint32_t smr = rd(flip_smmu + SMMU_SMR(i));
        if (!(smr & 0x80000000u)) continue;
        unsigned mask = (smr >> 16) & 0x7fff;
        if (!((smr ^ 0x800u) & ~(mask | 0x420u) & 0x7fff)) {
            flip_smr_saved[flip_smr_saved_count].slot = i;
            flip_smr_saved[flip_smr_saved_count].smr = smr;
            flip_smr_saved[flip_smr_saved_count].s2cr = rd(flip_smmu + SMMU_S2CR(i));
            flip_smr_saved_count++;
        }
    }
}

static bool
flip_smmu_fast(void)
{
    if (rd(flip_smmu + SMMU_SCR0) != flip_smmu_scr0) return false;
    for (unsigned i = 0; i < flip_smr_saved_count; i++) {
        unsigned s = flip_smr_saved[i].slot;
        if (rd(flip_smmu + SMMU_SMR(s)) != flip_smr_saved[i].smr ||
            rd(flip_smmu + SMMU_S2CR(s)) != flip_smr_saved[i].s2cr) return false;
    }
    if (flip_route == DPU_SMMU_BYPASS) return true;
    struct flip_context now = flip_read_context(flip_route & 255);
    return now.cbar == flip_ctx.cbar && now.cba2r == flip_ctx.cba2r &&
        now.sctlr == flip_ctx.sctlr && now.tcr == flip_ctx.tcr && now.tcr2 == flip_ctx.tcr2 &&
        now.ttbr0 == flip_ctx.ttbr0 && now.ttbr1 == flip_ctx.ttbr1 && now.mair == flip_ctx.mair;
}

static bool
flip_pool_address(uint64_t pa)
{
    for (unsigned i = 0; i < flip_pool_count; i++)
        if (pa >= flip_pool[i].pa && pa - flip_pool[i].pa <= flip_pool[i].bytes - DPU_FRAME_BYTES) return true;
    return false;
}

static bool
flip_table_ram(uint64_t page)
{
    static const uint64_t ram[][2] = {
        {0x80000000, 0x85700000}, {0x85f40000, 0x86000000},
        {0x98f17000, 0x99000000}, {0x9a500000, 0x9e400000},
        {0x9f800000, 0xa4c00000}, {0xa8800000, 0xaf000000},
        {0xb0000000, 0xbcc00000}, {0xc0000000, 0x200000000ull},
    };
    for (unsigned i = 0; i < sizeof(ram)/sizeof(ram[0]); i++)
        if (page >= ram[i][0] && page <= ram[i][1] - PAGE_SIZE) return true;
    return false;
}

static void
flip_table_close(void)
{
    for (unsigned i = 0; i < sizeof(flip_tables)/sizeof(flip_tables[0]); i++) {
        if (flip_tables[i].va) ml_io_unmap(flip_tables[i].va, PAGE_SIZE);
        flip_tables[i].va = 0;
    }
    flip_table_next = 0;
}

static bool
flip_read_pte(uint64_t slot, uint64_t *pte)
{
    uint64_t page = slot & ~(uint64_t)PAGE_MASK;
    unsigned count = sizeof(flip_tables)/sizeof(flip_tables[0]);
    unsigned i;
    for (i = 0; i < count; i++)
        if (flip_tables[i].va && flip_tables[i].pa == page) break;
    if (i == count) {
        if (!flip_table_ram(page)) return false;
        i = flip_table_next++ % count;
        if (flip_tables[i].va) ml_io_unmap(flip_tables[i].va, PAGE_SIZE);
        flip_tables[i].va = io_map(page, PAGE_SIZE, VM_WIMG_DEFAULT, VM_PROT_READ, true);
        if (!flip_tables[i].va) return false;
        flip_tables[i].pa = page;
    }
    *pte = *(const volatile uint64_t *)(flip_tables[i].va + (slot & PAGE_MASK));
    return true;
}

static enum dpu_walk_status
flip_walk(uint64_t iova, struct dpu_walk *walk)
{
    return dpu_walk_s1(iova, flip_ctx.tcr, flip_ctx.tcr2, flip_ctx.ttbr0, flip_ctx.ttbr1,
        flip_read_pte, walk);
}

static unsigned
flip_mair(uint64_t pte)
{
    return (flip_ctx.mair >> (8 * ((pte >> 2) & 7))) & 255;
}

static bool
flip_readable(const struct dpu_walk *walk)
{
    return (walk->pte & DPU_PTE_AF) && (walk->user || flip_privileged);
}

static void
flip_log_walk(const char *name, uint64_t iova, enum dpu_walk_status status, const struct dpu_walk *walk)
{
    if (status == DPU_WALK_OK) {
        hakios_tl("fb_flip: %s IOVA %#llx -> PA %#llx size %#llx PTE %#llx AttrIndx %u MAIR %#x SH %u AP %u AF %u EL0 %u readable %u\n",
            name, (unsigned long long)iova, (unsigned long long)walk->pa,
            (unsigned long long)walk->size, (unsigned long long)walk->pte,
            (unsigned)(walk->pte >> 2 & 7), flip_mair(walk->pte), (unsigned)(walk->pte >> 8 & 3),
            (unsigned)(walk->pte >> 6 & 3), !!(walk->pte & DPU_PTE_AF), walk->user, flip_readable(walk));
        return;
    }
    static const char *const names[] = {"mapped", "unmapped", "unsupported", "table unreadable"};
    hakios_tl("fb_flip: %s IOVA %#llx %s (L%u slot %#llx PTE %#llx)\n",
        name, (unsigned long long)iova, names[status], walk->level,
        (unsigned long long)walk->slot, (unsigned long long)walk->pte);
}

static bool
flip_install_pte(uint64_t slot, uint64_t value, bool *changed)
{
    uint64_t page = slot & ~(uint64_t)PAGE_MASK;
    if (!flip_table_ram(page)) return false;
    vm_offset_t va = io_map(page, PAGE_SIZE, VM_WIMG_DEFAULT, VM_PROT_READ | VM_PROT_WRITE, true);
    if (!va) return false;
    volatile uint64_t *pte = (volatile uint64_t *)(va + (slot & PAGE_MASK));
    uint64_t expected = 0;
    bool installed = __atomic_compare_exchange_n(pte, &expected, value, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    if (installed) {
        *changed = true;
        hakios_cache_clean((uintptr_t)pte, (uintptr_t)pte + sizeof(*pte));
        hakios_tl("fb_flip: CB2 write slot PA %#llx = %#llx\n",
            (unsigned long long)slot, (unsigned long long)value);
    }
    ml_io_unmap(va, PAGE_SIZE);
    return installed;
}

static bool
flip_fill(uint64_t iova, uint64_t end, struct dpu_walk *walk, uint64_t attrs, bool *changed)
{
    while (walk->level < 3 && ((iova & (walk->size - 1)) || end - iova < walk->size || !walk->level)) {
        vm_offset_t page;
        if (kmem_alloc(kernel_map, &page, PAGE_SIZE, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
            VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) return false;
        uint64_t pa = kvtophys(page);
        hakios_cache_clean(page, page + PAGE_SIZE);
        if (!pa || (pa & ~DPU_PTE_ADDR) || !flip_table_ram(pa) ||
            pa >= dpu_s1_pa_limit(flip_ctx.tcr2) || !flip_install_pte(walk->slot, pa | 3, changed)) {
            kmem_free(kernel_map, page, PAGE_SIZE);
            return false;
        }

        if (flip_walk(iova, walk) != DPU_WALK_HOLE || walk->pte != 0) return false;
    }
    return flip_install_pte(walk->slot, iova | attrs | (walk->level == 3 ? 3 : 1), changed);
}

enum flip_pool_pass { FLIP_POOL_CHECK, FLIP_POOL_PREFLIGHT, FLIP_POOL_INSTALL };

static bool
flip_walk_pool(enum flip_pool_pass pass, uint64_t attrs, bool *changed)
{
    bool all = flip_pool_count && !flip_pool_invalid;
    for (unsigned i = 0; i < flip_pool_count; i++) {
        uint64_t start = flip_pool[i].pa, end = start + flip_pool[i].bytes;
        bool identity = true;
        if (pass == FLIP_POOL_CHECK)
            hakios_tl("fb_flip: pool %u PA %#llx bytes %#llx\n", i,
                (unsigned long long)start, (unsigned long long)(end - start));
        for (uint64_t iova = start; iova < end;) {
            struct dpu_walk walk;
            enum dpu_walk_status status = flip_walk(iova, &walk);
            bool ok = status == DPU_WALK_OK && walk.pa == iova && flip_readable(&walk);
            if (pass == FLIP_POOL_CHECK && (iova == start || (!ok && identity)))
                flip_log_walk("pool", iova, status, &walk);
            if (!ok) {
                identity = false;
                if (pass != FLIP_POOL_CHECK) {
                    if (status != DPU_WALK_HOLE || walk.pte || (!walk.user && !flip_privileged) ||
                        (pass == FLIP_POOL_INSTALL && !flip_fill(iova, end, &walk, attrs, changed))) {
                        flip_log_walk("map stopped at pool", iova, status, &walk);
                        return false;
                    }
                }
            }
            if (!walk.size) break;
            iova += walk.size - (iova & (walk.size - 1));
        }
        if (pass == FLIP_POOL_CHECK) {
            hakios_tl("fb_flip: pool %u full-range identity readable %s\n", i, identity ? "yes" : "no");
            all &= identity;
        }
    }
    return all;
}

static bool
flip_sync_cb(void)
{
    hakios_barrier();
    wr(flip_cb + SMMU_CB_TLBIALL, 0);
    hakios_tl("fb_flip: CB2 write TLBIALL = 0\n");
    hakios_barrier();
    wr(flip_cb + SMMU_CB_TLBSYNC, 0);
    hakios_tl("fb_flip: CB2 write TLBSYNC = 0\n");
    for (unsigned i = 0; i < 100; i++) {
        if (!(rd(flip_cb + SMMU_CB_TLBSTATUS) & 1)) {
            hakios_barrier();
            hakios_tl("fb_flip: CB2 TLB sync complete\n");
            return true;
        }
        sleep_ms(1);
    }
    hakios_tl("fb_flip: CB2 TLB sync timeout\n");
    return false;
}

static bool
flip_smmu_prove(uint32_t base, bool layout)
{
    flip_route = flip_stream();
    flip_smmu_save_slots();
    if (flip_route == DPU_SMMU_BYPASS) return true;
    if (flip_route == DPU_SMMU_UNKNOWN || (flip_route & 255) != 2) return false;

    uint32_t idr1 = rd(flip_smmu + SMMU_IDR1);
    unsigned spacing = idr1 >> 31 ? 65536 : 4096;
    unsigned cb_start = spacing * (2u << ((idr1 >> 28) & 7));
    if ((idr1 & 255) <= 2 || !(rd(flip_smmu + SMMU_IDR0) & (1u << 30))) return false;
    flip_gr1 = ml_io_map(base + spacing, FLIP_SMMU_SIZE);
    flip_cb = ml_io_map(base + cb_start + 2 * spacing, FLIP_SMMU_SIZE);
    if (!flip_gr1 || !flip_cb) {
        hakios_tl("fb_flip: CB2 MMIO mapping failed\n");
        return false;
    }
    flip_ctx = flip_read_context(2);
    hakios_tl("fb_flip: CB2 CBAR %#x CBA2R %#x SCTLR %#x TCR %#x TCR2 %#x TTBR0 %#llx TTBR1 %#llx MAIR %#llx\n",
        flip_ctx.cbar, flip_ctx.cba2r, flip_ctx.sctlr, flip_ctx.tcr, flip_ctx.tcr2,
        (unsigned long long)flip_ctx.ttbr0, (unsigned long long)flip_ctx.ttbr1, (unsigned long long)flip_ctx.mair);

    if (((flip_ctx.cbar >> 16) & 3) == 1 && (flip_ctx.sctlr & 1) == 0 && !(flip_ctx.sctlr & 0x10)) {
        hakios_tl("fb_flip: CB2 translation off (SCTLR %#x): addresses pass unchanged, flips allowed\n", flip_ctx.sctlr);
        return true;
    }
    if (((flip_ctx.cbar >> 16) & 3) != 1 || !(flip_ctx.cba2r & 1) || (flip_ctx.sctlr & 0x11) != 1) {
        hakios_tl("fb_flip: CB2 requires enabled little-endian AArch64 stage 1\n");
        return false;
    }
    struct dpu_walk boot;
    enum dpu_walk_status status = flip_walk(DPU_BOOT_FB, &boot);
    unsigned privcfg = flip_route >> 24;

    flip_privileged = privcfg == 3 || (!privcfg && status == DPU_WALK_OK &&
        !boot.user && (boot.pte & DPU_PTE_AF));
    flip_log_walk("boot", DPU_BOOT_FB, status, &boot);

    bool changed = false;
    bool proven = flip_walk_pool(FLIP_POOL_CHECK, 0, &changed);
    uint32_t map = 0;
    PE_parse_boot_argn("fb_flip_map", &map, sizeof(map));
    if (!proven && map == 1) {
        if (!layout || !flip_pool_count || flip_pool_invalid || status != DPU_WALK_OK ||
            !flip_readable(&boot) || flip_mair(boot.pte) < 16 || !flip_smmu_unchanged() ||
            !flip_walk_pool(FLIP_POOL_PREFLIGHT, 0, &changed)) {
            hakios_tl("fb_flip: CB2 map preflight refused\n");
        } else if (flip_smmu_unchanged()) {
            uint64_t attrs = (boot.pte & 0x31c) | DPU_PTE_AF | DPU_PTE_USER |
                (1ull << 7) | (1ull << 11) | (3ull << 53);
            bool installed = flip_walk_pool(FLIP_POOL_INSTALL, attrs, &changed);
            bool synced = !changed || flip_sync_cb();
            proven = installed && synced && flip_smmu_unchanged() &&
                flip_walk_pool(FLIP_POOL_CHECK, 0, &changed);
            hakios_tl("fb_flip: CB2 map %s\n", proven ? "complete" : "incomplete");
        } else {
            hakios_tl("fb_flip: CB2 map preflight refused\n");
        }
    } else if (!proven) {
        hakios_tl("fb_flip: CB2 identity not proven (fb_flip_map disabled)\n");
    }
    flip_table_close();
    return proven && flip_smmu_unchanged();
}
