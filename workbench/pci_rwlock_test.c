/* Exercise the actual PCI/MHI lock implementation against pthread OS hooks. */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <linux/rwlock.h>

static pthread_mutex_t os_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static _Thread_local char thread_token;
static rwlock_t lock;
static unsigned value, readers, writers;
static unsigned overlap;

void lx_os_lock(void) { assert(!pthread_mutex_lock(&os_lock)); }
void lx_os_unlock(void) { assert(!pthread_mutex_unlock(&os_lock)); }
void *lx_os_thread_self(void) { return &thread_token; }
void lx_os_panic(const char *text) { fputs(text, stderr); abort(); }
int lx_os_sleep(const void *addr, unsigned long long ns)
{
	(void)addr; (void)ns;
	assert(!pthread_cond_wait(&wake, &os_lock));
	return 0;
}
void lx_os_wakeup(const void *addr) { (void)addr; assert(!pthread_cond_broadcast(&wake)); }

static void *reader(void *arg)
{
	(void)arg;
	for (unsigned n = 0; n < 20000; n++) {
		read_lock(&lock);
		assert(__atomic_load_n(&writers, __ATOMIC_SEQ_CST) == 0);
		unsigned active = __atomic_add_fetch(&readers, 1, __ATOMIC_SEQ_CST);
		if (active > 1) __atomic_store_n(&overlap, 1, __ATOMIC_SEQ_CST);
		unsigned before = value;
		for (volatile unsigned i = 0; i < 30; i++) { }
		assert(value == before);
		__atomic_sub_fetch(&readers, 1, __ATOMIC_SEQ_CST);
		read_unlock(&lock);
	}
	return NULL;
}

static void *writer(void *arg)
{
	(void)arg;
	for (unsigned n = 0; n < 10000; n++) {
		write_lock(&lock);
		assert(__atomic_load_n(&readers, __ATOMIC_SEQ_CST) == 0);
		assert(__atomic_add_fetch(&writers, 1, __ATOMIC_SEQ_CST) == 1);
		value++;
		__atomic_sub_fetch(&writers, 1, __ATOMIC_SEQ_CST);
		write_unlock(&lock);
	}
	return NULL;
}

int main(void)
{
	pthread_t threads[6];
	rwlock_init(&lock);
	for (unsigned i = 0; i < 6; i++)
		assert(!pthread_create(&threads[i], NULL, i < 4 ? reader : writer, NULL));
	for (unsigned i = 0; i < 6; i++) assert(!pthread_join(threads[i], NULL));
	assert(value == 20000 && !lock.readers && !lock.writer && !lock.waiting_writers);
	assert(overlap);
	puts("PCI rwlock: PASS (parallel readers, exclusive writers, 100000 acquisitions)");
}
