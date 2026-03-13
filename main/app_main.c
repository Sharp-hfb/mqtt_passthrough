#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "app_config.h"
#include "mqtt_bridge.h"
#include "uart_shell.h"
#include "wifi_manager.h"

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_NONE);

    app_config_init();
    uart_shell_init();
    mqtt_bridge_init();
    wifi_manager_init();

    ESP_ERROR_CHECK(wifi_manager_start());
    
    while (1) {
        ESP_LOGI("APP", "Main loop");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
