#ifndef __USART_COMM_H
#define __USART_COMM_H

#include "stm32f10x.h"
#include <stdint.h>

#define ZIGBEE_RX_BUF_SIZE  256
#define ESP_RX_BUF_SIZE     512

void USART1_Debug_Init(uint32_t baud);
void USART2_ZigBee_Init(uint32_t baud);
void USART3_ESP8266_Init(uint32_t baud);

void USART_SendString(USART_TypeDef *USARTx, const char *str);
void USART_SendBytes(USART_TypeDef *USARTx, const uint8_t *buf, uint16_t len);

/* ZigBee 行接收接口 (以 '\n' 结尾) */
uint8_t ZigBee_ReadLine(char *out_buf, uint16_t max_len);
void ZigBee_SendLine(const char *json_str);

/* ESP8266 接收缓冲接口 */
uint16_t ESP_GetRxLength(void);
const char *ESP_GetRxBuffer(void);
void ESP_ClearRxBuffer(void);
void ESP_ConsumeRxBytes(uint16_t count);

#endif /* __USART_COMM_H */
