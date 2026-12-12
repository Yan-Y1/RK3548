#include "soft_i2c.h"
#include "bsp_pinmap.h"
#include "delay.h"

#define SCL_H() GPIO_SetBits(AHT30_I2C_PORT, AHT30_SCL_PIN)
#define SCL_L() GPIO_ResetBits(AHT30_I2C_PORT, AHT30_SCL_PIN)
#define SDA_H() GPIO_SetBits(AHT30_I2C_PORT, AHT30_SDA_PIN)
#define SDA_L() GPIO_ResetBits(AHT30_I2C_PORT, AHT30_SDA_PIN)
#define SDA_READ() GPIO_ReadInputDataBit(AHT30_I2C_PORT, AHT30_SDA_PIN)

void SoftI2C_Init(void)
{
    GPIO_InitTypeDef gpio;
    RCC_APB2PeriphClockCmd(AHT30_I2C_RCC, ENABLE);

    /* 开漏输出，外接上拉电阻 (多数 AHT30 模块已板载 4.7k/10k 上拉) */
    gpio.GPIO_Pin = AHT30_SCL_PIN | AHT30_SDA_PIN;
    gpio.GPIO_Mode = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(AHT30_I2C_PORT, &gpio);

    SCL_H();
    SDA_H();
}

void SoftI2C_Start(void)
{
    SDA_H();
    SCL_H();
    Delay_us(5);
    SDA_L();
    Delay_us(5);
    SCL_L();
    Delay_us(5);
}

void SoftI2C_Stop(void)
{
    SDA_L();
    SCL_H();
    Delay_us(5);
    SDA_H();
    Delay_us(5);
}

/* 返回 0 表示收到 ACK，1 表示 NACK */
uint8_t SoftI2C_SendByte(uint8_t byte)
{
    uint8_t i, ack;
    for (i = 0; i < 8; i++) {
        if (byte & 0x80) {
            SDA_H();
        } else {
            SDA_L();
        }
        Delay_us(4);
        SCL_H();
        Delay_us(5);
        SCL_L();
        Delay_us(2);
        byte <<= 1;
    }

    SDA_H(); /* 释放 SDA 等待从机 ACK */
    Delay_us(4);
    SCL_H();
    Delay_us(5);
    ack = (SDA_READ() == Bit_SET) ? 1 : 0;
    SCL_L();
    Delay_us(2);
    return ack;
}

uint8_t SoftI2C_ReceiveByte(uint8_t ack)
{
    uint8_t i, byte = 0;
    SDA_H();
    for (i = 0; i < 8; i++) {
        byte <<= 1;
        SCL_H();
        Delay_us(5);
        if (SDA_READ() == Bit_SET) {
            byte |= 0x01;
        }
        SCL_L();
        Delay_us(4);
    }

    if (ack) {
        SDA_L(); /* ACK */
    } else {
        SDA_H(); /* NACK */
    }
    Delay_us(4);
    SCL_H();
    Delay_us(5);
    SCL_L();
    SDA_H();
    return byte;
}
