#include "uart_shell.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "app_config.h"
#include "at_cmd.h"

#define UART_PORT_NUM           UART_NUM_0
#define UART_RX_BUFFER_SIZE     2048
#define UART_TX_BUFFER_SIZE     2048
#define UART_TASK_STACK_SIZE    4096
#define UART_TASK_PRIORITY      10
#define UART_LINE_MAX           512

static const char *TAG = "uart_shell";
static bool s_uart_installed = false;

static uart_word_length_t map_data_bits(int bits)
{
    switch (bits) {
        case 5: return UART_DATA_5_BITS;
        case 6: return UART_DATA_6_BITS;
        case 7: return UART_DATA_7_BITS;
        case 8:
        default:
            return UART_DATA_8_BITS;
    }
}

static uart_stop_bits_t map_stop_bits(int bits)
{
    return (bits == 2) ? UART_STOP_BITS_2 : UART_STOP_BITS_1;
}

static uart_parity_t map_parity(int parity)
{
    switch (parity) {
        case 1: return UART_PARITY_ODD;
        case 2: return UART_PARITY_EVEN;
        case 0:
        default:
            return UART_PARITY_DISABLE;
    }
}

esp_err_t uart_shell_apply_config(int baud_rate, int data_bits, int stop_bits, int parity)
{
    uart_config_t cfg = {
        .baud_rate = baud_rate,
        .data_bits = map_data_bits(data_bits),
        .parity = map_parity(parity),
        .stop_bits = map_stop_bits(stop_bits),
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(uart_param_config(UART_PORT_NUM, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT_NUM, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    if (!s_uart_installed) {
        ESP_ERROR_CHECK(uart_driver_install(UART_PORT_NUM,
                                            UART_RX_BUFFER_SIZE,
                                            UART_TX_BUFFER_SIZE,
                                            0,
                                            NULL,
                                            0));
        s_uart_installed = true;
    }

    return ESP_OK;
}

void uart_shell_write(const char *text)
{
    if (!text) {
        return;
    }
    uart_write_bytes(UART_PORT_NUM, text, strlen(text));
}

void uart_shell_write_bytes(const uint8_t *data, size_t len)
{
    if (!data || len == 0) {
        return;
    }
    uart_write_bytes(UART_PORT_NUM, (const char *)data, len);
}

void uart_shell_printf(const char *fmt, ...)
{
    char buffer[512];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);

    if (len < 0) {
        return;
    }
    if ((size_t)len >= sizeof(buffer)) {
        len = sizeof(buffer) - 1;
    }
    uart_shell_write_bytes((const uint8_t *)buffer, (size_t)len);
}

void uart_shell_send_mqtt_message(const char *topic, const uint8_t *payload, size_t payload_len)
{
    size_t topic_len = topic ? strlen(topic) : 0;
    uart_shell_printf("+MQTTRX:%u,%u\r\n", (unsigned)topic_len, (unsigned)payload_len);
    if (topic_len > 0) {
        uart_shell_write(topic);
    }
    uart_shell_write("\r\n");
    if (payload && payload_len > 0) {
        uart_shell_write_bytes(payload, payload_len);
    }
    uart_shell_write("\r\n");
}

static void uart_rx_task(void *arg)
{
    (void)arg;
    uint8_t ch = 0;
    char line[UART_LINE_MAX];
    size_t pos = 0;

    while (1) {
        int len = uart_read_bytes(UART_PORT_NUM, &ch, 1, pdMS_TO_TICKS(100));
        if (len <= 0) {
            continue;
        }

        if (ch == '\r') {
            continue;
        }

        if (ch == '\n') {
            if (pos > 0) {
                line[pos] = '\0';
                at_cmd_handle_line(line);
                pos = 0;
            }
            continue;
        }

        if (pos < sizeof(line) - 1) {
            line[pos++] = (char)ch;
        } else {
            ESP_LOGW(TAG, "AT line too long, dropping");
            pos = 0;
        }
    }
}

void uart_shell_init(void)
{
    app_config_t cfg;
    app_config_get(&cfg);
    ESP_ERROR_CHECK(uart_shell_apply_config(cfg.uart_baud_rate,
                                            cfg.uart_data_bits,
                                            cfg.uart_stop_bits,
                                            cfg.uart_parity));
    xTaskCreate(uart_rx_task, "uart_rx_task", UART_TASK_STACK_SIZE, NULL, UART_TASK_PRIORITY, NULL);
    uart_shell_write("\r\nREADY\r\n");
}
