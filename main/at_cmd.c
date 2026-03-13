#include "at_cmd.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_check.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app_config.h"
#include "mqtt_bridge.h"
#include "uart_shell.h"
#include "wifi_manager.h"
#include "web_config.h"

#define AT_MAX_ARGS 8
#define AT_ARG_LEN  256

static const char *TAG = "at_cmd";

typedef struct {
    char value[AT_ARG_LEN];
} at_arg_t;

static void send_ok(void)
{
    uart_shell_write("OK\r\n");
}

static void send_error(const char *reason)
{
    uart_shell_printf("ERROR:%s\r\n", reason ? reason : "UNKNOWN");
}

static void delayed_restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

static void trim_whitespace(char *s)
{
    if (!s) return;
    char *start = s;
    while (*start && isspace((unsigned char)*start)) {
        start++;
    }
    if (start != s) {
        memmove(s, start, strlen(start) + 1);
    }
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
}

static int parse_csv_args(const char *src, at_arg_t *args, int max_args)
{
    int argc = 0;
    bool in_quote = false;
    char token[AT_ARG_LEN] = {0};
    size_t token_len = 0;

    while (*src) {
        char c = *src++;
        if (c == '"') {
            in_quote = !in_quote;
            continue;
        }
        if (c == ',' && !in_quote) {
            if (argc >= max_args) {
                return -1;
            }
            token[token_len] = '\0';
            trim_whitespace(token);
            strlcpy(args[argc++].value, token, sizeof(args[argc - 1].value));
            token_len = 0;
            token[0] = '\0';
            continue;
        }
        if (token_len < sizeof(token) - 1) {
            token[token_len++] = c;
        }
    }

    if (argc >= max_args) {
        return -1;
    }
    token[token_len] = '\0';
    trim_whitespace(token);
    strlcpy(args[argc++].value, token, sizeof(args[argc - 1].value));
    return argc;
}

static bool parse_int(const char *s, int *out)
{
    if (!s || !out || *s == '\0') {
        return false;
    }
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (*end != '\0') {
        return false;
    }
    *out = (int)v;
    return true;
}

static void handle_help(void)
{
    uart_shell_write(
        "+HELP:\r\n"
        "AT\r\n"
        "AT+RST\r\n"
        "AT+RESTORE\r\n"
        "AT+WIFICONN=\"ssid\",\"password\"\r\n"
        "AT+WIFIDISCONN\r\n"
        "AT+WIFISTATUS?\r\n"
        "AT+MQTTCFG=\"uri\",\"client_id\",\"username\",\"password\",60,1\r\n"
        "AT+MQTTCONN\r\n"
        "AT+MQTTDISC\r\n"
        "AT+MQTTSTATUS?\r\n"
        "AT+MQTTPUB=\"topic\",\"payload\",0,0\r\n"
        "AT+MQTTSUB=\"topic\",0\r\n"
        "AT+MQTTUNSUB=\"topic\"\r\n"
        "AT+MQTTSUBLIST?\r\n"
        "AT+MQTTCLEAR\r\n"
        "AT+UARTCFG=115200,8,1,0\r\n"
        "AT+UARTCFG?\r\n");
    send_ok();
}

static void handle_wifi_status(void)
{
    if (wifi_manager_is_connected()) {
        uart_shell_printf("+WIFISTATUS:CONNECTED,%s\r\n", wifi_manager_get_ip_string());
    } else if (wifi_manager_is_ap_mode()) {
        uart_shell_printf("+WIFISTATUS:AP,%s\r\n", wifi_manager_get_ap_ssid());
    } else {
        uart_shell_write("+WIFISTATUS:DISCONNECTED\r\n");
    }
    send_ok();
}

static void handle_mqtt_status(void)
{
    uart_shell_printf("+MQTTSTATUS:%s\r\n", mqtt_bridge_is_connected() ? "CONNECTED" : "DISCONNECTED");
    send_ok();
}

static void handle_uartcfg_query(void)
{
    app_config_t cfg;
    app_config_get(&cfg);
    uart_shell_printf("+UARTCFG:%d,%d,%d,%d\r\n",
                      cfg.uart_baud_rate,
                      cfg.uart_data_bits,
                      cfg.uart_stop_bits,
                      cfg.uart_parity);
    send_ok();
}

static void handle_sublist_query(void)
{
    app_config_t cfg;
    app_config_get(&cfg);
    uart_shell_printf("+MQTTSUBLIST:%d\r\n", cfg.topic_count);
    for (int i = 0; i < cfg.topic_count; ++i) {
        uart_shell_printf("%d,\"%s\",%d\r\n", i, cfg.topics[i], cfg.topic_qos[i]);
    }
    send_ok();
}

static void handle_wificonn(const char *arg_str)
{
    at_arg_t args[AT_MAX_ARGS] = {0};
    int argc = parse_csv_args(arg_str, args, AT_MAX_ARGS);
    if (argc != 2) {
        send_error("WIFICONN_ARG");
        return;
    }

    esp_err_t err = app_config_set_wifi(args[0].value, args[1].value);
    if (err != ESP_OK) {
        send_error("SAVE_WIFI");
        return;
    }

    err = wifi_manager_connect_sta(args[0].value, args[1].value);
    if (err != ESP_OK) {
        send_error("WIFI_CONNECT");
        return;
    }

    send_ok();
}

static void handle_mqttcfg(const char *arg_str)
{
    at_arg_t args[AT_MAX_ARGS] = {0};
    int argc = parse_csv_args(arg_str, args, AT_MAX_ARGS);
    int keepalive = 60;
    int clean_session = 1;

    if (argc != 6 || !parse_int(args[4].value, &keepalive) || !parse_int(args[5].value, &clean_session)) {
        send_error("MQTTCFG_ARG");
        return;
    }

    esp_err_t err = app_config_set_mqtt(args[0].value,
                                        args[1].value,
                                        args[2].value,
                                        args[3].value,
                                        keepalive,
                                        clean_session);
    if (err != ESP_OK) {
        send_error("SAVE_MQTT");
        return;
    }

    send_ok();
}

static void handle_mqttpub(const char *arg_str)
{
    at_arg_t args[AT_MAX_ARGS] = {0};
    int argc = parse_csv_args(arg_str, args, AT_MAX_ARGS);
    int qos = 0;
    int retain = 0;

    if (argc != 4 || !parse_int(args[2].value, &qos) || !parse_int(args[3].value, &retain)) {
        send_error("MQTTPUB_ARG");
        return;
    }

    esp_err_t err = mqtt_bridge_publish(args[0].value, args[1].value, qos, retain);
    if (err != ESP_OK) {
        send_error("MQTTPUB_FAIL");
        return;
    }

    send_ok();
}

static void handle_mqttsub(const char *arg_str)
{
    at_arg_t args[AT_MAX_ARGS] = {0};
    int argc = parse_csv_args(arg_str, args, AT_MAX_ARGS);
    int qos = 0;

    if (argc != 2 || !parse_int(args[1].value, &qos)) {
        send_error("MQTTSUB_ARG");
        return;
    }

    esp_err_t err = mqtt_bridge_add_subscription(args[0].value, qos, false);
    if (err != ESP_OK) {
        send_error("MQTTSUB_FAIL");
        return;
    }

    send_ok();
}

static void handle_mqttunsub(const char *arg_str)
{
    at_arg_t args[AT_MAX_ARGS] = {0};
    int argc = parse_csv_args(arg_str, args, AT_MAX_ARGS);

    if (argc != 1) {
        send_error("MQTTUNSUB_ARG");
        return;
    }

    esp_err_t err = mqtt_bridge_remove_subscription(args[0].value, false);
    if (err != ESP_OK) {
        send_error("MQTTUNSUB_FAIL");
        return;
    }

    send_ok();
}

static void handle_uartcfg_set(const char *arg_str)
{
    at_arg_t args[AT_MAX_ARGS] = {0};
    int argc = parse_csv_args(arg_str, args, AT_MAX_ARGS);
    int baud = 115200, data_bits = 8, stop_bits = 1, parity = 0;

    if (argc != 4 || !parse_int(args[0].value, &baud) || !parse_int(args[1].value, &data_bits)
        || !parse_int(args[2].value, &stop_bits) || !parse_int(args[3].value, &parity)) {
        send_error("UARTCFG_ARG");
        return;
    }

    esp_err_t err = app_config_set_uart(baud, data_bits, stop_bits, parity);
    if (err != ESP_OK) {
        send_error("SAVE_UART");
        return;
    }

    send_ok();
    vTaskDelay(pdMS_TO_TICKS(100));
    uart_shell_apply_config(baud, data_bits, stop_bits, parity);
}

void at_cmd_handle_line(const char *line)
{
    if (!line || *line == '\0') {
        return;
    }

    ESP_LOGI(TAG, "AT RX: %s", line);

    if (strcmp(line, "AT") == 0) {
        send_ok();
        return;
    }
    if (strcmp(line, "AT+HELP") == 0) {
        handle_help();
        return;
    }
    if (strcmp(line, "AT+RST") == 0) {
        send_ok();
        xTaskCreate(delayed_restart_task, "at_rst", 2048, NULL, 5, NULL);
        return;
    }
    if (strcmp(line, "AT+RESTORE") == 0) {
        if (app_config_restore_factory() != ESP_OK) {
            send_error("RESTORE_FAIL");
            return;
        }
        send_ok();
        xTaskCreate(delayed_restart_task, "at_restore", 2048, NULL, 5, NULL);
        return;
    }
    if (strcmp(line, "AT+WIFIDISCONN") == 0) {
        app_config_clear_wifi();
        wifi_manager_disconnect_sta();
        wifi_manager_start_provisioning_ap();
        web_config_start();
        send_ok();
        return;
    }
    if (strcmp(line, "AT+WIFISTATUS?") == 0) {
        handle_wifi_status();
        return;
    }
    if (strcmp(line, "AT+MQTTCONN") == 0) {
        if (mqtt_bridge_connect_at() != ESP_OK) {
            send_error("MQTTCONN_FAIL");
            return;
        }
        send_ok();
        return;
    }
    if (strcmp(line, "AT+MQTTDISC") == 0) {
        mqtt_bridge_disconnect();
        send_ok();
        return;
    }
    if (strcmp(line, "AT+MQTTSTATUS?") == 0) {
        handle_mqtt_status();
        return;
    }
    if (strcmp(line, "AT+MQTTSUBLIST?") == 0) {
        handle_sublist_query();
        return;
    }
    if (strcmp(line, "AT+MQTTCLEAR") == 0) {
        if (mqtt_bridge_clear_subscriptions(false) != ESP_OK) {
            send_error("MQTTCLEAR_FAIL");
            return;
        }
        send_ok();
        return;
    }
    if (strcmp(line, "AT+UARTCFG?") == 0) {
        handle_uartcfg_query();
        return;
    }

    if (strncmp(line, "AT+WIFICONN=", 12) == 0) {
        handle_wificonn(line + 12);
        return;
    }
    if (strncmp(line, "AT+MQTTCFG=", 11) == 0) {
        handle_mqttcfg(line + 11);
        return;
    }
    if (strncmp(line, "AT+MQTTPUB=", 11) == 0) {
        handle_mqttpub(line + 11);
        return;
    }
    if (strncmp(line, "AT+MQTTSUB=", 11) == 0) {
        handle_mqttsub(line + 11);
        return;
    }
    if (strncmp(line, "AT+MQTTUNSUB=", 13) == 0) {
        handle_mqttunsub(line + 13);
        return;
    }
    if (strncmp(line, "AT+UARTCFG=", 11) == 0) {
        handle_uartcfg_set(line + 11);
        return;
    }

    send_error("UNKNOWN_CMD");
}
