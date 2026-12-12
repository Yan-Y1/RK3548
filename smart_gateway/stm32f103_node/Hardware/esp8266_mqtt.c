#include "esp8266_mqtt.h"
#include "bsp_pinmap.h"
#include "usart_comm.h"
#include "delay.h"
#include <stdio.h>
#include <string.h>

#define MQTT_RX_QUEUE_CAP  8
#define MQTT_RX_ITEM_SIZE  256

static uint8_t s_wifi_connected = 0;
static uint8_t s_mqtt_connected = 0;

static char s_sub_queue[MQTT_RX_QUEUE_CAP][MQTT_RX_ITEM_SIZE];
static uint8_t s_q_head = 0;
static uint8_t s_q_tail = 0;
static uint8_t s_q_count = 0;

static void SubQueue_Push(const char *json, uint16_t len)
{
    uint16_t copy_len = len;
    if (copy_len >= MQTT_RX_ITEM_SIZE) {
        copy_len = MQTT_RX_ITEM_SIZE - 1;
    }
    if (s_q_count == MQTT_RX_QUEUE_CAP) {
        /* 队列满时丢弃最旧指令，确保最新开关状态不会丢失 */
        s_q_head = (uint8_t)((s_q_head + 1U) % MQTT_RX_QUEUE_CAP);
        s_q_count--;
    }
    memcpy(s_sub_queue[s_q_tail], json, copy_len);
    s_sub_queue[s_q_tail][copy_len] = '\0';
    s_q_tail = (uint8_t)((s_q_tail + 1U) % MQTT_RX_QUEUE_CAP);
    s_q_count++;
}

static uint8_t SubQueue_Pop(char *out_json, uint16_t max_len)
{
    uint16_t copy_len;
    if (s_q_count == 0) {
        return 0;
    }
    copy_len = (uint16_t)strlen(s_sub_queue[s_q_head]);
    if (copy_len >= max_len) {
        copy_len = max_len - 1;
    }
    memcpy(out_json, s_sub_queue[s_q_head], copy_len);
    out_json[copy_len] = '\0';
    s_q_head = (uint8_t)((s_q_head + 1U) % MQTT_RX_QUEUE_CAP);
    s_q_count--;
    return 1;
}

/* 从 USART3 接收缓冲中无损提取所有完整的 +MQTTSUBRECV JSON 帧并压入队列 */
static void ESP_HarvestSubMsgs(void)
{
    for (;;) {
        const char *buf = ESP_GetRxBuffer();
        const char *tag = strstr(buf, "+MQTTSUBRECV:");
        const char *brace;
        const char *p;
        int depth = 0;
        uint16_t len;

        if (strstr(buf, "+MQTTDISCONNECTED") != NULL) {
            s_mqtt_connected = 0;
        }

        if (!tag) {
            len = ESP_GetRxLength();
            if (len >= ESP_RX_BUF_SIZE - 32U) {
                /* 防止非 JSON 噪声把 512B 缓冲塞满导致后续串口字节丢弃 */
                ESP_ConsumeRxBytes((uint16_t)(len - 32U));
            }
            break;
        }

        if (tag > buf) {
            ESP_ConsumeRxBytes((uint16_t)(tag - buf));
            continue;
        }

        brace = strchr(tag, '{');
        if (!brace) {
            if (ESP_GetRxLength() >= ESP_RX_BUF_SIZE - 16U) {
                ESP_ConsumeRxBytes(13U); /* 跳过损坏的 "+MQTTSUBRECV:" 头 */
                continue;
            }
            break;
        }

        p = brace;
        while (*p) {
            if (*p == '{') {
                depth++;
            } else if (*p == '}') {
                depth--;
                if (depth == 0) {
                    break;
                }
            }
            p++;
        }

        if (*p != '}' || depth != 0) {
            /* 半包仍在接收中；若缓冲已满则丢弃异常半包防止卡死 */
            if (ESP_GetRxLength() >= ESP_RX_BUF_SIZE - 8U) {
                ESP_ConsumeRxBytes((uint16_t)(brace - buf + 1U));
                continue;
            }
            break;
        }

        SubQueue_Push(brace, (uint16_t)(p - brace + 1));
        ESP_ConsumeRxBytes((uint16_t)(p - buf + 1));
    }
}

static void ESP_PrintRxSummary(const char *prefix)
{
    const char *raw = ESP_GetRxBuffer();
    char line[128];
    uint16_t i = 0;

    while (*raw && i < sizeof(line) - 1) {
        char ch = *raw++;
        if (ch == '\r' || ch == '\n') {
            if (i > 0 && line[i - 1] != ' ') {
                line[i++] = ' ';
            }
        } else {
            line[i++] = ch;
        }
    }
    while (i > 0 && line[i - 1] == ' ') {
        i--;
    }
    line[i] = '\0';
    printf("%s (%s)\r\n", prefix, (i > 0) ? line : "no response");
}

static uint8_t ESP_SendCmdWait(const char *cmd, const char *ack, uint32_t timeout_ms)
{
    uint32_t elapsed = 0;
    ESP_HarvestSubMsgs();
    ESP_ClearRxBuffer();
    USART_SendString(USART3, cmd);
    USART_SendString(USART3, "\r\n");

    while (elapsed < timeout_ms) {
        const char *buf = ESP_GetRxBuffer();
        if (strstr(buf, ack) != NULL) {
            return 1;
        }
        if (strstr(buf, "ERROR\r\n") != NULL) {
            return 0;
        }
        Delay_ms(20);
        elapsed += 20;
    }
    return 0;
}

uint8_t ESP8266_ConnectWiFiAndMQTT(void)
{
    char cmd[192];
    s_mqtt_connected = 0;

    if (!ESP_SendCmdWait("AT", "OK", 1000)) {
        printf("[ESP8266] AT no response\r\n");
        s_wifi_connected = 0;
        return 0;
    }
    ESP_SendCmdWait("ATE0", "OK", 500);

    if (s_wifi_connected) {
        if (!ESP_SendCmdWait("AT+CWJAP?", "OK", 1000) ||
            strstr(ESP_GetRxBuffer(), WIFI_SSID) == NULL) {
            s_wifi_connected = 0;
        }
    }

    if (!s_wifi_connected) {
        ESP_SendCmdWait("AT+CWMODE=1", "OK", 1000);

        snprintf(cmd, sizeof(cmd), "AT+CWJAP=\"%s\",\"%s\"", WIFI_SSID, WIFI_PASSWORD);
        if (!ESP_SendCmdWait(cmd, "WIFI GOT IP", 20000)) {
            ESP_PrintRxSummary("[ESP8266] WiFi connect failed");
            return 0;
        }
        Delay_ms(300);
        s_wifi_connected = 1;

        ESP_SendCmdWait("AT+CIFSR", "OK", 1000);
        ESP_PrintRxSummary("[ESP8266] WiFi connected");
    }

    ESP_SendCmdWait("AT+MQTTCLEAN=0", "OK", 300);
    Delay_ms(100);

    snprintf(cmd, sizeof(cmd),
             "AT+MQTTUSERCFG=0,1,\"%s\",\"%s\",\"%s\",0,0,\"\"",
             MQTT_CLIENT_ID, MQTT_USERNAME, MQTT_PASSWORD);
    if (!ESP_SendCmdWait(cmd, "OK", 2000)) {
        ESP_PrintRxSummary("[ESP8266] MQTTUSERCFG failed");
        return 0;
    }

    snprintf(cmd, sizeof(cmd),
             "AT+MQTTCONN=0,\"%s\",%d,0",
             MQTT_BROKER_IP, MQTT_BROKER_PORT);
    if (!ESP_SendCmdWait(cmd, "+MQTTCONNECTED", 10000)) {
        ESP_PrintRxSummary("[ESP8266] MQTTCONN failed");
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MQTTSUB=0,\"%s\",1", MQTT_TOPIC_DOWN);
    if (!ESP_SendCmdWait(cmd, "OK", 2000)) {
        ESP_PrintRxSummary("[ESP8266] MQTTSUB failed");
        return 0;
    }

    s_mqtt_connected = 1;
    printf("[ESP8266] Connected to MQTT broker %s:%d\r\n", MQTT_BROKER_IP, MQTT_BROKER_PORT);
    return 1;
}

uint8_t ESP8266_PublishRaw(const char *topic, const char *payload)
{
    char cmd[128];
    uint16_t len = (uint16_t)strlen(payload);
    if (!s_mqtt_connected || len == 0) {
        return 0;
    }

    ESP_HarvestSubMsgs();
    snprintf(cmd, sizeof(cmd), "AT+MQTTPUBRAW=0,\"%s\",%u,1,0", topic, len);
    if (!ESP_SendCmdWait(cmd, ">", 1500)) {
        ESP_HarvestSubMsgs();
        s_mqtt_connected = 0;
        return 0;
    }

    ESP_HarvestSubMsgs();
    ESP_ClearRxBuffer();
    USART_SendBytes(USART3, (const uint8_t *)payload, len);
    {
        uint32_t elapsed = 0;
        while (elapsed < 2000) {
            const char *buf;
            ESP_HarvestSubMsgs();
            buf = ESP_GetRxBuffer();
            if (strstr(buf, "+MQTTPUB:OK") != NULL ||
                strstr(buf, "\r\nOK") != NULL ||
                strncmp(buf, "OK", 2) == 0) {
                ESP_ClearRxBuffer();
                return 1;
            }
            if (strstr(buf, "ERROR") != NULL || strstr(buf, "+MQTTDISCONNECTED") != NULL) {
                s_mqtt_connected = 0;
                return 0;
            }
            Delay_ms(20);
            elapsed += 20;
        }
    }
    ESP_HarvestSubMsgs();
    return 0;
}

uint8_t ESP8266_PollIncomingMsg(char *out_json, uint16_t max_len)
{
    ESP_HarvestSubMsgs();
    return SubQueue_Pop(out_json, max_len);
}

uint8_t ESP8266_IsConnected(void)
{
    return s_mqtt_connected;
}
