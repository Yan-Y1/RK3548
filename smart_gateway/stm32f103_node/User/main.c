#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#include "bsp_pinmap.h"
#include "delay.h"
#include "usart_comm.h"
#include "aht30.h"
#include "sensors.h"
#include "actuators.h"
#include "esp8266_mqtt.h"
#include "protocol.h"

#include <stdio.h>
#include <string.h>

static DeviceState_t g_state = {
    .temp = 25.0f,
    .humi = 50.0f,
    .light = 300,
    .ir = 0,
    .led_on = 0,
    .led_bri = 60,
    .motor_on = 0,
    .motor_spd = 50,
    .motor_dir = 1,
    .buzzer = 0
};

static SemaphoreHandle_t g_state_mutex = NULL;

static void ApplyActuatorsSafe(void)
{
    DeviceState_t copy;
    xSemaphoreTake(g_state_mutex, portMAX_DELAY);
    copy = g_state;
    xSemaphoreGive(g_state_mutex);

    Actuator_SetLED(copy.led_on, copy.led_bri);
    Actuator_SetMotor(copy.motor_on, copy.motor_spd, copy.motor_dir);
    Actuator_SetBuzzer(copy.buzzer);
}

/* 任务1：周期采集 AHT30 温湿度、光敏强度、对射式传感器 */
static void Task_SensorAcquire(void *arg)
{
    float t = 0.0f, h = 0.0f;
    uint16_t lux = 0;
    uint8_t ir = 0;
    (void)arg;

    for (;;) {
        if (AHT30_ReadData(&t, &h) == 0) {
            xSemaphoreTake(g_state_mutex, portMAX_DELAY);
            g_state.temp = t;
            g_state.humi = h;
            xSemaphoreGive(g_state_mutex);
        }

        lux = Sensor_ReadLightLux();
        ir  = Sensor_ReadIR();

        xSemaphoreTake(g_state_mutex, portMAX_DELAY);
        g_state.light = lux;
        g_state.ir = ir;
        xSemaphoreGive(g_state_mutex);

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* 任务2：ZigBee (DL-30 模块A，预留 USART1 PA9/PA10) 双向通信与上报 */
static void Task_ZigBeeComm(void *arg)
{
#if ENABLE_ZIGBEE_UART1
    char rx_line[ZIGBEE_RX_BUF_SIZE];
    char tx_json[256];
    TickType_t last_pub = 0;
#endif
    (void)arg;

    for (;;) {
#if ENABLE_ZIGBEE_UART1
        /* 检查来自上位机 ZigBee 的下行控制指令 */
        if (ZigBee_ReadLine(rx_line, sizeof(rx_line))) {
            xSemaphoreTake(g_state_mutex, portMAX_DELAY);
            if (Protocol_ParseControlJson(rx_line, &g_state)) {
                xSemaphoreGive(g_state_mutex);
                ApplyActuatorsSafe();
            } else {
                xSemaphoreGive(g_state_mutex);
            }
        }

        /* 每 1500ms 通过 ZigBee 上报一次传感器数据 (末尾带 \r\n) */
        if ((xTaskGetTickCount() - last_pub) >= pdMS_TO_TICKS(1500)) {
            last_pub = xTaskGetTickCount();
            xSemaphoreTake(g_state_mutex, portMAX_DELAY);
            Protocol_BuildSensorJson(&g_state, tx_json, sizeof(tx_json));
            xSemaphoreGive(g_state_mutex);

            ZigBee_SendLine(tx_json);
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* 任务3：ESP8266 MQTT 通信任务 */
static void Task_MqttComm(void *arg)
{
#if ENABLE_ESP8266_MQTT
    char rx_json[256];
    char tx_json[256];
    TickType_t last_pub = 0;
#endif
    (void)arg;

#if ENABLE_ESP8266_MQTT
    vTaskDelay(pdMS_TO_TICKS(1500));
    ESP8266_ConnectWiFiAndMQTT();
#endif

    for (;;) {
#if ENABLE_ESP8266_MQTT
        if (!ESP8266_IsConnected()) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            ESP8266_ConnectWiFiAndMQTT();
            continue;
        }

        {
            uint8_t state_dirty = 0;
            while (ESP8266_PollIncomingMsg(rx_json, sizeof(rx_json))) {
                printf("[MQTT RX] %s\r\n", rx_json);
                xSemaphoreTake(g_state_mutex, portMAX_DELAY);
                if (Protocol_ParseControlJson(rx_json, &g_state)) {
                    xSemaphoreGive(g_state_mutex);
                    ApplyActuatorsSafe();
                    state_dirty = 1;
                } else {
                    xSemaphoreGive(g_state_mutex);
                }
            }

            if (state_dirty || (xTaskGetTickCount() - last_pub) >= pdMS_TO_TICKS(2000)) {
                last_pub = xTaskGetTickCount();
                xSemaphoreTake(g_state_mutex, portMAX_DELAY);
                Protocol_BuildSensorJson(&g_state, tx_json, sizeof(tx_json));
                xSemaphoreGive(g_state_mutex);

                ESP8266_PublishRaw(MQTT_TOPIC_UP, tx_json);
            }
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* 任务4：本地调试状态输出与执行器刷新 */
static void Task_Monitor(void *arg)
{
    DeviceState_t snap;
    (void)arg;

    for (;;) {
        ApplyActuatorsSafe();

        xSemaphoreTake(g_state_mutex, portMAX_DELAY);
        snap = g_state;
        xSemaphoreGive(g_state_mutex);

        printf("[NODE] T=%.1fC H=%.1f%% L=%uLux IR=%u | LED=%u(%u%%) MOT=%u(%u%%,dir=%u) BUZ=%u\r\n",
               snap.temp, snap.humi, snap.light, snap.ir,
               snap.led_on, snap.led_bri, snap.motor_on, snap.motor_spd, snap.motor_dir, snap.buzzer);

        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);
    Delay_Init();

#if ENABLE_ZIGBEE_UART1
    USART2_ZigBee_Init(115200);
#else
    USART1_Debug_Init(115200);
#endif
    USART3_ESP8266_Init(115200);

    Sensors_Init();
    Actuators_Init();

    printf("\r\n=== STM32F103 + FreeRTOS Smart Node Boot ===\r\n");

    g_state_mutex = xSemaphoreCreateMutex();
    if (g_state_mutex != NULL) {
        xTaskCreate(Task_SensorAcquire, "Sensor",   256, NULL, 3, NULL);
        xTaskCreate(Task_ZigBeeComm,    "ZigBee",   384, NULL, 3, NULL);
        xTaskCreate(Task_MqttComm,      "MQTT",     512, NULL, 2, NULL);
        xTaskCreate(Task_Monitor,       "Monitor",  256, NULL, 1, NULL);

        vTaskStartScheduler();
    }

    while (1) {
    }
}
