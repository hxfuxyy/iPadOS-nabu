/* Nabu SLPI FastRPC client and reverse listener. Driver init reserves the pool for the worker. */
#include <kern/kalloc.h>
#include <libkern/libkern.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "cache.h"
#include "fastrpc_wire.h"
#include "kernel.h"
#include "log.h"
#include "scm.h"
#include "time.h"

#define RPC_REVERSE_MAX (64u * 1024)
#define RPC_LISTENER_BYTES (2 * RPC_REVERSE_MAX + RPC_PAGE)
#define RPC_TIMEOUT_US 5000000
#define RPC_OPEN_ERROR 128
#define RPC_LISTENER_HANDLE 3
#define RPC_POOL_BYTES (PAGE_SIZE + round_page(RPC_LISTENER_BYTES))
#define RPC_ALLOCATION_BYTES (RPC_POOL_BYTES + 2 * PAGE_SIZE)
#define RPC_SCM_ASSIGN SCM_CALL(0xc, 0x16)
#define RPC_SCM_ASSIGN_ARGS 0x1117u
#define RPC_VMID_HLOS 3u
#define RPC_VMID_SSC_Q6 5u
#define RPC_VM_RWX 7u

enum rpc_step {
	RPC_ATTACH, RPC_INIT_LISTENER, RPC_OPEN_DEFAULT, RPC_REGISTER, RPC_REGISTERED,
};

/* Same MP_ASSIGN layout and x5 indirect arguments as the MSS/WLAN MSA code. */
struct rpc_assign {
	uint64_t address, size;
	_Alignas(64) uint32_t source[2];
	_Alignas(64) struct {
		uint32_t vmid, permission;
		uint64_t context;
		uint32_t context_size, reserved;
	} dest[2];
	_Alignas(64) uint64_t args[4];
};

_Static_assert(sizeof(struct rpc_assign) <= RPC_PAGE, "SCM arguments fit in one page");

struct rpc_call {
	struct rpc_message msg;
	uint32_t offsets[RPC_MAX_ARGS];
	uint64_t deadline;
	int32_t result;
	bool queued, waiting, complete;
};

static struct {
	vm_offset_t allocation, arena, scm_page;
	uint64_t physical, sequence, attach_retry_at;
	struct rpc_call control, listener;
	enum rpc_step step;
	uint32_t default_handle;
	unsigned attach_retries;
	uint32_t reverse_ctx, reverse_size;
	int32_t reverse_result;
	uint8_t *reply;
	bool started, failed, announced, shared, assign_pending;
} rpc;

static bool
rpc_assign_pool(bool share)
{
	struct rpc_assign *page = (void *)rpc.scm_page;
	uint64_t phys = kvtophys(rpc.scm_page);
	if (!phys || (phys & PAGE_MASK)) {
		hakios_say("fastrpc: SCM argument page has invalid physical address\n");
		return false;
	}
	memset(page, 0, sizeof(*page));
	page->address = rpc.physical;
	page->size = RPC_POOL_BYTES;
	page->source[0] = RPC_VMID_HLOS;
	page->source[1] = RPC_VMID_SSC_Q6;
	page->dest[0].vmid = RPC_VMID_HLOS;
	page->dest[0].permission = RPC_VM_RWX;
	page->dest[1].vmid = RPC_VMID_SSC_Q6;
	page->dest[1].permission = RPC_VM_RWX;
	page->args[0] = (share ? 1 : 2) * sizeof(page->source[0]);
	page->args[1] = phys + offsetof(struct rpc_assign, dest);
	page->args[2] = (share ? 2 : 1) * sizeof(page->dest[0]);
	hakios_cache_flush(rpc.scm_page, rpc.scm_page + sizeof(*page));

	uint64_t function = SCM_64 | SCM_SIP | RPC_SCM_ASSIGN;
	uint64_t session = 0;
	hakios_say("fastrpc: SCM %s HLOS/SSC_Q6 pool %#llx+%#llx begin\n", share ? "share" : "reclaim",
	    (unsigned long long)rpc.physical, (unsigned long long)RPC_POOL_BYTES);
	for (unsigned i = 0; i < 100; i++) {
		uint64_t regs[8] = { function, RPC_SCM_ASSIGN_ARGS, phys, 16,
			phys + offsetof(struct rpc_assign, source), phys + offsetof(struct rpc_assign, args), session };
		hakios_scm_instruction(regs);
		if (regs[0] != SCM_INTERRUPTED) {
			hakios_say("fastrpc: SCM %s rc=%d result=%#llx\n", share ? "share" : "reclaim",
			    (int32_t)regs[0], (unsigned long long)regs[1]);
			return regs[0] == 0 && regs[1] == 0;
		}
		function = SCM_INTERRUPTED;
		session = regs[6];
	}
	rpc.assign_pending = true;
	hakios_say("fastrpc: SCM %s interrupted 100 times, retaining its buffers\n",
	    share ? "share" : "reclaim");
	return false;
}

bool
fastrpc_slpi_reserve(void)
{
	/* As in Nabu rmtfs, keep one HLOS-only page on each side of the shared pool. */
	if (kmem_alloc_contig(kernel_map, &rpc.allocation, RPC_ALLOCATION_BYTES, PAGE_MASK,
	    UINT32_MAX >> PAGE_SHIFT, 0,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		hakios_say("fastrpc: no contiguous sensors PD pool below 4 GiB (%#llx bytes including guards)\n",
		    (unsigned long long)RPC_ALLOCATION_BYTES);
		return false;
	}
	vm_offset_t pool = rpc.allocation + PAGE_SIZE;
	uint64_t phys = kvtophys(pool);
	if (phys < PAGE_SIZE || (phys & PAGE_MASK) || phys > (1ull << 32) - RPC_POOL_BYTES - PAGE_SIZE) {
		hakios_say("fastrpc: invalid sensors PD pool physical range %#llx+%#llx\n",
		    (unsigned long long)phys, (unsigned long long)RPC_POOL_BYTES);
		kmem_free(kernel_map, rpc.allocation, RPC_ALLOCATION_BYTES);
		rpc.allocation = 0;
		return false;
	}
	rpc.arena = pool;
	rpc.physical = phys;
	hakios_say("fastrpc: reserved sensors PD invoke pool %#llx+%#llx below 4 GiB (guard %#llx each)\n",
	    (unsigned long long)phys, (unsigned long long)RPC_POOL_BYTES, (unsigned long long)PAGE_SIZE);
	return true;
}

static bool
rpc_start(void)
{
	if (!rpc.allocation) {
		return false;
	}
	rpc.reply = kalloc_data(RPC_REVERSE_MAX, Z_WAITOK);
	if (!rpc.reply || kmem_alloc(kernel_map, &rpc.scm_page, PAGE_SIZE,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		hakios_say("fastrpc: sensors PD buffer setup failed\n");
		return false;
	}
	vm_offset_t pool = rpc.allocation + PAGE_SIZE;
	hakios_cache_flush(pool, pool + RPC_POOL_BYTES);
	rpc.shared = rpc_assign_pool(true);
	if (!rpc.shared) {
		return false;
	}
	rpc.started = true;
	rpc.reverse_result = -1;
	hakios_say("fastrpc: sdsp shared invoke arena at %#llx\n", (unsigned long long)rpc.physical);
	return true;
}

static uint32_t
rpc_area(const struct rpc_call *call)
{
	return call == &rpc.control ? 0 : PAGE_SIZE;
}

static uint8_t *
rpc_data(const struct rpc_call *call, unsigned i)
{
	return (uint8_t *)rpc.arena + rpc_area(call) + call->offsets[i];
}

/* Emit a lossless dump, compacting complete 16-byte rows of zero padding. */
static void
rpc_dump(const char *part, const void *data, uint32_t size)
{
	static const uint8_t zero[16];
	static const char digits[] = "0123456789abcdef";
	const uint8_t *bytes = data;
	uint32_t at = 0;
	while (at < size) {
		uint32_t start = at;
		while (size - at >= sizeof(zero) && !memcmp(bytes + at, zero, sizeof(zero))) {
			at += sizeof(zero);
		}
		if (at != start) {
			hakios_say("fastrpc: invoke %s +%04x: %u zero bytes\n", part, start, at - start);
			continue;
		}
		char hex[2 * sizeof(zero) + 1];
		unsigned i = 0;
		for (; i < sizeof(zero) && at < size; i++, at++) {
			hex[2 * i] = digits[bytes[at] >> 4];
			hex[2 * i + 1] = digits[bytes[at] & 15];
		}
		hex[2 * i] = '\0';
		hakios_say("fastrpc: invoke %s +%04x: %s\n", part, start, hex);
	}
}

static bool
rpc_prepare(struct rpc_call *call, uint32_t pid, uint32_t handle, uint32_t sc,
    const struct sns_reg_arg *args)
{
	uint32_t at = rpc_area(call);
	uint64_t phys = rpc.physical + at;
	uint32_t bytes = 0;
	if (sc & RPC_SC(0, 255, 255)) {
		bytes = rpc_payload((uint8_t *)rpc.arena + at,
		    call == &rpc.control ? PAGE_SIZE : RPC_LISTENER_BYTES, phys, sc, args, call->offsets);
		if (!bytes) {
			hakios_say("fastrpc: invalid invoke payload handle=%#x sc=%#x\n", handle, sc);
			return false;
		}
		hakios_cache_flush(rpc.arena + at, rpc.arena + at + bytes);
	}
	/* Keep the Linux context index in bits 4..11 and a generation above it. */
	uint64_t sequence = rpc.sequence++;
	uint64_t index = sequence % 255 + 1;
	uint64_t context = (sequence / 255) << 12 | index << 4;
	bool listener_thread = rpc.step == RPC_INIT_LISTENER || call == &rpc.listener;
	call->msg = (struct rpc_message){
		pid, RPC_PROCESS + listener_thread, context | RPC_SENSORS_PD,
		handle, sc, bytes ? phys : 0, bytes,
	};
	if (call == &rpc.control) {
		hakios_say("fastrpc: invoke req pid=%u tid=%u ctx=%#llx handle=%#x sc=%#08x addr=%#llx size=%u\n",
		    pid, call->msg.tid, (unsigned long long)call->msg.context, handle, sc,
		    (unsigned long long)call->msg.address, bytes);
		rpc_dump("req header", &call->msg, sizeof(call->msg));
		rpc_dump("req payload", (const void *)(rpc.arena + at), bytes);
	}
	call->queued = true;
	call->deadline = now_us() + RPC_TIMEOUT_US;
	return true;
}

static struct sns_reg_arg
rpc_input(const void *data, uint32_t length)
{
	return (struct sns_reg_arg){ __DECONST(uint8_t *, data), length };
}

static bool
rpc_open(const char *name)
{
	uint32_t prim[] = { (uint32_t)strlen(name) + 1, RPC_OPEN_ERROR };
	const struct sns_reg_arg args[] = {
		rpc_input(prim, sizeof(prim)), rpc_input(name, prim[0]),
		{ .size = 8 }, { .size = RPC_OPEN_ERROR },
	};
	return rpc_prepare(&rpc.control, RPC_PROCESS, 0, RPC_SC(0, 2, 2), args);
}

static bool
rpc_next(void)
{
	uint32_t prim[] = { rpc.reverse_ctx, (uint32_t)rpc.reverse_result,
		rpc.reverse_size, RPC_REVERSE_MAX };
	const struct sns_reg_arg args[] = {
		rpc_input(prim, sizeof(prim)), rpc_input(rpc.reply, rpc.reverse_size),
		{ .size = 16 }, { .size = RPC_REVERSE_MAX },
	};
	return rpc_prepare(&rpc.listener, RPC_PROCESS, RPC_LISTENER_HANDLE, RPC_SC(4, 2, 2), args);
}

static bool
rpc_control_step(void)
{
	struct rpc_call *call = &rpc.control;
	switch (rpc.step) {
	case RPC_ATTACH: {
		uint32_t pid = RPC_PROCESS;
		const struct sns_reg_arg arg = rpc_input(&pid, sizeof(pid));
		/* INIT_ATTACH_SNS creates a client group in the already running PD. */
		return rpc_prepare(call, 0, RPC_INIT_HANDLE, RPC_SC(RPC_INIT_ATTACH, 1, 0), &arg);
	}
	case RPC_INIT_LISTENER:
		return rpc_prepare(call, RPC_PROCESS, RPC_LISTENER_HANDLE, RPC_SC(3, 0, 0), NULL);
	case RPC_OPEN_DEFAULT:
		return rpc_open("adsp_default_listener");
	case RPC_REGISTER:
		return rpc_prepare(call, RPC_PROCESS, rpc.default_handle, RPC_SC(0, 0, 0), NULL);
	default:
		return false;
	}
}

static void
rpc_finish_control(void)
{
	struct rpc_call *call = &rpc.control;
	call->complete = false;
	uint32_t handle = 0;
	if (!call->result && rpc.step == RPC_OPEN_DEFAULT) {
		const uint8_t *data = rpc_data(call, 2);
		handle = rpc_word(data);
		call->result = (int32_t)rpc_word(data + 4);
		if (!call->result && (!handle || handle == UINT32_MAX)) {
			call->result = -1;
		}
	}
	static const char *const names[] = {
		"attach sensors PD", "init2",
		"open adsp_default_listener", "register default listener",
	};
	hakios_say("fastrpc: %s result=%#x handle=%#x\n", names[rpc.step], call->result, handle);
	if (call->result) {
		/* A completed INIT_ATTACH_SNS refusal can precede sensors PD readiness. */
		if (rpc.step == RPC_ATTACH && call->result == -1 && rpc.attach_retries < 3) {
			rpc.attach_retries++;
			rpc.attach_retry_at = now_us() + 500000;
			hakios_say("fastrpc: waiting to retry sensors PD attach (%u of 3)\n", rpc.attach_retries);
			return;
		}
		rpc.failed = true;
		return;
	}
	if (rpc.step == RPC_OPEN_DEFAULT) {
		rpc.default_handle = handle;
	}
	rpc.step++;
}

static void
rpc_finish_listener(void)
{
	struct rpc_call *call = &rpc.listener;
	call->complete = false;
	rpc.reverse_size = 0;
	if (call->result) {
		hakios_say("fastrpc: next2 failed result=%#x\n", call->result);
		rpc.failed = true;
		return;
	}
	const uint8_t *prim = rpc_data(call, 2);
	rpc.reverse_ctx = rpc_word(prim);
	uint32_t handle = rpc_word(prim + 4), sc = rpc_word(prim + 8), size = rpc_word(prim + 12);
	struct sns_reg_arg in[RPC_MAX_ARGS], out[RPC_MAX_ARGS];
	if (size > RPC_REVERSE_MAX || !rpc_unpack(sc, rpc_data(call, 3), size, in,
	    rpc.reply, RPC_REVERSE_MAX, out, &rpc.reverse_size)) {
		hakios_say("fastrpc: invalid reverse invoke handle=%#x sc=%#x size=%u\n", handle, sc, size);
		rpc.reverse_result = 14; /* AEE_EBADPARM */
	} else {
		rpc.reverse_result = sns_reg_invoke(handle, sc, in, (sc >> 16) & 255, out, (sc >> 8) & 255);
		if (rpc.reverse_result) {
			hakios_say("fastrpc: reverse handle=%#x sc=%#x result=%#x\n",
			    handle, sc, rpc.reverse_result);
		}
	}
	if (rpc.reverse_result) {
		rpc.reverse_size = 0;
	}
}

static void
rpc_flush(struct rpc_call *call, slpi_rpc_send_fn send)
{
	if (call->queued && send(&call->msg, sizeof(call->msg))) {
		call->queued = false;
		call->waiting = true;
		call->deadline = now_us() + RPC_TIMEOUT_US;
		if (call == &rpc.listener && !rpc.announced) {
			hakios_say("fastrpc: first sensors PD next2 posted\n");
			rpc.announced = true;
		}
	}
	/* An idle next2 is a long poll. Only its transmit has a deadline. */
	if ((call->queued || (call == &rpc.control && call->waiting)) && now_us() >= call->deadline) {
		hakios_say("fastrpc: timeout %s handle=%#x sc=%#x\n",
		    call->queued ? "sending" : "waiting for", call->msg.handle, call->msg.scalars);
		rpc.failed = true;
	}
}

void
fastrpc_slpi_receive(const void *packet, uint32_t length)
{
	struct rpc_response response;
	if (!rpc.started || rpc.failed) {
		return;
	}
	if (length < RPC_RESPONSE_BYTES) {
		hakios_say("fastrpc: short invoke rsp (%u bytes)\n", length);
		rpc_dump("rsp", packet, length);
		return;
	}
	memcpy(&response, packet, RPC_RESPONSE_BYTES);
	struct rpc_call *call = &rpc.control;
	if (rpc.listener.waiting && (response.context & ~3ull) == (rpc.listener.msg.context & ~3ull)) {
		call = &rpc.listener;
	}
	if (call == &rpc.control || response.retval) {
		hakios_say("fastrpc: invoke handle=%#x sc=%#08x rsp ctx=%#llx retval=%#010x (%d) bytes=%u\n",
		    call->msg.handle, call->msg.scalars, (unsigned long long)response.context,
		    (uint32_t)response.retval, response.retval, length);
		rpc_dump("rsp", packet, length);
	}
	if (!call->waiting || (response.context & ~3ull) != (call->msg.context & ~3ull)) {
		hakios_say("fastrpc: unsolicited GLINK packet (%u bytes ctx=%#llx)\n", length,
		    (unsigned long long)response.context);
		return;
	}
	if (call->msg.size) {
		uintptr_t start = rpc.arena + rpc_area(call);
		hakios_cache_invalidate(start, start + call->msg.size);
	}
	call->waiting = false;
	call->complete = true;
	call->result = response.retval;
}

bool
fastrpc_slpi_poll(slpi_rpc_send_fn send)
{
	if (rpc.failed || (!rpc.started && !rpc_start())) {
		rpc.failed = true;
		return false;
	}
	if (rpc.control.complete) {
		rpc_finish_control();
	}
	if (rpc.listener.complete && !rpc.failed) {
		rpc_finish_listener();
	}
	if (!rpc.failed && rpc.step < RPC_REGISTERED && !rpc.control.queued && !rpc.control.waiting &&
	    now_us() >= rpc.attach_retry_at && !rpc_control_step()) {
		rpc.failed = true;
	}
	/* Queue next2 before register, which can make reverse services runnable. */
	if (!rpc.failed && rpc.step >= RPC_REGISTER && !rpc.listener.queued && !rpc.listener.waiting &&
	    !rpc_next()) {
		rpc.failed = true;
	}
	if (!rpc.failed) {
		rpc_flush(&rpc.listener, send);
		if (!rpc.failed && (rpc.step != RPC_REGISTER || !rpc.listener.queued)) {
			rpc_flush(&rpc.control, send);
		}
	}
	return !rpc.failed;
}

bool
fastrpc_slpi_ready(void)
{
	return rpc.step == RPC_REGISTERED && !rpc.failed;
}

void
fastrpc_slpi_release(bool dsp_stopped)
{
	rpc.failed = true;
	sns_reg_release();
	if (rpc.reply) {
		kfree_data(rpc.reply, RPC_REVERSE_MAX);
		rpc.reply = NULL;
	}
	if (rpc.allocation && !dsp_stopped) {
		hakios_say("fastrpc: PAS shutdown failed, retaining DSP pool\n");
		return;
	}
	if (rpc.assign_pending || (rpc.shared && !rpc_assign_pool(false))) {
		hakios_say("fastrpc: SCM ownership unconfirmed, retaining DSP pool\n");
		return;
	}
	if (rpc.allocation) {
		rpc.shared = false;
		kmem_free(kernel_map, rpc.allocation, RPC_ALLOCATION_BYTES);
		rpc.allocation = 0;
	}
	if (rpc.scm_page) {
		kmem_free(kernel_map, rpc.scm_page, PAGE_SIZE);
		rpc.scm_page = 0;
	}
}
