# ESP-IDF MQTT 透传固件（AT + AP Web 配网）

这是一个基于 **ESP-IDF** 的 MQTT 透传固件工程，满足以下需求：

- 通过 **AT 指令** 连接 Wi-Fi、配置 MQTT、连接 MQTT、订阅主题、发布消息、复位、恢复出厂、查询/清空订阅主题、设置串口参数。
- 通过 **SoftAP + HTTP Web 页面** 完成 Wi-Fi 与 MQTT 参数配网。
- 用户可以直接从串口收到已订阅主题的 MQTT 消息。
- 配置保存到 **NVS**，重启后自动恢复。

## 1. 工程特性

- 默认行为
  - 若未配置 Wi-Fi：启动 SoftAP 配网页面。
  - 若已配置 Wi-Fi：自动连接路由器。
  - 若已配置 MQTT 且 Wi-Fi 联网成功：自动连接 MQTT Broker。
  - 已保存的订阅主题在 MQTT 连接成功后自动重新订阅。
- 串口输出 MQTT 下行消息格式：

```text
+MQTTRX:<topic_len>,<payload_len>
<topic>
<payload>
```

示例：

```text
+MQTTRX:12,5
home/light/cmd
ON_01
```

## 2. 默认配网信息

当设备未配置 Wi-Fi，或者恢复出厂后，会启动 AP：

- SSID: `ESP-MQTT-XXXX`
- Password: `12345678`
- Web 地址: `http://192.168.4.1`

其中 `XXXX` 为 MAC 地址后两字节。

## 3. AT 指令

### 3.1 基础

```text
AT
AT+RST
AT+RESTORE
AT+HELP
```

### 3.2 Wi-Fi

```text
AT+WIFICONN="ssid","password"
AT+WIFIDISCONN
AT+WIFISTATUS?
```

### 3.3 MQTT

```text
AT+MQTTCFG="mqtt://broker:1883","client_id","username","password",60,1
AT+MQTTCONN
AT+MQTTDISC
AT+MQTTSTATUS?
AT+MQTTPUB="topic","payload",0,0
AT+MQTTSUB="topic",0
AT+MQTTUNSUB="topic"
AT+MQTTSUBLIST?
AT+MQTTCLEAR
```

### 3.4 串口

```text
AT+UARTCFG=115200,8,1,0
AT+UARTCFG?
```

参数说明：

- `AT+MQTTCFG`：
  - `uri`：如 `mqtt://192.168.1.100:1883`
  - `client_id`：客户端 ID
  - `username` / `password`：可为空字符串
  - `keepalive`：保活秒数
  - `clean_session`：1=开启，0=关闭
- `AT+MQTTPUB`：
  - `qos`：0/1/2
  - `retain`：0/1
- `AT+MQTTSUB`：
  - `qos`：0/1/2
- `AT+UARTCFG`：
  - `baudrate,data_bits,stop_bits,parity`
  - `data_bits`: 5/6/7/8
  - `stop_bits`: 1/2
  - `parity`: 0=None, 1=Odd, 2=Even

## 4. 常用返回格式

成功：

```text
OK
```

失败：

```text
ERROR:<reason>
```

状态示例：

```text
+WIFISTATUS:CONNECTED,192.168.1.23
+MQTTSTATUS:CONNECTED
+MQTTSUBLIST:2
0,"home/light/cmd",0
1,"home/fan/cmd",1
+UARTCFG:115200,8,1,0
```

## 5. 编译方法

建议使用 **ESP-IDF v5.5.x**。

```bash
idf.py set-target esp32
idf.py build
```

刷写与监视：

```bash
idf.py -p /dev/ttyUSB0 flash monitor
```

若你是 ESP32-C3 / S3 / C2，可改成：

```bash
idf.py set-target esp32c3
# 或 esp32s3 / esp32c2
idf.py build
```

## 6. Web 配网页面说明

访问 `http://192.168.4.1`，可配置：

- Wi-Fi SSID / Password
- MQTT URI / Client ID / Username / Password
- Keepalive / Clean Session
- 订阅主题列表（每行一个主题）
- 串口波特率 / 数据位 / 停止位 / 校验位

点击保存后，会写入 NVS 并自动重启。

## 7. 目录结构

```text
mqtt_passthrough_at/
├── CMakeLists.txt
├── README.md
└── main/
    ├── CMakeLists.txt
    ├── app_config.c
    ├── app_config.h
    ├── app_main.c
    ├── at_cmd.c
    ├── at_cmd.h
    ├── mqtt_bridge.c
    ├── mqtt_bridge.h
    ├── uart_shell.c
    ├── uart_shell.h
    ├── web_config.c
    ├── web_config.h
    ├── wifi_manager.c
    └── wifi_manager.h
```

## 8. 建议

- 若用于量产，建议：
  - 增加 MQTT TLS 证书配置；
  - 给 Web 配网页增加登录密码；
  - 给订阅下行消息增加二进制透传模式；
  - 给 AT 指令增加更多状态查询与日志等级控制。

