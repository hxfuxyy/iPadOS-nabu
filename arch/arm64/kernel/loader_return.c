/*
 * Return-to-loader debug channel.
 *
 * On hardware without a serial port there is no way to get the kernel log
 * out. The XNU loader therefore leaves UEFI intact (no ExitBootServices) and
 * publishes the physical address of a return stub in /chosen/loader-return.
 * When the kernel has nothing more to do (panic, halt, timer) it collects its
 * message buffer, the panic buffer and any kprintf output, maps the stub 1:1
 * through TTBR0 and jumps to it with that log. The loader then restores the UEFI environment and writes
 * the log to storage.
 *
 * Only valid while the kernel does not drive hardware that UEFI also uses.
 */
#include <mach/mach_types.h>
#include <machine/atomic.h>
#include <kern/cpu_number.h>
#include <kern/debug.h>
#include <kern/startup.h>
#include <kern/thread_call.h>
#include <kern/processor.h>
#include <kern/clock.h>
#include <arm/cpu_internal.h>
#include <arm/machine_routines.h>
#include <arm64/psci_smp.h>
#include <arm64/proc_reg.h>
#include <pexpert/pexpert.h>
#include <pexpert/device_tree.h>
#include <pexpert/arm64/board_config.h>
#include <vm/vm_page.h>
#include <vm/vm_compressor_xnu.h>

/*
 * The console log handed back to the loader. A long session writes more than fits, and both
 * ends matter: the start of the boot is kept as it is, and of everything after it the most
 * recent part (a ring); room is left for what is appended on the way out (the kernel message
 * buffer, a panic's text). loader_log_linearize() puts the pieces in order before returning.
 */
#define LOADER_LOG_SIZE (1536 * 1024)
#define LOADER_LOG_HEAD (256 * 1024)
#define LOADER_LOG_RING (1024 * 1024)

#if defined(GENERIC_GIC_V3_IRQ)
extern void gic_v3_irq_quiesce(void);
extern void gic_v3_irq_cpu_shutdown(void);
#endif

void loader_log_putc(char c);
void loader_return(void);
extern void hakios_adreno_quiesce(void);
extern void hakios_adreno_stop(void);
extern void hakios_adreno_minute(void);
extern void hakios_adsp_stop(void);
extern void hakios_adsp_quiesce(void);
extern void hakios_mpss_stop(void);
extern void hakios_mpss_quiesce(void);
extern void hakios_ddr_quiesce(void);
extern void hakios_backlight_quiesce(void);
extern void hakios_thermal_quiesce(void);
extern void hakios_camera_quiesce(void);
extern void hakios_mic_quiesce(void);
extern void hakios_bt_uart_quiesce(void);
extern void hakios_usbhost_quiesce(void);
extern void hakios_ufs_quiesce(void);
extern void hakios_ufs_close(void);
extern void hakios_hfs_sync_for_exit(const char *reason);
void loader_checkpoint(uint64_t n);

/* Also referenced from the early exception vector in start.s. */
char     loader_log[LOADER_LOG_SIZE];
uint32_t loader_log_len;
static bool     loader_return_entered;

/* One L1 table and one L2 table are enough to map a single 2 MB block. */
static uint64_t loader_l1[512] __attribute__((aligned(4096)));
static uint64_t loader_l2[512] __attribute__((aligned(4096)));

static uint32_t loader_log_ring_at;
static bool     loader_log_wrapped;
static bool     loader_log_linear;
static char     loader_log_scratch[LOADER_LOG_RING];

/*
 * Characters come from every processor, and from interrupt handlers on top of whatever was
 * writing one. The lock is of the simplest kind, good from the first line of C code to the
 * last of a panic; whoever cannot have it for a long while (its holder is gone: a panic
 * inside this very function) goes ahead without it.
 */
static uint32_t loader_log_lock;

#define HK_RAMLOG_MAGIC         0x474f4c524b48414bULL
#define HK_RAMLOG_MAGIC_END     0x444e454c4b48414bULL
#define HK_RAMLOG_VERSION       1u
#define HK_RAMLOG_SIZE          0x200000u
#define HK_RAMLOG_HEADER_SIZE   0x1000u
#define HK_RAMLOG_HEAD_SIZE     (256u * 1024u)
#define HK_RAMLOG_PANIC_SIZE    (64u * 1024u)
#define HK_RAMLOG_RING_SIZE     (HK_RAMLOG_SIZE - HK_RAMLOG_HEADER_SIZE - HK_RAMLOG_HEAD_SIZE - HK_RAMLOG_PANIC_SIZE)

#define HK_RAMLOG_FLAG_WRAPPED  (1u << 0)
#define HK_RAMLOG_FLAG_PANIC    (1u << 1)
#define HK_RAMLOG_FLAG_CLEAN    (1u << 2)
#define HK_RAMLOG_FLAG_ACTIVE   (1u << 3)

struct hakios_ramlog_header {
	uint64_t magic;
	uint32_t version;
	uint32_t flags;
	uint32_t boot_seq;
	uint32_t head_len;
	uint32_t ring_pos;
	uint32_t ring_len;
	uint32_t panic_len;
	uint32_t header_crc;
	uint64_t boot_epoch;
	uint64_t magic_end;
};

static volatile uint8_t *hk_ramlog_va;
static volatile struct hakios_ramlog_header *hk_ramlog_hdr;

static void
hk_ramlog_put_locked(char c)
{
	volatile struct hakios_ramlog_header *h = hk_ramlog_hdr;
	volatile uint8_t *base = hk_ramlog_va;

	if (h == NULL || base == NULL || c == '\r') {
		return;
	}
	uint32_t head_len = h->head_len;
	if (head_len < HK_RAMLOG_HEAD_SIZE) {
		base[HK_RAMLOG_HEADER_SIZE + head_len] = (uint8_t)c;
		h->head_len = head_len + 1;
	} else {
		uint32_t pos = h->ring_pos;
		if (pos >= HK_RAMLOG_RING_SIZE) {
			pos = 0;
		}
		base[HK_RAMLOG_HEADER_SIZE + HK_RAMLOG_HEAD_SIZE + pos] = (uint8_t)c;
		pos++;
		if (pos >= HK_RAMLOG_RING_SIZE) {
			pos = 0;
			h->flags = h->flags | HK_RAMLOG_FLAG_WRAPPED;
		}
		h->ring_pos = pos;
		h->ring_len = (h->flags & HK_RAMLOG_FLAG_WRAPPED) ? HK_RAMLOG_RING_SIZE : pos;
	}
	if (c == '\n') {
		__asm__ volatile ("dsb sy" ::: "memory");
	}
}

void hakios_ramlog_record_panic(void);

static void loader_log_put_locked(char c);

/*
 * Lines worth keeping whatever the ring loses: a driver's or a library's of ours being brought up
 * ("dtouch: ", "dgpu: ", "hakios26: ", "exec: ") are copied here as they pass, and appended to the log on
 * the way out (the stock daemons' chatter can push them out of the ring in a minute).
 */
#define LOADER_KEEP_SIZE (96 * 1024)
static char     loader_keep[LOADER_KEEP_SIZE];
static uint32_t loader_keep_len;
static char     loader_keep_line[512];
static uint32_t loader_keep_line_len;
static volatile bool loader_keep_replaying;

static bool
loader_keep_wanted(const char *line)
{
	static const char *const prefixes[] = { "dtouch: ", "dgpu: ", "hakios26: ", "exec: ", "hakios: crash ", "hakios:   x0 ",
		"hakios:   frame " };
	static unsigned dyld_lines;

	/* boot-arg keep_words="a,b": any line containing one of them (e.g. the wallpaper's: keep_words=oster,allpaper) */
	{
		static char words[128];
		static int known;

		if (!known) {
			known = 1;
			if (!PE_parse_boot_arg_str("keep_words", words, sizeof(words))) {
				words[0] = 0;
			}
		}
		for (const char *w = words; *w != 0;) {
			const char *end = w;
			size_t n;

			while (*end != 0 && *end != ',') {
				end++;
			}
			n = (size_t)(end - w);
			for (const char *l = line; n != 0 && *l != 0; l++) {
				if (strncmp(l, w, n) == 0) {
					return true;
				}
			}
			w = *end == ',' ? end + 1 : end;
		}
	}

	{
		bool exited = false, ours = false;

		for (const char *l = line; *l != 0; l++) {
			exited |= l[0] == 'e' && l[1] == 'x' && l[2] == 'i' && l[3] == 't' && l[4] == 'e' && l[5] == 'd' && l[6] == ' ';
			ours |= (l[0] == 'S' && l[1] == 'p' && l[2] == 'r' && l[3] == 'i' && l[4] == 'n' && l[5] == 'g' && l[6] == 'B') ||
			    (l[0] == 'b' && l[1] == 'a' && l[2] == 'c' && l[3] == 'k' && l[4] == 'b' && l[5] == 'o' && l[6] == 'a');
		}
		if (exited && ours) {
			return true;
		}

		if (ours) {
			static const char *const words[] = { "Assertion failed", "uncaught exception", "Terminating app",
				"RBSTerminateContext", "watchdog", "Watchdog", "8badf00d", "Fatal error", "BUG IN CLIENT",
				"abort() called", "exit reason" };

			for (unsigned w = 0; w < sizeof(words) / sizeof(words[0]); w++) {
				for (const char *l = line; *l != 0; l++) {
					const char *a = l, *b = words[w];

					while (*b != 0 && *a == *b) {
						a++;
						b++;
					}
					if (*b == 0) {
						return true;
					}
				}
			}
		}

		if (ours) {
			static const char *const words[] = { "ssert", "xception", "erminat", "atal", "bort", "BUG IN", "rash" };

			for (unsigned w = 0; w < sizeof(words) / sizeof(words[0]); w++) {
				for (const char *l = line; *l != 0; l++) {
					const char *a = l, *b = words[w];

					while (*b != 0 && *a == *b) {
						a++;
						b++;
					}
					if (*b == 0) {
						return true;
					}
				}
			}
		}
	}

	/* dyld's own lines (DYLD_PRINT_LIBRARIES, inject_print=1): the first few, and any about our library */
	if (line[0] == 'd' && line[1] == 'y' && line[2] == 'l' && line[3] == 'd' && line[4] == '[') {
		for (const char *l = line; *l != 0; l++) {
			if (l[0] == 'r' && l[1] == 'e' && l[2] == 'd' && l[3] == 'w' && l[4] == 'o' && l[5] == 'o' && l[6] == 'd') {
				return true;
			}
		}
		return dyld_lines++ < 6;
	}

	for (unsigned i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
		const char *p = prefixes[i], *l = line;

		while (*p != 0 && *p == *l) {
			p++;
			l++;
		}
		if (*p == 0) {
			return true;
		}
	}
	return false;
}

/* (under the log's lock) one more character of the line being written */
static void
loader_keep_char(char c)
{
	if (c != '\n') {
		if (loader_keep_line_len < sizeof(loader_keep_line) - 2) {
			loader_keep_line[loader_keep_line_len++] = c;
		}
		return;
	}
	loader_keep_line[loader_keep_line_len] = 0;
	if (loader_keep_wanted(loader_keep_line) && loader_keep_len + loader_keep_line_len + 1 < LOADER_KEEP_SIZE) {
		__builtin_memcpy(loader_keep + loader_keep_len, loader_keep_line, loader_keep_line_len);
		loader_keep_len += loader_keep_line_len;
		loader_keep[loader_keep_len++] = '\n';
	}
	loader_keep_line_len = 0;
}

void
loader_log_putc(char c)
{
	uint64_t daif;
	bool locked = false;

	if (c == '\r') {
		return;
	}
	daif = __builtin_arm_rsr64("DAIF");
	__builtin_arm_wsr("DAIFSet", DAIFSC_IRQF | DAIFSC_FIQF);
	for (uint32_t tries = 0; !locked && tries < 10000000; tries++) {
		locked = os_atomic_cmpxchg(&loader_log_lock, 0, 1, acquire);
	}
	loader_log_put_locked(c);
	if (locked) {
		os_atomic_store(&loader_log_lock, 0, release);
	}
	__builtin_arm_wsr64("DAIF", daif);
}

/*
 * A whole line at once, under the lock: lines written from several processors at the same time
 * (tools/latency.py's "tl:" lines, a frame's on one and a touch's on another) are not mixed up.
 */
void loader_log_line(const char *line);

void
loader_log_line(const char *line)
{
	uint64_t daif;
	bool locked = false;

	daif = __builtin_arm_rsr64("DAIF");
	__builtin_arm_wsr("DAIFSet", DAIFSC_IRQF | DAIFSC_FIQF);
	for (uint32_t tries = 0; !locked && tries < 10000000; tries++) {
		locked = os_atomic_cmpxchg(&loader_log_lock, 0, 1, acquire);
	}
	for (; *line != 0; line++) {
		if (*line != '\r') {
			loader_log_put_locked(*line);
		}
	}
	if (locked) {
		os_atomic_store(&loader_log_lock, 0, release);
	}
	__builtin_arm_wsr64("DAIF", daif);
}

static void
loader_log_put_locked(char c)
{
	hk_ramlog_put_locked(c);
	if (!loader_log_linear && !loader_keep_replaying) {
		loader_keep_char(c);
	}
	if (loader_log_linear || loader_log_len < LOADER_LOG_HEAD) {
		if (loader_log_len < LOADER_LOG_SIZE) {
			loader_log[loader_log_len++] = c;
		}
	} else {
		loader_log[LOADER_LOG_HEAD + loader_log_ring_at] = c;
		if (++loader_log_ring_at == LOADER_LOG_RING) {
			loader_log_ring_at = 0;
			loader_log_wrapped = true;
		}
		if (!loader_log_wrapped) {
			loader_log_len = LOADER_LOG_HEAD + loader_log_ring_at;
		}
	}
}

size_t hakios_log_copy(char *dst, size_t max);

size_t
hakios_log_copy(char *dst, size_t max)
{
	uint32_t len = os_atomic_load(&loader_log_len, relaxed), at = os_atomic_load(&loader_log_ring_at, relaxed);
	size_t n = 0;

	if (loader_log_linear || !loader_log_wrapped || at >= LOADER_LOG_RING) {
		n = len < max ? len : max;
		__builtin_memcpy(dst, loader_log, n);
		return n;
	}
	size_t take = LOADER_LOG_HEAD < max ? LOADER_LOG_HEAD : max;
	__builtin_memcpy(dst, loader_log, take);
	n = take;
	take = LOADER_LOG_RING - at < max - n ? LOADER_LOG_RING - at : max - n;
	__builtin_memcpy(dst + n, loader_log + LOADER_LOG_HEAD + at, take);
	n += take;
	take = at < max - n ? at : max - n;
	__builtin_memcpy(dst + n, loader_log + LOADER_LOG_HEAD, take);
	return n + take;
}

/* Oldest first: the head, a note about what was dropped, then the ring from its oldest character. */
static void
loader_log_linearize(void)
{
	static const char note[] = "\n\n[... the log between the first 256 KB and the last 1 MB was dropped ...]\n\n";
	uint32_t older = LOADER_LOG_RING - loader_log_ring_at, n = LOADER_LOG_HEAD;

	if (loader_log_linear) {
		return;
	}
	loader_log_linear = true;
	if (!loader_log_wrapped) {
		return;
	}
	__builtin_memcpy(loader_log_scratch, loader_log + LOADER_LOG_HEAD + loader_log_ring_at, older);
	__builtin_memcpy(loader_log_scratch + older, loader_log + LOADER_LOG_HEAD, loader_log_ring_at);

	__builtin_memcpy(loader_log + n, note, sizeof(note) - 1);
	n += sizeof(note) - 1;
	__builtin_memcpy(loader_log + n, loader_log_scratch + sizeof(note) - 1, LOADER_LOG_RING - (sizeof(note) - 1));
	loader_log_len = LOADER_LOG_HEAD + LOADER_LOG_RING;
}

/* Patched by the loader: { magic, PA of its return stub, checkpoint to stop at, PA - VA }. See start.s. */
extern uint64_t loader_stub_slot[4];

/*
 * For a loader that watches from another processor core while the kernel runs (it starts the
 * kernel on a core of its choice and stays on the first one): a sign of life, and where the log
 * is, so that the log of a kernel that hangs -- or dies before it has said a word through any
 * other channel -- is not lost with it. The loader finds this by its first word in the kernel
 * it has loaded. The addresses are the kernel's virtual ones, filled in by the linker and so
 * valid from the first instruction; the loader knows the distance to the physical ones.
 */
struct loader_live {
	uint64_t magic;
	uint64_t heartbeat;
	const char *log;
	const uint32_t *log_len;
	const uint32_t *log_ring_at;
	const bool *log_wrapped;
	uint64_t log_head, log_ring;
	const uint64_t *recording;
	volatile uint64_t stop;
	uint64_t magic2;
	const uint64_t *sound;
	volatile uint64_t crumb;
};

/*
 * A screen recording (the display driver makes one with boot-arg rec_secs): where it is, for the
 * loader to hand to the host once the kernel is back. { physical address, bytes, kernel address }.
 */
uint64_t loader_recording[3];
/* ... and of the sound (/dev/hakios-audio makes one with boot-arg rec_sound). */
uint64_t loader_sound[3];

struct loader_live loader_live = {
	.magic = 0x214556494c554e58ULL, .log = loader_log, .log_len = &loader_log_len, .log_ring_at = &loader_log_ring_at,
	.log_wrapped = &loader_log_wrapped, .log_head = LOADER_LOG_HEAD, .log_ring = LOADER_LOG_RING,
	.recording = loader_recording,
	.magic2 = 0x324556494c554e58ULL, .sound = loader_sound,
};

/* Valid from the first instruction of C code: does not depend on gVirtBase/gPhysBase being set up. */
static inline uint64_t
static_kvtophys(const void *va)
{
	return (uint64_t)va + loader_stub_slot[3];
}

/*
 * Jump to the loader's return stub. reason: 0 = orderly end, 2 = checkpoint.
 * Returns only if no loader is listening.
 */
static void
loader_jump(uint64_t reason, uint64_t code)
{
#if ARM_PGSHIFT == 12
	uint64_t stub = loader_stub_slot[1];
	uint64_t tcr, t0sz;
	uint32_t own_core = 0;

	if (stub == 0 || loader_return_entered) {
		return;
	}

	tcr = __builtin_arm_rsr64("TCR_EL1");
	t0sz = tcr & 0x3f;

	if (t0sz < 25 || t0sz > 33 || (stub >> (64 - t0sz)) != 0) {
		return;
	}
	loader_return_entered = true;
#if defined(GENERIC_GIC_V3_IRQ)
	gic_v3_irq_quiesce();
	/*
	 * With a core of its own (bootcpu=) the kernel does not go back into the loader's code on
	 * this processor: the stub leaves the log where the loader's core finds it and has the
	 * firmware switch this one off. It must go as the other cores do (psci_smp_cpu_off()), with
	 * nothing pending: after a panic the "stop" signal and the timer are.
	 */
	if (PE_parse_boot_argn("bootcpu", &own_core, sizeof(own_core))) {
		__builtin_arm_wsr64("CNTV_CTL_EL0", CNTV_CTL_EL0_IMASKED);
		gic_v3_irq_cpu_shutdown();
	}
#endif

	loader_l1[stub >> 30] = static_kvtophys(loader_l2) | ARM_TTE_TYPE_TABLE | ARM_TTE_VALID;
	loader_l2[(stub >> 21) & 0x1ff] = (stub & ~0x1fffffULL) | ARM_TTE_VALID | ARM_TTE_TYPE_BLOCK |
	    ARM_TTE_BLOCK_AF | ARM_TTE_BLOCK_SH(SH_OUTER_MEMORY) | ARM_TTE_BLOCK_AP(AP_RWNA) |
	    ARM_TTE_BLOCK_ATTRINDX(CACHE_ATTRINDX_WRITEBACK);

	for (uintptr_t p = (uintptr_t)loader_log & ~63UL; p < (uintptr_t)loader_log + loader_log_len; p += 64) {
		__asm__ volatile ("dc cvac, %0" : : "r" (p) : "memory");
	}

	for (uintptr_t p = loader_recording[2] & ~63UL; p < loader_recording[2] + loader_recording[1]; p += 64) {
		__asm__ volatile ("dc cvac, %0" : : "r" (p) : "memory");
	}
	__asm__ volatile ("dc cvac, %0" : : "r" ((uintptr_t)loader_recording) : "memory");
	__asm__ volatile ("dc cvac, %0" : : "r" ((uintptr_t)loader_recording + 16) : "memory");
	for (uintptr_t p = loader_sound[2] & ~63UL; p < loader_sound[2] + loader_sound[1]; p += 64) {
		__asm__ volatile ("dc cvac, %0" : : "r" (p) : "memory");
	}
	__asm__ volatile ("dc cvac, %0" : : "r" ((uintptr_t)loader_sound) : "memory");
	__asm__ volatile ("dc cvac, %0" : : "r" ((uintptr_t)loader_sound + 16) : "memory");
	__asm__ volatile ("dsb sy" ::: "memory");

	register uint64_t r_ttbr0 __asm__("x0") = static_kvtophys(loader_l1);
	register uint64_t r_log __asm__("x2") = static_kvtophys(loader_log);
	register uint64_t r_len __asm__("x3") = loader_log_len;
	register uint64_t r_tcr __asm__("x4") = tcr;
	register uint64_t r_stub __asm__("x5") = stub;
	register uint64_t r_reason __asm__("x6") = reason;
	register uint64_t r_code __asm__("x7") = code;

	__asm__ volatile (
                "msr DAIFSet, #0xf\n"
                "bic x4, x4, #0x80\n"
                "msr TCR_EL1, x4\n"
                "msr TTBR0_EL1, x0\n"
                "isb\n"
                "tlbi vmalle1\n"
                "dsb sy\n"
                "isb\n"
                "mov x0, x2\n"
                "mov x1, x3\n"
                "mov x2, x6\n"
                "mov x3, x7\n"
                "br x5\n"
                : : "r" (r_ttbr0), "r" (r_log), "r" (r_len), "r" (r_tcr), "r" (r_stub), "r" (r_reason), "r" (r_code));
	__builtin_unreachable();
#else
	(void)reason; (void)code;
#endif
}

extern char *debug_buf_base, *debug_buf_ptr;

/* bsd/sys/msgbuf.h (not includable from osfmk) */
struct msgbuf {
	int   msg_magic;
	int   msg_size;
	int   msg_bufx;
	int   msg_bufr;
	char *msg_bufc;
};
extern struct msgbuf *msgbufp;

static void
loader_log_puts(const char *s)
{
	for (; *s; s++) {
		loader_log_putc(*s);
	}
}

/*
 * Everything printf()/IOLog()/os_log wrote ends up in the kernel message
 * buffer (what dmesg shows), whether or not a console displayed it.
 */
static void
loader_log_append_msgbuf(void)
{
	struct msgbuf *mb = msgbufp;

	if (mb == NULL || mb->msg_bufc == NULL || mb->msg_size <= 0 || mb->msg_bufx < 0 || mb->msg_bufx > mb->msg_size) {
		return;
	}
	loader_log_puts("\n--- kernel message buffer ---\n");

	for (int pass = 0; pass < 2; pass++) {
		int from = pass == 0 ? mb->msg_bufx : 0;
		int to = pass == 0 ? mb->msg_size : mb->msg_bufx;
		for (int i = from; i < to; i++) {
			if (mb->msg_bufc[i] != 0) {
				loader_log_putc(mb->msg_bufc[i]);
			}
		}
	}
}

static bool
loader_in_thread(void)
{
	return !panic_active() && not_in_kdp && ml_get_interrupts_enabled() &&
	       !ml_at_interrupt_context() && get_preemption_level() == 0;
}

static void
loader_sync_hfs_if_thread(const char *reason)
{
	if (loader_in_thread())
		hakios_hfs_sync_for_exit(reason);
}

#define LOADER_END_SHUTDOWN     1
#define LOADER_END_RESTART      2

static uint64_t loader_end_kind;
static bool loader_end_dsps_stopped;

static void
loader_stop_dsps_once(void)
{
	if (loader_end_dsps_stopped) {
		return;
	}
	loader_end_dsps_stopped = true;
	hakios_adsp_stop();
	hakios_mpss_stop();
}

void hakios_end_run(const char *reason);

void
hakios_end_run(const char *reason)
{
	hakios_hfs_sync_for_exit(reason);
	hakios_adreno_stop();
	loader_stop_dsps_once();
	loader_return();
}

void
loader_return(void)
{
	if (!loader_return_entered && debug_buf_base != NULL && debug_buf_ptr > debug_buf_base) {
		hakios_ramlog_record_panic();
	}
	if (loader_end_kind != 0 && loader_in_thread()) {
		loader_stop_dsps_once();
	}
	loader_sync_hfs_if_thread("loader return");
	hakios_ufs_close();
#if defined(GENERIC_PSCI_SMP)

	psci_smp_stop_others();
#endif
	hakios_bt_uart_quiesce();
	hakios_usbhost_quiesce();
	hakios_ufs_quiesce();
	hakios_adreno_quiesce();
	hakios_adsp_quiesce();
	hakios_mpss_quiesce();
	hakios_ddr_quiesce();
	hakios_backlight_quiesce();
	hakios_thermal_quiesce();
	hakios_camera_quiesce();
	hakios_mic_quiesce();

	loader_log_linearize();
	if (!loader_return_entered && loader_keep_len != 0) {
		loader_log_puts("\n--- kept lines (dtouch, hakios26, exec) ---\n");
		for (uint32_t i = 0; i < loader_keep_len; i++) {
			loader_log_putc(loader_keep[i]);
		}
	}
	if (!loader_return_entered) {
		loader_log_append_msgbuf();
	}
	if (!loader_return_entered && debug_buf_base != NULL && debug_buf_ptr > debug_buf_base &&
	    (size_t)(debug_buf_ptr - debug_buf_base) < 256 * 1024) {
		hakios_ramlog_record_panic();
		loader_log_puts("\n--- panic buffer ---\n");
		for (const char *c = debug_buf_base; c < debug_buf_ptr; c++) {
			loader_log_putc(*c);
		}
	}
	if (hk_ramlog_hdr != NULL) {
		__asm__ volatile ("dsb sy" ::: "memory");
	}
	loader_jump(0, loader_end_kind);
#if defined(GENERIC_PSCI_SMP)
	if (loader_end_kind != 0) {
		psci_smp_system_halt(loader_end_kind == LOADER_END_RESTART);
	}
#endif
}

void
hakios_ramlog_record_panic(void)
{
	volatile struct hakios_ramlog_header *h = hk_ramlog_hdr;
	volatile uint8_t *base = hk_ramlog_va;

	if (h == NULL || base == NULL || debug_buf_base == NULL || debug_buf_ptr <= debug_buf_base) {
		return;
	}
	size_t len = (size_t)(debug_buf_ptr - debug_buf_base);
	if (len > HK_RAMLOG_PANIC_SIZE) {
		len = HK_RAMLOG_PANIC_SIZE;
	}
	volatile uint8_t *dst = base + HK_RAMLOG_HEADER_SIZE + HK_RAMLOG_HEAD_SIZE + HK_RAMLOG_RING_SIZE;
	for (size_t i = 0; i < len; i++) {
		dst[i] = (uint8_t)debug_buf_base[i];
	}
	h->panic_len = (uint32_t)len;
	h->flags = h->flags | HK_RAMLOG_FLAG_PANIC;
	__asm__ volatile ("dsb sy" ::: "memory");
}

__startup_func
static void
hakios_ramlog_init(void)
{
	DTEntry chosen;
	const void *value;
	unsigned int prop_size;
	uint64_t pa = 0, size = 0;

	if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
	    SecureDTGetProperty(chosen, "ramlog-pa", &value, &prop_size) != kSuccess || prop_size != sizeof(pa)) {
		return;
	}
	__builtin_memcpy(&pa, value, sizeof(pa));
	if (SecureDTGetProperty(chosen, "ramlog-size", &value, &prop_size) != kSuccess || prop_size != sizeof(size)) {
		return;
	}
	__builtin_memcpy(&size, value, sizeof(size));
	if (pa == 0 || (pa % PAGE_SIZE) != 0 || size != HK_RAMLOG_SIZE) {
		return;
	}
	vm_offset_t va = ml_io_map_wcomb((vm_offset_t)pa, (vm_size_t)size);
	if (va == 0) {
		return;
	}
	volatile struct hakios_ramlog_header *h = (volatile struct hakios_ramlog_header *)va;
	if (h->magic != HK_RAMLOG_MAGIC || h->magic_end != HK_RAMLOG_MAGIC_END || h->version != HK_RAMLOG_VERSION ||
	    h->head_len > HK_RAMLOG_HEAD_SIZE || h->ring_pos >= HK_RAMLOG_RING_SIZE || h->ring_len > HK_RAMLOG_RING_SIZE) {
		return;
	}
	uint64_t daif = __builtin_arm_rsr64("DAIF");
	__builtin_arm_wsr("DAIFSet", DAIFSC_IRQF | DAIFSC_FIQF);
	bool locked = false;
	for (uint32_t tries = 0; !locked && tries < 10000000; tries++) {
		locked = os_atomic_cmpxchg(&loader_log_lock, 0, 1, acquire);
	}
	hk_ramlog_va = (volatile uint8_t *)va;
	hk_ramlog_hdr = h;
	static const char sep[] = "\n== KERNEL LOG ==\n";
	for (size_t i = 0; i < sizeof(sep) - 1; i++) {
		hk_ramlog_put_locked(sep[i]);
	}
	if (loader_log_linear || !loader_log_wrapped || loader_log_ring_at >= LOADER_LOG_RING) {
		uint32_t n = loader_log_len < LOADER_LOG_SIZE ? loader_log_len : LOADER_LOG_SIZE;
		for (uint32_t i = 0; i < n; i++) {
			hk_ramlog_put_locked(loader_log[i]);
		}
	} else {
		for (uint32_t i = 0; i < LOADER_LOG_HEAD; i++) {
			hk_ramlog_put_locked(loader_log[i]);
		}
		for (uint32_t i = loader_log_ring_at; i < LOADER_LOG_RING; i++) {
			hk_ramlog_put_locked(loader_log[LOADER_LOG_HEAD + i]);
		}
		for (uint32_t i = 0; i < loader_log_ring_at; i++) {
			hk_ramlog_put_locked(loader_log[LOADER_LOG_HEAD + i]);
		}
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	if (locked) {
		os_atomic_store(&loader_log_lock, 0, release);
	}
	__builtin_arm_wsr64("DAIF", daif);
	char line[96];
	snprintf(line, sizeof(line), "hakios: ramlog active at 0x%llx (%u KB, seq=%u)\n",
	    (unsigned long long)pa, (unsigned)(size >> 10), (unsigned)h->boot_seq);
	loader_log_line(line);
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, hakios_ramlog_init);

void
loader_sync_for_halt(boolean_t reboot)
{
	if (hk_ramlog_hdr != NULL) {
		hk_ramlog_hdr->flags = hk_ramlog_hdr->flags | HK_RAMLOG_FLAG_CLEAN;
		__asm__ volatile ("dsb sy" ::: "memory");
	}
	loader_log_line(reboot ? "\n--- Darwin restart: back to the loader ---\n" :
	    "\n--- Darwin shutdown: back to the loader ---\n");
	loader_end_kind = reboot ? LOADER_END_RESTART : LOADER_END_SHUTDOWN;
	loader_sync_hfs_if_thread(reboot ? "reboot" : "shutdown");
}

/* Bring-up aid: stop here if the loader asked for checkpoint n. */
void
loader_checkpoint(uint64_t n)
{
	loader_live.crumb = n;
	__asm__ volatile ("dsb sy" ::: "memory");
	if (loader_stub_slot[2] == n) {
		loader_jump(2, n);
	}
}

/*
 * boot-arg loader_return_after=<seconds>: hand control back to the loader
 * after that long, whatever the kernel is doing. This is how the log gets out
 * when the kernel does not panic but simply waits (e.g. for a root device).
 */
/*
 * For trying the ways out when there is more than one processor: boot-arg return_cpu=<n> has
 * that processor make the timed return, from an interrupt handler -- any but the boot processor
 * has to hand it over (psci_smp_stop_others()) --, and return_panic=1 makes a panic of it.
 */
static void
loader_return_test(void *as_panic)
{
	if (as_panic != (void *)1) {
		panic("return_panic: the panic that was asked for, on cpu %d", cpu_number());
	}
	loader_return();
}

static void hk_stack_snapshot(bool kernel);

static LCK_GRP_DECLARE(hk_boot_watchdog_group, "display watchdog");
static LCK_MTX_DECLARE(hk_boot_watchdog_lock, &hk_boot_watchdog_group);
static thread_call_t hk_boot_watchdog_call;
static bool hk_boot_watchdog_opened;
static bool hk_boot_watchdog_created;
static bool hk_boot_watchdog_done;
static bool hk_boot_watchdog_counting;
static uint64_t hk_boot_watchdog_start;
static uint64_t hk_boot_watchdog_deadline;
static unsigned hk_boot_watchdog_frames;

void hakios_boot_watchdog_surface(const char *name, bool created);
void hakios_boot_watchdog_frame(uint64_t shown_at);

void
hakios_boot_watchdog_surface(const char *name, bool created)
{
	if (hk_boot_watchdog_call == NULL || strcmp(name, "SpringBoard") != 0) {
		return;
	}
	lck_mtx_lock(&hk_boot_watchdog_lock);

	if (!hk_boot_watchdog_done && !hk_boot_watchdog_created &&
	    (created || !hk_boot_watchdog_opened)) {
		uint64_t window;
		clock_interval_to_absolutetime_interval(60, NSEC_PER_SEC, &window);
		hk_boot_watchdog_opened = true;
		hk_boot_watchdog_created = created;
		hk_boot_watchdog_frames = 0;
		hk_boot_watchdog_start = mach_absolute_time();
		hk_boot_watchdog_deadline = hk_boot_watchdog_start + window;
		os_atomic_store(&hk_boot_watchdog_counting, true, relaxed);
		thread_call_enter_delayed(hk_boot_watchdog_call, hk_boot_watchdog_deadline);
	}
	lck_mtx_unlock(&hk_boot_watchdog_lock);
}

void
hakios_boot_watchdog_frame(uint64_t shown_at)
{
	if (!os_atomic_load(&hk_boot_watchdog_counting, relaxed)) {
		return;
	}
	lck_mtx_lock(&hk_boot_watchdog_lock);
	if (os_atomic_load(&hk_boot_watchdog_counting, relaxed) &&
	    shown_at >= hk_boot_watchdog_start && shown_at <= hk_boot_watchdog_deadline &&
	    ++hk_boot_watchdog_frames == 10) {
		os_atomic_store(&hk_boot_watchdog_counting, false, relaxed);
	}
	lck_mtx_unlock(&hk_boot_watchdog_lock);
}

static void
hk_boot_watchdog_fire(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	char line[128];

	lck_mtx_lock(&hk_boot_watchdog_lock);
	if (hk_boot_watchdog_done || mach_absolute_time() < hk_boot_watchdog_deadline) {
		lck_mtx_unlock(&hk_boot_watchdog_lock);
		return;
	}
	unsigned frames = hk_boot_watchdog_frames;
	bool created = hk_boot_watchdog_created;
	hk_boot_watchdog_done = created || frames < 10;
	os_atomic_store(&hk_boot_watchdog_counting, false, relaxed);
	lck_mtx_unlock(&hk_boot_watchdog_lock);

	if (frames < 10) {
		snprintf(line, sizeof(line), "hakios: display watchdog: %u frames in 60 s after SpringBoard %s\n",
		    frames, created ? "created its first surface" : "opened IOSurface (no surface created)");
		loader_log_line(line);
		hk_stack_snapshot(true);
	}
}

__startup_func
static void
hk_boot_watchdog_init(void)
{
	hk_boot_watchdog_call = thread_call_allocate(hk_boot_watchdog_fire, NULL);
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, hk_boot_watchdog_init);

/*
 * The kept lines once more, into the ring this time: the host fetches the log only while the
 * kernel runs, so what is appended on the way out never reaches it; 10 s before the end it does.
 */
static void
loader_keep_replay(void)
{
	char line[200];
	uint32_t at = 0, end = loader_keep_len;

	loader_keep_replaying = true;
	loader_log_line("\n--- kept lines (dtouch, hakios26, exec), again ---\n");
	while (at < end) {
		uint32_t n = 0;

		while (at < end && loader_keep[at] != '\n' && n < sizeof(line) - 2) {
			line[n++] = loader_keep[at++];
		}
		at++;
		line[n++] = '\n';
		line[n] = 0;
		loader_log_line(line);
	}
	loader_log_line("--- end of kept lines ---\n");
	loader_keep_replaying = false;
}

static void
hk_stack_snapshot_call(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	loader_keep_replay();
	hk_stack_snapshot(false);
}

static void
loader_return_timer(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	static const char banner[] = "\n--- loader_return_after expired ---\n";
	uint32_t cpu = 0, as_panic = 0;

	for (const char *c = banner; *c; c++) {
		loader_log_putc(*c);
	}
	PE_parse_boot_argn("return_panic", &as_panic, sizeof(as_panic));

	if (PE_parse_boot_arg_str("stacks", (char [8]){ 0 }, 8)) {
		hk_stack_snapshot(false);
	}
	if (!as_panic) {
		hakios_hfs_sync_for_exit("loader_return_after");
		hakios_adreno_stop();
		loader_stop_dsps_once();
	}

	{
		int boot_cpu = master_processor->cpu_id;

		if (!PE_parse_boot_argn("return_cpu", &cpu, sizeof(cpu)) && cpu_number() != boot_cpu) {
			cpu = (uint32_t)boot_cpu;
			if (cpu_xcall((int)cpu, loader_return_test, (void *)(uintptr_t)(as_panic ? 2 : 1)) == KERN_SUCCESS) {
				for (;;) {
					delay_for_interval(1000, NSEC_PER_MSEC);
				}
			}
		}
	}
	if (PE_parse_boot_argn("return_cpu", &cpu, sizeof(cpu)) && cpu <= (uint32_t)ml_get_max_cpu_number() &&
	    cpu_xcall((int)cpu, loader_return_test, (void *)(uintptr_t)(as_panic ? 2 : 1)) == KERN_SUCCESS) {
		for (;;) {
			delay_for_interval(1000, NSEC_PER_MSEC);
		}
	}
	loader_return_test((void *)(uintptr_t)(as_panic ? 2 : 1));
}

__startup_func
static void
loader_return_timer_init(void)
{
	uint32_t seconds = 0;
	uint64_t deadline;

	if (!PE_parse_boot_argn("loader_return_after", &seconds, sizeof(seconds)) || seconds == 0) {
		return;
	}
	thread_call_t call = thread_call_allocate(loader_return_timer, NULL);
	clock_interval_to_deadline(seconds, NSEC_PER_SEC, &deadline);
	thread_call_enter_delayed(call, deadline);

	if (seconds > 20) {
		thread_call_t snap = thread_call_allocate(hk_stack_snapshot_call, NULL);
		clock_interval_to_deadline(seconds - 10, NSEC_PER_SEC, &deadline);
		thread_call_enter_delayed(snap, deadline);
	}
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, loader_return_timer_init);

/*
 * A loader that watches from another core also listens to the host, and passes on a request to
 * end the run ("bench stop") by setting loader_live.stop. Look once a second.
 */
static thread_call_t loader_stop_call;

static void
loader_stop_poll(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	uint64_t deadline;

	if (loader_live.stop) {
		static const char banner[] = "\n--- the host asked for the end of the run: back to the loader ---\n";
		for (const char *c = banner; *c; c++) {
			loader_log_putc(*c);
		}
		hakios_end_run("oem stop");
	}
	clock_interval_to_deadline(1, NSEC_PER_SEC, &deadline);
	thread_call_enter_delayed(loader_stop_call, deadline);
}

__startup_func
static void
loader_stop_poll_init(void)
{
	loader_stop_call = thread_call_allocate(loader_stop_poll, NULL);
	loader_stop_poll(NULL, NULL);
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, loader_stop_poll_init);

/*
 * boot-arg hv_wdt_pet=1: the loader has armed the Qualcomm hypervisor's
 * virtual watchdog (it resets the phone when a kernel hangs, so that test
 * runs need nobody at the device). Its timeout is at most 65 seconds; feed
 * it from a timer so that a healthy kernel can run for as long as it likes.
 */
#define VIRT_WDT_PET            0x86000007u
#define HV_WDT_PET_SECONDS      10

static thread_call_t hv_wdt_call;
static uint32_t hv_wdt_enabled;

#define MEMORY_REPORT_BEATS     6

extern unsigned int memorystatus_available_pages;
/* xnu-12377 keeps the jetsam thresholds behind these; the old memorystatus_available_pages_critical
 * names are only this port's stand-ins for the closed KernelSupport library and stay 0. */
extern uint32_t memorystatus_get_idle_exit_page_shortage_threshold(void);
extern uint32_t memorystatus_get_critical_page_shortage_threshold(void);
extern uint32_t memorystatus_get_reaper_page_shortage_threshold(void);
extern boolean_t memstat_reaper_enabled;
extern uint32_t c_segment_pages_compressed;
extern void MiniIOSurfaceUsage(uint32_t *count, uint64_t *bytes);
extern uint64_t MiniIOSurfaceKeptBytes(void);
extern void MiniIOSurfaceTrim(void);
extern void hakios_gpu_kept_line(char *buf, size_t len);
extern void hakios_gpu_trim_kept(bool all);

/*
 * Where the memory is, in megabytes: for reading a session's log afterwards. "available" is what
 * the kernel's own count says (free and file-backed): below the first threshold it kills every
 * daemon and app idle for minutes in one sweep, below the second idle daemons, and once none is
 * left and it is below the third, whatever is next in line -- the window server included.
 */
void hakios_memory_line(char *buf, size_t len);

/* The line itself, as the heartbeat prints it */
void
hakios_memory_line(char *buf, size_t len)
{
#define MB(pages)       ((unsigned int)(((uint64_t)(pages) * PAGE_SIZE) >> 20))
	uint32_t surfaces = 0;
	uint64_t surface_bytes = 0;
	char gpu[160];

	MiniIOSurfaceUsage(&surfaces, &surface_bytes);
	hakios_gpu_kept_line(gpu, sizeof(gpu));
	snprintf(buf, len, "memory: free %u, active %u, inactive %u, files %u, programs %u, wired %u (%u surfaces %u, surfaces kept %u), "
	    "compressor %u (holding %u) MB; available %u, kills below %u (the long idle), %u (the idle) and %u (anybody); %s\n",
	    MB(vm_page_free_count), MB(vm_page_active_count), MB(vm_page_inactive_count),
	    MB(vm_page_pageable_external_count), MB(vm_page_pageable_internal_count),
	    MB(vm_page_wire_count), surfaces, (unsigned int)(surface_bytes >> 20),
	    (unsigned int)(MiniIOSurfaceKeptBytes() >> 20),
	    MB(VM_PAGE_COMPRESSOR_COUNT), MB(c_segment_pages_compressed),
	    MB(memorystatus_available_pages),
	    memstat_reaper_enabled ? MB(memorystatus_get_reaper_page_shortage_threshold()) : 0,
	    MB(memorystatus_get_idle_exit_page_shortage_threshold()),
	    MB(memorystatus_get_critical_page_shortage_threshold()), gpu);
#undef MB
}

static void
memory_report(void)
{
	char line[448];

	hakios_memory_line(line, sizeof(line));
	loader_log_line(line);
	hakios_adreno_minute();
}

#define MEMORY_SPARE_MB         256

bool hakios_memory_tight(void);

bool
hakios_memory_tight(void)
{
	uint32_t idle = memorystatus_get_idle_exit_page_shortage_threshold();
	uint32_t spare = (uint32_t)((MEMORY_SPARE_MB << 20) / PAGE_SIZE);
	uint32_t below = idle + spare;

	if (memstat_reaper_enabled) {
		uint32_t reaper = memorystatus_get_reaper_page_shortage_threshold() + spare / 2;

		if (reaper > below) {
			below = reaper;
		}
	}
	return idle != 0 && memorystatus_available_pages < below;
}

static thread_call_t memory_trim_call;
static uint64_t memory_trim_said;

static void
memory_trim(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	bool tight = hakios_memory_tight();
	uint64_t now = mach_absolute_time(), gap;

	hakios_gpu_trim_kept(tight);
	if (tight) {
		MiniIOSurfaceTrim();
		nanoseconds_to_absolutetime(5 * NSEC_PER_SEC, &gap);
		if (memory_trim_said == 0 || now - memory_trim_said > gap) {
			char line[448];

			memory_trim_said = now;
			loader_log_line("memory: short: kept GPU buffers and surfaces let go\n");
			hakios_memory_line(line, sizeof(line));
			loader_log_line(line);
		}
	}
}

/* Every HV_WDT_PET_SECONDS: feed the watchdog if there is one, and show any watching loader a sign of life. */
static void
hv_wdt_pet(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	uint64_t deadline;

	if (hv_wdt_enabled) {
		register uint64_t x0 __asm__("x0") = VIRT_WDT_PET;
		register uint64_t x1 __asm__("x1") = 0;
		register uint64_t x2 __asm__("x2") = 0;
		register uint64_t x3 __asm__("x3") = 0;

		__asm__ volatile ("smc #0" : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3) : :
		    "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17");
	}
	if (++loader_live.heartbeat % MEMORY_REPORT_BEATS == 0) {
		memory_report();
	}
	if (memory_trim_call != NULL) {
		thread_call_enter(memory_trim_call);
	}
#if HAS_STD_PAC
	if (loader_live.heartbeat == 1) {
		extern void hk_ib_report(const char *where);
		hk_ib_report("first heartbeat");
	}
#endif

	clock_interval_to_deadline(HV_WDT_PET_SECONDS, NSEC_PER_SEC, &deadline);
	thread_call_enter_delayed(hv_wdt_call, deadline);
}

__startup_func
static void
hv_wdt_pet_init(void)
{
	PE_parse_boot_argn("hv_wdt_pet", &hv_wdt_enabled, sizeof(hv_wdt_enabled));
	memory_trim_call = thread_call_allocate_with_priority(memory_trim, NULL, THREAD_CALL_PRIORITY_USER);
	hv_wdt_call = thread_call_allocate(hv_wdt_pet, NULL);
	hv_wdt_pet(NULL, NULL);
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, hv_wdt_pet_init);

/*
 * hakios: a crash report in the loader's log. A process that dies of a signal that would dump core
 * (SIGABRT, SIGSEGV, SIGBUS, SIGTRAP, SIGILL) leaves its registers and the return addresses of its
 * frame chain here, with the shared cache's slide, so they can be named offline (ipsw dyld a2s); Darwin's
 * own crash reports need daemons that are not running yet. Called on the dying thread, from postsig.
 */
#include <kern/task.h>
#include <arm/thread.h>
#include <libkern/copyio.h>

#define HK_USER_ADDR(a) ((a) & 0x0000007fffffffffULL)

void hk_crash_report(const char *name, int pid, int sig);

void
hk_crash_report(const char *name, int pid, int sig)
{
	thread_t thread = current_thread();
	task_t task = current_task();
	struct arm_saved_state *ss = find_user_regs(thread);
	char line[200];
	uint64_t fp, frame[2];

	if (ss == NULL || !is_saved_state64(ss)) {
		return;
	}
	snprintf(line, sizeof(line), "hakios: crash %s[%d] signal %d pc %llx lr %llx sp %llx far %llx esr %llx slide %llx\n",
	    name, pid, sig, HK_USER_ADDR(get_saved_state_pc(ss)), HK_USER_ADDR(get_saved_state_lr(ss)),
	    get_saved_state_sp(ss), get_saved_state_far(ss), (unsigned long long)get_saved_state_esr(ss),
	    (unsigned long long)task->task_shared_region_slide);
	loader_log_line(line);
	snprintf(line, sizeof(line), "hakios:   x0 %llx x1 %llx x2 %llx x3 %llx x8 %llx x16 %llx\n",
	    get_saved_state_reg(ss, 0), get_saved_state_reg(ss, 1), get_saved_state_reg(ss, 2),
	    get_saved_state_reg(ss, 3), get_saved_state_reg(ss, 8), get_saved_state_reg(ss, 16));
	loader_log_line(line);
	fp = get_saved_state_fp(ss);
	for (int i = 0; i < 24 && fp != 0 && (fp & 7) == 0; i++) {
		if (copyin((user_addr_t)fp, frame, sizeof(frame)) != 0) {
			break;
		}
		snprintf(line, sizeof(line), "hakios:   frame %d: %llx\n", i, HK_USER_ADDR(frame[1]));
		loader_log_line(line);
		if (frame[0] <= fp) {
			break;
		}
		fp = frame[0];
	}

	if (task->all_image_info_addr != 0) {
		uint32_t head[2];
		uint64_t array = 0;

		if (copyin((user_addr_t)task->all_image_info_addr, head, sizeof(head)) == 0 &&
		    copyin((user_addr_t)task->all_image_info_addr + 8, &array, sizeof(array)) == 0) {
			for (uint32_t i = 0; i < head[1] && i < 1024; i++) {
				uint64_t info[3];
				char path[96] = "";

				if (copyin((user_addr_t)(array + 24 * i), info, sizeof(info)) != 0) {
					break;
				}
				if (info[0] >= 0x180000000ull && info[0] < 0x300000000ull) {
					continue;
				}
				size_t got = 0;

				(void)copyinstr((user_addr_t)info[1], path, sizeof(path) - 1, &got);
				path[sizeof(path) - 1] = '\0';
				if (strnstr(path, "/hakios/", sizeof(path)) == NULL) {
					continue;
				}
				snprintf(line, sizeof(line), "hakios:   frame image %llx %s\n", info[0], path);
				loader_log_line(line);
			}
		}
	}
}

/*
 * hakios: where the threads of a few processes are when the run ends: each thread's user pc and lr
 * and the return addresses of its frame chain (read from its own memory), with the shared cache's
 * slide, for naming offline. Boot-arg stacks="name name ..." (p_comm, at most 16 characters each);
 * by default the window server and the system shell.
 */
#include <kern/processor.h>
#include <kern/kalloc.h>
#include <kern/turnstile.h>
#include <ipc/ipc_port.h>
#include <ipc/ipc_space.h>
#include <vm/vm_map_xnu.h>

extern const char *proc_name_address(void *p);
extern void *get_bsdtask_info(task_t);
extern const char *hakios_thread_wmesg(thread_t thread);
extern bool hakios_thread_wait_details(thread_t thread, block_hint_t hint,
    void *parameter, uint64_t args[3], uint64_t *owner);

static bool
hk_snapshot_name_matches(const char *wanted, const char *name)
{
	size_t len = strlen(name);
	const char *match = wanted;

	if (len == 0) {
		return false;
	}
	while ((match = strnstr(match, name, strlen(match))) != NULL) {
		if ((match == wanted || match[-1] == ' ') &&
		    (match[len] == ' ' || match[len] == '\0')) {
			return true;
		}
		match += len;
	}
	return false;
}

enum { HK_KERNEL_FRAMES = 24, HK_USER_FRAMES = 40, HK_CPU_TASKS = 10, HK_WAIT_HOPS = 8 };

struct hk_wait_target {
	uint64_t tid;
	int pid;
};

/* Port locked. Its receive right holds the space in place. */
static int
hk_ipc_receiver_pid(ipc_port_t port)
{
	if (ip_active(port) && ip_in_a_space(port)) {
		ipc_space_t space = port->ip_receiver;
		return space != ipc_space_kernel ? task_pid(space->is_task) : 0;
	}
	return 0;
}

/* The caller pins ts. Try-lock each link so diagnostics cannot invert a blocking lock order. */
static uint64_t
hk_turnstile_owner(struct turnstile *ts, unsigned hops)
{
	uint64_t tid = 0;

	if (ts == NULL || hops == 0 || !waitq_lock_try(&ts->ts_waitq)) {
		return 0;
	}
	if (ts->ts_inheritor_flags & TURNSTILE_INHERITOR_THREAD) {
		tid = thread_tid(ts->ts_inheritor);
	} else if (ts->ts_inheritor_flags & TURNSTILE_INHERITOR_TURNSTILE) {
		tid = hk_turnstile_owner(ts->ts_inheritor, hops - 1);
	}
	waitq_unlock(&ts->ts_waitq);
	return tid;
}

/* Scheduler lock held. A sleeping thread's waitq stays alive until it is dequeued. */
static struct hk_wait_target
hk_live_wait_target(thread_t thread)
{
	struct hk_wait_target target = { 0 };
	waitq_t wq = thread->waitq;

	if ((thread->state & (TH_WAIT | TH_RUN | TH_WAKING)) != TH_WAIT || waitq_is_null(wq)) {
		return target;
	}
	if (waitq_type(wq) == WQT_TURNSTILE) {
		struct turnstile *ts = waitq_to_turnstile(wq.wq_q);
		target.tid = hk_turnstile_owner(ts, HK_WAIT_HOPS);
		if (thread->block_hint == kThreadWaitPortSend) {
			ipc_port_t port = (ipc_port_t)ts->ts_proprietor;
			if (port != IPC_PORT_NULL && ip_mq_lock_try(port)) {
				target.pid = hk_ipc_receiver_pid(port);
				ip_mq_unlock(port);
			}
		}
	} else if (waitq_type(wq) == WQT_PORT && thread->block_hint == kThreadWaitPortReceive) {
		ipc_port_t reply = ip_from_waitq(wq.wq_q);
		if (ip_mq_lock_try(reply)) {
			if (ip_active(reply) && ip_is_special_reply_port(reply)) {
				target.tid = hk_turnstile_owner(reply->ip_waitq.waitq_ts, HK_WAIT_HOPS);
				target.pid = ipc_special_reply_get_pid_locked(reply);
				if (target.pid == 0 && reply->ip_sync_link_state == PORT_SYNC_LINK_PORT) {
					ipc_port_t dest = reply->ip_sync_inheritor_port;
					if (dest != IPC_PORT_NULL && ip_mq_lock_try(dest)) {
						target.pid = hk_ipc_receiver_pid(dest);
						ip_mq_unlock(dest);
					}
				}
			}
			ip_mq_unlock(reply);
		}
	}
	return target;
}

/* The global list lock pins these objects for the duration of selection. */
static unsigned
hk_watchdog_dependencies(task_t *owners)
{
	thread_t thread, source = THREAD_NULL;
	unsigned count = 0;
	uint64_t seen[HK_WAIT_HOPS];

	queue_iterate(&threads, thread, thread_t, threads) {
		task_t task = get_threadtask(thread);
		if (get_bsdtask_info(task) != NULL && strcmp(task_best_name(task), "SpringBoard") == 0 &&
		    (source == THREAD_NULL || thread_tid(thread) < thread_tid(source))) {
			source = thread;
		}
	}
	for (unsigned hop = 0; source != THREAD_NULL && hop < HK_WAIT_HOPS; hop++) {
		seen[hop] = thread_tid(source);
		spl_t s = splsched();
		thread_lock(source);
		struct hk_wait_target target = hk_live_wait_target(source);
		if (target.tid == 0 && (source->state & (TH_WAIT | TH_RUN | TH_WAKING)) == TH_WAIT &&
		    source->continuation != NULL) {
			uint64_t args[3];
			hakios_thread_wait_details(source, source->block_hint, source->parameter, args, &target.tid);
		}
		thread_unlock(source);
		splx(s);

		if (target.pid > 0) {
			task_t task;
			queue_iterate(&tasks, task, task_t, tasks) {
				if (task_pid(task) == target.pid) {
					owners[count++] = task;
					break;
				}
			}
		}
		for (unsigned i = 0; i <= hop; i++) {
			if (seen[i] == target.tid) {
				return count;
			}
		}
		source = THREAD_NULL;
		if (target.tid != 0) {
			queue_iterate(&threads, thread, thread_t, threads) {
				if (thread_tid(thread) == target.tid) {
					source = thread;
					owners[count++] = get_threadtask(thread);
					break;
				}
			}
		}
	}
	return count;
}

struct hk_cpu_task {
	task_t task;
	uint64_t cpu_time;
	int pid;
	char name[32];
};

static unsigned
hk_watchdog_cpu_tasks(struct hk_cpu_task *top)
{
	unsigned count = 0;
	task_t task;

	queue_iterate(&tasks, task, task_t, tasks) {
		int pid = task_pid(task);
		if (pid <= 0 || get_bsdtask_info(task) == NULL) {
			continue;
		}
		uint64_t cpu_time = get_task_cpu_time(task);
		unsigned i = count;
		while (i > 0 && (cpu_time > top[i - 1].cpu_time ||
		    (cpu_time == top[i - 1].cpu_time && pid < top[i - 1].pid))) {
			i--;
		}
		if (i == HK_CPU_TASKS) {
			continue;
		}
		if (count < HK_CPU_TASKS) {
			count++;
		}
		for (unsigned j = count - 1; j > i; j--) {
			top[j] = top[j - 1];
		}
		top[i] = (struct hk_cpu_task){ .task = task, .cpu_time = cpu_time, .pid = pid };
		strlcpy(top[i].name, task_best_name(task), sizeof(top[i].name));
	}
	return count;
}

struct hk_kernel_thread {
	char name[32];
	char wmesg[48];
	int pid;
	int state;
	uint64_t id;
	uint64_t wait_event;
	uintptr_t user_pc;
	uintptr_t user_lr;
	uintptr_t user_fp;
	uintptr_t user_sp;
	task_t task;
	uint32_t slide;
	block_hint_t block_hint;
	uint64_t wait_arg[3];
	uint64_t wait_owner;
	struct hk_wait_target live_owner;
	uintptr_t continuation;
	unsigned frames;
	uintptr_t stack[HK_KERNEL_FRAMES];
};

/* The scheduler lock keeps a non-runnable thread and its saved stack in place. */
static void
hk_snapshot_kernel_thread(thread_t thread, struct hk_kernel_thread *entry)
{
	entry->id = thread->thread_id;
	entry->state = thread->state;
	if (thread->state & (TH_RUN | TH_WAKING)) {
		return;
	}

	struct arm_saved_state *ss = find_user_regs(thread);
	if (ss != NULL && is_saved_state64(ss)) {
		entry->user_pc = HK_USER_ADDR(get_saved_state_pc(ss));
		entry->user_lr = HK_USER_ADDR(get_saved_state_lr(ss));
		entry->user_fp = get_saved_state_fp(ss);
		entry->user_sp = get_saved_state_sp(ss);
	}
	entry->wait_event = thread->wait_event;
	entry->live_owner = hk_live_wait_target(thread);
	entry->continuation = (uintptr_t)ptrauth_strip(thread->continuation, ptrauth_key_function_pointer);
	if ((thread->state & TH_WAIT) && entry->continuation != 0 &&
	    hakios_thread_wait_details(thread, thread->block_hint, thread->parameter,
	    entry->wait_arg, &entry->wait_owner)) {
		entry->block_hint = thread->block_hint;
	}
	uintptr_t base = thread->kernel_stack;
	if (base == 0) {
		return;
	}

	const arm_kernel_saved_state_t *saved = &thread_get_kernel_state(thread)->machine.ss;
	uintptr_t fp = saved->fp;
	entry->stack[entry->frames++] = (uintptr_t)ptrauth_strip((void *)saved->lr, ptrauth_key_return_address);
	while (entry->frames < HK_KERNEL_FRAMES && (fp & 7) == 0 && fp >= base &&
	    fp - base <= kernel_stack_size - 2 * sizeof(uintptr_t)) {
		const uintptr_t *frame = (const uintptr_t *)fp;
		entry->stack[entry->frames++] = (uintptr_t)ptrauth_strip((void *)frame[1], ptrauth_key_return_address);
		if (frame[0] <= fp) {
			break;
		}
		fp = frame[0];
	}
}

static void
hk_watchdog_user_frames(vm_map_t map, const struct hk_kernel_thread *entry)
{
	char line[160];
	uintptr_t fp = entry->user_fp;

	for (unsigned i = 0; i < HK_USER_FRAMES && fp != 0 && (fp & 15) == 0 &&
	    fp >= entry->user_sp; i++) {
		uintptr_t frame[2];
		if (vm_map_read_user(map, fp, frame, sizeof(frame)) != KERN_SUCCESS) {
			snprintf(line, sizeof(line), "hakios: watchdog [%d] tid %llu unreadable user fp %#lx\n",
			    entry->pid, entry->id, fp);
			loader_log_line(line);
			break;
		}
		snprintf(line, sizeof(line), "hakios: watchdog [%d] tid %llu user frame %u %#llx\n",
		    entry->pid, entry->id, i, HK_USER_ADDR(frame[1]));
		loader_log_line(line);
		if (frame[0] <= fp) {
			break;
		}
		fp = frame[0];
	}
}

static void
hk_watchdog_user_images(vm_map_t map, const struct hk_kernel_thread *entry)
{
	struct {
		uint32_t version;
		uint32_t count;
		uint64_t array;
	} head;
	uint64_t addr = entry->task->all_image_info_addr;
	char line[224];

	if (addr == 0 || vm_map_read_user(map, addr, &head, sizeof(head)) != KERN_SUCCESS ||
	    head.array == 0) {
		return;
	}
	for (unsigned i = 0; i < head.count && i < 1024; i++) {
		uint64_t info[3];
		char path[128];

		if (vm_map_read_user(map, head.array + i * sizeof(info), info, sizeof(info)) != KERN_SUCCESS) {
			break;
		}
		if (info[0] >= 0x180000000ull && info[0] < 0x300000000ull) {
			continue;
		}
		if (vm_map_read_user(map, info[1], path, sizeof(path) - 1) != KERN_SUCCESS) {
			continue;
		}
		path[sizeof(path) - 1] = '\0';
		snprintf(line, sizeof(line), "hakios: watchdog [%d] image %#llx %s\n",
		    entry->pid, info[0], path);
		loader_log_line(line);
	}
}

static void
hk_snapshot_kernel(void)
{
	static const char wanted[] = "SpringBoard backboardd PosterBoard CollectionsPoster CollectionsPoste "
	    "launchd launchd.darwin cfprefsd chronod";
	char line[200];
	struct hk_kernel_thread *entries;
	struct hk_cpu_task top[HK_CPU_TASKS];
	task_t owners[HK_WAIT_HOPS * 2];
	unsigned capacity, used = 0;
	thread_t thread;

	for (;;) {
		lck_mtx_lock(&tasks_threads_lock);
		capacity = (unsigned)threads_count + 32;
		lck_mtx_unlock(&tasks_threads_lock);
		entries = kalloc_data(capacity * sizeof(*entries), Z_WAITOK | Z_ZERO);
		if (entries == NULL) {
			loader_log_line("hakios: display watchdog: no memory for thread snapshot\n");
			return;
		}
		lck_mtx_lock(&tasks_threads_lock);
		if ((unsigned)threads_count <= capacity) {
			break;
		}
		lck_mtx_unlock(&tasks_threads_lock);
		kfree_data(entries, capacity * sizeof(*entries));
	}

	unsigned ntop = hk_watchdog_cpu_tasks(top);
	unsigned nowners = hk_watchdog_dependencies(owners);
	queue_iterate(&threads, thread, thread_t, threads) {
		task_t task = get_threadtask(thread);
		bool has_proc = get_bsdtask_info(task) != NULL;
		const char *name = has_proc ? task_best_name(task) : "kernel";
		bool wanted_proc = hk_snapshot_name_matches(wanted, name);
		for (unsigned i = 0; !wanted_proc && i < ntop; i++) {
			wanted_proc = task == top[i].task;
		}
		for (unsigned i = 0; !wanted_proc && i < nowners; i++) {
			wanted_proc = task == owners[i];
		}
		struct hk_kernel_thread *entry = &entries[used];
		spl_t s = splsched();

		thread_lock(thread);
		const char *wmesg = NULL;
		if ((thread->state & (TH_WAIT | TH_RUN | TH_WAKING)) == TH_WAIT) {
			wmesg = hakios_thread_wmesg(thread);
		}
		bool capture = wanted_proc || (wmesg != NULL &&
		    (strncmp(wmesg, "hfs ", 4) == 0 || strncmp(wmesg, "hfs_", 4) == 0));
		if (capture) {
			if (wmesg != NULL) {
				strlcpy(entry->wmesg, wmesg, sizeof(entry->wmesg));
			}
			hk_snapshot_kernel_thread(thread, entry);
			used++;
		}
		thread_unlock(thread);
		splx(s);
		if (capture) {
			strlcpy(entry->name, name, sizeof(entry->name));
			entry->pid = has_proc ? task_pid(task) : 0;
			if (wanted_proc && entry->user_pc != 0) {
				task_reference(task);
				entry->task = task;
				entry->slide = task->task_shared_region_slide;
			}
		}
	}
	lck_mtx_unlock(&tasks_threads_lock);

	for (unsigned i = 0; i < ntop; i++) {
		uint64_t cpu_ns;
		absolutetime_to_nanoseconds(top[i].cpu_time, &cpu_ns);
		snprintf(line, sizeof(line), "hakios: watchdog CPU rank %u %s[%d] accumulated %llu ns\n",
		    i + 1, top[i].name, top[i].pid, cpu_ns);
		loader_log_line(line);
	}
	for (unsigned i = 0; i < used; i++) {
		const struct hk_kernel_thread *entry = &entries[i];
		snprintf(line, sizeof(line), "hakios: watchdog %s[%d] tid %llu state %#x wmesg %s event %#llx user pc %#lx lr %#lx\n",
		    entry->name, entry->pid, entry->id, entry->state, entry->wmesg[0] ? entry->wmesg : "-",
		    entry->wait_event, entry->user_pc, entry->user_lr);
		loader_log_line(line);
		if (entry->state & (TH_RUN | TH_WAKING)) {
			loader_log_line("hakios:   runnable, no stable saved kernel stack\n");
		} else if (entry->continuation) {
			snprintf(line, sizeof(line), "hakios:   kernel continuation %#lx\n",
			    VM_KERNEL_UNSLIDE(entry->continuation));
			loader_log_line(line);
		}
		if (entry->block_hint == kThreadWaitWorkloopSyncWait) {
			snprintf(line, sizeof(line), "hakios:   workloop id %#llx fflags %#llx entry owner tid %llu\n",
			    entry->wait_arg[0], entry->wait_arg[1], entry->wait_owner);
			loader_log_line(line);
		} else if (entry->block_hint == kThreadWaitUserLock) {
			snprintf(line, sizeof(line), "hakios:   ulock op %#llx addr %#llx expected %#llx entry owner tid %llu\n",
			    entry->wait_arg[0], entry->wait_arg[1], entry->wait_arg[2], entry->wait_owner);
			loader_log_line(line);
		}
		if (entry->live_owner.tid != 0 || entry->live_owner.pid > 0) {
			snprintf(line, sizeof(line), "hakios:   live wait owner tid %llu ipc pid %d\n",
			    entry->live_owner.tid, entry->live_owner.pid);
			loader_log_line(line);
		}
		for (unsigned f = 0; f < entry->frames; f++) {
			snprintf(line, sizeof(line), "hakios:   kernel frame %u %#lx\n",
			    f, VM_KERNEL_UNSLIDE(entry->stack[f]));
			loader_log_line(line);
		}
	}

	loader_log_line("hakios: display watchdog: kernel snapshot complete; reading user stacks\n");
	for (unsigned i = 0; i < used; i++) {
		const struct hk_kernel_thread *entry = &entries[i];
		if (entry->task == TASK_NULL) {
			continue;
		}
		vm_map_t map = get_task_map_reference(entry->task);
		if (map != VM_MAP_NULL) {
			hk_watchdog_user_frames(map, entry);
			vm_map_deallocate(map);
		}
	}
	for (unsigned i = 0; i < used; i++) {
		const struct hk_kernel_thread *entry = &entries[i];
		if (entry->task == TASK_NULL) {
			continue;
		}
		bool first = true;
		for (unsigned j = 0; j < i; j++) {
			if (entries[j].task == entry->task) {
				first = false;
				break;
			}
		}
		if (!first) {
			continue;
		}
		snprintf(line, sizeof(line), "hakios: watchdog %s[%d] slide %#x\n",
		    entry->name, entry->pid, entry->slide);
		loader_log_line(line);
		vm_map_t map = get_task_map_reference(entry->task);
		if (map != VM_MAP_NULL) {
			hk_watchdog_user_images(map, entry);
			vm_map_deallocate(map);
		}
	}
	for (unsigned i = 0; i < used; i++) {
		if (entries[i].task != TASK_NULL) {
			task_deallocate(entries[i].task);
		}
	}
	snprintf(line, sizeof(line), "hakios: display watchdog: end snapshot (%u threads)\n", used);
	loader_log_line(line);
	kfree_data(entries, capacity * sizeof(*entries));
}

static void
hk_stack_snapshot(bool kernel)
{
	enum { HK_TASKS = 4, HK_THREADS = 96 };
	char wanted[128] = "backboardd SpringBoard";
	char line[200];
	task_t task, found[HK_TASKS];
	unsigned nfound = 0;

	if (kernel) {
		hk_snapshot_kernel();
		return;
	}

	PE_parse_boot_arg_str("stacks", wanted, sizeof(wanted));
	lck_mtx_lock(&tasks_threads_lock);
	queue_iterate(&tasks, task, task_t, tasks) {
		void *p = get_bsdtask_info(task);
		const char *name = p ? proc_name_address(p) : NULL;
		if (name != NULL && nfound < HK_TASKS && hk_snapshot_name_matches(wanted, name)) {
			task_reference(task);
			found[nfound++] = task;
		}
	}
	lck_mtx_unlock(&tasks_threads_lock);

	for (unsigned t = 0; t < nfound; t++) {
		static struct { uint64_t id, pc, lr, fp; } regs[HK_THREADS];
		unsigned nregs = 0;
		thread_t thread;
		void *p;

		task = found[t];
		p = get_bsdtask_info(task);
		snprintf(line, sizeof(line), "hakios: stacks of %s (slide %x)\n", p ? proc_name_address(p) : "?",
		    task->task_shared_region_slide);
		loader_log_line(line);
		task_lock(task);
		queue_iterate(&task->threads, thread, thread_t, task_threads) {
			struct arm_saved_state *ss = find_user_regs(thread);

			if (ss == NULL || !is_saved_state64(ss) || nregs == HK_THREADS) {
				continue;
			}
			regs[nregs].id = thread->thread_id;
			regs[nregs].pc = get_saved_state_pc(ss);
			regs[nregs].lr = get_saved_state_lr(ss);
			regs[nregs].fp = get_saved_state_fp(ss);
			nregs++;
		}
		task_unlock(task);

		if (task->all_image_info_addr != 0) {
			uint32_t head[2];
			uint64_t array = 0;

			if (vm_map_read_user(task->map, task->all_image_info_addr, head, sizeof(head)) == KERN_SUCCESS &&
			    vm_map_read_user(task->map, task->all_image_info_addr + 8, &array, sizeof(array)) == KERN_SUCCESS) {
				for (uint32_t i = 0; i < head[1] && i < 1024; i++) {
					uint64_t info[3];
					char path[96] = "";

					if (vm_map_read_user(task->map, array + 24 * i, info, sizeof(info)) != KERN_SUCCESS) {
						break;
					}
					if (info[0] >= 0x180000000ull && info[0] < 0x300000000ull) {
						continue;
					}
					(void)vm_map_read_user(task->map, info[1], path, sizeof(path) - 1);
					path[sizeof(path) - 1] = '\0';
					snprintf(line, sizeof(line), "hakios:   image %llx %s\n", info[0], path);
					loader_log_line(line);
				}
			}
		}
		for (unsigned r = 0; r < nregs; r++) {
			uint64_t fp = regs[r].fp, frame[2];
			char chain[120];
			size_t used = 0;

			chain[0] = '\0';
			for (int i = 0; i < 10 && fp != 0 && (fp & 7) == 0 && used < sizeof(chain) - 12; i++) {
				if (vm_map_read_user(task->map, (vm_map_address_t)fp, frame, sizeof(frame)) != KERN_SUCCESS) {
					break;
				}
				used += (size_t)snprintf(chain + used, sizeof(chain) - used, " %llx", HK_USER_ADDR(frame[1]));
				if (frame[0] <= fp) {
					break;
				}
				fp = frame[0];
			}
			snprintf(line, sizeof(line), "hakios:   thread %llx pc %llx lr %llx:%s\n", regs[r].id,
			    HK_USER_ADDR(regs[r].pc), HK_USER_ADDR(regs[r].lr), chain);
			loader_log_line(line);
		}
		task_deallocate(task);
	}
}
