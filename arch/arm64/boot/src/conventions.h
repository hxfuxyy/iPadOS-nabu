/* Part of the loader (included by loader.c, not compiled alone): what the boot shim, the packer and the kernel agree on with the loader. */
/* ------------------------------------------------------------------------ */
/* Fixed conventions shared with the boot shim, the packer and the kernel   */

/* Where the boot shim puts the payload. Overridable at build time with -DPAYLOAD_BASE=...
 * for a shim that uses another address. */
#ifndef PAYLOAD_BASE
#define PAYLOAD_BASE        0xF0000000ULL
#endif
#define PAYLOAD_MAGIC       0x50554E58u

struct payload_header { uint32_t magic; uint32_t size; };
struct payload_entry { char name[16]; uint32_t size; uint32_t reserved; };

/* nabu's BootShim snapshots ABL's FDT at the tail of the original payload area. */
#define ABL_FDT_OFFSET      0x03e00000ULL
#define ABL_FDT_CAPACITY    0x001ff000u
#define ANDROID_SERIAL_SIZE 32

#define KERNEL_VIRT_BASE    0xFFFFFFF004000000ULL
#define KERNEL_LINK_OFFSET  0x03000000ULL
#define BASE_ALIGN          0x02000000ULL
#define MAX_MEM_SIZE        0x1F0000000ULL
/*
 * A root image too big for the payload area is placed here, at a fixed
 * offset inside the kernel's memory window, once; it then survives any
 * number of kernel runs (nothing writes to it: the root is read-only).
 */
#define RESIDENT_RD_OFFSET  0x08000000ULL
#define RESIDENT_RD_RESERVE 0x30000000ULL
#define PAGE_SIZE_MAX       0x4000ULL

#define LOG_PARTITION       u"logdump"
#define CHECKPOINT_SELFTEST 999
#define PANIC_LOG_SIZE      0x80000u
#define NVRAM_BANK_SIZE     0x2000u
/*
 * The panic log: the last MB of XNU's window, which the kernel is told is not its memory. (It used
 * to be the tail of the payload reservation, but under the Qualcomm hypervisor that RAM behaves as
 * Device memory -- DC ZVA and unaligned loads fault there -- while the window is ordinary DRAM.)
 */
#define PANIC_LOG_RESERVE   0x100000ULL
#define RAMLOG_RESERVE      0x200000ULL
#define TAIL_RESERVE        (PANIC_LOG_RESERVE + RAMLOG_RESERVE)
#define PANIC_LOG_BASE      (win_base + win_size - PANIC_LOG_RESERVE)
#define RAMLOG_BASE         (win_base + win_size - TAIL_RESERVE)
/* RAM reserved for the payload in the UEFI memory map. -DPAYLOAD_MAX_SIZE=... where the reservation is
 * bigger. */
#ifndef PAYLOAD_MAX_SIZE
#define PAYLOAD_MAX_SIZE    0x04000000ULL
#endif
