#include <linux/interrupt.h>
#ifndef PCI_SERVICE_TEST_NETDEVICE
#define PCI_SERVICE_TEST_NETDEVICE
struct list_head { struct list_head *next, *prev; };
#define INIT_LIST_HEAD(p) ((p)->next = (p)->prev = (p))
#define NAPI_POLL_WEIGHT 64
#define NAPI_STATE_SCHED 1
static inline bool test_bit(unsigned i, unsigned long *s) { return (*s >> i) & 1; }
static inline void set_bit(unsigned i, unsigned long *s) { *s |= 1ul << i; }
static inline void clear_bit(unsigned i, unsigned long *s) { *s &= ~(1ul << i); }
struct net_device {
 int name_assign_type;
 TAILQ_HEAD(, napi_struct) napi_head;
 void (*priv_destructor)(struct net_device *);
};
struct napi_struct {
 struct lx_pci_job lx_job;
 TAILQ_ENTRY(napi_struct) entry;
 struct list_head rx_list;
 struct net_device *dev;
 int (*poll)(struct napi_struct *, int);
 int budget;
 unsigned long state;
};
void linuxkpi_netif_napi_add(struct net_device *, struct napi_struct *, int (*)(struct napi_struct *, int));
void linuxkpi_netif_napi_del(struct napi_struct *);
bool linuxkpi_napi_schedule(struct napi_struct *);
bool linuxkpi_napi_complete_done(struct napi_struct *, int);
void linuxkpi_napi_disable(struct napi_struct *);
void linuxkpi_napi_enable(struct napi_struct *);
void linuxkpi_napi_synchronize(struct napi_struct *);
struct net_device *linuxkpi_alloc_netdev(size_t, const char *, uint32_t, void (*)(struct net_device *));
void linuxkpi_free_netdev(struct net_device *);
#endif
