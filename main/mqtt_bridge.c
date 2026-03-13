#include "mqtt_bridge.h"

#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "mqtt_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "app_config.h"
#include "uart_shell.h"
#include "wifi_manager.h"

static const char *TAG = "mqtt_bridge";

static esp_mqtt_client_handle_t s_client = NULL;
static bool s_connected = false;
static SemaphoreHandle_t s_mqtt_mutex;

static void mqtt_subscribe_saved_topics(void)
{
    if (!s_client || !s_connected) {
        return;
    }

    app_config_t cfg;
    app_config_get(&cfg);
    for (int i = 0; i < cfg.topic_count; ++i) {
        if (cfg.topics[i][0] != '\0') {
            esp_mqtt_client_subscribe(s_client, cfg.topics[i], cfg.topic_qos[i]);
        }
    }
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_connected = true;
            ESP_LOGI(TAG, "MQTT connected");
            uart_shell_write("+MQTTSTATUS:CONNECTED\r\n");
            mqtt_subscribe_saved_topics();
            break;

        case MQTT_EVENT_DISCONNECTED:
            s_connected = false;
            ESP_LOGW(TAG, "MQTT disconnected");
            uart_shell_write("+MQTTSTATUS:DISCONNECTED\r\n");
            break;

        case MQTT_EVENT_SUBSCRIBED:
            ESP_LOGI(TAG, "MQTT subscribed, msg_id=%d", event->msg_id);
            break;

        case MQTT_EVENT_UNSUBSCRIBED:
            ESP_LOGI(TAG, "MQTT unsubscribed, msg_id=%d", event->msg_id);
            break;

        case MQTT_EVENT_PUBLISHED:
            ESP_LOGI(TAG, "MQTT published, msg_id=%d", event->msg_id);
            break;

        case MQTT_EVENT_DATA: {
            char topic[APP_MAX_TOPIC_LEN];
            int copy_len = event->topic_len;
            if (copy_len >= (int)sizeof(topic)) {
                copy_len = sizeof(topic) - 1;
            }
            memcpy(topic, event->topic, copy_len);
            topic[copy_len] = '\0';
            uart_shell_send_mqtt_message(topic, (const uint8_t *)event->data, (size_t)event->data_len);
            break;
        }

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT error event");
            uart_shell_write("+MQTTSTATUS:ERROR\r\n");
            break;

        default:
            break;
    }
}

void mqtt_bridge_init(void)
{
    s_mqtt_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mqtt_mutex != NULL);
}

void mqtt_bridge_connect(void *arg)
{
    app_config_t cfg;
    app_config_get(&cfg);

    if (!cfg.mqtt_valid || !wifi_manager_is_connected()) {
        vTaskDelete(NULL);
    }

    xSemaphoreTake(s_mqtt_mutex, portMAX_DELAY);

    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        s_connected = false;
    }

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = cfg.mqtt_uri,
        .credentials.client_id = cfg.mqtt_client_id[0] ? cfg.mqtt_client_id : NULL,
        .credentials.username = cfg.mqtt_username[0] ? cfg.mqtt_username : NULL,
        .credentials.authentication.password = cfg.mqtt_password[0] ? cfg.mqtt_password : NULL,
        .session.keepalive = cfg.mqtt_keepalive,
        .session.disable_clean_session = cfg.mqtt_clean_session ? false : true,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) {
        xSemaphoreGive(s_mqtt_mutex);
        // return ESP_FAIL;
        vTaskDelete(NULL);
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_err_t err = esp_mqtt_client_start(s_client);
    xSemaphoreGive(s_mqtt_mutex);
    // return err;
    vTaskDelete(NULL);
}

esp_err_t mqtt_bridge_connect_at(void)
{
    app_config_t cfg;
    app_config_get(&cfg);

    if (!cfg.mqtt_valid || !wifi_manager_is_connected()) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_mqtt_mutex, portMAX_DELAY);

    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        s_connected = false;
    }

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = cfg.mqtt_uri,
        .credentials.client_id = cfg.mqtt_client_id[0] ? cfg.mqtt_client_id : NULL,
        .credentials.username = cfg.mqtt_username[0] ? cfg.mqtt_username : NULL,
        .credentials.authentication.password = cfg.mqtt_password[0] ? cfg.mqtt_password : NULL,
        .session.keepalive = cfg.mqtt_keepalive,
        .session.disable_clean_session = cfg.mqtt_clean_session ? false : true,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) {
        xSemaphoreGive(s_mqtt_mutex);
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_err_t err = esp_mqtt_client_start(s_client);
    xSemaphoreGive(s_mqtt_mutex);
    return err;
}

esp_err_t mqtt_bridge_disconnect(void)
{
    xSemaphoreTake(s_mqtt_mutex, portMAX_DELAY);
    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        s_connected = false;
    }
    xSemaphoreGive(s_mqtt_mutex);
    return ESP_OK;
}

bool mqtt_bridge_is_connected(void)
{
    return s_connected;
}

esp_err_t mqtt_bridge_publish(const char *topic, const char *payload, int qos, int retain)
{
    if (!s_client || !s_connected || !topic || !payload) {
        return ESP_ERR_INVALID_STATE;
    }
    int msg_id = esp_mqtt_client_publish(s_client, topic, payload, 0, qos, retain);
    return (msg_id >= 0) ? ESP_OK : ESP_FAIL;
}

esp_err_t mqtt_bridge_add_subscription(const char *topic, int qos, bool persist_only)
{
    esp_err_t err = app_config_add_topic(topic, qos);
    if (err != ESP_OK) {
        return err;
    }

    if (!persist_only && s_client && s_connected) {
        int msg_id = esp_mqtt_client_subscribe(s_client, topic, qos);
        return (msg_id >= 0) ? ESP_OK : ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t mqtt_bridge_remove_subscription(const char *topic, bool persist_only)
{
    if (!persist_only && s_client && s_connected) {
        esp_mqtt_client_unsubscribe(s_client, topic);
    }
    return app_config_remove_topic(topic);
}

esp_err_t mqtt_bridge_clear_subscriptions(bool persist_only)
{
    if (!persist_only && s_client && s_connected) {
        app_config_t cfg;
        app_config_get(&cfg);
        for (int i = 0; i < cfg.topic_count; ++i) {
            if (cfg.topics[i][0] != '\0') {
                esp_mqtt_client_unsubscribe(s_client, cfg.topics[i]);
            }
        }
    }
    return app_config_clear_topics();
}
