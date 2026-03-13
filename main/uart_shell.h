#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

void uart_shell_init(void);
esp_err_t uart_shell_apply_config(int baud_rate, int data_bits, int stop_bits, int parity);
void uart_shell_write(const char *text);
void uart_shell_write_bytes(const uint8_t *data, size_t len);
void uart_shell_printf(const char *fmt, ...);
void uart_shell_send_mqtt_message(const char *topic, const uint8_t *payload, size_t payload_len);

#ifdef __cplusplus
}
#endif
