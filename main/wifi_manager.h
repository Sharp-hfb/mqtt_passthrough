#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_wifi_types_generic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char ssid[33];
    int rssi;
    uint8_t channel;
    wifi_auth_mode_t authmode;
} wifi_manager_ap_info_t;

void wifi_manager_init(void);
esp_err_t wifi_manager_start(void);
esp_err_t wifi_manager_connect_sta(const char *ssid, const char *password);
esp_err_t wifi_manager_disconnect_sta(void);
esp_err_t wifi_manager_start_provisioning_ap(void);
esp_err_t wifi_manager_scan(wifi_manager_ap_info_t *aps, size_t max_aps, uint16_t *out_count);

bool wifi_manager_is_connected(void);
bool wifi_manager_is_ap_mode(void);
const char *wifi_manager_get_ip_string(void);
const char *wifi_manager_get_ap_ssid(void);

#ifdef __cplusplus
}
#endif
