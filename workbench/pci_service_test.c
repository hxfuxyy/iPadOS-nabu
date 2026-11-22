/* Execute the actual threaded adapter with native mutex/sleep boundaries. */
#include <linux/netdevice.h>
#include <lx_os.h>
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sched.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t event = PTHREAD_COND_INITIALIZER;
void lx_os_lock(void) { assert(!pthread_mutex_lock(&lock)); }
void lx_os_unlock(void) { assert(!pthread_mutex_unlock(&lock)); }
int lx_os_sleep(const void *key, unsigned long long ns)
{
 (void)key;
 if (!ns) return pthread_cond_wait(&event, &lock);
 struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
 ts.tv_nsec += ns % 1000000000; ts.tv_sec += ns / 1000000000 + ts.tv_nsec / 1000000000;
 ts.tv_nsec %= 1000000000;
 return pthread_cond_timedwait(&event, &lock, &ts);
}
void lx_os_wakeup(const void *key) { (void)key; pthread_cond_broadcast(&event); }
void *lx_os_thread_self(void) { return (void *)(uintptr_t)pthread_self(); }
void lx_os_panic(const char *text) { fprintf(stderr, "%s\n", text); abort(); }
static void (*entry)(void *); static void *argument;
static void *start(void *unused) { (void)unused; entry(argument); return NULL; }
int lx_os_thread(const char *name, void (*fn)(void *), void *arg)
{
 (void)name; entry = fn; argument = arg;
 pthread_t t; int error = pthread_create(&t, NULL, start, NULL);
 if (!error) pthread_detach(t);
 return error;
}
static atomic_uint calls, polls;
static atomic_bool hold, entered, release_poll, disabled;
static struct tasklet_struct tasklet;
static void legacy(unsigned long data)
{
 assert(data == 42);
 unsigned n = atomic_fetch_add(&calls, 1);
 if (!n) tasklet_schedule(&tasklet); /* rescheduling while executing */
}
static void modern(struct tasklet_struct *t) { assert(t == &tasklet); atomic_fetch_add(&calls, 1); }
static int poll(struct napi_struct *n, int budget)
{
 unsigned p = atomic_fetch_add(&polls, 1);
 if (atomic_load(&hold)) {
  atomic_store(&entered, true);
  while (!atomic_load(&release_poll)) sched_yield();
 }
 if (p < 2) return budget;
 assert(linuxkpi_napi_complete_done(n, 3) == !atomic_load(&hold));
 return 3;
}
static void *disable(void *arg)
{
 linuxkpi_napi_disable(arg); atomic_store(&disabled, true); return NULL;
}
static void wait_for(atomic_uint *counter, unsigned expected)
{
 struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); time_t limit = ts.tv_sec + 5;
 while (atomic_load(counter) < expected) {
  sched_yield(); clock_gettime(CLOCK_MONOTONIC, &ts); assert(ts.tv_sec < limit);
 }
}
int main(void)
{
 tasklet_init(&tasklet, legacy, 42);
 tasklet_disable(&tasklet); tasklet_disable(&tasklet);
 for (unsigned i = 0; i < 100; i++) tasklet_schedule(&tasklet);
 assert(!atomic_load(&calls));
 tasklet_enable(&tasklet); assert(!atomic_load(&calls));
 tasklet_enable(&tasklet); wait_for(&calls, 2);
 tasklet_kill(&tasklet);
 tasklet_setup(&tasklet, modern); tasklet_schedule(&tasklet);
 wait_for(&calls, 3); tasklet_kill(&tasklet);
 struct net_device *dev = linuxkpi_alloc_netdev(32, "dummy", 0, NULL); assert(dev);
 struct napi_struct n;
 linuxkpi_netif_napi_add(dev, &n, poll);
 assert(!linuxkpi_napi_schedule(&n));
 linuxkpi_napi_enable(&n); assert(linuxkpi_napi_schedule(&n));
 wait_for(&polls, 3); linuxkpi_napi_synchronize(&n);
 assert(atomic_load(&polls) == 3);
 /* Disable must wait for an in-flight poll and prevent another schedule. */
 atomic_store(&hold, true); assert(linuxkpi_napi_schedule(&n));
 while (!atomic_load(&entered)) sched_yield();
 pthread_t t; assert(!pthread_create(&t, NULL, disable, &n));
 for (;;) {
  lx_os_lock(); bool draining = !n.lx_job.enabled; lx_os_unlock();
  if (draining) break;
  sched_yield();
 }
 assert(!atomic_load(&disabled)); assert(!linuxkpi_napi_schedule(&n));
 atomic_store(&release_poll, true); pthread_join(t, NULL);
 assert(atomic_load(&disabled));
 linuxkpi_netif_napi_del(&n); linuxkpi_free_netdev(dev);
 puts("PCI tasklet/NAPI: PASS (coalescing, requeue, nested disable, budget, concurrent drain)");
 return 0;
}
