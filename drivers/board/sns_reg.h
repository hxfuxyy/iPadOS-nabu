#ifndef HAKIOS_SNS_REG_H
#define HAKIOS_SNS_REG_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef bool (*slpi_rpc_send_fn)(const void *, uint32_t);
bool fastrpc_slpi_reserve(void);
bool fastrpc_slpi_poll(slpi_rpc_send_fn send);
bool fastrpc_slpi_ready(void);
void fastrpc_slpi_receive(const void *packet, uint32_t length);
void fastrpc_slpi_release(bool dsp_stopped);

#define RPC_SC(method, in, out) ((uint32_t)(method) << 24 | (uint32_t)(in) << 16 | (uint32_t)(out) << 8)
#define RPC_MAX_ARGS 8
#define SNS_REG_PATH_MAX 256

struct sns_reg_arg {
	uint8_t *data;
	uint32_t size;
};

int sns_reg_invoke(uint32_t handle, uint32_t sc, struct sns_reg_arg *in, unsigned ni,
    struct sns_reg_arg *out, unsigned no);
void sns_reg_release(void);

#endif
