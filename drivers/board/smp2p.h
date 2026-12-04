/*
 * SMP2P: how two of the SoC's processors tell each other their state. Each side has an item in the
 * shared memory (board/smem.h) with up to sixteen named words of 32 bits; a side changes a word of
 * its own item and rings the other's SMP2P doorbell. The item's shape, once, for the drivers that
 * talk to another processor.
 *
 * Layout: Linux drivers/soc/qcom/smp2p.c.
 */
#ifndef HAKIOS_SMP2P_H
#define HAKIOS_SMP2P_H

#include <libkern/libkern.h>
#include <mach/mach_types.h>

/* An SMP2P item: who it is from and to, and up to 16 named words. */
struct smp2p {
	uint32_t magic;
	uint32_t version;
	uint16_t local, remote, total, valid;
	uint32_t flags;
	struct {
		char name[16];
		uint32_t value;
	} entry[16];
};
#define SMP2P_MAGIC             0x504d5324
#define SMP2P_VERSION           1
#define SMP2P_RESTART_ACKS      1u
#define SMP2P_RESTART_DONE      (1u << 0)
#define SMP2P_RESTART_ACK       (1u << 1)
/* where the words of an item are, for writing them one at a time */
#define SMP2P_AT_VERSION        4
#define SMP2P_AT_PROCESSORS     8
#define SMP2P_AT_COUNTS         12
#define SMP2P_AT_FLAGS          16
#define SMP2P_AT_NAME(i)        (20 + 20 * (i))
#define SMP2P_AT_VALUE(i)       (36 + 20 * (i))

/* Which of an item's valid words has that name; -1: none. (The item is a copy: the other side writes the original.) */
static inline int
smp2p_entry(const struct smp2p *words, const char *name)
{
	for (unsigned i = 0; i < words->valid && i < 16; i++) {
		if (strncmp(words->entry[i].name, name, sizeof(words->entry[i].name)) == 0) {
			return (int)i;
		}
	}
	return -1;
}

#endif
