/*
 * clang -D_DEFAULT_SOURCE -std=gnu11 -Wall -Wextra -Werror -Wno-unused-but-set-global -fsanitize=address,undefined \
 *   -Iworkbench/slpi_registry_fake -Iworkbench/fakekernel workbench/slpi_registry_test.c \
 *   workbench/fakekernel/fakekernel.c -lz -pthread -o /tmp/slpi_registry_test
 */
#include <assert.h>
#include <errno.h>

#include "../drivers/board/sns_reg.c"
#include "../drivers/board/scm.h"
#define PAGE_SHIFT 14
static int reserve_contig(void *map, vm_offset_t *address, vm_size_t size, vm_offset_t mask,
    int max_pnum, int pnum_mask, int flags, int tag);
static void fake_scm_instruction(uint64_t regs[8]);
#define hakios_scm_instruction fake_scm_instruction
#define kmem_alloc_contig reserve_contig
#include "../drivers/board/fastrpc_slpi.c"
#undef kmem_alloc_contig
#undef hakios_scm_instruction
#include "../drivers/board/glink_queue.h"
#include "../drivers/board/qrtr_frame.h"
#include "../drivers/board/sensors_see.h"
#include "../drivers/board/smem.h"

static uint8_t shared[0x9000];
static struct hakios_smem smem = { shared, sizeof(shared) };
#define SLPI_HOST 3
#define SLPI_GLINK_DESC 478
#define SLPI_GLINK_TX 479
#define SLPI_GLINK_RX 480
#define SLPI_GLINK_BIT 24

static uint32_t
edge_alloc(uint16_t id, uint32_t size)
{
	assert(id == SLPI_GLINK_DESC || id == SLPI_GLINK_TX);
	assert(size <= 0x4000);
	return id == SLPI_GLINK_DESC ? 0x20 : 0x100;
}

static uint32_t
edge_item(uint16_t id, uint32_t *size)
{
	assert(id == SLPI_GLINK_RX);
	*size = 0x4000;
	return 0x4100;
}

static uint32_t smem_read(uint32_t off) { return rpc_word(shared + off); }
static void smem_write(uint32_t off, uint32_t word) { rpc_store(shared + off, word); }
static void ring(unsigned bit) { assert(bit == SLPI_GLINK_BIT); }
static uint32_t smp_state(void) { return 0; }
static void crash_reason(void) { assert(false); }
#define SLPI_FATAL 1
#include "../drivers/board/slpi_link.h"

static void see_receive(const uint8_t *data, uint32_t size) { (void)data; (void)size; }

struct test_vnode {
	unsigned io, refs;
	const char *data;
	size_t size;
};
static const uint64_t config_mtime[] = { 1794069725, 123 };
static struct test_vnode mtime_file = { .data = (const char *)config_mtime, .size = sizeof(config_mtime) };
static struct test_vnode registry_dir;
static struct dirent **staged_entries;
static unsigned staged_count, staged_batches;
static struct test_vnode registry_file = { .data = "registry test\n" };

vfs_context_t vfs_context_kernel(void) { return NULL; }
void *vfs_context_ucred(vfs_context_t ctx) { return ctx; }
void *vfs_context_proc(vfs_context_t ctx) { return ctx; }
bool vnode_isreg(vnode_t vn) { return vn->data != NULL; }
bool vnode_isdir(vnode_t vn) { return !vnode_isreg(vn); }
int vnode_ref(vnode_t vn) { assert(vn->io); vn->refs++; return 0; }
void vnode_rele(vnode_t vn) { assert(vn->refs); vn->refs--; }
int vnode_getwithref(vnode_t vn) { assert(vn->refs); vn->io++; return 0; }
void vnode_put(vnode_t vn) { assert(vn->io); vn->io--; }

int
vnode_lookup(const char *path, int flags, vnode_t *vn, vfs_context_t ctx)
{
	(void)ctx;
	assert(flags == VNODE_LOOKUP_NOFOLLOW_ANY);
	const char root[] = "/hakios/fw/sensors/mnt/vendor/persist/sensors/registry";
	if (!strcmp(path, "/hakios/fw/sensors/.sns_config_mtime/sensor.json")) {
		*vn = &mtime_file;
		(*vn)->io++;
		return 0;
	}
	if (!strcmp(path, "/hakios/fw/sensors/vendor/etc/sensors/config/sensor.json") ||
	    !strcmp(path, "/hakios/fw/sensors/vendor/etc/sensors/sns_reg_config") ||
	    !strcmp(path, "/hakios/fw/sensors/vendor/etc/sensors/hals.conf")) {
		*vn = &registry_file;
		(*vn)->io++;
		return 0;
	}
	if (strncmp(path, root, sizeof(root) - 1)) {
		return ENOENT;
	}
	const char *tail = path + sizeof(root) - 1;
	if (!strcmp(tail, "/registry")) {
		*vn = &registry_dir;
	} else if (!strcmp(tail, "/registry/test.config") || !strcmp(tail, "/sns_reg_version")) {
		*vn = &registry_file;
	} else {
		return ENOENT;
	}
	(*vn)->io++;
	return 0;
}

int
vnode_getattr(vnode_t vn, struct vnode_attr *attr, vfs_context_t ctx)
{
	(void)ctx;
	assert(vn->io);
	attr->va_data_size = vn->size ? vn->size : vn->data ? strlen(vn->data) : 0;
	return 0;
}

int
vn_rdwr(int rw, vnode_t vn, caddr_t dest, int len, off_t offset, int space,
    int flags, void *cred, int *resid, void *proc)
{
	(void)flags;
	(void)cred;
	(void)proc;
	assert(rw == UIO_READ && space == UIO_SYSSPACE && vn->io && vn->data);
	assert((size_t)offset + len <= (vn->size ? vn->size : strlen(vn->data)));
	memcpy(dest, vn->data + offset, (size_t)len);
	*resid = 0;
	return 0;
}

uio_t
uio_create(int n, off_t offset, int space, int rw)
{
	assert(n == 1 && space == UIO_SYSSPACE && rw == UIO_READ);
	uio_t uio = calloc(1, sizeof(*uio));
	uio->offset = offset;
	return uio;
}

int uio_addiov(uio_t uio, user_addr_t base, size_t len)
{
	uio->base = (char *)base;
	uio->resid = len;
	return 0;
}
void uio_free(uio_t uio) { free(uio); }

int
VNOP_READDIR(vnode_t vn, struct uio *uio, int flags, int *eof, int *entries, vfs_context_t ctx)
{
	(void)ctx;
	assert(vn->io && vnode_isdir(vn) && flags == 0);
	if (staged_entries) {
		char *dst = uio->base;
		*entries = 0;
		while ((unsigned)uio->offset < staged_count) {
			const struct dirent *entry = staged_entries[uio->offset];
			size_t len = strlen(entry->d_name);
			struct sns_dirent header = {
				.ino = (uint32_t)entry->d_ino, .reclen = (sizeof(header) + len + 4) & ~3u,
				.namlen = len, .type = entry->d_type,
			};
			if (header.reclen > uio->resid) {
				break;
			}
			memcpy(dst, &header, sizeof(header));
			memcpy(dst + sizeof(header), entry->d_name, len + 1);
			dst += header.reclen;
			uio->resid -= header.reclen;
			uio->offset++;
			(*entries)++;
		}
		*eof = (unsigned)uio->offset == staged_count;
		staged_batches++;
		return 0;
	}
	const struct sns_dirent record = { .ino = 5, .reclen = 20, .namlen = 11, .type = DT_REG };
	assert(!uio->offset && uio->resid >= record.reclen);
	memcpy(uio->base, &record, sizeof(record));
	memcpy(uio->base + sizeof(record), "test.config", sizeof("test.config"));
	uio->resid -= record.reclen;
	uio->offset = 1;
	*eof = 1;
	*entries = 1;
	return 0;
}

static uint64_t pool_phys = 0xcd084000;
static const uint64_t scm_phys = 0x91000000;
static unsigned share_calls, reclaim_calls, pool_frees, reserve_calls;
static bool reject_share, reject_reclaim, interrupt_share, reject_reserve;
static uint64_t session;

static int
reserve_contig(void *map, vm_offset_t *address, vm_size_t size, vm_offset_t mask,
    int max_pnum, int pnum_mask, int flags, int tag)
{
	assert(map == kernel_map && address == &rpc.allocation && !*address);
	assert(size == 0x30000 && mask == PAGE_MASK && !pnum_mask);
	assert(max_pnum == (UINT32_MAX >> PAGE_SHIFT));
	assert(flags == (KMA_KOBJECT | KMA_ZERO | KMA_DATA) && tag == VM_KERN_MEMORY_IOKIT);
	reserve_calls++;
	return reject_reserve ? KERN_FAILURE : kmem_alloc_contig(map, address, size, mask,
	    max_pnum, pnum_mask, flags, tag);
}

void
kmem_free(void *map, vm_offset_t address, vm_size_t size)
{
	assert(map == kernel_map);
	if (address == rpc.allocation) {
		assert(size == RPC_ALLOCATION_BYTES);
		pool_frees++;
	} else {
		assert(address == rpc.scm_page && size == PAGE_SIZE);
	}
	free((void *)address);
}

uint64_t
kvtophys(vm_offset_t addr)
{
	assert(addr);
	assert(addr == rpc.allocation + PAGE_SIZE || addr == rpc.scm_page);
	return addr == rpc.scm_page ? scm_phys : pool_phys;
}

static void
fake_scm_instruction(uint64_t regs[8])
{
	const struct rpc_assign *page = (const void *)rpc.scm_page;
	bool share = page->args[0] == 4;
	assert(regs[0] == (session ? SCM_INTERRUPTED : 0x42000c16));
	assert(regs[1] == 0x1117 && regs[2] == scm_phys && regs[3] == 16);
	assert(regs[4] == scm_phys + 64 && regs[5] == scm_phys + 192 && regs[6] == session);
	assert(page->address == pool_phys && page->size == 0x28000);
	assert(page->source[0] == 3 && page->source[1] == 5);
	assert(page->dest[0].vmid == 3 && page->dest[0].permission == 7);
	assert(page->dest[1].vmid == 5 && page->dest[1].permission == 7);
	assert(page->args[1] == scm_phys + 128 && page->args[2] == (share ? 48 : 24));
	assert(page->args[0] == (share ? 4 : 8) && !page->args[3]);
	if (share) {
		share_calls++;
		if (interrupt_share) {
			regs[0] = SCM_INTERRUPTED;
			regs[1] = 42; /* The next attempt must reload argument registers. */
			regs[6] = ++session;
			return;
		}
	} else {
		reclaim_calls++;
	}
	regs[0] = 0;
	regs[1] = share ? reject_share : reject_reclaim;
}

static unsigned packet_count, initially_shared;
static struct rpc_message sent[128];

static bool
fake_send(const void *packet, uint32_t length)
{
	assert(length == sizeof(struct rpc_message));
	assert(packet_count < sizeof(sent) / sizeof(sent[0]));
	assert(rpc.shared && share_calls > initially_shared);
	memcpy(&sent[packet_count++], packet, length);
	return true;
}

/* Only the test writes the DSP side's DMA output. */
static void
respond(struct rpc_call *call, int result)
{
	struct rpc_response response = { .context = call->msg.context & ~3ull, .retval = result };
	fastrpc_slpi_receive(&response, RPC_RESPONSE_BYTES);
}

static uint32_t
reverse(uint32_t handle, uint32_t sc, const struct sns_reg_arg *in, const uint32_t *out)
{
	assert(rpc.listener.waiting);
	uint32_t at = 0;
	uint8_t *packet = rpc_data(&rpc.listener, 3);
	for (unsigned i = 0; i < ((sc >> 16) & 255); i++) {
		rpc_store(packet + at, in[i].size);
		at += 4;
		if (in[i].size) {
			at = (at + 7) & ~7u;
			memcpy(packet + at, in[i].data, in[i].size);
		}
		at += in[i].size;
	}
	for (unsigned i = 0; i < ((sc >> 8) & 255); i++) {
		rpc_store(packet + at, out[i]);
		at += 4;
	}
	uint32_t prim[] = { 0x1234, handle, sc, at };
	memcpy(rpc_data(&rpc.listener, 2), prim, sizeof(prim));
	respond(&rpc.listener, 0);
	fastrpc_slpi_poll(fake_send);
	assert(rpc.listener.waiting);
	assert(rpc_word(rpc_data(&rpc.listener, 0)) == 0x1234);
	return rpc_word(rpc_data(&rpc.listener, 0) + 4);
}

static void
attach_wire_test(void)
{
	/*
	 * Reconstruct Linux INIT_ATTACH_SNS with the test DMA base and client ID.
	 * Normalize the per-run AP virtual page base to 0xffff800000000000.
	 */
	static const uint8_t request[] = {
		0x00, 0x00, 0x00, 0x00, 0x4e, 0x53, 0x00, 0x00,
		0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
		0x00, 0x40, 0x08, 0xcd, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	};
	static const uint8_t payload[4096] = {
		/* remote_buf at 0x00 */
		0x00, 0x02, 0x00, 0x00, 0x00, 0x80, 0xff, 0xff,
		0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		/* invoke_buf at 0x10 */
		0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		/* phy_page at 0x18 */
		0x00, 0x40, 0x08, 0xcd, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		[0x200] = 0x4e, 0x53,
	};
	assert(packet_count == 1 && !memcmp(&sent[0], request, sizeof(request)));
	uint8_t actual[sizeof(payload)];
	memcpy(actual, (const void *)rpc.arena, sizeof(actual));
	uint64_t pv;
	memcpy(&pv, actual, sizeof(pv));
	assert(pv == (uintptr_t)rpc_data(&rpc.control, 0));
	pv = 0xffff800000000000ull + (pv - rpc.arena);
	memcpy(actual, &pv, sizeof(pv));
	assert(!memcmp(actual, payload, sizeof(actual)));

	/* A truncated reply must leave the original request waiting. */
	const uint8_t reply[] = { 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	fastrpc_slpi_receive(reply, sizeof(reply) - 1);
	assert(rpc.control.waiting && !rpc.control.complete);
	fastrpc_slpi_receive(reply, sizeof(reply));
	assert(!rpc.control.waiting && rpc.control.complete);
}

static uint8_t *
reverse_output(void)
{
	return rpc_data(&rpc.listener, 1) + 8;
}

static uint32_t
path_call(uint32_t handle, unsigned method, const char *path, uint32_t mode, uint32_t out_size)
{
	uint32_t prim[] = { (uint32_t)strlen(path) + 1, mode };
	if (method == 31) {
		prim[1] = prim[0];
		prim[0] = 31;
	}
	struct sns_reg_arg in[] = {
		rpc_input(prim, method == 29 || method == 31 ? 8 : 4),
		rpc_input(path, (uint32_t)strlen(path) + 1),
	};
	return reverse(handle, RPC_SC(method, 2, out_size != 0), in, &out_size);
}

static uint32_t
file_open(uint32_t handle, const char *path, const char *mode)
{
	uint32_t prim[] = { (uint32_t)strlen(path) + 1, (uint32_t)strlen(mode) + 1 };
	struct sns_reg_arg in[] = {
		rpc_input(prim, sizeof(prim)), rpc_input(path, prim[0]), rpc_input(mode, prim[1]),
	};
	const uint32_t out = 4;
	assert(!reverse(handle, RPC_SC(0, 3, 1), in, &out));
	return rpc_word(reverse_output());
}

static uint32_t
file_call(uint32_t handle, unsigned method, uint32_t token, uint32_t out_size)
{
	const struct sns_reg_arg in = rpc_input(&token, 4);
	return reverse(handle, RPC_SC(method, 1, out_size != 0), &in, &out_size);
}

static void
overlay_test(uint32_t handle)
{
	const char dir[] = "/persist/sensors/registry/registry";
	const char temp[] = "/persist/sensors/registry/registry/temp";
	const char original[] = "/mnt/vendor/persist/sensors/registry/registry/test.config";
	const char subdir[] = "/persist/sensors/registry/registry/newdir";
	const char nested[] = "/persist/sensors/registry/registry/newdir/temp";
	const char prop[] = "/mnt/vendor/persist/sensors/registry/file1";
	assert(path_call(handle, 31, prop, 0, 96) == ENOENT);
	const char config[] = "/vendor/etc/sensors/config/sensor.json";
	assert(!path_call(handle, 31, config, 0, 96));
	assert(rpc_word(reverse_output() + 64) == config_mtime[0]);
	assert(rpc_word(reverse_output() + 72) == config_mtime[1]);
	assert(!file_call(handle, 3, file_open(handle, "/vendor/etc/sensors/sns_reg_config", "r"), 0));
	assert(!file_call(handle, 3, file_open(handle, "/vendor/etc/sensors/hals.conf", "r"), 0));
	assert(!path_call(handle, 31, "hals.conf", 0, 96));
	assert(!path_call(handle, 31, dir, 0, 96));
	assert(S_ISDIR(rpc_word(reverse_output() + 24)));

	/* Mirror the trace's method-19 directory request in read mode. */
	const uint32_t env_prim[] = { sizeof("ADSP_LIBRARY_PATH"), sizeof(";"), sizeof(dir), sizeof("rb") };
	const struct sns_reg_arg env[] = { rpc_input(env_prim, sizeof(env_prim)),
		rpc_input("ADSP_LIBRARY_PATH", env_prim[0]), rpc_input(";", env_prim[1]),
		rpc_input(dir, env_prim[2]), rpc_input("rb", env_prim[3]) };
	const uint32_t env_out = 4;
	assert(!reverse(handle, RPC_SC(19, 5, 1), env, &env_out));
	uint32_t token = rpc_word(reverse_output());
	uint32_t prim[] = { token, 3, 0 };
	struct sns_reg_arg in[] = { rpc_input(prim, 8), rpc_input("xyz", 3) };
	uint32_t out[] = { 8, 3 };
	assert(reverse(handle, RPC_SC(4, 1, 2), in, out) == EISDIR);
	assert(!file_call(handle, 13, token, 4) && rpc_word(reverse_output()) == 1);
	assert(!file_call(handle, 14, token, 0));
	assert(!file_call(handle, 13, token, 4) && rpc_word(reverse_output()) == 0);
	assert(!file_call(handle, 3, token, 0));

	assert(path_call(handle, 29, dir, 0700, 0) == EEXIST);
	assert(!path_call(handle, 29, subdir, 0700, 0));
	token = file_open(handle, nested, "w+b");
	assert(path_call(handle, 30, subdir, 0, 0) == 39);
	assert(!path_call(handle, 24, nested, 0, 0)); /* Open stream survives unlink. */
	assert(!path_call(handle, 30, subdir, 0, 0));
	assert(!file_call(handle, 3, token, 0));

	uint32_t old_reader = file_open(handle, original, "r");
	uint32_t editor = file_open(handle, original, "r+");
	prim[0] = editor;
	assert(!reverse(handle, RPC_SC(5, 2, 1), in, out));
	assert(rpc_word(reverse_output()) == 3);
	prim[0] = old_reader;
	assert(!reverse(handle, RPC_SC(4, 1, 2), in, out));
	assert(!memcmp(reverse_output() + 16, "xyz", 3));
	assert(!file_call(handle, 3, editor, 0));

	token = file_open(handle, temp, "wb+");
	prim[0] = token;
	assert(!reverse(handle, RPC_SC(5, 2, 1), in, out));
	assert(!file_call(handle, 23, token, 0));
	assert(!file_call(handle, 8, token, 4) && rpc_word(reverse_output()) == 3);
	out[0] = 4;
	out[1] = prim[1] = 8;
	assert(!reverse(handle, RPC_SC(6, 1, 2), in, out));
	assert(rpc_word(reverse_output()) == 8 && rpc_word(reverse_output() + 8) == 3);
	uint64_t pos;
	memcpy(&pos, reverse_output() + 8, 8);
	assert(!file_call(handle, 11, token, 0));
	in[1] = rpc_input(&pos, 8);
	assert(!reverse(handle, RPC_SC(7, 2, 0), in, out));
	assert(!file_call(handle, 8, token, 4) && rpc_word(reverse_output()) == 3);

	prim[0] = 32;
	prim[1] = token;
	prim[2] = 1;
	in[0].size = 12;
	assert(!reverse(handle, RPC_SC(31, 1, 0), in, out));
	assert(!file_call(handle, 10, token, 8) && rpc_word(reverse_output()) == 1);

	prim[0] = 33;
	prim[1] = sizeof(temp);
	prim[2] = sizeof(original);
	const struct sns_reg_arg rename[] = {
		in[0], rpc_input(temp, sizeof(temp)), rpc_input(original, sizeof(original)),
	};
	assert(!reverse(handle, RPC_SC(31, 3, 0), rename, out));
	assert(path_call(handle, 31, temp, 0, 96) == ENOENT);
	assert(!path_call(handle, 31, original, 0, 96) && rpc_word(reverse_output() + 40) == 1);
	assert(!file_call(handle, 10, old_reader, 8) &&
	    rpc_word(reverse_output()) == strlen(registry_file.data));
	assert(!file_call(handle, 3, old_reader, 0));
	assert(!file_call(handle, 3, token, 0));

	token = file_open(handle, original, "ab+");
	uint32_t seek[] = { token, 0, 0 };
	struct sns_reg_arg seek_in = rpc_input(seek, sizeof(seek));
	assert(!reverse(handle, RPC_SC(9, 1, 0), &seek_in, NULL));
	prim[0] = token;
	prim[1] = 3;
	in[0].size = 8;
	in[1] = rpc_input("123", 3);
	out[0] = 8;
	assert(!reverse(handle, RPC_SC(5, 2, 1), in, out));
	assert(!file_call(handle, 8, token, 4) && rpc_word(reverse_output()) == 4);
	assert(!file_call(handle, 3, token, 0));

	assert(!path_call(handle, 26, dir, 0, 8));
	uint64_t dir_token;
	memcpy(&dir_token, reverse_output(), 8);
	const struct sns_reg_arg dir_in = rpc_input(&dir_token, 8);
	const uint32_t dir_out = 264;
	assert(!reverse(handle, RPC_SC(28, 1, 1), &dir_in, &dir_out));
	assert(!strcmp((const char *)reverse_output() + 4, "test.config"));
	assert(!reverse(handle, RPC_SC(28, 1, 1), &dir_in, &dir_out));
	assert(rpc_word(reverse_output() + 260) == 1);
	assert(!reverse(handle, RPC_SC(27, 1, 0), &dir_in, NULL));

	assert(!path_call(handle, 24, original, 0, 0));
	assert(path_call(handle, 31, original, 0, 96) == ENOENT);
	assert(overlay_bytes == 0);

	/* The same Linux directory payload as the live call, including a count query
	 * for the public API that wraps Qualcomm's internal get_dirlist helper. */
	uint32_t lengths[] = { sizeof("ADSP_LIBRARY_PATH"), sizeof(";"), 0 };
	const struct sns_reg_arg search[] = { rpc_input(lengths, sizeof(lengths)),
		rpc_input("ADSP_LIBRARY_PATH", lengths[0]), rpc_input(";", lengths[1]), rpc_input(NULL, 0) };
	const uint32_t search_out = 6;
	assert(!reverse(handle, RPC_SC(21, 4, 1), search, &search_out));
	assert(rpc_word(reverse_output()) == 1);

	const char key[] = "SNS_TEST_PATH";
	const char value[] = "/vendor/etc/sensors";
	uint32_t set_prim[] = { sizeof(key), sizeof(value), 1 };
	struct sns_reg_arg env_in[] = { rpc_input(set_prim, sizeof(set_prim)),
		rpc_input(key, sizeof(key)), rpc_input(value, sizeof(value)) };
	assert(!reverse(handle, RPC_SC(17, 3, 0), env_in, NULL));
	uint32_t get_out[] = { 4, 5 };
	set_prim[1] = 5;
	env_in[0].size = 8;
	assert(!reverse(handle, RPC_SC(16, 2, 2), env_in, get_out));
	assert(rpc_word(reverse_output()) == sizeof(value));
	assert(!strcmp((const char *)reverse_output() + 8, "/ven"));
	env_in[0].size = 4;
	assert(!reverse(handle, RPC_SC(18, 2, 0), env_in, NULL));
	env_in[0].size = 8;
	assert(reverse(handle, RPC_SC(16, 2, 2), env_in, get_out) == UINT32_MAX);
}

static void
listener_test(void)
{
	assert(fastrpc_slpi_reserve() && reserve_calls == 1);
	assert(!rpc.started && !share_calls && !rpc.scm_page && !rpc.reply && !packet_count);
	assert(fastrpc_slpi_poll(fake_send));
	assert(reserve_calls == 1);
	attach_wire_test();
	assert(fastrpc_slpi_poll(fake_send));
	assert(packet_count == 2 && sent[1].pid == RPC_PROCESS && sent[1].context == 0x22);
	assert(sent[1].handle == 3 && sent[1].scalars == RPC_SC(3, 0, 0) && !sent[1].address && !sent[1].size);
	respond(&rpc.control, 0);
	assert(fastrpc_slpi_poll(fake_send));
	assert(sent[2].handle == 0 && sent[2].scalars == RPC_SC(0, 2, 2));
	assert(!strcmp((char *)rpc_data(&rpc.control, 1), "adsp_default_listener"));
	rpc_store(rpc_data(&rpc.control, 2), 0x410);
	respond(&rpc.control, 0);
	fastrpc_slpi_poll(fake_send);
	assert(packet_count == 5 && sent[3].handle == 3 && sent[3].scalars == RPC_SC(4, 2, 2));
	assert(sent[4].handle == 0x410 && !sent[4].scalars && !sent[4].address && !sent[4].size);
	assert(sent[3].address == sent[0].address + PAGE_SIZE && sent[3].tid != sent[4].tid);
	assert(sent[1].tid == sent[3].tid);
	for (unsigned i = 1; i < packet_count; i++) {
		assert((sent[i].context & 3) == 2 && sent[i].pid == RPC_PROCESS);
	}
	assert(!fastrpc_slpi_ready());

	uint32_t prim[] = { sizeof("apps_std"), 16 };
	struct sns_reg_arg in[] = { rpc_input(prim, sizeof(prim)), rpc_input("apps_std", prim[0]) };
	uint32_t out[] = { 8, 16 };
	assert(reverse(0, RPC_SC(0, 2, 2), in, out) == 0);
	uint32_t handle = rpc_word(rpc_data(&rpc.listener, 1) + 8);
	assert(handle);
	respond(&rpc.control, 0);
	fastrpc_slpi_poll(fake_send);
	assert(fastrpc_slpi_ready());

	const char directory[] = "/mnt/vendor/persist/sensors/registry/registry";
	prim[0] = sizeof(directory);
	in[0].size = 4;
	in[1] = rpc_input(directory, prim[0]);
	assert(reverse(handle, RPC_SC(26, 2, 1), in, out) == 0);
	uint64_t dir_token;
	memcpy(&dir_token, rpc_data(&rpc.listener, 1) + 8, 8);
	in[0] = rpc_input(&dir_token, 8);
	out[0] = 264;
	assert(reverse(handle, RPC_SC(28, 1, 1), in, out) == 0);
	assert(!strcmp((char *)rpc_data(&rpc.listener, 1) + 12, "test.config"));
	assert(reverse(handle, RPC_SC(28, 1, 1), in, out) == 0);
	assert(rpc_word(rpc_data(&rpc.listener, 1) + 8 + 260) == 1);
	assert(reverse(handle, RPC_SC(27, 1, 0), in, out) == 0 && !registry_dir.refs);

	const char path[] = "/persist/sensors/registry/registry/../sns_reg_version";
	const uint32_t env_prim[] = { sizeof("ADSP_LIBRARY_PATH"), sizeof(";"), sizeof(path), sizeof("rb") };
	struct sns_reg_arg env[] = { rpc_input(env_prim, sizeof(env_prim)),
		rpc_input("ADSP_LIBRARY_PATH", env_prim[0]), rpc_input(";", env_prim[1]),
		rpc_input(path, env_prim[2]), rpc_input("wb", env_prim[3]) };
	out[0] = 4;
	env[4] = rpc_input("rb", env_prim[3]);
	assert(reverse(handle, RPC_SC(19, 5, 1), env, out) == 0 && registry_file.refs == 1);
	prim[0] = rpc_word(rpc_data(&rpc.listener, 1) + 8);
	prim[1] = 32;
	in[0] = rpc_input(prim, sizeof(prim));
	out[0] = 8;
	out[1] = 32;
	assert(reverse(handle, RPC_SC(4, 1, 2), in, out) == 0);
	const uint8_t *read = rpc_data(&rpc.listener, 1);
	assert(rpc_word(read + 8) == strlen(registry_file.data) && rpc_word(read + 12) == 1);
	assert(!memcmp(read + 24, registry_file.data, strlen(registry_file.data)));
	out[1] = UINT32_MAX;
	assert(reverse(handle, RPC_SC(4, 1, 2), in, out) == AEE_BAD_PARAMETER);
	in[0].size = 4;
	assert(reverse(handle, RPC_SC(3, 1, 0), in, out) == 0 && !registry_file.refs);
	assert(reverse(handle, RPC_SC(3, 1, 0), in, out) == EBADF);
	overlay_test(handle);
	fastrpc_slpi_release(true);
	assert(!sns_name("/mnt/vendor/persist/sensors/registry/registry/test.config", false));
	assert(reclaim_calls == 1 && pool_frees == 1 && !rpc.allocation && !rpc.scm_page);
}

static void
reset_rpc(void)
{
	assert(!rpc.allocation && !rpc.scm_page && !rpc.reply);
	memset(&rpc, 0, sizeof(rpc));
	packet_count = 0;
	initially_shared = share_calls;
}

static void
failure_test(void)
{
	reset_rpc();
	reject_reserve = true;
	assert(!fastrpc_slpi_reserve() && !rpc.allocation && pool_frees == 1);
	reject_reserve = false;
	unsigned attempts = reserve_calls;
	assert(!fastrpc_slpi_poll(fake_send) && reserve_calls == attempts && !packet_count);

	reset_rpc();
	const uint64_t valid_phys = pool_phys;
	pool_phys = (1ull << 32) - RPC_POOL_BYTES;
	assert(!fastrpc_slpi_reserve() && !rpc.allocation && pool_frees == 2);
	pool_phys -= PAGE_SIZE;
	assert(fastrpc_slpi_reserve());
	/* The worker can fail before FastRPC starts, e.g. if firmware is missing. */
	fastrpc_slpi_release(true);
	assert(!rpc.allocation && pool_frees == 3 && share_calls == initially_shared && reclaim_calls == 1);
	pool_phys = valid_phys;

	reset_rpc();
	reject_share = true;
	assert(fastrpc_slpi_reserve());
	assert(!fastrpc_slpi_poll(fake_send) && !packet_count && share_calls == initially_shared + 1);
	fastrpc_slpi_release(true);
	assert(reclaim_calls == 1);
	reject_share = false;

	reset_rpc();
	interrupt_share = true;
	assert(fastrpc_slpi_reserve());
	assert(!fastrpc_slpi_poll(fake_send) && !packet_count && share_calls == initially_shared + 100);
	fastrpc_slpi_release(true);
	assert(rpc.allocation && rpc.scm_page && reclaim_calls == 1 && pool_frees == 4);
	/* Simulate later confirmation from SCM that the interrupted share was rejected. */
	rpc.assign_pending = interrupt_share = false;
	session = 0;
	fastrpc_slpi_release(true);

	reset_rpc();
	assert(fastrpc_slpi_reserve());
	assert(fastrpc_slpi_poll(fake_send));
	const uint8_t attach_error[] = {
		0x12, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0,
	};
	fastrpc_slpi_receive(attach_error, sizeof(attach_error));
	assert(rpc.control.complete && rpc.control.result == -1);
	assert(!fastrpc_slpi_poll(fake_send) && packet_count == 1);
	fastrpc_slpi_release(false);
	assert(rpc.allocation && rpc.scm_page && reclaim_calls == 1 && pool_frees == 5);
	reject_reclaim = true;
	fastrpc_slpi_release(true);
	assert(rpc.allocation && rpc.scm_page && reclaim_calls == 2 && pool_frees == 5);
	reject_reclaim = false;
	fastrpc_slpi_release(true);
	assert(!rpc.allocation && !rpc.scm_page && reclaim_calls == 3 && pool_frees == 6);

	reset_rpc();
	assert(fastrpc_slpi_reserve());
	assert(fastrpc_slpi_poll(fake_send));
	respond(&rpc.control, 0);
	assert(fastrpc_slpi_poll(fake_send));
	rpc.control.deadline = 0;
	assert(!fastrpc_slpi_poll(fake_send) && packet_count == 2);
	fastrpc_slpi_release(true);
	assert(!rpc.allocation && !rpc.scm_page && reclaim_calls == 4 && pool_frees == 7);
}

static void
glink_test(void)
{
	assert(glink_prepare());
	link.rx = edge_item(SLPI_GLINK_RX, &link.rx_size);
	link.agreed = true;
	const uint16_t peers[] = { 2, 1 }; /* Deliberate local/remote ID collision. */
	for (unsigned i = 0; i < 2; i++) {
		struct slpi_channel *channel = &channels[i];
		size_t length = strlen(channel->name) + 1;
		memcpy(shared + link.rx + 8, channel->name, length);
		glink_rx_command((struct glink_message){ GLINK_OPEN, peers[i], length }, 0, NULL);
		glink_rx_command((struct glink_message){ GLINK_OPEN_ACK, channel->id, 0 }, 0, NULL);
		assert(channel->peer == peers[i] && channel->acknowledged);
		uint32_t intent[] = { 128, 7 };
		memcpy(shared + link.rx + 8, intent, sizeof(intent));
		glink_rx_command((struct glink_message){ GLINK_INTENT, peers[i], 1 }, 0, NULL);
		channel->open = true;
	}
	uint8_t data[40] = { 0 };
	assert(glink_send(&rpc_channel, data, sizeof(data)));
	assert(rpc_channel.remote[0].busy && !qrtr_channel.remote[0].busy);
	assert(glink_send(&qrtr_channel, data, sizeof(data)));
	glink_rx_command((struct glink_message){ GLINK_DONE_REUSE, rpc_channel.peer, 7 }, 0, NULL);
	assert(!rpc_channel.remote[0].busy && qrtr_channel.remote[0].busy);
	glink_release();
	/* Keep the full transport compiled while the synthetic test controls individual messages. */
	(void)link_start;
}

static void
staged_listing_test(const char *host_path)
{
	int count = scandir(host_path, &staged_entries, NULL, alphasort);
	assert(count > 0);
	staged_count = (unsigned)count;

	const char path[] = "/mnt/vendor/persist/sensors/registry/registry";
	uint32_t path_len = sizeof(path);
	uint64_t token = 0;
	struct sns_reg_arg open_in[] = { rpc_input(&path_len, 4), rpc_input(path, path_len) };
	struct sns_reg_arg out = rpc_input(&token, sizeof(token));
	assert(!sns_reg_invoke(APPS_STD_HANDLE, RPC_SC(26, 2, 1), open_in, 2, &out, 1));

	uint8_t record[264] = { 0 };
	struct sns_reg_arg in = rpc_input(&token, sizeof(token));
	out = rpc_input(record, sizeof(record));
	for (unsigned i = 0; i < staged_count; i++) {
		assert(!sns_reg_invoke(APPS_STD_HANDLE, RPC_SC(28, 1, 1), &in, 1, &out, 1));
		assert(!rpc_word(record + 260));
		assert(!strcmp((const char *)record + 4, staged_entries[i]->d_name));
	}
	assert(!sns_reg_invoke(APPS_STD_HANDLE, RPC_SC(28, 1, 1), &in, 1, &out, 1));
	assert(rpc_word(record + 260) == 1 && staged_batches > 1);
	assert(!sns_reg_invoke(APPS_STD_HANDLE, RPC_SC(27, 1, 0), &in, 1, NULL, 0));
	for (unsigned i = 0; i < staged_count; i++) {
		free(staged_entries[i]);
	}
	free(staged_entries);
	staged_entries = NULL;
	printf("Staged directory listing passed (%u regular files)\n", staged_count - 2);
}

int
main(int argc, char **argv)
{
	char mapped[SNS_REG_PATH_MAX];
	assert(sns_reg_path("/persist/sensors/registry/registry/../sns_reg_version", mapped));
	assert(!strcmp(mapped, "/mnt/vendor/persist/sensors/registry/sns_reg_version"));
	assert(sns_reg_path("/system/vendor/etc/sensors/config/", mapped));
	assert(!strcmp(mapped, "/vendor/etc/sensors/config"));
	assert(sns_reg_path("/sys/devices/soc0/soc_id", mapped));
	assert(!sns_reg_path("/sys/devices/soc0/../../etc/passwd", mapped));
	assert(!sns_reg_path("/persist/sensors/a/../../private", mapped));
	assert(!sns_reg_path("/vendor/etc/sensors-other/config", mapped));
	glink_test();
	listener_test();
	failure_test();
	if (argc > 1) {
		staged_listing_test(argv[1]);
	}
	puts("SLPI FastRPC registry tests passed");
}
