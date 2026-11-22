/* Resident allocation, separate from the kernel's memory window. Never allocated without pull=1. */
#include "../../../../include/board/pull.h"
static struct hk_pull_shared *pull_shared;
static int pull_enabled;
static int starts_with(const char *, const char *);
static int pull_boot_enabled(const char *args)
{
    for (const char *c = args; *c; c++)
        if ((c == args || c[-1] == ' ') && starts_with(c, "pull=1") &&
            (c[6] == 0 || c[6] == ' ')) return 1;
    return 0;
}

static int pull_start(int enabled)
{
    pull_enabled = 0;
    if (pull_shared && staged_data == (const char *)(uintptr_t)pull_shared->buffer_pa) {
        staged_data = NULL;
        staged_len = 0;
    }
    if (!enabled) return 1;
    if (!pull_shared) {
        static uint8_t map[65536];
        uint64_t size = sizeof(map), key, stride;
        uint32_t version;
        const uint64_t bytes = HK_PULL_MAX + 0x4000;
        if (EFI_ERROR(BS->get_memory_map(&size, map, &key, &stride, &version)) ||
            stride < sizeof(efi_memory_descriptor)) return 0;
        /* Some firmware calls the payload free. Explicitly exclude it, as choose_window does. */
        for (uint64_t off = 0; off + stride <= size; off += stride) {
            efi_memory_descriptor *d = (void *)(map + off);
            if (d->type != EfiConventionalMemory || d->pages > (~0ULL >> 12)) continue;
            uint64_t hi = d->phys_start + (d->pages << 12);
            uint64_t lo = (d->phys_start + 0x3fff) & ~0x3fffULL;
            if (hi < d->phys_start || lo < d->phys_start) continue;
            if (lo < payload_at + PAYLOAD_MAX_SIZE && hi > payload_at) {
                /* Try below the payload first, then above it. */
                if (lo > payload_at || bytes > payload_at - lo)
                    lo = (payload_at + PAYLOAD_MAX_SIZE + 0x3fff) & ~0x3fffULL;
                else hi = payload_at;
            }
            if (!lo || lo > hi || bytes > hi - lo) continue;
            uint64_t pa = lo;
            if (!EFI_ERROR(BS->allocate_pages(AllocateAddress, EfiLoaderData, bytes >> 12, &pa))) {
                pull_shared = (void *)(uintptr_t)pa;
                break;
            }
        }
        if (!pull_shared) return 0;
    }
    memset(pull_shared, 0, sizeof(*pull_shared));
    pull_shared->magic = HK_PULL_MAGIC;
    pull_shared->version = 1;
    pull_shared->capacity = HK_PULL_MAX;
    pull_shared->buffer_pa = (uint64_t)(uintptr_t)pull_shared + 0x4000;
    clean_dcache((uint64_t)(uintptr_t)pull_shared,
        (uint64_t)(uintptr_t)pull_shared + sizeof(*pull_shared));
    pull_enabled = 1;
    return 1;
}

static void pull_snapshot(void)
{
    /* Only XNU writes answer. Our clean initialization preceded XNU's mapping. */
    uint64_t at = (uint64_t)(uintptr_t)&pull_shared->answer;
    flush_dcache(at, at + sizeof(pull_shared->answer));
}
