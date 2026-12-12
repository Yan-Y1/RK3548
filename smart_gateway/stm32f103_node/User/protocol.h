#ifndef __PROTOCOL_H
#define __PROTOCOL_H

#include <stdint.h>

typedef struct {
    float    temp;       /* 温度 °C */
    float    humi;       /* 湿度 %RH */
    uint16_t light;      /* 光照强度 Lux */
    uint8_t  ir;         /* 红外状态: 0=正常, 1=触发 */

    uint8_t  led_on;     /* LED开关: 0/1 */
    uint8_t  led_bri;    /* LED亮度: 0~100 */
    uint8_t  motor_on;   /* 直流电机开关: 0/1 */
    uint8_t  motor_spd;  /* 电机速度: 0~100 */
    uint8_t  motor_dir;  /* 电机方向: 1=正向, 0=反向 */
    uint8_t  buzzer;     /* 蜂鸣器报警: 0/1 */
} DeviceState_t;

void Protocol_BuildSensorJson(const DeviceState_t *st, char *buf, uint16_t max_len);
/* 解析下行控制 JSON，若至少解析出一个有效字段则返回 1 */
uint8_t Protocol_ParseControlJson(const char *json, DeviceState_t *st);

#endif /* __PROTOCOL_H */
