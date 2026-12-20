static struct {
	uint64_t ttbr0, tcr, mair, cpacr, sctlr, stack, ttbr1, vbar;
} usb_worker_context __attribute__((aligned(64)));
uint64_t usb_worker_fault[4] __attribute__((aligned(64)));
static uint8_t usb_worker_stack[65536] __attribute__((aligned(64)));
static uint64_t usb_worker_mpidr = UINT64_MAX;
static unsigned usb_worker_ready, usb_worker_stop;
static uint64_t usb_worker_progress;
static int usbhost_handoff_poll(void);
static void usbhost_handoff_reclaim(void);
#include "usb_worker_poll.c"

void usb_worker_entry(void);
void usb_worker_main(void);
extern char usb_worker_vectors[];

__asm__ (
	".text\n"
	".balign 64\n"
	".globl usb_worker_entry\n"
	"usb_worker_entry:\n"
	"  msr daifset, #0xf\n"
	"  ldp x9, x10, [x0]\n"
	"  msr ttbr0_el1, x9\n"
	"  msr tcr_el1, x10\n"
	"  ldp x9, x10, [x0, #16]\n"
	"  msr mair_el1, x9\n"
	"  msr cpacr_el1, x10\n"
	"  ldp x9, x10, [x0, #32]\n"
	"  msr spsel, #1\n"
	"  mov sp, x10\n"
	"  ldp x10, x11, [x0, #48]\n"
	"  msr ttbr1_el1, x10\n"
	"  msr tpidr_el1, xzr\n"
	"  msr tpidr_el0, xzr\n"
	"  msr tpidrro_el0, xzr\n"
	"  mov x18, xzr\n"
	"  msr vbar_el1, x11\n"
	"  dsb sy\n"
	"  isb\n"
	"  tlbi vmalle1\n"
	"  dsb sy\n"
	"  isb\n"
	"  msr sctlr_el1, x9\n"
	"  isb\n"
	"  bl usb_worker_main\n"
	"1: wfe\n"
	"  b 1b\n"
	".balign 2048\n"
	".globl usb_worker_vectors\n"
	"usb_worker_vectors:\n"
	".rept 16\n"
	"  b usb_worker_exception\n"
	"  .balign 128\n"
	".endr\n"
	"usb_worker_exception:\n"
	"  adrp x9, usb_worker_fault\n"
	"  add x9, x9, :lo12:usb_worker_fault\n"
	"  mrs x10, esr_el1\n"
	"  mrs x11, elr_el1\n"
	"  mrs x12, far_el1\n"
	"  stp x10, x11, [x9]\n"
	"  str x12, [x9, #16]\n"
	"  mov x10, #1\n"
	"  add x9, x9, #24\n"
	"  dsb sy\n"
	"  str x10, [x9]\n"
	"  dsb sy\n"
	"2: wfe\n"
	"  b 2b\n"
);


void
usb_worker_main(void)
{
	__atomic_store_n(&usb_worker_ready, 1, __ATOMIC_RELEASE);
	while (!__atomic_load_n(&usb_worker_stop, __ATOMIC_ACQUIRE)) {
		usb_worker_poll();
		__atomic_add_fetch(&usb_worker_progress, 1, __ATOMIC_RELAXED);
	}
	usbnet_cancel();
	register uint64_t x0 __asm__("x0") = PSCI_CPU_OFF;
	if (PLAT->psci_hvc) __asm__ volatile ("hvc #0" : "+r" (x0) : : "memory");
	else __asm__ volatile ("smc #0" : "+r" (x0) : : "memory");
}

static int
usb_worker_start(void)
{
	if (usb_worker_mpidr == UINT64_MAX) return 1;
	usb_worker_ready = usb_worker_stop = 0;
	usb_worker_progress = 0;
	memset(usb_worker_fault, 0, sizeof(usb_worker_fault));
	clean_dcache((uintptr_t)usb_worker_fault, (uintptr_t)usb_worker_fault + sizeof(usb_worker_fault));
	usb_worker_context.ttbr0 = READ_SYSREG(TTBR0_EL1);
	usb_worker_context.tcr = READ_SYSREG(TCR_EL1);
	usb_worker_context.mair = READ_SYSREG(MAIR_EL1);
	usb_worker_context.cpacr = READ_SYSREG(CPACR_EL1);
	usb_worker_context.sctlr = READ_SYSREG(SCTLR_EL1);
	usb_worker_context.stack = (uint64_t)(uintptr_t)(usb_worker_stack + sizeof(usb_worker_stack));
	usb_worker_context.ttbr1 = READ_SYSREG(TTBR1_EL1);
	usb_worker_context.vbar = (uint64_t)(uintptr_t)usb_worker_vectors;
	clean_dcache((uintptr_t)&usb_worker_context, (uintptr_t)&usb_worker_context + sizeof(usb_worker_context));
	clean_dcache((uintptr_t)usb_worker_entry, (uintptr_t)usb_worker_vectors + 2176);
	int64_t status = psci_call(PSCI_CPU_ON, usb_worker_mpidr, (uintptr_t)usb_worker_entry,
	    (uintptr_t)&usb_worker_context);
	if (status != 0) {
		print("usb: isolated gadget core start failed %x\n", (uint64_t)status);
		usb_worker_mpidr = UINT64_MAX;
		return 0;
	}
	uint64_t began = READ_SYSREG(CNTVCT_EL0);
	while (!__atomic_load_n(&usb_worker_ready, __ATOMIC_ACQUIRE)) {
		if (seconds_since(began) >= 2) {
			__atomic_store_n(&usb_worker_stop, 1, __ATOMIC_RELEASE);
			return 0;
		}
	}
	print("usb: isolated gadget core %x online\n", usb_worker_mpidr);
	return 1;
}

static void
usb_worker_join(void)
{
	if (usb_worker_mpidr == UINT64_MAX) return;
	__atomic_store_n(&usb_worker_stop, 1, __ATOMIC_RELEASE);
	uint64_t began = READ_SYSREG(CNTVCT_EL0);
	int noted = 0;
	while (psci_call(PSCI_AFFINITY_INFO, usb_worker_mpidr, 0, 0) != 1) {
		if (seconds_since(began) < 5) {
			wdt_pet();
		} else if (!noted) {
			noted = 1;
			print("usb: waiting for isolated gadget core to stop\n");
		}
	}
}
