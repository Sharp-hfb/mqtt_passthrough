#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_MAX_STR_LEN        128
#define APP_MAX_SSID_LEN       32
#define APP_MAX_PASS_LEN       64
#define APP_MAX_CLIENT_ID_LEN  64
#define APP_MAX_TOPIC_LEN      128
#define APP_MAX_TOPIC_COUNT    10

typedef struct {
    bool wifi_valid;
    char wifi_ssid[APP_MAX_SSID_LEN + 1];
    char wifi_password[APP_MAX_PASS_LEN + 1];

    bool mqtt_valid;
    char mqtt_uri[APP_MAX_STR_LEN];
    char mqtt_client_id[APP_MAX_CLIENT_ID_LEN];
    char mqtt_username[APP_MAX_STR_LEN];
    char mqtt_password[APP_MAX_STR_LEN];
    int mqtt_keepalive;
    int mqtt_clean_session;

    int uart_baud_rate;
    int uart_data_bits;
    int uart_stop_bits;
    int uart_parity;

    int topic_count;
    char topics[APP_MAX_TOPIC_COUNT][APP_MAX_TOPIC_LEN];
    int topic_qos[APP_MAX_TOPIC_COUNT];
} app_config_t;

void app_config_init(void);
void app_config_get(app_config_t *out_cfg);
esp_err_t app_config_save(const app_config_t *cfg);
esp_err_t app_config_restore_factory(void);

esp_err_t app_config_set_wifi(const char *ssid, const char *password);
esp_err_t app_config_clear_wifi(void);
esp_err_t app_config_set_mqtt(const char *uri,
                              const char *client_id,
                              const char *username,
                              const char *password,
                              int keepalive,
                              int clean_session);
esp_err_t app_config_clear_mqtt(void);
esp_err_t app_config_set_uart(int baud_rate, int data_bits, int stop_bits, int parity);

int app_config_get_topic_count(void);
bool app_config_topic_exists(const char *topic);
esp_err_t app_config_add_topic(const char *topic, int qos);
esp_err_t app_config_remove_topic(const char *topic);
esp_err_t app_config_clear_topics(void);

#ifdef __cplusplus
}
#endif
