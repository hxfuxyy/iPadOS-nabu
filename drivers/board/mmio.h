/*
 * Register access for drivers: rd(address) and wr(address, value), 32 bits, on what ml_io_map()
 * returned. A driver picks one of three modes before including this file:
 *
 *   (nothing)             volatile load or store, as the compiler writes it; for real hardware
 *   HAKIOS_MMIO_SYNC      the same, with "dsb sy" after each write, for sequences where a write must
 *                         reach the device before what follows (a delay, another block's read)
 *   HAKIOS_MMIO_EXACT     each access is one plain "ldr" or "str" of a general register in its own
 *                         function. Some devices (at least the SMMU) are the hypervisor's emulation:
 *                         the access traps and is replayed, which works only for the simplest forms,
 *                         and the vendor's SMMU driver warns it "goes horribly wrong" for a store of
 *                         the zero register.
 *
 * A host test builds the driver with HAKIOS_MMIO_TEST and provides hakios_test_rd() and
 * hakios_test_wr() over a register model (workbench/README.md); the driver code is the same.
 */
#ifndef HAKIOS_MMIO_H
#define HAKIOS_MMIO_H

#include <mach/mach_types.h>

#if defined(HAKIOS_MMIO_TEST)

extern uint32_t hakios_test_rd(vm_offset_t address);
extern void hakios_test_wr(vm_offset_t address, uint32_t value);
#define rd(a)           hakios_test_rd(a)
#define wr(a, v)        hakios_test_wr((a), (v))

#elif defined(HAKIOS_MMIO_EXACT)

static uint32_t __attribute__((noinline, unused))
rd(vm_offset_t address)
{
	uint32_t value;

	__asm__ volatile ("ldr %w0, [%1]" : "=r" (value) : "r" (address) : "memory");
	return value;
}

static void __attribute__((noinline, unused))
wr(vm_offset_t address, uint32_t value)
{
	__asm__ volatile ("str %w0, [%1]" : : "r" (value), "r" (address) : "memory");
}

#else

static inline uint32_t
rd(vm_offset_t address)
{
	return *(volatile uint32_t *)address;
}

static inline void
wr(vm_offset_t address, uint32_t value)
{
	*(volatile uint32_t *)address = value;
#if defined(HAKIOS_MMIO_SYNC)
	__asm__ volatile ("dsb sy" ::: "memory");
#endif
}

#endif

#endif
