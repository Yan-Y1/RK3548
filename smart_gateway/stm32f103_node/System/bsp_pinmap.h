#ifndef __BSP_PINMAP_H
#define __BSP_PINMAP_H

#include "stm32f10x.h"

/* ================= 硬件引脚映射表 (STM32F103C8T6) ================= */
/*
 * 1. 调试/预留 ZigBee 串口 USART1: PA9(TX), PA10(RX) - 115200 bps
 * 2. WiFi/MQTT (ESP8266) USART3: PB10(TX), PB11(RX) - 115200 bps
 * 3. AHT30 温湿度传感器 (软件I2C): PB0(SCL), PB1(SDA)
 * 4. 光敏传感器 (模拟输出AO): PA7 (ADC1_CH7)
 * 5. 对射式红外光电传感器 (数字输出OUT): PB14 (EXTI14 下降沿中断)
 * 6. LED1 照明灯 (PWM调光): PA0 (TIM2_CH1, 高电平点亮)
 * 7. TB6612 直流电机驱动: PA3(PWMA/TIM2_CH4), PB12(AIN1), PB13(AIN2), STBY 硬件接 3.3V
 * 8. 蜂鸣器模块: PA6 (GPIO推挽输出, 低电平响)
 */

/* AHT30 软件 I2C (PB0=SCL, PB1=SDA) */
#define AHT30_I2C_PORT      GPIOB
#define AHT30_I2C_RCC       RCC_APB2Periph_GPIOB
#define AHT30_SCL_PIN       GPIO_Pin_0
#define AHT30_SDA_PIN       GPIO_Pin_1

/* 光敏传感器 ADC (PA7 = ADC1_CH7; 若遮挡时数值反而变大可改为 1) */
#define LIGHT_PORT          GPIOA
#define LIGHT_RCC           RCC_APB2Periph_GPIOA
#define LIGHT_PIN           GPIO_Pin_7
#define LIGHT_ADC_CH        ADC_Channel_7
#define LIGHT_INVERT        0

/* 对射式红外传感器 (PB14 = EXTI14; 默认未遮挡为低电平=0没人, 遮挡输出高电平=1触发) */
#define BEAM_PORT           GPIOB
#define BEAM_RCC            RCC_APB2Periph_GPIOB
#define BEAM_PIN            GPIO_Pin_14
#define BEAM_PORT_SOURCE    GPIO_PortSourceGPIOB
#define BEAM_PIN_SOURCE     GPIO_PinSource14
#define BEAM_EXTI_LINE      EXTI_Line14
#define BEAM_ACTIVE_LEVEL   1

/* LED1 PWM (PA0 = TIM2_CH1; 高电平点亮=1, 低电平点亮=0) */
#define LED_PORT            GPIOA
#define LED_PIN             GPIO_Pin_0
#define LED_ACTIVE_LEVEL    1

/* TB6612 直流电机驱动 (PA3=PWMA/TIM2_CH4, PB12=AIN1, PB13=AIN2, STBY 硬件接高) */
#define MOTOR_PWM_PORT      GPIOA
#define MOTOR_PWM_PIN       GPIO_Pin_3
#define MOTOR_CTRL_PORT     GPIOB
#define MOTOR_CTRL_RCC      RCC_APB2Periph_GPIOB
#define MOTOR_AIN1_PIN      GPIO_Pin_12
#define MOTOR_AIN2_PIN      GPIO_Pin_13

/* 蜂鸣器模块 (PA6; 低电平触发=0, 高电平触发=1) */
#define BUZZER_PORT         GPIOA
#define BUZZER_RCC          RCC_APB2Periph_GPIOA
#define BUZZER_PIN          GPIO_Pin_6
#define BUZZER_ACTIVE_LEVEL 0

/* ================= WiFi 与 MQTT 默认参数 ================= */
#define WIFI_SSID           ""
#define WIFI_PASSWORD       ""
#define MQTT_BROKER_IP      ""
#define MQTT_BROKER_PORT    1883
#define MQTT_CLIENT_ID      "STM32_Node_01"
#define MQTT_USERNAME       ""
#define MQTT_PASSWORD       ""
#define MQTT_TOPIC_UP       "smart_gateway/sensor/up"
#define MQTT_TOPIC_DOWN     "smart_gateway/ctrl/down"

/* 启用/禁用 ESP8266 MQTT (USART3 PB10/PB11) */
#define ENABLE_ESP8266_MQTT 1

/* 启用/禁用 ZigBee (USART1 PA9/PA10，与 RK3568 DL-30 透传通信) */
#define ENABLE_ZIGBEE_UART1 1

#endif /* __BSP_PINMAP_H */
