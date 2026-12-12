#ifndef __AHT30_H
#define __AHT30_H

#include <stdint.h>

/* 初始化 AHT30 (返回 0 成功) */
uint8_t AHT30_Init(void);
/* 读取温湿度 (返回 0 成功, 非 0 失败) */
uint8_t AHT30_ReadData(float *temp, float *humi);

#endif /* __AHT30_H */
