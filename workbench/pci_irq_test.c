/* IRQ masking, threaded delivery, reuse, and concurrent disable of the real
 * Linux IRQ adapter. The native dispatcher below models mask-and-drain. */
#include <linux/interrupt.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <assert.h>
#include <sched.h>

static pthread_mutex_t os = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t native = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t idle = PTHREAD_COND_INITIALIZER;
static void (*callback)(void *);
static void *context;
static bool enabled, running;
static unsigned attaches, primary_calls, thread_calls;
static atomic_bool pause_primary, entered, released, masked, disabled;
static _Thread_local bool in_irq;

void lx_os_lock(void) { assert(!pthread_mutex_lock(&os)); }
void lx_os_unlock(void) { assert(!pthread_mutex_unlock(&os)); }
int lx_os_irq_attach(unsigned irq, void (*fn)(void *), void *arg)
{
	if (irq == 31) return ENXIO;
	assert(irq == 0);
	callback = fn; context = arg; attaches++;
	return 0;
}
void lx_os_irq_enable(unsigned irq)
{
	assert(irq == 0);
	pthread_mutex_lock(&native); enabled = true; pthread_mutex_unlock(&native);
}
void lx_os_irq_disable(unsigned irq)
{
	assert(irq == 0);
	pthread_mutex_lock(&native);
	enabled = false;
	atomic_store(&masked, true);
	while (running && !in_irq) pthread_cond_wait(&idle, &native);
	pthread_mutex_unlock(&native);
}
void lx_os_irq_detach_all(void) { lx_os_irq_disable(0); callback = NULL; }

static irqreturn_t primary(int irq, void *arg)
{
	assert(irq == 0 && arg == &primary_calls);
	primary_calls++;
	if (atomic_load(&pause_primary)) {
		atomic_store(&entered, true);
		while (!atomic_load(&released)) sched_yield();
	}
	return IRQ_WAKE_THREAD;
}
static irqreturn_t secondary(int irq, void *arg)
{
	assert(irq == 0 && arg == &primary_calls);
	thread_calls++;
	return IRQ_HANDLED;
}
static void *fire(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&native);
	assert(enabled);
	enabled = false; running = true;
	pthread_mutex_unlock(&native);
	in_irq = true;
	callback(context);
	in_irq = false;
	pthread_mutex_lock(&native);
	running = false; pthread_cond_broadcast(&idle);
	pthread_mutex_unlock(&native);
	return NULL;
}
static void *disable(void *arg)
{
	(void)arg;
	lkpi_disable_irq(0);
	atomic_store(&disabled, true);
	return NULL;
}

int main(void)
{
	assert(lkpi_request_irq(NULL, 32, primary, secondary, 0, "bad", NULL) == -EINVAL);
	assert(lkpi_request_irq(NULL, 31, primary, secondary, 0, "bad", NULL) == -ENXIO);
	assert(lkpi_request_irq(NULL, 0, primary, secondary, IRQF_SHARED, "test", &primary_calls) == 0);
	assert(lkpi_request_irq(NULL, 0, primary, secondary, IRQF_SHARED, "duplicate", &primary_calls) == -EBUSY);
	assert(enabled);
	fire(NULL);
	assert(primary_calls == 1 && thread_calls == 1 && enabled);
	lkpi_disable_irq(0); lkpi_disable_irq(0);
	assert(!enabled);
	assert(lkpi_enable_irq(0) == 0 && !enabled);
	assert(lkpi_enable_irq(0) == 0 && enabled);

	pthread_t firer, disabler;
	atomic_store(&pause_primary, true); atomic_store(&masked, false);
	assert(!pthread_create(&firer, NULL, fire, NULL));
	while (!atomic_load(&entered)) sched_yield();
	assert(!pthread_create(&disabler, NULL, disable, NULL));
	while (!atomic_load(&masked)) sched_yield();
	assert(!atomic_load(&disabled)); /* disable must drain the running callback */
	atomic_store(&released, true);
	assert(!pthread_join(firer, NULL)); assert(!pthread_join(disabler, NULL));
	assert(!enabled && primary_calls == 2 && thread_calls == 2);
	lkpi_free_irq(0, &primary_calls);
	assert(!enabled);
	assert(lkpi_request_irq(NULL, 0, primary, secondary, 0, "reuse", &primary_calls) == 0);
	assert(attaches == 1 && enabled);
	lx_pci_irq_reset();
	assert(!enabled && callback == NULL);
	puts("PCI IRQ: PASS (threaded delivery, nesting, reuse, concurrent mask/drain)");
}
