#include "usart_comm.h"
#include "bsp_pinmap.h"
#include <stdio.h>
#include <string.h>

static volatile char s_zigbee_buf[ZIGBEE_RX_BUF_SIZE];
static volatile uint16_t s_zigbee_len = 0;
static volatile uint8_t s_zigbee_line_ready = 0;

static volatile char s_esp_buf[ESP_RX_BUF_SIZE];
static volatile uint16_t s_esp_len = 0;

/* 重定向 printf 到 USART1；启用 ZigBee UART1 时静默调试输出以免干扰 JSON 透传 */
int fputc(int ch, FILE *f)
{
    (void)f;
#if !ENABLE_ZIGBEE_UART1
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET);
    USART_SendData(USART1, (uint8_t)ch);
#else
    (void)ch;
#endif
    return ch;
}

void USART1_Debug_Init(uint32_t baud)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef usart;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_9;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    usart.USART_BaudRate = baud;
    usart.USART_WordLength = USART_WordLength_8b;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART1, &usart);
    USART_Cmd(USART1, ENABLE);
}

/* 预留：ZigBee A 使用 USART1 (PA9/PA10)，释放 PA2/PA3 给 TIM2_CH4 电机 PWM */
void USART2_ZigBee_Init(uint32_t baud)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef nvic;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_9;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);

    usart.USART_BaudRate = baud;
    usart.USART_WordLength = USART_WordLength_8b;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART1, &usart);

    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

    nvic.NVIC_IRQChannel = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(USART1, ENABLE);
}

void USART3_ESP8266_Init(uint32_t baud)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef nvic;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    gpio.GPIO_Pin = GPIO_Pin_11;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &gpio);

    usart.USART_BaudRate = baud;
    usart.USART_WordLength = USART_WordLength_8b;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART3, &usart);

    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);

    nvic.NVIC_IRQChannel = USART3_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(USART3, ENABLE);
}

void USART_SendString(USART_TypeDef *USARTx, const char *str)
{
    while (*str) {
        while (USART_GetFlagStatus(USARTx, USART_FLAG_TXE) == RESET);
        USART_SendData(USARTx, (uint8_t)(*str++));
    }
}

void USART_SendBytes(USART_TypeDef *USARTx, const uint8_t *buf, uint16_t len)
{
    uint16_t i;
    for (i = 0; i < len; i++) {
        while (USART_GetFlagStatus(USARTx, USART_FLAG_TXE) == RESET);
        USART_SendData(USARTx, buf[i]);
    }
}

/* 注意：DL-30 资料要求发送的消息必须带有换行符 (改用 USART1 PA9/PA10) */
void ZigBee_SendLine(const char *json_str)
{
    USART_SendString(USART1, json_str);
    USART_SendString(USART1, "\r\n");
}

uint8_t ZigBee_ReadLine(char *out_buf, uint16_t max_len)
{
    uint16_t copy_len;
    if (!s_zigbee_line_ready) {
        return 0;
    }

    __disable_irq();
    copy_len = s_zigbee_len;
    if (copy_len >= max_len) {
        copy_len = max_len - 1;
    }
    memcpy(out_buf, (const void *)s_zigbee_buf, copy_len);
    out_buf[copy_len] = '\0';
    s_zigbee_len = 0;
    s_zigbee_line_ready = 0;
    __enable_irq();

    return 1;
}

uint16_t ESP_GetRxLength(void)
{
    return s_esp_len;
}

const char *ESP_GetRxBuffer(void)
{
    return (const char *)s_esp_buf;
}

void ESP_ClearRxBuffer(void)
{
    __disable_irq();
    s_esp_len = 0;
    s_esp_buf[0] = '\0';
    __enable_irq();
}

void ESP_ConsumeRxBytes(uint16_t count)
{
    __disable_irq();
    if (count >= s_esp_len) {
        s_esp_len = 0;
        s_esp_buf[0] = '\0';
    } else if (count > 0) {
        uint16_t remain = s_esp_len - count;
        memmove((void *)s_esp_buf, (const void *)(s_esp_buf + count), remain);
        s_esp_len = remain;
        s_esp_buf[s_esp_len] = '\0';
    }
    __enable_irq();
}

void USART1_IRQHandler(void)
{
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
    }
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        char ch = (char)USART_ReceiveData(USART1);
        if (!s_zigbee_line_ready) {
            if (ch == '\n') {
                if (s_zigbee_len > 0) {
                    s_zigbee_buf[s_zigbee_len] = '\0';
                    s_zigbee_line_ready = 1;
                }
            } else if (ch != '\r') {
                if (s_zigbee_len < ZIGBEE_RX_BUF_SIZE - 1) {
                    s_zigbee_buf[s_zigbee_len++] = ch;
                } else {
                    s_zigbee_len = 0;
                }
            }
        }
        USART_ClearITPendingBit(USART1, USART_IT_RXNE);
    }
}

void USART3_IRQHandler(void)
{
    if (USART_GetFlagStatus(USART3, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART3);
    }
    if (USART_GetITStatus(USART3, USART_IT_RXNE) != RESET) {
        char ch = (char)USART_ReceiveData(USART3);
        if (s_esp_len < ESP_RX_BUF_SIZE - 1) {
            s_esp_buf[s_esp_len++] = ch;
            s_esp_buf[s_esp_len] = '\0';
        }
        USART_ClearITPendingBit(USART3, USART_IT_RXNE);
    }
}
