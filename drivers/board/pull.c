/* Root-only, pull=1 USB export. Lazy mapping under the sysctl's serialization lock. */
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/kauth.h>
#include <sys/board/pull.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include "kernel.h"

static struct hk_pull_shared *pull;
static unsigned char *pull_data;
static unsigned pull_lock;
SYSCTL_DECL(_kern_hakios);

static int pull_map(void)
{
    uint32_t enabled = 0;
    uint64_t pa = 0;
    if (pull) return 0;
    if (!PE_parse_boot_argn("pull", &enabled, sizeof(enabled)) || enabled != 1 ||
        !PE_parse_boot_argn("pull_shared_pa", &pa, sizeof(pa)) || !pa || (pa & 0x3fff)) return ENXIO;
    /* Uncached metadata: each side can observe the other's cache-line publication. */
    struct hk_pull_shared *s = (void *)ml_io_map_unmappable((vm_offset_t)pa, 0x4000, VM_WIMG_WCOMB);
    if (!s) return ENOMEM;
    if (s->magic != HK_PULL_MAGIC || s->version != 1 || s->capacity != HK_PULL_MAX ||
        s->buffer_pa != pa + 0x4000 || s->buffer_pa > UINT64_MAX - HK_PULL_MAX) {
        ml_io_unmap((vm_offset_t)s, 0x4000);
        return ENXIO;
    }
    pull_data = (void *)ml_io_map_unmappable((vm_offset_t)s->buffer_pa, HK_PULL_MAX, VM_WIMG_WCOMB);
    if (!pull_data) {
        ml_io_unmap((vm_offset_t)s, 0x4000);
        return ENOMEM;
    }
    pull = s;
    return 0;
}

static int pull_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1,
    __unused int arg2, struct sysctl_req *req)
{
    int error;
    struct hk_pull_packet p;
    /* CTLFLAG_ANYBODY is deliberately absent; also protect reads (file names). */
    if (suser(kauth_cred_get(), NULL)) return EPERM;
    if (__sync_lock_test_and_set(&pull_lock, 1)) return EBUSY;
    if ((error = pull_map())) goto out;
    if (!req->newptr) {
        /* Suppress requests already claimed, including by a manually invoked tool. */
        __asm__ volatile("dmb sy" ::: "memory");
        struct hk_pull_request r = pull->ask;
        if (pull->answer.id == r.id && pull->answer.state != HK_PULL_IDLE) r.path[0] = 0;
        error = SYSCTL_OUT(req, &r, sizeof(r));
        goto out;
    }
    if (req->newlen < sizeof(p)) { error = EINVAL; goto out; }
    if ((error = SYSCTL_IN(req, &p, sizeof(p)))) goto out;
    if (p.id != pull->ask.id) { error = ESTALE; goto out; }
    if (p.op == HK_PULL_BEGIN) {
        if (req->newlen != sizeof(p) || p.offset || p.length ||
            (pull->answer.id == p.id && pull->answer.state != HK_PULL_IDLE)) { error = EBUSY; goto out; }
        pull->answer = (struct hk_pull_answer){p.id, HK_PULL_WRITING, 0, 0};
    } else {
        if (pull->answer.id != p.id || pull->answer.state != HK_PULL_WRITING) { error = EINVAL; goto out; }
        if (p.op == HK_PULL_DATA) {
            if (!hk_pull_room(p.offset, p.length) || p.offset != pull->answer.length ||
                req->newlen != sizeof(p) + p.length) { error = EINVAL; goto out; }
            error = SYSCTL_IN(req, pull_data + p.offset, p.length);
            if (error) { pull->answer.error = error; pull->answer.state = HK_PULL_ERROR; goto out; }
            pull->answer.length += p.length;
        } else if (p.op == HK_PULL_END || p.op == HK_PULL_ABORT) {
            if (req->newlen != sizeof(p) || p.length || p.offset != pull->answer.length ||
                (p.op == HK_PULL_END && p.offset < 20)) { error = EINVAL; goto out; }
            pull->answer.error = p.op == HK_PULL_ABORT ? EIO : 0;
            __asm__ volatile("dsb sy" ::: "memory");
            pull->answer.state = p.op == HK_PULL_ABORT ? HK_PULL_ERROR : HK_PULL_READY;
        } else error = EINVAL;
    }
    __asm__ volatile("dsb sy" ::: "memory");
out:
    __sync_lock_release(&pull_lock);
    return error;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, pull, CTLTYPE_OPAQUE | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL, 0, pull_sysctl, "S,hk_pull_request", "pull=1: root USB file export");
