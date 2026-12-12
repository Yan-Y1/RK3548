#ifndef __ESP8266_MQTT_H
#define __ESP8266_MQTT_H

#include <stdint.h>

uint8_t ESP8266_ConnectWiFiAndMQTT(void);
uint8_t ESP8266_PublishRaw(const char *topic, const char *payload);
/* 检查是否收到 +MQTTSUBRECV 下行控制消息，返回 1 表示提取出一条 JSON */
uint8_t ESP8266_PollIncomingMsg(char *out_json, uint16_t max_len);
uint8_t ESP8266_IsConnected(void);

#endif /* __ESP8266_MQTT_H */
