#ifndef PCI_SERVICE_TEST_TYPES
#define PCI_SERVICE_TEST_TYPES
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <sys/queue.h>
#include <lx_pci_service.h>
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
typedef struct { int value; } atomic_t;
static inline int atomic_read(atomic_t *a) { return a->value; }
static inline void atomic_inc(atomic_t *a) { a->value++; }
static inline void atomic_dec(atomic_t *a) { a->value--; }
struct tasklet_struct;
typedef void tasklet_func_t(unsigned long);
typedef void tasklet_callback_t(struct tasklet_struct *);
struct tasklet_struct {
 struct lx_pci_job lx_job;
 tasklet_func_t *func;
 tasklet_callback_t *callback;
 unsigned long data;
 atomic_t count;
 bool use_callback;
};
void tasklet_init(struct tasklet_struct *, tasklet_func_t *, unsigned long);
void tasklet_setup(struct tasklet_struct *, tasklet_callback_t *);
void tasklet_schedule(struct tasklet_struct *);
void tasklet_kill(struct tasklet_struct *);
void tasklet_disable(struct tasklet_struct *);
void tasklet_disable_nosync(struct tasklet_struct *);
void tasklet_enable(struct tasklet_struct *);
#endif
