#!/usr/bin/env python3
"""Run the live checkpoint and transaction functions with fault-injected VFS and UFS calls."""

from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1] / "components/hfs/core"


def function(source, name):
    """Extract a top-level C function, whose closing brace is unindented."""
    start = source.index("\n" + name + "(")
    start = source.rindex("\n", 0, start)
    end = source.index("\n}", start) + 2
    return source[start:end]


STUBS = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>
#include <sys/time.h>

#define HFS_THAWED 0
#define HFS_IN_CHANGEFS 1
#define HFS_RDONLY_DOWNGRADE 2
#define HFS_READ_ONLY 4
#define HFS_SHARED_LOCK 1
#define HFS_EXCLUSIVE_LOCK 2
#define MNT_WAIT 1
#define HFS_FLUSH_CACHE 1
#define HFS_FVH_WAIT 1
#define HFS_FVH_FLUSH_IF_DIRTY 4
#define PWAIT 0
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define HFS_CHECKPOINT_WAIT_MS 5000
#define HFS_EXIT_WAIT_MS 30000
#define NSEC_PER_MSEC 1000000
#define HFS_RUN_SYNCER 8
#define ISSET(flags, mask) ((flags) & (mask))
#define SET(flags, mask) ((flags) |= (mask))
#define CLR(flags, mask) ((flags) &= ~(mask))
#define kHFSVolumeUnmountedMask 256
#define kHFSVolumeInconsistentMask 16384
#define os_atomic_load(p, order) (*(p))
#define os_atomic_store(p, value, order) (*(p) = (value))
#define hfs_assert assert

typedef void *thread_t;
typedef int vfs_context_t;
typedef int32_t SInt32;

struct cat_fork { off_t cf_size; uint32_t cf_blocks, cf_vblocks; };
struct rl_entry { off_t rl_start; TAILQ_ENTRY(rl_entry) rl_link; };
typedef struct {
    struct cat_fork ff_data;
    TAILQ_HEAD(, rl_entry) ff_invalidranges;
} filefork_t;
#define ff_size ff_data.cf_size
#define panic(...) abort()
static off_t hfs_blk_to_bytes(uint32_t blocks, uint32_t size) { return (off_t)blocks * size; }

struct hfsmount {
    int hfs_mutex, hfs_flags, hfs_freeze_state, hfs_global_lock;
    thread_t hfs_exit_owner, hfs_global_lockowner, hfs_downgrading_thread;
    unsigned hfs_active_writes, hfs_transaction_nesting, hfs_syncers;
    SInt32 hfs_active_threads;
    bool hfs_stopping_writes, hfs_publishing_clean, hfs_metadata_transaction, hfs_needs_dirty_header;
    thread_t hfs_syncer_thread;
    struct timeval hfs_last_metadata_change;
    uint64_t hfs_metadata_generation;
    uint32_t vcbAtrb;
    void *jnl, *hfs_devvp;
    struct hfsmount *hfs_mp;
};

static int thread_id[2];
static thread_t thread = &thread_id[0];
static char trace[32];
static size_t cursor;
static int flush_count, fail_flush, fail_header, fail_sync, race_writer;
static int fail_try, fail_sleep, fail_device, sleep_count, sync_ms;
static unsigned progress_after;
static struct hfsmount *active_mount;
static uint64_t now_ms;
static bool disk_clean;

static void event(char name)
{
    assert(cursor + 1 < sizeof(trace));
    trace[cursor++] = name;
    trace[cursor] = 0;
}

static int hfs_start_header_transaction(struct hfsmount *);
static int hfs_end_transaction(struct hfsmount *);
static int hfs_publish_clean(struct hfsmount *, const char *, uint64_t);

static thread_t current_thread(void) { return thread; }
static thread_t journal_owner(void *unused) { assert(!unused); return NULL; }
static int journal_start_transaction(void *unused) { assert(!unused); return EINVAL; }
static int journal_end_transaction(void *unused) { assert(!unused); return EINVAL; }
static void OSAddAtomic(int amount, SInt32 *value) { *value += amount; }
static void hfs_lock_mount(struct hfsmount *mp) { assert(!mp->hfs_mutex++); }
static void hfs_unlock_mount(struct hfsmount *mp) { assert(mp->hfs_mutex-- == 1); }
static void hfs_lock_global(struct hfsmount *mp, int flags)
{
    assert(flags == HFS_EXCLUSIVE_LOCK && !mp->hfs_global_lockowner);
    mp->hfs_global_lockowner = thread;
}
static void hfs_unlock_global(struct hfsmount *mp)
{
    assert(mp->hfs_global_lockowner == thread);
    mp->hfs_global_lockowner = 0;
}
static bool lck_rw_try_lock_exclusive(int *lock)
{
    (void)lock;
    return !fail_try;
}
static bool hfs_is_frozen(struct hfsmount *mp) { return mp->hfs_freeze_state != HFS_THAWED; }
static void microuptime(struct timeval *tv)
{
    tv->tv_sec = now_ms / 1000;
    tv->tv_usec = (now_ms % 1000) * 1000;
}
static void wakeup(void *channel) { (void)channel; }
static int msleep(void *channel, int *mutex, int pri, const char *wmesg,
    struct timespec *timeout)
{
    (void)channel;
    assert(*mutex == 1 && pri == PWAIT && !strncmp(wmesg, "hfs ", 4));
    uint64_t remaining = timeout->tv_sec * 1000 + timeout->tv_nsec / NSEC_PER_MSEC;
    if (!strcmp(wmesg, "hfs exit transaction")) {
        assert(fail_try && remaining == 50);
        now_ms += remaining;
        if (fail_try > 0)
            --fail_try;
        return EWOULDBLOCK;
    }
    uint64_t budget = !strcmp(wmesg, "hfs clean checkpoint") ?
        HFS_CHECKPOINT_WAIT_MS : HFS_EXIT_WAIT_MS;
    assert(fail_sleep && remaining == budget - (uint64_t)sleep_count * 1000);
    ++sleep_count;
    now_ms += 1000;
    if (progress_after && (unsigned)sleep_count == progress_after) {
        if (channel == &active_mount->hfs_syncer_thread)
            active_mount->hfs_syncer_thread = NULL;
        if (channel == &active_mount->hfs_active_writes)
            active_mount->hfs_active_writes = 0;
    }
    return 0; /* A wakeup that leaves the state unchanged. */
}
static vfs_context_t vfs_context_kernel(void) { return 1; }

static int VFS_SYNC(struct hfsmount *mp, int wait, int context)
{
    assert(mp->hfs_transaction_nesting == 0 && wait == MNT_WAIT && context == 1);
    if (mp->hfs_stopping_writes)
        assert(mp->hfs_exit_owner == current_thread());
    event('S');
    now_ms += sync_ms;
    if (race_writer)
        ++mp->hfs_metadata_generation;
    return fail_sync ? EIO : 0;
}

static int vnode_waitforwrites(void *dev, int a, int b, int c, const char *why)
{
    (void)dev; (void)a; (void)b;
    assert(c >= 1 && c <= 99 && !strcmp(why, "hfs checkpoint device"));
    if (fail_device) {
        if (fail_device > 0)
            --fail_device;
        now_ms += c * 10;
        return EWOULDBLOCK;
    }
    event('W');
    return 0;
}

static int hfs_flush(struct hfsmount *mp, int mode)
{
    assert(mp->hfs_global_lockowner == thread && mode == HFS_FLUSH_CACHE);
    event('F');
    return ++flush_count == fail_flush ? EIO : 0;
}

static int hfs_flushvolumeheader(struct hfsmount *mp, unsigned options)
{
    assert(mp->hfs_global_lockowner == thread && options == HFS_FVH_WAIT);
    bool clean = (mp->vcbAtrb & kHFSVolumeUnmountedMask) != 0;
    event(clean ? 'C' : 'D');
    if (fail_header-- == 1)
        return EIO;
    disk_clean = clean;
    return 0;
}

static void hfs_say(const char *format, ...)
{
    if (!strncmp(format, "hfs: waited ", 12)) {
        event('T');
        return;
    }
    event('L');
}
"""

CASES = r"""
static void reset(struct hfsmount *mp)
{
    *mp = (struct hfsmount){ .hfs_mp = mp, .hfs_syncer_thread = &thread_id[0] };
    cursor = flush_count = fail_flush = fail_header = fail_sync = race_writer = 0;
    fail_try = fail_sleep = fail_device = sleep_count = sync_ms = 0;
    progress_after = 0;
    active_mount = mp;
    now_ms = 7000;
    trace[0] = 0;
    disk_clean = false;
}

int main(void)
{
    filefork_t fork = { .ff_data = { .cf_size = 32768, .cf_blocks = 1 } };
    struct cat_fork saved;
    TAILQ_INIT(&fork.ff_invalidranges);
    assert(hfs_prepare_fork_for_update(&fork, NULL, &saved, 4096) == &saved);
    assert(saved.cf_size == 4096 && saved.cf_blocks == 1 && fork.ff_size == 32768);

    fork.ff_data.cf_blocks = 8;
    assert(hfs_prepare_fork_for_update(&fork, NULL, &saved, 4096) == &fork.ff_data);
    fork.ff_data.cf_vblocks = 4;
    struct rl_entry unwritten = { .rl_start = 8192 };
    TAILQ_INSERT_HEAD(&fork.ff_invalidranges, &unwritten, rl_link);
    assert(hfs_prepare_fork_for_update(&fork, NULL, &saved, 4096) == &saved);
    assert(saved.cf_size == 8192 && saved.cf_blocks == 4 && fork.ff_size == 32768);

    struct hfsmount mp;
    reset(&mp);
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == 0);
    assert(!strcmp(trace, "SWFCFL") && disk_clean);

    thread = &thread_id[1];
    cursor = 0;
    assert(hfs_start_header_transaction(&mp) == 0);
    assert(disk_clean && mp.hfs_needs_dirty_header && cursor == 0);
    assert(hfs_end_transaction(&mp) == 0);
    assert(hfs_start_transaction(&mp) == 0);
    assert(!strcmp(trace, "DFL") && !disk_clean);
    assert(hfs_start_transaction(&mp) == 0);
    assert(!strcmp(trace, "DFL"));
    assert(hfs_end_transaction(&mp) == 0 && hfs_end_transaction(&mp) == 0);
    assert(timerisset(&mp.hfs_last_metadata_change) && mp.hfs_metadata_generation == 1);

    thread = &thread_id[0];
    reset(&mp);
    race_writer = 1;
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == EBUSY);
    assert(!strcmp(trace, "S") && !disk_clean);

    reset(&mp);
    fail_sync = 1;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == EIO);
    assert(!strcmp(trace, "S") && !disk_clean);
    thread = &thread_id[1];
    assert(!mp.hfs_stopping_writes && !mp.hfs_exit_owner);
    assert(hfs_begin_data_write(&mp) == 0);
    hfs_end_data_write(&mp, false);
    assert(hfs_start_transaction(&mp) == 0);
    assert(hfs_end_transaction(&mp) == 0);
    assert(!mp.hfs_global_lockowner && !mp.hfs_active_threads);
    thread = &thread_id[0];

    reset(&mp);
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == 0);
    assert(mp.hfs_exit_owner == thread && mp.hfs_stopping_writes);
    assert(!strcmp(trace, "SWFCFL") && disk_clean);
    thread = &thread_id[1];
    assert(hfs_begin_data_write(&mp) == EROFS);
    assert(hfs_start_transaction(&mp) == EROFS);
    thread = &thread_id[0];

    reset(&mp);
    fail_try = -1;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == ETIMEDOUT);
    assert(!mp.hfs_stopping_writes && !mp.hfs_exit_owner && !mp.hfs_active_threads);

    reset(&mp);
    fail_try = 1;
    fail_sleep = 1;
    progress_after = 6;
    mp.hfs_active_writes = 1;
    sync_ms = 5759;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == 0);
    assert(!strcmp(trace, "TSTWFCFL") && disk_clean && sleep_count == 6);

    reset(&mp);
    fail_sleep = 1;
    mp.hfs_active_writes = 1;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == ETIMEDOUT);
    assert(!mp.hfs_stopping_writes && !mp.hfs_exit_owner && !strcmp(trace, "T"));
    assert(sleep_count == 30);

    reset(&mp);
    fail_sleep = 1;
    mp.hfs_syncers = 1;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == ETIMEDOUT);
    assert(!mp.hfs_stopping_writes && !mp.hfs_exit_owner && !strcmp(trace, "T"));

    reset(&mp);
    fail_sleep = 1;
    mp.hfs_publishing_clean = true;
    assert(hfs_begin_data_write(&mp) == ETIMEDOUT);
    assert(!mp.hfs_active_writes && mp.hfs_publishing_clean && !strcmp(trace, "T"));

    reset(&mp);
    fail_sleep = 1;
    mp.hfs_flags = HFS_RUN_SYNCER;
    bool restart = true;
    assert(hfs_syncer_stop(&mp, &restart, now_ms + HFS_EXIT_WAIT_MS) == ETIMEDOUT);
    assert(!restart && mp.hfs_flags == HFS_RUN_SYNCER && !strcmp(trace, "T"));

    reset(&mp);
    fail_sleep = 1;
    progress_after = 6;
    mp.hfs_flags = HFS_RUN_SYNCER;
    assert(hfs_syncer_stop(&mp, &restart, now_ms + HFS_EXIT_WAIT_MS) == 0);
    assert(restart && !mp.hfs_syncer_thread && !strcmp(trace, "T"));

    reset(&mp);
    fail_device = -1;
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == ETIMEDOUT);
    assert(!mp.hfs_publishing_clean && !mp.hfs_global_lockowner && !strcmp(trace, "ST"));

    reset(&mp);
    fail_device = 7;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == 0);
    assert(!strcmp(trace, "SWTFCFL") && disk_clean);

    reset(&mp);
    fail_device = -1;
    assert(hfs_checkpoint(&mp, "oem stop", true, now_ms + HFS_EXIT_WAIT_MS) == ETIMEDOUT);
    assert(now_ms == 7000 + HFS_EXIT_WAIT_MS && !mp.hfs_exit_owner && !disk_clean);

    reset(&mp);
    fail_flush = 1;
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == EIO);
    assert(!strcmp(trace, "SWFDF") && !disk_clean);
    reset(&mp);
    fail_header = 1;
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == EIO);
    assert(!strcmp(trace, "SWFCDF") && !disk_clean && mp.hfs_needs_dirty_header);
    reset(&mp);
    fail_flush = 2;
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == EIO);
    assert(!strcmp(trace, "SWFCFDF") && !disk_clean && mp.hfs_needs_dirty_header);

    reset(&mp);
    mp.vcbAtrb = kHFSVolumeInconsistentMask;
    assert(hfs_checkpoint(&mp, "idle checkpoint", false, now_ms + HFS_CHECKPOINT_WAIT_MS) == EIO);
    assert(!strcmp(trace, "SWFDF") && !disk_clean);

    for (int header = 0; header <= 1; ++header) {
        reset(&mp);
        mp.vcbAtrb = kHFSVolumeUnmountedMask;
        mp.hfs_needs_dirty_header = disk_clean = true;
        fail_header = header;
        fail_flush = !header;
        assert(hfs_start_transaction(&mp) == EIO);
        assert(mp.hfs_needs_dirty_header && !mp.hfs_transaction_nesting && !mp.hfs_global_lockowner);
        assert(hfs_start_transaction(&mp) == 0);
        assert(!disk_clean && !mp.hfs_needs_dirty_header);
        assert(hfs_end_transaction(&mp) == 0);
    }

    puts("PASS HFS checkpoint ordering, exit fence rollback, deadlines, writer race, and failure injection");
    return 0;
}
"""


def main():
    ops = (ROOT / "hfs_vfsops.c").read_text()
    utils = (ROOT / "hfs_vfsutils.c").read_text()
    vnops = (ROOT / "hfs_vnops.c").read_text()
    functions = [function(utils, name) for name in (
        "hfs_schedule_checkpoint", "hfs_uptime_ms", "hfs_log_wait",
        "hfs_checkpoint_sleep", "hfs_begin_data_write", "hfs_end_data_write",
        "hfs_begin_transaction", "hfs_start_transaction",
        "hfs_start_header_transaction", "hfs_try_checkpoint_transaction", "hfs_end_transaction",
    )]
    functions.extend(function(ops, name) for name in (
        "hfs_checkpoint_transaction", "hfs_checkpoint", "hfs_publish_clean", "hfs_syncer_stop",
    ))
    functions.append(function(vnops, "hfs_prepare_fork_for_update"))
    with tempfile.TemporaryDirectory(prefix="hfs-durable-test-") as directory:
        source = Path(directory) / "checkpoint.c"
        binary = source.with_suffix("")
        source.write_text(STUBS + "\n".join(functions) + CASES)
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                        str(source), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
