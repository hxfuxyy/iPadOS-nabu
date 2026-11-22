#ifndef HAKIOS_QCA6390_QRTR_H
#define HAKIOS_QCA6390_QRTR_H

#include <sys/board/qrtr.h>

/* QCA6390 and the AHB Wi-Fi radio are mutually exclusive board features. */
const struct hakios_qrtr_ops *hakios_wifi_qrtr_mhi_start(int (*send)(const void *, uint32_t));
void hakios_wifi_qrtr_mhi_service(const uint8_t *, uint32_t);
void hakios_wifi_qrtr_mhi_stop(void);

#endif
