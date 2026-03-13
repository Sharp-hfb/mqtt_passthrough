#include "app_config.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "app_config";
static const char *NVS_NAMESPACE = "cfg";
static const char *NVS_KEY_BLOB = "blob";

static app_config_t s_cfg;
static SemaphoreHandle_t s_cfg_mutex;

static void app_config_set_defaults_locked(void)
{
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.mqtt_keepalive = 60;
    s_cfg.mqtt_clean_session = 1;
    s_cfg.uart_baud_rate = 115200;
    s_cfg.uart_data_bits = 8;
    s_cfg.uart_stop_bits = 1;
    s_cfg.uart_parity = 0;
}

static esp_err_t app_config_save_locked(void)
{
    nvs_handle_t nvs = 0;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_blob(nvs, NVS_KEY_BLOB, &s_cfg, sizeof(s_cfg));
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

void app_config_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    s_cfg_mutex = xSemaphoreCreateMutex();
    configASSERT(s_cfg_mutex != NULL);

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    app_config_set_defaults_locked();

    nvs_handle_t nvs = 0;
    size_t required = sizeof(s_cfg);
    err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        err = nvs_get_blob(nvs, NVS_KEY_BLOB, &s_cfg, &required);
        nvs_close(nvs);
        if (err == ESP_OK && required == sizeof(s_cfg)) {
            ESP_LOGI(TAG, "Configuration loaded from NVS");
        } else {
            app_config_set_defaults_locked();
            ESP_LOGI(TAG, "Using default configuration");
        }
    } else {
        ESP_LOGI(TAG, "No saved config, using defaults");
    }
    xSemaphoreGive(s_cfg_mutex);
}

void app_config_get(app_config_t *out_cfg)
{
    if (!out_cfg) {
        return;
    }
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    memcpy(out_cfg, &s_cfg, sizeof(*out_cfg));
    xSemaphoreGive(s_cfg_mutex);
}

esp_err_t app_config_save(const app_config_t *cfg)
{
    if (!cfg) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    memcpy(&s_cfg, cfg, sizeof(s_cfg));
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_restore_factory(void)
{
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    app_config_set_defaults_locked();
    esp_err_t err = nvs_flash_erase();
    if (err == ESP_OK) {
        err = nvs_flash_init();
    }
    if (err == ESP_OK) {
        err = app_config_save_locked();
    }
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_set_wifi(const char *ssid, const char *password)
{
    if (!ssid || strlen(ssid) == 0 || strlen(ssid) > APP_MAX_SSID_LEN) {
        return ESP_ERR_INVALID_ARG;
    }
    if (password && strlen(password) > APP_MAX_PASS_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.wifi_valid = true;
    strlcpy(s_cfg.wifi_ssid, ssid, sizeof(s_cfg.wifi_ssid));
    strlcpy(s_cfg.wifi_password, password ? password : "", sizeof(s_cfg.wifi_password));
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_clear_wifi(void)
{
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.wifi_valid = false;
    s_cfg.wifi_ssid[0] = '\0';
    s_cfg.wifi_password[0] = '\0';
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_set_mqtt(const char *uri,
                              const char *client_id,
                              const char *username,
                              const char *password,
                              int keepalive,
                              int clean_session)
{
    if (!uri || strlen(uri) == 0 || strlen(uri) >= sizeof(s_cfg.mqtt_uri)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (client_id && strlen(client_id) >= sizeof(s_cfg.mqtt_client_id)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (username && strlen(username) >= sizeof(s_cfg.mqtt_username)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (password && strlen(password) >= sizeof(s_cfg.mqtt_password)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (keepalive <= 0) {
        keepalive = 60;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.mqtt_valid = true;
    strlcpy(s_cfg.mqtt_uri, uri, sizeof(s_cfg.mqtt_uri));
    strlcpy(s_cfg.mqtt_client_id, client_id ? client_id : "", sizeof(s_cfg.mqtt_client_id));
    strlcpy(s_cfg.mqtt_username, username ? username : "", sizeof(s_cfg.mqtt_username));
    strlcpy(s_cfg.mqtt_password, password ? password : "", sizeof(s_cfg.mqtt_password));
    s_cfg.mqtt_keepalive = keepalive;
    s_cfg.mqtt_clean_session = clean_session ? 1 : 0;
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_clear_mqtt(void)
{
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.mqtt_valid = false;
    s_cfg.mqtt_uri[0] = '\0';
    s_cfg.mqtt_client_id[0] = '\0';
    s_cfg.mqtt_username[0] = '\0';
    s_cfg.mqtt_password[0] = '\0';
    s_cfg.mqtt_keepalive = 60;
    s_cfg.mqtt_clean_session = 1;
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_set_uart(int baud_rate, int data_bits, int stop_bits, int parity)
{
    if (baud_rate <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (data_bits < 5 || data_bits > 8) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!(stop_bits == 1 || stop_bits == 2)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (parity < 0 || parity > 2) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.uart_baud_rate = baud_rate;
    s_cfg.uart_data_bits = data_bits;
    s_cfg.uart_stop_bits = stop_bits;
    s_cfg.uart_parity = parity;
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

int app_config_get_topic_count(void)
{
    int count = 0;
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    count = s_cfg.topic_count;
    xSemaphoreGive(s_cfg_mutex);
    return count;
}

bool app_config_topic_exists(const char *topic)
{
    if (!topic) {
        return false;
    }

    bool found = false;
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    for (int i = 0; i < s_cfg.topic_count; ++i) {
        if (strcmp(s_cfg.topics[i], topic) == 0) {
            found = true;
            break;
        }
    }
    xSemaphoreGive(s_cfg_mutex);
    return found;
}

esp_err_t app_config_add_topic(const char *topic, int qos)
{
    if (!topic || strlen(topic) == 0 || strlen(topic) >= APP_MAX_TOPIC_LEN || qos < 0 || qos > 2) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    for (int i = 0; i < s_cfg.topic_count; ++i) {
        if (strcmp(s_cfg.topics[i], topic) == 0) {
            s_cfg.topic_qos[i] = qos;
            esp_err_t err = app_config_save_locked();
            xSemaphoreGive(s_cfg_mutex);
            return err;
        }
    }

    if (s_cfg.topic_count >= APP_MAX_TOPIC_COUNT) {
        xSemaphoreGive(s_cfg_mutex);
        return ESP_ERR_NO_MEM;
    }

    strlcpy(s_cfg.topics[s_cfg.topic_count], topic, sizeof(s_cfg.topics[s_cfg.topic_count]));
    s_cfg.topic_qos[s_cfg.topic_count] = qos;
    s_cfg.topic_count++;
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}

esp_err_t app_config_remove_topic(const char *topic)
{
    if (!topic) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    for (int i = 0; i < s_cfg.topic_count; ++i) {
        if (strcmp(s_cfg.topics[i], topic) == 0) {
            for (int j = i; j < s_cfg.topic_count - 1; ++j) {
                memcpy(s_cfg.topics[j], s_cfg.topics[j + 1], sizeof(s_cfg.topics[j]));
                s_cfg.topic_qos[j] = s_cfg.topic_qos[j + 1];
            }
            s_cfg.topic_count--;
            if (s_cfg.topic_count >= 0 && s_cfg.topic_count < APP_MAX_TOPIC_COUNT) {
                s_cfg.topics[s_cfg.topic_count][0] = '\0';
                s_cfg.topic_qos[s_cfg.topic_count] = 0;
            }
            esp_err_t err = app_config_save_locked();
            xSemaphoreGive(s_cfg_mutex);
            return err;
        }
    }
    xSemaphoreGive(s_cfg_mutex);
    return ESP_ERR_NOT_FOUND;
}

esp_err_t app_config_clear_topics(void)
{
    xSemaphoreTake(s_cfg_mutex, portMAX_DELAY);
    s_cfg.topic_count = 0;
    memset(s_cfg.topics, 0, sizeof(s_cfg.topics));
    memset(s_cfg.topic_qos, 0, sizeof(s_cfg.topic_qos));
    esp_err_t err = app_config_save_locked();
    xSemaphoreGive(s_cfg_mutex);
    return err;
}
