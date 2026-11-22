/* Host stand-in for LinuxKPI's IRQ ABI, to test the real adapter without XNU. */
#ifndef PCI_IRQ_TEST_INTERRUPT_H
#define PCI_IRQ_TEST_INTERRUPT_H
#include <stdbool.h>
#include <stddef.h>
struct device;
typedef enum { IRQ_NONE = 0, IRQ_HANDLED = 1, IRQ_WAKE_THREAD = 2 } irqreturn_t;
typedef irqreturn_t (*irq_handler_t)(int, void *);
#define IRQF_SHARED 0x0004
#define IRQF_NOBALANCING 0
int lkpi_request_irq(struct device *, unsigned, irq_handler_t, irq_handler_t,
    unsigned long, const char *, void *);
int lkpi_enable_irq(unsigned);
void lkpi_disable_irq(unsigned);
void lkpi_free_irq(unsigned, void *);
void lx_pci_irq_reset(void);
#endif
