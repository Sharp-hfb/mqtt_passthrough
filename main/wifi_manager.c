#include "wifi_manager.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/err.h"
#include "lwip/ip4_addr.h"
#include "lwip/ip_addr.h"
#include "app_config.h"
#include "mqtt_bridge.h"
#include "web_config.h"

#define WIFI_CONNECTED_BIT    BIT0
#define WIFI_FAIL_BIT         BIT1
#define MAXIMUM_RETRY         10
#define PROV_AP_PASSWORD      "12345678"
#define DNS_SERVER_PORT       53
#define DNS_TTL_SECONDS       60
#define MAX_SCAN_RESULTS      20

static const char *TAG = "wifi_manager";

static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static int s_retry_num = 0;
static bool s_ap_mode = false;
static char s_sta_ip[16] = "0.0.0.0";
static char s_ap_ssid[32] = {0};
static TaskHandle_t s_dns_task_handle = NULL;
static int s_dns_sock = -1;

#pragma pack(push, 1)
typedef struct {
    uint16_t id;
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t nscount;
    uint16_t arcount;
} dns_header_t;
#pragma pack(pop)

static esp_err_t wifi_stop_if_needed(void)
{
    esp_err_t err = esp_wifi_stop();
    if (err == ESP_ERR_WIFI_NOT_STARTED || err == ESP_ERR_WIFI_NOT_INIT) {
        return ESP_OK;
    }
    return err;
}
static void configure_ap_dns(void)
{
    if (!s_ap_netif) {
        return;
    }

    esp_netif_ip_info_t ip_info = {0};
    if (esp_netif_get_ip_info(s_ap_netif, &ip_info) != ESP_OK) {
        return;
    }

    esp_netif_dns_info_t dns = {0};
    dns.ip.type = IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = ip_info.ip.addr;
    esp_err_t err = esp_netif_set_dns_info(s_ap_netif, ESP_NETIF_DNS_MAIN, &dns);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Set AP DNS failed: %s", esp_err_to_name(err));
    }
}

static size_t dns_skip_qname(const uint8_t *packet, size_t packet_len, size_t offset)
{
    while (offset < packet_len && packet[offset] != 0) {
        uint8_t label_len = packet[offset];
        offset += (size_t)label_len + 1;
    }
    if (offset < packet_len) {
        offset++;
    }
    return offset;
}

static void dns_server_task(void *arg)
{
    (void)arg;

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "DNS socket create failed: errno=%d", errno);
        s_dns_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }
    s_dns_sock = sock;

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(DNS_SERVER_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "DNS socket bind failed: errno=%d", errno);
        close(sock);
        s_dns_sock = -1;
        s_dns_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    esp_netif_ip_info_t ap_ip_info = {0};
    esp_netif_get_ip_info(s_ap_netif, &ap_ip_info);
    uint32_t ap_ip_be = ap_ip_info.ip.addr;

    ESP_LOGI(TAG, "Captive DNS started on port %d", DNS_SERVER_PORT);

    while (1) {
        uint8_t rx_buf[512] = {0};
        struct sockaddr_in from_addr = {0};
        socklen_t from_len = sizeof(from_addr);
        ssize_t len = recvfrom(sock,
                               rx_buf,
                               sizeof(rx_buf),
                               0,
                               (struct sockaddr *)&from_addr,
                               &from_len);
        if (len <= 0) {
            ESP_LOGW(TAG, "DNS recv failed/stopped: errno=%d", errno);
            break;
        }
        if ((size_t)len < sizeof(dns_header_t)) {
            continue;
        }

        dns_header_t *hdr = (dns_header_t *)rx_buf;
        if (ntohs(hdr->qdcount) == 0) {
            continue;
        }

        size_t qname_end = dns_skip_qname(rx_buf, (size_t)len, sizeof(dns_header_t));
        if (qname_end + 4 > (size_t)len) {
            continue;
        }

        uint8_t tx_buf[512] = {0};
        memcpy(tx_buf, rx_buf, (size_t)len);
        dns_header_t *resp = (dns_header_t *)tx_buf;
        resp->flags = htons(0x8180);
        resp->ancount = htons(1);
        resp->nscount = 0;
        resp->arcount = 0;

        size_t offset = (size_t)len;
        if (offset + 16 > sizeof(tx_buf)) {
            continue;
        }

        tx_buf[offset++] = 0xC0;
        tx_buf[offset++] = 0x0C;
        tx_buf[offset++] = 0x00;
        tx_buf[offset++] = 0x01;
        tx_buf[offset++] = 0x00;
        tx_buf[offset++] = 0x01;
        tx_buf[offset++] = 0x00;
        tx_buf[offset++] = 0x00;
        tx_buf[offset++] = 0x00;
        tx_buf[offset++] = DNS_TTL_SECONDS;
        tx_buf[offset++] = 0x00;
        tx_buf[offset++] = 0x04;
        memcpy(&tx_buf[offset], &ap_ip_be, sizeof(ap_ip_be));
        offset += sizeof(ap_ip_be);

        sendto(sock,
               tx_buf,
               offset,
               0,
               (struct sockaddr *)&from_addr,
               from_len);
    }

    if (s_dns_sock >= 0) {
        close(s_dns_sock);
        s_dns_sock = -1;
    }
    s_dns_task_handle = NULL;
    vTaskDelete(NULL);
}

static void start_dns_server(void)
{
    if (s_dns_task_handle) {
        return;
    }

    BaseType_t ok = xTaskCreate(dns_server_task,
                                "dns_server",
                                4096,
                                NULL,
                                4,
                                &s_dns_task_handle);
    if (ok != pdPASS) {
        s_dns_task_handle = NULL;
        ESP_LOGE(TAG, "Failed to create DNS server task");
    }
}
static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_data;

    if (event_base == WIFI_EVENT) {
        if (event_id == WIFI_EVENT_STA_START) {
            esp_wifi_connect();
        } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            memset(s_sta_ip, 0, sizeof(s_sta_ip));
            strcpy(s_sta_ip, "0.0.0.0");
            if (s_retry_num < MAXIMUM_RETRY) {
                esp_wifi_connect();
                s_retry_num++;
                ESP_LOGW(TAG, "Retrying Wi-Fi connection (%d/%d)", s_retry_num, MAXIMUM_RETRY);
            } else {
                xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
                ESP_LOGE(TAG, "Wi-Fi connect failed, fallback to SoftAP provisioning");
                wifi_manager_start_provisioning_ap();
                web_config_start();
            }
            xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        xEventGroupClearBits(s_wifi_event_group, WIFI_FAIL_BIT);
        snprintf(s_sta_ip, sizeof(s_sta_ip), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "Got IP: %s", s_sta_ip);
        // mqtt_bridge_connect();
        xTaskCreate(mqtt_bridge_connect, "mqtt_bridge_task", 4096, NULL, 5, NULL);
    }
}

void wifi_manager_init(void)
{
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_ap_netif = esp_netif_create_default_wifi_ap();
    (void)s_sta_netif;
    (void)s_ap_netif;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,
                                              ESP_EVENT_ANY_ID,
                                              &wifi_event_handler,
                                              NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,
                                              IP_EVENT_STA_GOT_IP,
                                              &wifi_event_handler,
                                              NULL));
}

esp_err_t wifi_manager_connect_sta(const char *ssid, const char *password)
{
    if (!ssid || strlen(ssid) == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t wifi_config = {0};
    strlcpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, password ? password : "", sizeof(wifi_config.sta.password));
    ESP_ERROR_CHECK(wifi_stop_if_needed());
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    s_ap_mode = false;
    s_retry_num = 0;
    web_config_stop();
    return ESP_OK;
}

esp_err_t wifi_manager_disconnect_sta(void)
{
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    mqtt_bridge_disconnect();
    return esp_wifi_disconnect();
}

esp_err_t wifi_manager_start_provisioning_ap(void)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "ESP-MQTT-%02X%02X", mac[4], mac[5]);

    wifi_config_t ap_config = {0};
    strlcpy((char *)ap_config.ap.ssid, s_ap_ssid, sizeof(ap_config.ap.ssid));
    strlcpy((char *)ap_config.ap.password, PROV_AP_PASSWORD, sizeof(ap_config.ap.password));
    ap_config.ap.ssid_len = strlen(s_ap_ssid);
    ap_config.ap.channel = 1;
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;
    ap_config.ap.pmf_cfg.required = false;

    ESP_ERROR_CHECK(wifi_stop_if_needed());
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    s_ap_mode = true;
    memset(s_sta_ip, 0, sizeof(s_sta_ip));
    strcpy(s_sta_ip, "0.0.0.0");
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);

    configure_ap_dns();
    start_dns_server();

    ESP_LOGI(TAG, "Provisioning AP started: %s / %s", s_ap_ssid, PROV_AP_PASSWORD);
    return ESP_OK;
}

esp_err_t wifi_manager_start(void)
{
    app_config_t cfg;
    app_config_get(&cfg);

    if (cfg.wifi_valid && cfg.wifi_ssid[0] != '\0') {
        return wifi_manager_connect_sta(cfg.wifi_ssid, cfg.wifi_password);
    }

    esp_err_t err = wifi_manager_start_provisioning_ap();
    if (err == ESP_OK) {
        err = web_config_start();
    }
    return err;
}

bool wifi_manager_is_connected(void)
{
    EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);
    return (bits & WIFI_CONNECTED_BIT) != 0;
}

bool wifi_manager_is_ap_mode(void)
{
    return s_ap_mode;
}

const char *wifi_manager_get_ip_string(void)
{
    return s_sta_ip;
}

const char *wifi_manager_get_ap_ssid(void)
{
    return s_ap_ssid;
}
