#ifndef __ACTUATORS_H
#define __ACTUATORS_H

#include <stdint.h>

void Actuators_Init(void);
void Actuator_SetLED(uint8_t on, uint8_t brightness);
void Actuator_SetMotor(uint8_t on, uint8_t speed, uint8_t dir_fwd);
void Actuator_SetBuzzer(uint8_t on);

#endif /* __ACTUATORS_H */
