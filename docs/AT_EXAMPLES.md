# AT 指令使用示例

## 1. 配置并连接 Wi-Fi

```text
AT+WIFICONN="YourWiFi","12345678"
```

查询状态：

```text
AT+WIFISTATUS?
```

## 2. 配置 MQTT

```text
AT+MQTTCFG="mqtt://192.168.1.10:1883","esp32-node-01","user","pass",60,1
```

连接 MQTT：

```text
AT+MQTTCONN
```

查询 MQTT 状态：

```text
AT+MQTTSTATUS?
```

## 3. 订阅主题

```text
AT+MQTTSUB="home/light/cmd",0
AT+MQTTSUB="home/fan/cmd",1
```

查看已订阅主题：

```text
AT+MQTTSUBLIST?
```

## 4. 发布主题

```text
AT+MQTTPUB="home/light/state","ON",0,0
AT+MQTTPUB="home/fan/state","75",1,0
```

## 5. 串口接收 MQTT 下行示例

当 Broker 向已订阅主题下发消息时，串口输出类似：

```text
+MQTTRX:14,2
home/light/cmd
ON
```

## 6. 修改串口参数

```text
AT+UARTCFG=9600,8,1,0
AT+UARTCFG?
```

## 7. 清空订阅主题

```text
AT+MQTTCLEAR
```

## 8. 恢复出厂

```text
AT+RESTORE
```

恢复出厂后，设备会重启并重新进入 AP Web 配网模式。
