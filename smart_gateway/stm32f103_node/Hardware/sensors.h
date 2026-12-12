#ifndef __SENSORS_H
#define __SENSORS_H

#include <stdint.h>

void Sensors_Init(void);
uint16_t Sensor_ReadLightLux(void);
uint8_t Sensor_ReadIR(void);

#endif /* __SENSORS_H */
