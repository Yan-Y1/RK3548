#include "aht30.h"
#include "soft_i2c.h"
#include "delay.h"

#define AHT30_ADDR_W 0x70
#define AHT30_ADDR_R 0x71

static uint8_t AHT30_ReadStatus(uint8_t *status)
{
    SoftI2C_Start();
    if (SoftI2C_SendByte(AHT30_ADDR_R) != 0) {
        SoftI2C_Stop();
        return 1;
    }
    *status = SoftI2C_ReceiveByte(0);
    SoftI2C_Stop();
    return 0;
}

static uint8_t AHT30_CalcCRC8(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0xFF;
    uint8_t i, j;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (j = 0; j < 8; j++) {
            if (crc & 0x80) {
                crc = (uint8_t)((crc << 1) ^ 0x31);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

uint8_t AHT30_Init(void)
{
    uint8_t status = 0;
    SoftI2C_Init();
    Delay_ms(45);

    if (AHT30_ReadStatus(&status) != 0) {
        return 1;
    }

    /* 检查校准使能位 Bit3，未校准时发送 0xBE 初始化命令 */
    if ((status & 0x08) == 0) {
        SoftI2C_Start();
        SoftI2C_SendByte(AHT30_ADDR_W);
        SoftI2C_SendByte(0xBE);
        SoftI2C_SendByte(0x08);
        SoftI2C_SendByte(0x00);
        SoftI2C_Stop();
        Delay_ms(15);
    }
    return 0;
}

uint8_t AHT30_ReadData(float *temp, float *humi)
{
    uint8_t buf[7];
    uint8_t i;
    uint8_t retry = 0;
    uint32_t raw_h, raw_t;

    /* 1. 触发测量: 0xAC 0x33 0x00 */
    SoftI2C_Start();
    if (SoftI2C_SendByte(AHT30_ADDR_W) != 0) {
        SoftI2C_Stop();
        return 1;
    }
    SoftI2C_SendByte(0xAC);
    SoftI2C_SendByte(0x33);
    SoftI2C_SendByte(0x00);
    SoftI2C_Stop();

    /* 2. 等待转换完成 (~80ms) */
    Delay_ms(80);

    /* 3. 读取 7 字节 (Status + 5 字节温湿度 + 1 字节 CRC8) */
    do {
        SoftI2C_Start();
        if (SoftI2C_SendByte(AHT30_ADDR_R) != 0) {
            SoftI2C_Stop();
            return 2;
        }
        for (i = 0; i < 6; i++) {
            buf[i] = SoftI2C_ReceiveByte(1);
        }
        buf[6] = SoftI2C_ReceiveByte(0);
        SoftI2C_Stop();

        if ((buf[0] & 0x80) == 0) {
            break;
        }
        Delay_ms(10);
    } while (++retry < 10);

    if (buf[0] & 0x80) {
        return 3; /* 忙超时 */
    }

    if (AHT30_CalcCRC8(buf, 6) != buf[6]) {
        return 4; /* CRC 校验失败 */
    }

    raw_h = ((uint32_t)buf[1] << 12) | ((uint32_t)buf[2] << 4) | ((uint32_t)(buf[3] >> 4));
    raw_t = (((uint32_t)buf[3] & 0x0F) << 16) | ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];

    *humi = ((float)raw_h / 1048576.0f) * 100.0f;
    *temp = ((float)raw_t / 1048576.0f) * 200.0f - 50.0f;
    return 0;
}
