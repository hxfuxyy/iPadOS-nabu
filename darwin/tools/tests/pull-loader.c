/* Exercise the exact OEM handler without firmware or hardware. */
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../../include/board/pull.h"

static const char *staged_data;
static uint64_t staged_len, flushed_start, flushed_end;
static char reply[5], message[128];
static void *allocation;
static unsigned allocations;
static int allocation_fail;
enum {AllocateAddress, EfiLoaderData, EfiConventionalMemory};
#define PAYLOAD_MAX_SIZE 0x04000000ULL
static uint64_t payload_at = 0xF0000000;
typedef struct { uint32_t type; uint64_t phys_start, pages; } efi_memory_descriptor;
static int get_memory_map(uint64_t *size, void *map, uint64_t *key, uint64_t *stride, uint32_t *version) {
    assert(*size >= 2 * sizeof(efi_memory_descriptor));
    if (!allocation) allocation = aligned_alloc(0x4000, HK_PULL_MAX + 0x8000);
    assert(allocation);
    efi_memory_descriptor descriptors[2] = {
        {EfiConventionalMemory, payload_at, PAYLOAD_MAX_SIZE >> 12},
        {EfiConventionalMemory, (uintptr_t)allocation, (HK_PULL_MAX + 0x8000) >> 12}
    };
    memcpy(map, descriptors, sizeof(descriptors));
    *size = sizeof(descriptors); *key = 0; *stride = sizeof(efi_memory_descriptor); *version = 1;
    return 0;
}
#define EFI_ERROR(s) ((s) != 0)
static int allocate_pages(int how, int type, uint64_t pages, uint64_t *pa) {
    assert(how == AllocateAddress && type == EfiLoaderData);
    assert(*pa == (uintptr_t)allocation && pages * 4096 == HK_PULL_MAX + 0x4000);
    if (allocation_fail) return 1;
    allocations++;
    return 0;
}
static struct {
    int (*allocate_pages)(int, int, uint64_t, uint64_t *);
    int (*get_memory_map)(uint64_t *, void *, uint64_t *, uint64_t *, uint32_t *);
} services = {allocate_pages, get_memory_map}, *BS = &services;
static void fb_reply(const char *code, const char *text) {
    strcpy(reply, code); strcpy(message, text);
}
static int starts_with(const char *s, const char *prefix) { return !strncmp(s, prefix, strlen(prefix)); }
static int str_eq(const char *a, const char *b) { return !strcmp(a,b); }
static void clean_dcache(uint64_t a, uint64_t b) { assert(b > a); }
static void flush_dcache(uint64_t a, uint64_t b) { flushed_start = a; flushed_end = b; }
#include "../../../arch/arm64/boot/src/pull.c"
#include "../../../arch/arm64/boot/src/pull_command.c"
#define shared (*pull_shared)
int main(void) {
    assert(pull_boot_enabled("pull=1"));
    assert(pull_boot_enabled("cpus=1 pull=1 -v"));
    assert(!pull_boot_enabled(""));
    assert(!pull_boot_enabled("pull=0"));
    assert(!pull_boot_enabled("pull=10"));
    assert(!pull_boot_enabled("notpull=1"));
    assert(!pull_boot_enabled("pull=1x"));
    assert(pull_start(0) && !allocations && !pull_enabled);
    allocation_fail = 1;
    assert(!pull_start(1) && !allocations && !pull_enabled);
    allocation_fail = 0;
    assert(pull_start(1) && allocations == 1 && pull_enabled);
    assert(!((uintptr_t)pull_shared & 0x3fff));
    assert(shared.buffer_pa >= (uintptr_t)allocation);
    assert(shared.buffer_pa + HK_PULL_MAX <= (uintptr_t)allocation + HK_PULL_MAX + 0x8000);
    assert(pull_start(0) && !pull_enabled);

    pull_command("oem pull", 1); assert(!strcmp(reply,"FAIL"));
    pull_enabled = 1;
    pull_command("oem pull", 0); assert(!strcmp(reply,"FAIL"));
    pull_command("oem pull request relative", 1); assert(!strcmp(reply,"FAIL") && !shared.ask.id);
    pull_command("oem pull request /cache with spaces", 1);
    assert(!strcmp(reply,"OKAY") && shared.ask.id == 1 && !strcmp(shared.ask.path,"/cache with spaces"));
    pull_command("oem pull request /other", 1); assert(!strcmp(reply,"FAIL") && shared.ask.id == 1);
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"FAIL") && !staged_data && !staged_len);
    shared.answer = (struct hk_pull_answer){1, HK_PULL_WRITING, 20, 0};
    pull_command("oem pull request /other", 1); assert(!strcmp(reply,"FAIL"));
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"FAIL"));
    shared.answer.state = HK_PULL_READY;
    shared.answer.length = HK_PULL_MAX + 1;
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"FAIL"));
    shared.answer.length = 19;
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"FAIL"));
    shared.answer.length = HK_PULL_MAX;
    pull_command("oem pull stage", 1);
    assert(!strcmp(reply,"OKAY") && staged_len == HK_PULL_MAX && (uintptr_t)staged_data == shared.buffer_pa);
    assert(flushed_start == shared.buffer_pa && flushed_end == shared.buffer_pa + HK_PULL_MAX);
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"OKAY")); /* retry stable data */
    pull_command("oem pull request /next", 1);
    assert(!strcmp(reply,"OKAY") && shared.ask.id == 2 && !staged_len && !staged_data);
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"FAIL")); /* stale READY */
    shared.answer = (struct hk_pull_answer){2, HK_PULL_ERROR, 123, 5};
    pull_command("oem pull status", 1); assert(!strcmp(reply,"OKAY"));
    pull_command("oem pull stage", 1); assert(!strcmp(reply,"FAIL"));
    pull_command("oem pull request /retry", 1); assert(!strcmp(reply,"OKAY"));
    shared.ask.id = shared.answer.id = UINT32_MAX; shared.answer.state = HK_PULL_ERROR;
    pull_command("oem pull request /wrap", 1); assert(!strcmp(reply,"FAIL"));
    assert(hk_pull_room(HK_PULL_MAX - 1, 1));
    assert(!hk_pull_room(HK_PULL_MAX, 1));
    assert(!hk_pull_room(UINT32_MAX, 2));
    assert(!hk_pull_room(0, HK_PULL_CHUNK + 1));
    staged_data = (const char *)(uintptr_t)shared.buffer_pa; staged_len = 20;
    assert(pull_start(0) && !staged_data && !staged_len && !pull_enabled);
    assert(pull_start(1) && allocations == 1 && !shared.ask.id && !shared.answer.state);
    free(allocation);
    puts("pull loader: passed");
}
