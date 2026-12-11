#ifndef __LORA_H
#define __LORA_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void lora_init(void);

void lora_send(const uint8_t *buf, uint8_t len);

void lora_recv_start(void);

bool lora_recv_poll(uint8_t *out, uint8_t out_size,
                    uint8_t *out_len, int8_t *out_rssi_dbm, int8_t *out_snr_db);

bool lora_crc_err_poll(void);

#ifdef __cplusplus
}
#endif

#endif
