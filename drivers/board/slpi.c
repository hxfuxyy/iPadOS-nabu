/*
 * slpi=1     Start the nabu sensor DSP and the SEE client (default off).
 * als_auto=1  Feed SEE lux into the backlight policy. The existing auto switch controls the policy.
 * The single worker owns the SMEM edge and all SEE state.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/startup.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/board/fwpart.h>
#include <sys/board/input.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/vnode.h>
#include <sys/vnode_internal.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"
#include "cache.h"
#include "cmd_db.h"
#include "display_power.h"
#include "glink_queue.h"
#include "ipc.h"
#include "kernel.h"
#include "log.h"
#include "mdt.h"
#define HAKIOS_MMIO_EXACT
#include "mmio.h"
#include "qrtr_frame.h"
#include "rpmh.h"
#include "scm.h"
#include "sensors_see.h"
#include "slpi.h"
#include "smem.h"
#include "smp2p.h"
#include "sns_reg.h"
#include "time.h"

#define SLPI_PAS                 12
#define SLPI_BASE                0x97b00000u
#define SLPI_SIZE                0x01400000u
#define SLPI_RELOCATABLE         (1u << 27)
#define SLPI_HOST                3
#define SLPI_SMP2P_OUT           430
#define SLPI_SMP2P_IN            481
#define SLPI_CRASH_REASON        424
#define SLPI_GLINK_DESC          478
#define SLPI_GLINK_TX            479
#define SLPI_GLINK_RX            480
#define SLPI_GLINK_BIT           24
#define SLPI_SMP2P_BIT           26
#define SLPI_FATAL               1u
#define SLPI_READY               2u
#define SLPI_HANDOVER            4u
#define SLPI_STOP_ACK            8u
#define SLPI_AOSS_SIZE           0x1000
#define SLPI_RSC_SIZE            0x4000
#define SLPI_PROXY_LEVEL         384
#define SLPI_MAX_SEGMENTS        32

extern lck_mtx_t hakios_aop_mailbox_lock, hakios_smem_alloc_lock;
extern const uint8_t *hakios_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);
extern void hakios_als_report(uint32_t millilux, const char *source);

static struct hakios_smem smem;
static vm_offset_t apcs, aoss, mutex_reg;
static uint32_t partition, partition_size, cacheline, smp_out, smp_in;
static bool aop_loaded, pas_started, als_auto, rotate;
static uint32_t restart_flag;

static uint8_t
slpi_image_byte(const uint8_t *data, uint32_t file_size, uint32_t at)
{
	return at < file_size ? data[at] : 0;
}

static uint64_t
slpi_image_word(const uint8_t *data, uint32_t file_size, uint32_t at)
{
	uint64_t word = 0;
	if (at + sizeof(word) <= file_size) {
		memcpy(&word, data + at, sizeof(word));
	} else if (at < file_size) {
		memcpy(&word, data + at, file_size - at);
	}
	return word;
}

static void
slpi_write_segment(volatile uint8_t *dest, const uint8_t *data, uint32_t file_size, uint32_t memory_size)
{
	uint32_t j = 0;
	for (; j < memory_size && ((uintptr_t)(dest + j) & (sizeof(uint64_t) - 1)); j++) {
		dest[j] = slpi_image_byte(data, file_size, j);
	}
	for (; j + sizeof(uint64_t) <= memory_size; j += sizeof(uint64_t)) {
		*(volatile uint64_t *)(dest + j) = slpi_image_word(data, file_size, j);
	}
	for (; j < memory_size; j++) {
		dest[j] = slpi_image_byte(data, file_size, j);
	}
}

static uint32_t
slpi_readback_differs(const volatile uint8_t *dest, const uint8_t *data, uint32_t file_size, uint32_t memory_size)
{
	uint32_t j = 0;
	for (; j < memory_size && ((uintptr_t)(dest + j) & (sizeof(uint64_t) - 1)); j++) {
		if (dest[j] != slpi_image_byte(data, file_size, j)) {
			return j;
		}
	}
	for (; j + sizeof(uint64_t) <= memory_size; j += sizeof(uint64_t)) {
		if (*(const volatile uint64_t *)(dest + j) != slpi_image_word(data, file_size, j)) {
			break;
		}
	}
	for (; j < memory_size; j++) {
		if (dest[j] != slpi_image_byte(data, file_size, j)) {
			return j;
		}
	}
	return UINT32_MAX;
}

/* Only mappings from this helper may be unmapped. */
static vm_offset_t
slpi_map(const char *name, vm_offset_t phys, vm_size_t size, unsigned wimg)
{
	if (startup_phase < STARTUP_SUB_KMEM) {
		hakios_say("SLPI: cannot map %s before kernel VM initialization\n", name);
		return 0;
	}
	hakios_say("SLPI: map %s at %#llx size %#llx\n", name, (unsigned long long)phys,
	    (unsigned long long)size);
	vm_offset_t addr = ml_io_map_unmappable(phys, size, wimg);
	hakios_say("SLPI: map %s %s\n", name, addr ? "done" : "failed");
	return addr;
}

static void
slpi_unmap(const char *name, vm_offset_t addr, vm_size_t size)
{
	if (addr) {
		vm_offset_t base = trunc_page(addr);
		hakios_say("SLPI: unmap %s\n", name);
		ml_io_unmap(base, round_page(size + (addr - base)));
		hakios_say("SLPI: unmap %s done\n", name);
	}
}

static void
ring(unsigned bit)
{
	static uint32_t traced;
	const uint32_t mask = 1u << bit;
	bool first = !(traced & mask);
	if (first) {
		hakios_say("SLPI: APCS doorbell bit %u first write\n", bit);
	}
	hakios_barrier();
	wr(apcs, mask);
	if (first) {
		hakios_barrier();
		traced |= mask;
		hakios_say("SLPI: APCS doorbell bit %u first write done\n", bit);
	}
}

static uint32_t
smem_read(uint32_t at)
{
	return rd((vm_offset_t)smem.at + at);
}

static void
smem_write(uint32_t at, uint32_t value)
{
	wr((vm_offset_t)smem.at + at, value);
}

/* GLINK item IDs are reused on every edge. Never look them up in the global partition. */
static uint32_t
edge_item(uint16_t id, uint32_t *size)
{
	static struct smem_item items[256];
	unsigned count = hakios_smem_items(&smem, partition, cacheline, items, 256);

	for (unsigned i = 0; i < count && i < 256; i++) {
		if (items[i].item == id) {
			*size = items[i].size;
			return items[i].offset;
		}
	}
	*size = 0;
	return 0;
}

/* Share the TCSR mutex with the other AP drivers. Drop the AP mutex before each retry sleep. */
static bool
smem_lock(uint16_t id)
{
	uint32_t owner = UINT32_MAX;
	bool touched = false;

	hakios_say("SLPI: SMEM item %u acquire AP allocation mutex and TCSR mutex\n", id);
	for (unsigned i = 0; i < 1000; i++) {
		if (lck_mtx_try_lock(&hakios_smem_alloc_lock)) {
			if (!touched) {
				hakios_say("SLPI: SMEM item %u acquired AP mutex, first TCSR claim\n", id);
			}
			wr(mutex_reg, 1);
			owner = rd(mutex_reg);
			if (!touched) {
				hakios_say("SLPI: SMEM item %u first TCSR claim read owner=%u\n", id, owner);
				touched = true;
			}
			if (owner == 1) {
				hakios_say("SLPI: SMEM item %u acquired AP and TCSR mutexes\n", id);
				return true;
			}
			lck_mtx_unlock(&hakios_smem_alloc_lock);
		}
		sleep_ms(1);
	}
	hakios_say("SLPI: SMEM item %u mutex timeout (last TCSR owner=%u)\n", id, owner);
	return false;
}

/* Publish an uncached SMEM entry in the AP/SLPI partition. */
static uint32_t
edge_alloc(uint16_t id, uint32_t bytes)
{
	struct smem_partition header;
	const uint32_t padded = (bytes + 7) & ~7u;
	const uint32_t needed = sizeof(struct smem_entry) + padded;
	uint32_t item = 0, size, at;
	if (!smem_lock(id)) {
		return 0;
	}
	item = edge_item(id, &size);
	if (item != 0) {
		if (size != bytes || (item & 3)) {
			item = 0;
		}
		goto out;
	}
	if (!hakios_smem_peek(&smem, partition, &header, sizeof(header)) ||
	    header.size != partition_size || header.free_uncached < sizeof(header) ||
	    (header.free_uncached & 7) || header.free_cached > header.size ||
	    header.free_uncached > header.free_cached || needed > header.free_cached - header.free_uncached) {
		goto out;
	}
	for (at = sizeof(header); at < header.free_uncached;) {
		struct smem_entry entry;
		if (header.free_uncached - at < sizeof(entry) ||
		    !hakios_smem_peek(&smem, partition + at, &entry, sizeof(entry)) ||
		    entry.canary != SMEM_CANARY || entry.item == id || entry.padding_header > header.free_uncached - at - sizeof(entry) ||
		    entry.size > header.free_uncached - at - sizeof(entry) - entry.padding_header) {
			goto out;
		}
		at += sizeof(entry) + entry.padding_header + entry.size;
	}
	at += partition;
	item = at + sizeof(struct smem_entry);
	hakios_say("SLPI: SMEM item %u publish %#x bytes at %#x\n", id, bytes, item);
	smem_write(at, SMEM_CANARY | (uint32_t)id << 16);
	smem_write(at + 4, padded);
	smem_write(at + 8, padded - bytes);
	smem_write(at + 12, 0);

	if (id != SLPI_GLINK_TX) {
		for (uint32_t i = 0; i < padded; i += 4) {
			smem_write(item + i, 0);
		}
	}
	hakios_barrier();
	smem_write(partition + offsetof(struct smem_partition, free_uncached), header.free_uncached + needed);
	hakios_barrier();
	hakios_say("SLPI: SMEM item %u published\n", id);
out:
	hakios_say("SLPI: SMEM item %u release TCSR and AP mutexes\n", id);
	wr(mutex_reg, 0);
	hakios_barrier();
	lck_mtx_unlock(&hakios_smem_alloc_lock);
	hakios_say("SLPI: SMEM item %u released both mutexes (offset=%#x)\n", id, item);
	return item;
}

static bool
qmp_wait(const char *step, uint32_t offset, uint32_t value)
{
	hakios_say("SLPI: AOSS QMP wait for %s\n", step);
	for (unsigned i = 0; i < 1000; i++) {
		if (rd(aoss + offset) == value) {
			hakios_say("SLPI: AOSS QMP %s observed\n", step);
			return true;
		}
		sleep_ms(1);
	}
	hakios_say("SLPI: AOSS QMP %s timed out\n", step);
	return false;
}

static void
qmp_notify(const char *step)
{
	hakios_say("SLPI: AOSS QMP notify %s\n", step);
	ring(0);
	hakios_barrier();
	hakios_say("SLPI: AOSS QMP notified %s\n", step);
}

static bool
qmp_channel(void)
{
	hakios_say("SLPI: AOSS QMP inspect channel\n");
	if (rd(aoss + QMP_OUR_LINK_ACK) == QMP_UP && rd(aoss + QMP_OUR_LINK) == QMP_UP &&
	    rd(aoss + QMP_OUR_CHANNEL_ACK) == QMP_UP && rd(aoss + QMP_OUR_CHANNEL) == QMP_UP &&
	    rd(aoss + QMP_THEIR_CHANNEL) == QMP_UP) {
		hakios_say("SLPI: AOSS QMP channel already up\n");
		return true;
	}
	hakios_say("SLPI: AOSS QMP bring link up\n");
	wr(aoss + QMP_THEIR_LINK_ACK, rd(aoss + QMP_THEIR_LINK));
	wr(aoss + QMP_OUR_LINK, QMP_UP);
	qmp_notify("link up");
	if (qmp_wait("link acknowledgement", QMP_OUR_LINK_ACK, QMP_UP)) {
		hakios_say("SLPI: AOSS QMP bring channel up\n");
		wr(aoss + QMP_OUR_CHANNEL, QMP_UP);
		qmp_notify("channel up");
		if (qmp_wait("peer channel up", QMP_THEIR_CHANNEL, QMP_UP)) {
			hakios_say("SLPI: AOSS QMP acknowledge peer channel\n");
			wr(aoss + QMP_THEIR_CHANNEL_ACK, QMP_UP);
			qmp_notify("peer channel acknowledgement");
			if (qmp_wait("channel acknowledgement", QMP_OUR_CHANNEL_ACK, QMP_UP)) {
				return true;
			}
		}
	}
	hakios_say("SLPI: AOSS QMP bring channel and link down\n");
	wr(aoss + QMP_OUR_CHANNEL, QMP_DOWN);
	wr(aoss + QMP_OUR_LINK, QMP_DOWN);
	qmp_notify("channel and link down");
	return false;
}

static bool
load_state(bool on)
{
	uint32_t words[QMP_MESSAGE / 4] = { 0 };
	bool ok = false;
	const char *vote = on ? "load_state on" : "load_state off";

	snprintf((char *)words, sizeof(words), "{class: image, res: load_state, name: slpi, val: %s}", on ? "on" : "off");
	hakios_say("SLPI: AOP %s acquire mailbox mutex\n", vote);
	lck_mtx_lock(&hakios_aop_mailbox_lock);
	hakios_say("SLPI: AOP %s acquired mailbox mutex\n", vote);
	hakios_say("SLPI: AOSS QMP read mailbox descriptor\n");
	uint32_t box = rd(aoss + QMP_OUR_BOX), size = rd(aoss + QMP_OUR_BOX_SIZE);
	uint32_t magic = rd(aoss + QMP_MAGIC), version = rd(aoss + QMP_VERSION);
	hakios_say("SLPI: AOSS QMP descriptor read magic=%#x version=%u box=%#x size=%#x\n",
	    magic, version, box, size);
	if (magic == QMP_MAGIC_VALUE && version == 1 && qmp_box_usable(box, size, SLPI_AOSS_SIZE) &&
	    qmp_channel() && qmp_wait("mailbox idle", box, 0)) {
		hakios_say("SLPI: AOP %s write vote\n", vote);
		for (unsigned i = 0; i < QMP_MESSAGE / 4; i++) {
			wr(aoss + box + 4 + 4 * i, words[i]);
		}
		hakios_barrier();
		wr(aoss + box, QMP_MESSAGE);
		qmp_notify(vote);
		ok = qmp_wait("vote acknowledgement", box, 0);
	}
	hakios_say("SLPI: AOP %s release mailbox mutex\n", vote);
	lck_mtx_unlock(&hakios_aop_mailbox_lock);
	hakios_say("SLPI: AOP %s released mailbox mutex, vote %s\n", vote, ok ? "acked" : "failed");
	return ok;
}

static bool
proxy_power(const struct hakios_board *board)
{
	static const char *const names[] = { "lcx.lvl", "lmx.lvl", "xo.lvl" };
	const unsigned count = sizeof(names) / sizeof(names[0]);
	uint32_t address[3] = { 0 }, value[3] = { 0, 0, 3 };
	vm_offset_t db = slpi_map("RPMh cmd-db", board->rpmh.cmd_db, board->rpmh.cmd_db_size, VM_WIMG_WCOMB);
	if (!db) {
		return false;
	}
	const struct cmd_db_header *header = (const struct cmd_db_header *)db;
	hakios_say("SLPI: RPMh cmd-db read LCX/LMX ARC corners and XO\n");
	for (unsigned i = 0; i < 2; i++) {
		uint16_t levels[16];
		unsigned n = 0;
		uint32_t resource = hakios_cmd_db_levels(header, board->rpmh.cmd_db_size, names[i], levels, 16, &n);
		for (unsigned j = 0; j < n; j++) {
			if (levels[j] >= SLPI_PROXY_LEVEL) {
				address[i] = resource;
				value[i] = j;
				hakios_say("SLPI: RPMh %s level %u is corner %u\n", names[i], levels[j], j);
				break;
			}
		}
	}
	address[2] = hakios_cmd_db_address(header, board->rpmh.cmd_db_size, names[2]);
	hakios_say("SLPI: RPMh cmd-db read done\n");
	slpi_unmap("RPMh cmd-db", db, board->rpmh.cmd_db_size);
	for (unsigned i = 0; i < count; i++) {
		if (address[i] >> 16 != CMD_DB_ARC) {
			hakios_say("SLPI: RPMh ARC vote %s unavailable\n", names[i]);
			return false;
		}
	}

	vm_offset_t rsc = slpi_map("RPMh APPS DRV2", board->rpmh.rsc, SLPI_RSC_SIZE, VM_WIMG_IO);
	if (!rsc) {
		return false;
	}
	hakios_say("SLPI: RPMh acquire AP TCS mutex\n");
	hakios_rpmh_lock();
	hakios_say("SLPI: RPMh acquired AP TCS mutex\n");
	for (unsigned i = 0; i < count; i++) {
		hakios_say("SLPI: RPMh send %s address=%#x data=%u\n", names[i], address[i], value[i]);
	}

	hakios_say("SLPI: RPMh APPS DRV2 submit %u votes via shared active TCS0 at offset %#x\n",
	    count, board->rpmh.tcs_offset);
	const char *error = hakios_rpmh_send_rsc(rsc, board->rpmh.tcs_offset, address, value, count);
	hakios_say("SLPI: RPMh shared active TCS0 returned: %s\n", error ? error : "acked");
	hakios_say("SLPI: RPMh release AP TCS mutex\n");
	hakios_rpmh_unlock();
	hakios_say("SLPI: RPMh released AP TCS mutex\n");
	for (unsigned i = 0; i < count; i++) {
		hakios_say("SLPI: RPMh %s batch result: %s\n", names[i], error ? error : "acked");
	}
	slpi_unmap("RPMh APPS DRV2", rsc, SLPI_RSC_SIZE);
	return error == NULL;
}

static bool
pas(const char *action, uint64_t call, unsigned args, uint64_t address, uint64_t size)
{
	uint64_t response = UINT64_MAX;
	hakios_say("SLPI: 1 PAS %s begin\n", action);
	int rc = hakios_scm_call(SCM_64 | SCM_SIP | call, args, SLPI_PAS, address, size, &response);
	hakios_say("SLPI: 1 PAS %s: rc=%d response=%#llx\n", action, rc, (unsigned long long)response);
	return rc == 0 && response == 0;
}

/* The staged firmware can be owned by the small image or by the mounted root. */
static const uint8_t *
root_firmware(const char *name, uint64_t *size)
{
	char path[48];
	vnode_t vnode;
	vfs_context_t context = vfs_context_kernel();
	struct vnode_attr attributes;
	uint8_t *data = NULL;

	if (rootvnode == NULLVP) {
		return NULL;
	}
	snprintf(path, sizeof(path), "/fw/%s", name);
	if (vnode_lookup(path, 0, &vnode, context) != 0) {
		return NULL;
	}
	VATTR_INIT(&attributes);
	VATTR_WANTED(&attributes, va_data_size);
	if (vnode_getattr(vnode, &attributes, context) == 0 && attributes.va_data_size > 0 &&
	    attributes.va_data_size <= SLPI_SIZE) {
		vm_size_t length = (vm_size_t)attributes.va_data_size;
		data = kalloc_data(length, Z_WAITOK);
		if (data) {
			int residual = 0;
			int error = vn_rdwr(UIO_READ, vnode, (caddr_t)data, (int)length, 0, UIO_SYSSPACE, 0,
			    vfs_context_ucred(context), &residual, vfs_context_proc(context));
			if (error || residual) {
				kfree_data(data, length);
				data = NULL;
			} else {
				*size = length;
			}
		}
	}
	vnode_put(vnode);
	return data;
}

static void
free_firmware(const uint8_t *data, uint64_t size)
{
	uint8_t *owned = __DECONST(uint8_t *, data);
	kfree_data(owned, size);
}

struct slpi_image {
	const char *name;
	const uint8_t *metadata;
	uint64_t size;
	const char *partition;
	bool owned;
};

static struct slpi_image
firmware_find(void)
{
	static const char *const names[] = { "slpi_nb", "slpi" };
	struct slpi_image image = { 0 };

	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		char name[24];

		snprintf(name, sizeof(name), "%s.mdt", names[i]);
		image.partition = hakios_fwpart_find(name, NULL, NULL);
		while (image.partition != NULL) {
			image.metadata = hakios_fwpart_read(image.partition, name, PAGE_SIZE, &image.size);
			if (image.metadata) {
				image.name = names[i];
				image.owned = true;
				return image;
			}
			image.partition = hakios_fwpart_find(name, NULL, image.partition);
		}
	}
	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		char name[24];
		snprintf(name, sizeof(name), "%s.mdt", names[i]);
		image.name = names[i];
		image.owned = false;
		image.metadata = hakios_image_file("fw", name, &image.size, NULL);
		if (!image.metadata) {
			image.owned = true;
			image.metadata = root_firmware(name, &image.size);
		}
		if (image.metadata) {
			return image;
		}
	}
	return image;
}

struct slpi_segment {
	struct elf_segment elf;
	const uint8_t *data;
};

/* Same PAS metadata and relocation sequence as ADSP, for the stock SLPI reservation. */
static bool
firmware_load(const struct slpi_image *image, bool *pas_initialized)
{
	struct slpi_segment segments[SLPI_MAX_SEGMENTS] = { 0 };
	struct elf_segment hash = { 0 };
	const uint8_t *metadata = image->metadata;
	uint64_t metadata_size = image->size;
	const char *name = image->name;
	vm_offset_t buffer = 0, region = 0;
	uint32_t lowest = UINT32_MAX, highest = 0, span = 0;
	unsigned loaded = 0;
	bool done = false;

	unsigned count = mdt_segment_count(metadata, metadata_size, SLPI_MAX_SEGMENTS, PAGE_SIZE);
	if (count == 0 || metadata[5] != 1) {
		goto invalid;
	}
	mdt_segment(metadata, 1, &hash);
	if (!MDT_HASH(hash.flags) || !mdt_header_whole(count, hash.file_size, metadata_size)) {
		goto invalid;
	}
	for (unsigned i = 0; i < count; i++) {
		struct elf_segment *elf = &segments[i].elf;
		mdt_segment(metadata, i, elf);
		if (!mdt_loaded(elf)) {
			continue;
		}
		if (!(elf->flags & SLPI_RELOCATABLE) || elf->file_size > elf->memory_size ||
		    elf->memory_size > SLPI_SIZE || elf->paddr > UINT32_MAX - elf->memory_size) {
			goto invalid;
		}
		if (elf->paddr < lowest) {
			lowest = elf->paddr;
		}
		if (elf->paddr + elf->memory_size > highest) {
			highest = elf->paddr + elf->memory_size;
		}
		for (unsigned j = 0; j < i; j++) {
			struct elf_segment *other = &segments[j].elf;
			if (mdt_loaded(other) && elf->paddr < other->paddr + other->memory_size &&
			    other->paddr < elf->paddr + elf->memory_size) {
				goto invalid;
			}
		}
		loaded++;
	}
	if (!loaded || (lowest & (PAGE_SIZE - 1)) || highest - lowest > SLPI_SIZE) {
		goto invalid;
	}
	span = (uint32_t)round_page(highest - lowest);

	for (unsigned i = 0; i < count; i++) {
		struct elf_segment *elf = &segments[i].elf;
		if (mdt_loaded(elf) && elf->file_size) {
			char split[24];
			uint64_t size = 0;
			snprintf(split, sizeof(split), "%s.b%02u", name, i);
			if (image->partition != NULL) {
				segments[i].data = hakios_fwpart_read(image->partition, split, elf->file_size, &size);
			} else {
				segments[i].data = image->owned ? root_firmware(split, &size) :
				    hakios_image_file("fw", split, &size, NULL);
			}
			if (!segments[i].data || size != elf->file_size) {
				hakios_say("SLPI: 1 firmware %s missing or wrong size (want %#x, got %#llx)\n",
				    split, elf->file_size, (unsigned long long)size);
				if (image->owned && segments[i].data) {
					free_firmware(segments[i].data, size);
				}
				segments[i].data = NULL;
				goto out;
			}
		}
	}

	hakios_say("SLPI: 1 firmware %s: %u load segments, %#x bytes at %#x\n", name, loaded, span, SLPI_BASE);
	region = slpi_map("SLPI firmware DRAM", SLPI_BASE, span, VM_WIMG_WCOMB);
	if (!region || kmem_alloc(kernel_map, &buffer, PAGE_SIZE, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
	    VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		hakios_say("SLPI: 1 firmware mapping or metadata allocation failed\n");
		goto out;
	}
	hakios_say("SLPI: 1 prepare PAS metadata and clean cache\n");
	memcpy((void *)buffer, metadata, metadata_size);
	hakios_cache_flush(buffer, buffer + PAGE_SIZE);
	hakios_barrier();
	hakios_say("SLPI: 1 PAS metadata prepared\n");
	uint64_t physical = kvtophys(buffer);
	if (!physical || !pas("init-image", SCM_PAS_INIT_IMAGE, SCM_VALUE_AND_BUFFER, physical, 0)) {
		goto out;
	}
	*pas_initialized = true;
	if (!pas("mem-setup", SCM_PAS_MEM_SETUP, SCM_THREE_VALUES, SLPI_BASE, span)) {
		goto out;
	}
	hakios_say("SLPI: 1 write firmware DRAM\n");
	for (unsigned i = 0; i < count; i++) {
		struct elf_segment *elf = &segments[i].elf;
		if (mdt_loaded(elf)) {
			slpi_write_segment((volatile uint8_t *)region + (elf->paddr - lowest), segments[i].data,
			    elf->file_size, elf->memory_size);
		}
	}
	hakios_barrier();
	hakios_say("SLPI: 1 firmware DRAM write done, start readback\n");
	for (unsigned i = 0; i < count; i++) {
		struct elf_segment *elf = &segments[i].elf;
		if (mdt_loaded(elf)) {
			uint32_t at = slpi_readback_differs((const volatile uint8_t *)region + (elf->paddr - lowest),
			    segments[i].data, elf->file_size, elf->memory_size);
			if (at != UINT32_MAX) {
				hakios_say("SLPI: 1 firmware readback differs in segment %u at %#x\n", i, at);
				goto out;
			}
		}
	}
	done = true;
	hakios_say("SLPI: 1 firmware copied and verified\n");
	goto out;
invalid:
	hakios_say("SLPI: 1 invalid %s MDT or image outside the SLPI reservation\n", name);
out:
	if (buffer) {
		kmem_free(kernel_map, buffer, PAGE_SIZE);
	}
	slpi_unmap("SLPI firmware DRAM", region, span);
	for (unsigned i = 0; i < count; i++) {
		if (image->owned && segments[i].data) {
			free_firmware(segments[i].data, segments[i].elf.file_size);
		}
	}
	return done;
}

static bool
smp_words(struct smp2p *words)
{
	uint32_t size;
	if (!smp_in) {
		uint32_t item = edge_item(SLPI_SMP2P_IN, &size);
		if (!item || size < sizeof(*words)) {
			return false;
		}
		smp_in = item;
	}
	return hakios_smem_peek(&smem, smp_in, words, sizeof(*words)) && words->magic == SMP2P_MAGIC &&
	       (words->version & 0xff) == SMP2P_VERSION && words->local == SLPI_HOST && words->remote == 0;
}

static uint32_t
smp_state(void)
{
	struct smp2p words;
	if (!smp_words(&words)) {
		return 0;
	}
	uint32_t version = SMP2P_VERSION | (words.version & (SMP2P_RESTART_ACKS << 8));
	uint32_t flags = (words.flags & SMP2P_RESTART_DONE) ? SMP2P_RESTART_ACK : 0;
	if (smem_read(smp_out + SMP2P_AT_VERSION) != version || restart_flag != flags) {
		smem_write(smp_out + SMP2P_AT_VERSION, version);
		smem_write(smp_out + SMP2P_AT_FLAGS, flags);
		restart_flag = flags;
		ring(SLPI_SMP2P_BIT);
	}
	int index = smp2p_entry(&words, "slave-kernel");
	return index >= 0 ? words.entry[index].value : 0;
}

static void
crash_reason(void)
{
	uint32_t size;
	uint32_t item = hakios_smem_item(&smem, 0, SLPI_HOST, SLPI_CRASH_REASON, &size);
	char reason[129] = { 0 };
	if (item && size && hakios_smem_peek(&smem, item, reason, size < 128 ? size : 128)) {
		hakios_say("SLPI: crash reason: %s\n", reason);
	}
}

static bool
smp_prepare(void)
{
	struct smp2p peer;
	hakios_say("SLPI: 1 SMP2P inspect inbound item %u\n", SLPI_SMP2P_IN);
	if (smp_words(&peer)) {
		hakios_say("SLPI: 1 existing peer SMP2P state, cold boot required\n");
		return false;
	}
	hakios_say("SLPI: 1 SMP2P inbound item checked, prepare AP item %u\n", SLPI_SMP2P_OUT);
	smp_out = edge_alloc(SLPI_SMP2P_OUT, sizeof(struct smp2p));
	if (!smp_out) {
		hakios_say("SLPI: 1 cannot allocate SMP2P item %u\n", SLPI_SMP2P_OUT);
		return false;
	}
	uint32_t name[4] = { 0 };
	const char names[2][16] = { "master-kernel", "sleepstate" };
	hakios_say("SLPI: 1 SMP2P publish AP state\n");
	smem_write(smp_out + SMP2P_AT_VERSION, 0);
	smem_write(smp_out, SMP2P_MAGIC);
	smem_write(smp_out + SMP2P_AT_PROCESSORS, SLPI_HOST << 16);
	smem_write(smp_out + SMP2P_AT_COUNTS, 16 | 2u << 16);
	smem_write(smp_out + SMP2P_AT_FLAGS, 0);
	for (unsigned i = 0; i < 2; i++) {
		memcpy(name, names[i], sizeof(name));
		for (unsigned word = 0; word < 4; word++) {
			smem_write(smp_out + SMP2P_AT_NAME(i) + word * 4, name[word]);
		}
		smem_write(smp_out + SMP2P_AT_VALUE(i), 0);
	}
	hakios_barrier();
	smem_write(smp_out + SMP2P_AT_VERSION, SMP2P_VERSION | SMP2P_RESTART_ACKS << 8);
	hakios_barrier();
	hakios_say("SLPI: 1 SMP2P AP state published\n");
	ring(SLPI_SMP2P_BIT);
	hakios_say("SLPI: 1 SMP2P items AP=%u DSP=%u, polling ready and handover\n", SLPI_SMP2P_OUT, SLPI_SMP2P_IN);
	return true;
}

static bool
smp_ready(void)
{
	uint32_t seen = 0;
	uint64_t until = now_us() + 10000000;
	hakios_say("SLPI: 1 SMP2P wait for ready and handover\n");
	while (now_us() < until) {
		uint32_t state = smp_state();
		if (state & SLPI_FATAL) {
			hakios_say("SLPI: 1 SMP2P fatal state=%#x\n", state);
			crash_reason();
			return false;
		}
		if ((state & SLPI_READY) && !(seen & SLPI_READY)) {
			hakios_say("SLPI: 1 SMP2P ready state=%#x\n", state);
		}
		if ((state & SLPI_HANDOVER) && !(seen & SLPI_HANDOVER)) {
			hakios_say("SLPI: 1 SMP2P handover state=%#x, shared AP proxy votes retained\n", state);
		}
		seen |= state;
		if ((seen & (SLPI_READY | SLPI_HANDOVER)) == (SLPI_READY | SLPI_HANDOVER)) {
			return true;
		}
		sleep_ms(2);
	}
	hakios_say("SLPI: 1 SMP2P timeout (observed %#x, want ready and handover)\n", seen);
	crash_reason();
	return false;
}

#include "slpi_link.h"
#include "slpi_client.h"

static bool
wait_for_launchd(void)
{
	char name[MAXCOMLEN + 1];

	hakios_say("SLPI: wait for launchd (PID 1) before hardware bring-up\n");
	for (unsigned i = 0; i < 120; i++) {
		proc_name(1, name, sizeof(name));
		if (strcmp(name, "launchd") == 0 || strcmp(name, "launchd.darwin") == 0 ||
		    strncmp(name, "launchd.development", MAXCOMLEN) == 0) {
			hakios_say("SLPI: PID 1 is %s, starting hardware bring-up\n", name);
			return true;
		}
		sleep_ms(1000);
	}
	hakios_say("SLPI: launchd wait timed out\n");
	return false;
}

static void
slpi_thread(__unused void *arg, __unused wait_result_t wait_result)
{
	const struct hakios_board *board = hakios_board();
	struct slpi_image image = { 0 };
	bool pas_initialized = false;
	unsigned stage = 1;

	if (!wait_for_launchd()) {
		goto out;
	}
	hakios_say("SLPI: 1 start PAS and SMP2P\n");
	image = firmware_find();
	if (!image.metadata) {
		hakios_say("SLPI: 1 firmware missing in " HAKIOS_FWPART_IMAGE " and /fw\n");
		goto out;
	}

	apcs = slpi_map("APCS IPC page", board->ipc.apcs, sizeof(uint32_t), VM_WIMG_IO);
	aoss = slpi_map("AOSS QMP message RAM", board->ipc.aoss, SLPI_AOSS_SIZE, VM_WIMG_IO);
	mutex_reg = slpi_map("SMEM TCSR mutex", board->ipc.smem_lock, sizeof(uint32_t), VM_WIMG_IO);
	smem = (struct hakios_smem){
		(const volatile uint8_t *)slpi_map("SMEM", board->ipc.smem, board->ipc.smem_size, VM_WIMG_WCOMB),
		board->ipc.smem_size
	};
	if (!apcs || !aoss || !mutex_reg || !smem.at) {
		hakios_say("SLPI: 1 IPC maps unavailable\n");
		goto out;
	}
	hakios_say("SLPI: 1 SMEM read AP/SLPI partition table (remote PID %u)\n", SLPI_HOST);
	partition = hakios_smem_partition(&smem, 0, SLPI_HOST, &cacheline, &partition_size);
	hakios_say("SLPI: 1 SMEM partition lookup done, offset=%#x size=%#x\n", partition, partition_size);
	if (!partition) {
		goto out;
	}
	if (!smp_prepare() || !proxy_power(board) || !firmware_load(&image, &pas_initialized)) {
		goto out;
	}
	if (image.owned) {
		free_firmware(image.metadata, image.size);
		image.metadata = NULL;
	}
	aop_loaded = load_state(true);
	if (!aop_loaded || !pas("authenticate-reset", SCM_PAS_AUTH_AND_RESET, SCM_ONE_VALUE, 0, 0)) {
		goto out;
	}
	pas_started = true;
	if (!smp_ready()) {
		goto out;
	}

	stage = 2;
	if (!glink_prepare() || !link_start()) {
		goto out;
	}
	stage = 3;

	uint64_t open_until = now_us() + 5000000;
	uint64_t until = now_us() + 60000000;
	while (!fastrpc_slpi_ready() && now_us() < until &&
	    (rpc_channel.open || now_us() < open_until) && slpi_poll()) {
		sleep_ms(2);
	}
	if (!fastrpc_slpi_ready()) {
		hakios_say("fastrpc: SLPI listener unavailable (peer=%u ack=%u failed=%u)\n",
		    rpc_channel.peer, rpc_channel.acknowledged, rpc_channel.failed);
		goto out;
	}
	if (!see_discover()) {
		goto out;
	}
	stage = 4;
	if (!see_start_streams()) {
		goto out;
	}
	stage = 5;
	see_start_consumers();

	bool dark_paused = false;
	for (;;) {
		bool dark = hakios_display_dark();
		if (dark && !dark_paused) {
			if (!see_set_streams_paused(true)) {
				break;
			}
			dark_paused = true;
		} else if (!dark && dark_paused) {
			if (!see_set_streams_paused(false)) {
				break;
			}
			dark_paused = false;
		}

		uint32_t rx_tail = smem_read(link.descriptor + GLINK_THEIR_TAIL);
		uint32_t tx_head = smem_read(link.descriptor + GLINK_OUR_HEAD);

		if (!slpi_poll()) {
			break;
		}
		if (dark &&
		    smem_read(link.descriptor + GLINK_THEIR_TAIL) == rx_tail &&
		    smem_read(link.descriptor + GLINK_OUR_HEAD) == tx_head) {
			hakios_display_sleep_ms(2000);
		} else {
			sleep_ms(5);
		}
	}
out:
	sensors_hid = 0;
	sensors_motion = 0;
	sensors_gyro = 0;
	sensors_compass = 0;
	if (image.owned && image.metadata) {
		free_firmware(image.metadata, image.size);
	}
	hakios_say("SLPI: stopped at stage %u\n", stage);
	if (pas_started && !(smp_state() & SLPI_FATAL)) {
		hakios_say("SLPI: 1 SMP2P request stop\n");
		smem_write(smp_out + SMP2P_AT_VALUE(0), 1);
		ring(SLPI_SMP2P_BIT);
		uint32_t state = 0;
		for (unsigned i = 0; i < 250; i++) {
			state = smp_state();
			if (state & (SLPI_FATAL | SLPI_STOP_ACK)) {
				break;
			}
			sleep_ms(1);
		}
		hakios_say("SLPI: 1 SMP2P stop %s (state=%#x)\n",
		    state & SLPI_STOP_ACK ? "acked" : "not acknowledged", state);
		smem_write(smp_out + SMP2P_AT_VALUE(0), 0);
		ring(SLPI_SMP2P_BIT);
	}
	bool dsp_stopped = !pas_initialized || pas("shutdown", SCM_PAS_SHUTDOWN, SCM_ONE_VALUE, 0, 0);
	fastrpc_slpi_release(dsp_stopped);
	if (!dsp_stopped) {
		hakios_say("SLPI: shutdown unconfirmed; retaining GLINK, IPC mappings and AOP load_state\n");
	} else {
		if (aop_loaded) {
			load_state(false);
		}
		glink_release();
		slpi_unmap("SMEM", (vm_offset_t)smem.at, smem.size);
		slpi_unmap("SMEM TCSR mutex", mutex_reg, sizeof(uint32_t));
		slpi_unmap("AOSS QMP message RAM", aoss, SLPI_AOSS_SIZE);
		slpi_unmap("APCS IPC page", apcs, sizeof(uint32_t));
		hakios_say("SLPI: teardown complete\n");
	}
	thread_terminate(current_thread());
}

void
hakios_slpi_init(void)
{
	const struct hakios_board *board = hakios_board();
	uint32_t on = 0, auto_arg = 0, rotate_arg = 0;
	thread_t thread;

	if (!board || strcmp(board->name, "nabu") != 0 ||
	    (PE_parse_boot_argn("slpi", &on, sizeof(on)) && on != 1)) {
		return;
	}
	if (!board->ipc.apcs || !board->ipc.aoss ||
	    !board->ipc.smem || !board->ipc.smem_lock || !board->rpmh.cmd_db || !board->rpmh.rsc) {
		hakios_say("SLPI: 1 slpi=1 requires nabu's APCS/SMEM and RPMh resources\n");
		return;
	}
	als_auto = !PE_parse_boot_argn("als_auto", &auto_arg, sizeof(auto_arg)) || auto_arg == 1;
	rotate = PE_parse_boot_argn("rotate", &rotate_arg, sizeof(rotate_arg)) && rotate_arg == 1;

	if (!fastrpc_slpi_reserve()) {
		return;
	}
	if (kernel_thread_start(slpi_thread, NULL, &thread) != KERN_SUCCESS) {
		hakios_say("SLPI: 1 could not start worker\n");
		fastrpc_slpi_release(true);
		return;
	}
	thread_deallocate(thread);
}
