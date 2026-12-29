/* Part of the loader (included by loader.c, not compiled alone): early UEFI A/B one-shot slot restore. */
#ifndef AB_SLOT_H
#define AB_SLOT_H

#include <stdint.h>
#include <stddef.h>

#ifndef XNULOADER_EFI_H
#include "../efi.h"
#endif

#define AB_GPT_SIGNATURE         0x5452415020494645ULL
#define AB_GPT_HEADER_MIN_SIZE   92u
#define AB_GPT_ENTRY_MIN_SIZE    128u
#define AB_GPT_MAX_BLOCK_SIZE    4096u
#define AB_GPT_MAX_TABLE_BYTES   65536u

#define AB_ATTR_PRIORITY_SHIFT   48u
#define AB_ATTR_PRIORITY_MASK    (0x3ULL << AB_ATTR_PRIORITY_SHIFT)
#define AB_ATTR_ACTIVE_BIT       50u
#define AB_ATTR_ACTIVE_MASK      (0x1ULL << AB_ATTR_ACTIVE_BIT)
#define AB_ATTR_TRIES_SHIFT      51u
#define AB_ATTR_TRIES_MASK       (0x7ULL << AB_ATTR_TRIES_SHIFT)
#define AB_ATTR_SUCCESSFUL_BIT   54u
#define AB_ATTR_SUCCESSFUL_MASK  (0x1ULL << AB_ATTR_SUCCESSFUL_BIT)
#define AB_ATTR_UNBOOTABLE_BIT   55u
#define AB_ATTR_UNBOOTABLE_MASK  (0x1ULL << AB_ATTR_UNBOOTABLE_BIT)
#define AB_ATTR_ALL_MASK         (0xFFULL << 48u)

#define AB_PRIORITY_MAX          3u
#define AB_PRIORITY_FALLBACK     2u
#define AB_TRIES_MAX             7u
#define AB_SLOT_KEEP             4
#define AB_BOOT_LUN_A            1u
#define AB_BOOT_LUN_B            2u
#define AB_MEM_CARDINFO_MIN_REV  0x00010002ULL

enum ab_slot_status {
	AB_SLOT_NOOP = 0,
	AB_SLOT_RESTORED = 1,
	AB_SLOT_NOT_FOUND = 2,
	AB_SLOT_ERR_IO = -1,
	AB_SLOT_ERR_GPT = -2,
	AB_SLOT_ERR_BACKUP_GPT = -3,
	AB_SLOT_ERR_LUN = -4
};

struct ab_slot_io {
	void *ctx;
	uint32_t block_size;
	uint64_t last_block;
	int (*read_blocks)(void *ctx, uint64_t lba, uint64_t bytes, void *buf);
	int (*write_blocks)(void *ctx, uint64_t lba, uint64_t bytes, const void *buf);
	int (*flush_blocks)(void *ctx);
	uint32_t (*set_boot_lun)(void *lun_ctx, uint32_t lun);
	void *lun_ctx;
};

struct ab_slot_result {
	int restored_slot;
	int deactivated_slot;
	uint32_t boot_lun;
	uint64_t old_attr_a;
	uint64_t old_attr_b;
	uint64_t new_attr_a;
	uint64_t new_attr_b;
};

static inline uint32_t
ab_attr_priority(uint64_t attr)
{
	return (uint32_t)((attr & AB_ATTR_PRIORITY_MASK) >> AB_ATTR_PRIORITY_SHIFT);
}

static inline uint32_t
ab_attr_active(uint64_t attr)
{
	return (uint32_t)((attr & AB_ATTR_ACTIVE_MASK) >> AB_ATTR_ACTIVE_BIT);
}

static inline uint32_t
ab_attr_tries(uint64_t attr)
{
	return (uint32_t)((attr & AB_ATTR_TRIES_MASK) >> AB_ATTR_TRIES_SHIFT);
}

static inline uint32_t
ab_attr_successful(uint64_t attr)
{
	return (uint32_t)((attr & AB_ATTR_SUCCESSFUL_MASK) >> AB_ATTR_SUCCESSFUL_BIT);
}

static inline uint32_t
ab_attr_unbootable(uint64_t attr)
{
	return (uint32_t)((attr & AB_ATTR_UNBOOTABLE_MASK) >> AB_ATTR_UNBOOTABLE_BIT);
}

static inline uint64_t
ab_attr_pack(uint64_t base, uint32_t priority, uint32_t active, uint32_t tries,
    uint32_t successful, uint32_t unbootable)
{
	uint64_t v = base & ~AB_ATTR_ALL_MASK;

	v |= ((uint64_t)(priority & 0x3u)) << AB_ATTR_PRIORITY_SHIFT;
	v |= ((uint64_t)(active & 0x1u)) << AB_ATTR_ACTIVE_BIT;
	v |= ((uint64_t)(tries & 0x7u)) << AB_ATTR_TRIES_SHIFT;
	v |= ((uint64_t)(successful & 0x1u)) << AB_ATTR_SUCCESSFUL_BIT;
	v |= ((uint64_t)(unbootable & 0x1u)) << AB_ATTR_UNBOOTABLE_BIT;
	return v;
}

uint32_t ab_slot_crc32(const uint8_t *buf, size_t len);
enum ab_slot_status ab_slot_restore_on_io(const struct ab_slot_io *io, struct ab_slot_result *out);
enum ab_slot_status ab_slot_restore_if_oneshot(efi_boot_services *bs, struct ab_slot_result *out);
enum ab_slot_status ab_slot_switch_on_io(const struct ab_slot_io *io, int slot, struct ab_slot_result *out);
enum ab_slot_status ab_slot_switch(efi_boot_services *bs, int slot, struct ab_slot_result *out);
enum ab_slot_status ab_slot_keep_on_io(const struct ab_slot_io *io, int slot, struct ab_slot_result *out);
enum ab_slot_status ab_slot_keep(efi_boot_services *bs, int slot, struct ab_slot_result *out);
int ab_slot_active(efi_boot_services *bs);

#endif
