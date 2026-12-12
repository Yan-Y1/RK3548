#ifndef __SOFT_I2C_H
#define __SOFT_I2C_H

#include <stdint.h>

void SoftI2C_Init(void);
void SoftI2C_Start(void);
void SoftI2C_Stop(void);
uint8_t SoftI2C_SendByte(uint8_t byte);
uint8_t SoftI2C_ReceiveByte(uint8_t ack);

#endif /* __SOFT_I2C_H */
