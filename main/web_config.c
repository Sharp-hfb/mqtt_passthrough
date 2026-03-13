#include "web_config.h"

#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app_config.h"
#include "mqtt_bridge.h"
#include "uart_shell.h"
#include "wifi_manager.h"
#include "esp_wifi.h" // 新增：用于 Wi-Fi 扫描

static const char *TAG = "web_config";
static httpd_handle_t s_server = NULL;

static const char *INDEX_HTML =
    "<!doctype html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>ESP MQTT 配网</title>"
    "<style>"
    "body{font-family:Arial;margin:24px;max-width:760px;}"
    "label{display:block;margin-top:12px;font-weight:bold;}"
    "input,textarea,select{width:100%;padding:8px;margin-top:6px;box-sizing:border-box;}"
    "button{margin-top:16px;padding:10px 18px;}"
    ".card{border:1px solid #ddd;border-radius:8px;padding:16px;margin-bottom:16px;}"
    ".muted{color:#666;font-size:14px;}"
    "#wifi_scan_results{margin-top:12px;border:1px solid #ccc;border-radius:4px;padding:8px;max-height:200px;overflow-y:auto;}"
    ".scan-result-item{padding:6px;cursor:pointer;border-bottom:1px solid #eee;}"
    ".scan-result-item:hover{background-color:#f0f0f0;}"
    ".scan-result-ssid{font-weight:bold;}"
    ".scan-result-rssi{color:#666;font-size:0.9em;margin-left:8px;}"
    ".scan-result-auth{color:#888;font-size:0.9em;margin-left:8px;}"
    "</style>"
    "</head><body>"
    "<h2>ESP MQTT 配网</h2><p class='muted'>保存后设备会自动重启。</p>"
    "<div class='card'><h3>Wi-Fi</h3>"
    "<label>SSID</label><input id='wifi_ssid'>"
    "<label>Password</label><input id='wifi_password' type='password'>"
    "<button onclick='scanWifi()'>扫描 Wi-Fi</button>"
    "<div id='wifi_scan_results'></div>"
    "</div>"
    "<div class='card'><h3>MQTT</h3>"
    "<label>URI</label><input id='mqtt_uri' placeholder='mqtt://192.168.1.100:1883'>"
    "<label>Client ID</label><input id='mqtt_client_id'>"
    "<label>Username</label><input id='mqtt_username'>"
    "<label>Password</label><input id='mqtt_password' type='password'>"
    "<label>Keepalive</label><input id='mqtt_keepalive' type='number' value='60'>"
    "<label>Clean Session</label><select id='mqtt_clean_session'><option value='1'>1</option><option value='0'>0</option></select>"
    "<label>订阅主题（每行一个）</label><textarea id='topics' rows='6'></textarea></div>"
    "<div class='card'><h3>UART</h3>"
    "<label>Baud Rate</label><input id='uart_baud_rate' type='number' value='115200'>"
    "<label>Data Bits</label><select id='uart_data_bits'><option>8</option><option>7</option><option>6</option><option>5</option></select>"
    "<label>Stop Bits</label><select id='uart_stop_bits'><option>1</option><option>2</option></select>"
    "<label>Parity</label><select id='uart_parity'><option value='0'>None</option><option value='1'>Odd</option><option value='2'>Even</option></select></div>"
    "<button onclick='saveCfg()'>保存配置</button> <span id='msg'></span>"
    "<script>"
    "async function load(){"
    "  const r=await fetch('/api/status');"
    "  const j=await r.json();"
    "  document.getElementById('wifi_ssid').value=j.wifi_ssid||'';"
    "  document.getElementById('wifi_password').value=j.wifi_password||'';"
    "  document.getElementById('mqtt_uri').value=j.mqtt_uri||'';"
    "  document.getElementById('mqtt_client_id').value=j.mqtt_client_id||'';"
    "  document.getElementById('mqtt_username').value=j.mqtt_username||'';"
    "  document.getElementById('mqtt_password').value=j.mqtt_password||'';"
    "  document.getElementById('mqtt_keepalive').value=j.mqtt_keepalive||60;"
    "  document.getElementById('mqtt_clean_session').value=String(j.mqtt_clean_session||1);"
    "  document.getElementById('topics').value=(j.topics||[]).join('\\n');"
    "  document.getElementById('uart_baud_rate').value=j.uart_baud_rate||115200;"
    "  document.getElementById('uart_data_bits').value=String(j.uart_data_bits||8);"
    "  document.getElementById('uart_stop_bits').value=String(j.uart_stop_bits||1);"
    "  document.getElementById('uart_parity').value=String(j.uart_parity||0);"
    "}"
    "async function scanWifi() {"
    "  const btn = document.querySelector('button[onclick=\"scanWifi()\"]');"
    "  const resultsDiv = document.getElementById('wifi_scan_results');"
    "  btn.disabled = true;"
    "  btn.textContent = '扫描中...';"
    "  resultsDiv.innerHTML = '<p>正在扫描，请稍候...</p>';"
    "  try {"
    "    const response = await fetch('/api/wifi/scan');"
    "    const data = await response.json();"
    "    if (data.ok && data.networks) {"
    "      if (data.networks.length === 0) {"
    "        resultsDiv.innerHTML = '<p>未发现 Wi-Fi 网络。</p>';"
    "      } else {"
    "        let html = '';"
    "        data.networks.forEach(net => {"
    "          const authText = net.auth_open ? '开放' : '加密';"
    "          html += `<div class='scan-result-item' onclick=\"selectWifi('${net.ssid}')\">`;"
    "          html += `<span class='scan-result-ssid'>${net.ssid}</span>`;"
    "          html += `<span class='scan-result-rssi'>(${net.rssi} dBm)</span>`;"
    "          html += `<span class='scan-result-auth'>${authText}</span>`;"
    "          html += '</div>';"
    "        });"
    "        resultsDiv.innerHTML = html;"
    "      }"
    "    } else {"
    "      resultsDiv.innerHTML = `<p>扫描失败: ${data.message || '未知错误'}</p>`;"
    "    }"
    "  } catch (err) {"
    "    resultsDiv.innerHTML = `<p>请求失败: ${err.message}</p>`;"
    "  } finally {"
    "    btn.disabled = false;"
    "    btn.textContent = '扫描 Wi-Fi';"
    "  }"
    "}"
    "function selectWifi(ssid) {"
    "  document.getElementById('wifi_ssid').value = ssid;"
    "  document.getElementById('wifi_password').focus();"
    "}"
    "async function saveCfg(){"
    "  const payload={"
    "    wifi_ssid:document.getElementById('wifi_ssid').value,"
    "    wifi_password:document.getElementById('wifi_password').value,"
    "    mqtt_uri:document.getElementById('mqtt_uri').value,"
    "    mqtt_client_id:document.getElementById('mqtt_client_id').value,"
    "    mqtt_username:document.getElementById('mqtt_username').value,"
    "    mqtt_password:document.getElementById('mqtt_password').value,"
    "    mqtt_keepalive:Number(document.getElementById('mqtt_keepalive').value),"
    "    mqtt_clean_session:Number(document.getElementById('mqtt_clean_session').value),"
    "    topics:document.getElementById('topics').value.split('\\n').map(s=>s.trim()).filter(Boolean),"
    "    uart_baud_rate:Number(document.getElementById('uart_baud_rate').value),"
    "    uart_data_bits:Number(document.getElementById('uart_data_bits').value),"
    "    uart_stop_bits:Number(document.getElementById('uart_stop_bits').value),"
    "    uart_parity:Number(document.getElementById('uart_parity').value)"
    "  };"
    "  const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(payload)});"
    "  const j=await r.json();document.getElementById('msg').innerText=j.message||'done';"
    "}"
    "load();"
    "</script></body></html>";

static void delayed_restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static void http_set_no_cache(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
}

static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t captive_redirect_handler(httpd_req_t *req)
{
    if (strcmp(req->uri, "/") == 0) {
        return root_get_handler(req);
    }

    if (strncmp(req->uri, "/api/", 5) == 0) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    }

    http_set_no_cache(req);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, "", 0);
}


static esp_err_t status_get_handler(httpd_req_t *req)
{
    app_config_t cfg;
    app_config_get(&cfg);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "wifi_valid", cfg.wifi_valid);
    cJSON_AddStringToObject(root, "wifi_ssid", cfg.wifi_ssid);
    cJSON_AddStringToObject(root, "wifi_password", cfg.wifi_password);
    cJSON_AddBoolToObject(root, "mqtt_valid", cfg.mqtt_valid);
    cJSON_AddStringToObject(root, "mqtt_uri", cfg.mqtt_uri);
    cJSON_AddStringToObject(root, "mqtt_client_id", cfg.mqtt_client_id);
    cJSON_AddStringToObject(root, "mqtt_username", cfg.mqtt_username);
    cJSON_AddStringToObject(root, "mqtt_password", cfg.mqtt_password);
    cJSON_AddNumberToObject(root, "mqtt_keepalive", cfg.mqtt_keepalive);
    cJSON_AddNumberToObject(root, "mqtt_clean_session", cfg.mqtt_clean_session);
    cJSON_AddNumberToObject(root, "uart_baud_rate", cfg.uart_baud_rate);
    cJSON_AddNumberToObject(root, "uart_data_bits", cfg.uart_data_bits);
    cJSON_AddNumberToObject(root, "uart_stop_bits", cfg.uart_stop_bits);
    cJSON_AddNumberToObject(root, "uart_parity", cfg.uart_parity);
    cJSON_AddStringToObject(root, "ap_ssid", wifi_manager_get_ap_ssid());

    cJSON *topics = cJSON_AddArrayToObject(root, "topics");
    for (int i = 0; i < cfg.topic_count; ++i) {
        cJSON_AddItemToArray(topics, cJSON_CreateString(cfg.topics[i]));
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    cJSON_free(json);
    return err;
}

// 新增：Wi-Fi 扫描处理器
static esp_err_t wifi_scan_get_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "Starting Wi-Fi scan...");
    
    wifi_scan_config_t scan_conf = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time.active.min = 100,
        .scan_time.active.max = 300
    };
    
    esp_err_t err = esp_wifi_scan_start(&scan_conf, true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_scan_start failed: %s", esp_err_to_name(err));
        cJSON *resp = cJSON_CreateObject();
        cJSON_AddBoolToObject(resp, "ok", false);
        cJSON_AddStringToObject(resp, "message", esp_err_to_name(err));
        char *json = cJSON_PrintUnformatted(resp);
        cJSON_Delete(resp);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
        cJSON_free(json);
        return err;
    }
    
    uint16_t ap_num = 10;
    wifi_ap_record_t ap_records[10];
    err = esp_wifi_scan_get_ap_records(&ap_num, ap_records);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_scan_get_ap_records failed: %s", esp_err_to_name(err));
        cJSON *resp = cJSON_CreateObject();
        cJSON_AddBoolToObject(resp, "ok", false);
        cJSON_AddStringToObject(resp, "message", esp_err_to_name(err));
        char *json = cJSON_PrintUnformatted(resp);
        cJSON_Delete(resp);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
        cJSON_free(json);
        return err;
    }
    
    cJSON *resp = cJSON_CreateObject();
    cJSON_AddBoolToObject(resp, "ok", true);
    cJSON *networks = cJSON_AddArrayToObject(resp, "networks");
    
    for (int i = 0; i < ap_num; ++i) {
        cJSON *net = cJSON_CreateObject();
        cJSON_AddStringToObject(net, "ssid", (char*)ap_records[i].ssid);
        cJSON_AddNumberToObject(net, "rssi", ap_records[i].rssi);
        cJSON_AddBoolToObject(net, "auth_open", (ap_records[i].authmode == WIFI_AUTH_OPEN));
        cJSON_AddItemToArray(networks, net);
    }
    
    char *json = cJSON_PrintUnformatted(resp);
    cJSON_Delete(resp);
    httpd_resp_set_type(req, "application/json");
    esp_err_t send_err = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    cJSON_free(json);
    
    ESP_LOGI(TAG, "Wi-Fi scan completed, found %d networks", ap_num);
    return send_err;
}

static esp_err_t config_post_handler(httpd_req_t *req)
{
    int total_len = req->content_len;
    if (total_len <= 0 || total_len > 4096) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid content length");
        return ESP_FAIL;
    }

    char *buf = calloc(1, total_len + 1);
    if (!buf) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
        return ESP_FAIL;
    }

    int cur_len = 0;
    while (cur_len < total_len) {
        int recv_len = httpd_req_recv(req, buf + cur_len, total_len - cur_len);
        if (recv_len <= 0) {
            free(buf);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv failed");
            return ESP_FAIL;
        }
        cur_len += recv_len;
    }

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid json");
        return ESP_FAIL;
    }

    const cJSON *wifi_ssid = cJSON_GetObjectItem(root, "wifi_ssid");
    const cJSON *wifi_password = cJSON_GetObjectItem(root, "wifi_password");
    const cJSON *mqtt_uri = cJSON_GetObjectItem(root, "mqtt_uri");
    const cJSON *mqtt_client_id = cJSON_GetObjectItem(root, "mqtt_client_id");
    const cJSON *mqtt_username = cJSON_GetObjectItem(root, "mqtt_username");
    const cJSON *mqtt_password = cJSON_GetObjectItem(root, "mqtt_password");
    const cJSON *mqtt_keepalive = cJSON_GetObjectItem(root, "mqtt_keepalive");
    const cJSON *mqtt_clean_session = cJSON_GetObjectItem(root, "mqtt_clean_session");
    const cJSON *topics = cJSON_GetObjectItem(root, "topics");
    const cJSON *uart_baud_rate = cJSON_GetObjectItem(root, "uart_baud_rate");
    const cJSON *uart_data_bits = cJSON_GetObjectItem(root, "uart_data_bits");
    const cJSON *uart_stop_bits = cJSON_GetObjectItem(root, "uart_stop_bits");
    const cJSON *uart_parity = cJSON_GetObjectItem(root, "uart_parity");

    esp_err_t err = ESP_OK;
    if (cJSON_IsString(wifi_ssid) && wifi_ssid->valuestring[0] != '\0') {
        err = app_config_set_wifi(wifi_ssid->valuestring,
                                  cJSON_IsString(wifi_password) ? wifi_password->valuestring : "");
    }
    if (err == ESP_OK && cJSON_IsString(mqtt_uri) && mqtt_uri->valuestring[0] != '\0') {
        err = app_config_set_mqtt(mqtt_uri->valuestring,
                                  cJSON_IsString(mqtt_client_id) ? mqtt_client_id->valuestring : "",
                                  cJSON_IsString(mqtt_username) ? mqtt_username->valuestring : "",
                                  cJSON_IsString(mqtt_password) ? mqtt_password->valuestring : "",
                                  cJSON_IsNumber(mqtt_keepalive) ? mqtt_keepalive->valueint : 60,
                                  cJSON_IsNumber(mqtt_clean_session) ? mqtt_clean_session->valueint : 1);
    }
    if (err == ESP_OK && cJSON_IsNumber(uart_baud_rate) && cJSON_IsNumber(uart_data_bits)
        && cJSON_IsNumber(uart_stop_bits) && cJSON_IsNumber(uart_parity)) {
        err = app_config_set_uart(uart_baud_rate->valueint,
                                  uart_data_bits->valueint,
                                  uart_stop_bits->valueint,
                                  uart_parity->valueint);
    }
    if (err == ESP_OK && cJSON_IsArray(topics)) {
        err = app_config_clear_topics();
        int count = cJSON_GetArraySize(topics);
        for (int i = 0; err == ESP_OK && i < count; ++i) {
            cJSON *item = cJSON_GetArrayItem(topics, i);
            if (cJSON_IsString(item) && item->valuestring[0] != '\0') {
                err = app_config_add_topic(item->valuestring, 0);
            }
        }
    }

    cJSON_Delete(root);

    cJSON *resp = cJSON_CreateObject();
    if (err == ESP_OK) {
        cJSON_AddBoolToObject(resp, "ok", true);
        cJSON_AddStringToObject(resp, "message", "配置已保存，设备即将重启");
        char *json = cJSON_PrintUnformatted(resp);
        cJSON_Delete(resp);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
        cJSON_free(json);
        uart_shell_write("+WEB:CONFIG_SAVED\r\n");
        xTaskCreate(delayed_restart_task, "restart_task", 2048, NULL, 5, NULL);
        return ESP_OK;
    }

    cJSON_AddBoolToObject(resp, "ok", false);
    cJSON_AddStringToObject(resp, "message", "配置保存失败");
    char *json = cJSON_PrintUnformatted(resp);
    cJSON_Delete(resp);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    cJSON_free(json);
    return err;
}

esp_err_t web_config_start(void)
{
    if (s_server) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 8;
    config.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    httpd_uri_t root = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = root_get_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t status = {
        .uri = "/api/status",
        .method = HTTP_GET,
        .handler = status_get_handler,
        .user_ctx = NULL,
    };
    // 新增：Wi-Fi 扫描接口
    httpd_uri_t wifi_scan = {
        .uri = "/api/wifi/scan",
        .method = HTTP_GET,
        .handler = wifi_scan_get_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t config_post = {
        .uri = "/api/config",
        .method = HTTP_POST,
        .handler = config_post_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t captive = {
        .uri = "/*",
        .method = HTTP_GET,
        .handler = captive_redirect_handler,
        .user_ctx = NULL,
    };

    httpd_register_uri_handler(s_server, &root);
    httpd_register_uri_handler(s_server, &status);
    httpd_register_uri_handler(s_server, &wifi_scan); // 注册新接口
    httpd_register_uri_handler(s_server, &config_post);
    httpd_register_uri_handler(s_server, &captive);
    ESP_LOGI(TAG, "Web config started with Wi-Fi scan support");
    return ESP_OK;
}

void web_config_stop(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
        ESP_LOGI(TAG, "Web config stopped");
    }
}
