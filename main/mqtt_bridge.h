#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

void mqtt_bridge_init(void);
void mqtt_bridge_connect(void *arg);
esp_err_t mqtt_bridge_connect_at(void);
esp_err_t mqtt_bridge_disconnect(void);
bool mqtt_bridge_is_connected(void);

esp_err_t mqtt_bridge_publish(const char *topic, const char *payload, int qos, int retain);
esp_err_t mqtt_bridge_add_subscription(const char *topic, int qos, bool persist_only);
esp_err_t mqtt_bridge_remove_subscription(const char *topic, bool persist_only);
esp_err_t mqtt_bridge_clear_subscriptions(bool persist_only);

#ifdef __cplusplus
}
#endif
