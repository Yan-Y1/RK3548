#include "actuators.h"
#include "bsp_pinmap.h"

void Actuators_Init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef tb;
    TIM_OCInitTypeDef oc;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | MOTOR_CTRL_RCC | RCC_APB2Periph_AFIO, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    /* PA0 (LED1 TIM2_CH1), PA3 (TB6612 PWMA TIM2_CH4) */
    gpio.GPIO_Pin = LED_PIN | MOTOR_PWM_PIN;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* PA6 (蜂鸣器推挽输出) */
    gpio.GPIO_Pin = BUZZER_PIN;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BUZZER_PORT, &gpio);

    /* PB12 (TB6612 AIN1), PB13 (TB6612 AIN2), STBY 硬件固定接高电平 */
    gpio.GPIO_Pin = MOTOR_AIN1_PIN | MOTOR_AIN2_PIN;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(MOTOR_CTRL_PORT, &gpio);

    /* TIM2: 72MHz / 72 = 1MHz, ARR = 1000 -> 1kHz PWM */
    TIM_TimeBaseStructInit(&tb);
    tb.TIM_Period = 999;
    tb.TIM_Prescaler = 71;
    tb.TIM_ClockDivision = TIM_CKD_DIV1;
    tb.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM2, &tb);

    TIM_OCStructInit(&oc);
    oc.TIM_OCMode = TIM_OCMode_PWM1;
    oc.TIM_OutputState = TIM_OutputState_Enable;
    oc.TIM_Pulse = 0;
    oc.TIM_OCPolarity = LED_ACTIVE_LEVEL ? TIM_OCPolarity_High : TIM_OCPolarity_Low;

    TIM_OC1Init(TIM2, &oc);
    TIM_OC1PreloadConfig(TIM2, TIM_OCPreload_Enable);

    oc.TIM_OCPolarity = TIM_OCPolarity_High;
    TIM_OC4Init(TIM2, &oc);
    TIM_OC4PreloadConfig(TIM2, TIM_OCPreload_Enable);

    TIM_ARRPreloadConfig(TIM2, ENABLE);
    TIM_Cmd(TIM2, ENABLE);

    Actuator_SetLED(0, 0);
    Actuator_SetMotor(0, 0, 1);
    Actuator_SetBuzzer(0);
}

void Actuator_SetLED(uint8_t on, uint8_t brightness)
{
    uint16_t pulse;
    if (!on || brightness == 0) {
        TIM_SetCompare1(TIM2, 0);
        return;
    }
    if (brightness >= 100) {
        pulse = 1000U; /* >= ARR+1，实现 100% 满占空比 */
    } else {
        pulse = (uint16_t)(brightness * 10U);
    }
    TIM_SetCompare1(TIM2, pulse);
}

/* TB6612 逻辑：STBY 硬件接高; AIN1/AIN2 决定正反转(同低停止); PA3(TIM2_CH4) 调速 */
void Actuator_SetMotor(uint8_t on, uint8_t speed, uint8_t dir_fwd)
{
    uint16_t pulse;
    if (!on || speed == 0) {
        GPIO_ResetBits(MOTOR_CTRL_PORT, MOTOR_AIN1_PIN | MOTOR_AIN2_PIN);
        TIM_SetCompare4(TIM2, 0);
        return;
    }
    if (dir_fwd) {
        GPIO_SetBits(MOTOR_CTRL_PORT, MOTOR_AIN1_PIN);
        GPIO_ResetBits(MOTOR_CTRL_PORT, MOTOR_AIN2_PIN);
    } else {
        GPIO_ResetBits(MOTOR_CTRL_PORT, MOTOR_AIN1_PIN);
        GPIO_SetBits(MOTOR_CTRL_PORT, MOTOR_AIN2_PIN);
    }
    if (speed >= 100) {
        pulse = 1000U;
    } else {
        pulse = (uint16_t)(speed * 10U);
    }
    TIM_SetCompare4(TIM2, pulse);
}

void Actuator_SetBuzzer(uint8_t on)
{
    if (on) {
        if (BUZZER_ACTIVE_LEVEL) {
            GPIO_SetBits(BUZZER_PORT, BUZZER_PIN);
        } else {
            GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);
        }
    } else {
        if (BUZZER_ACTIVE_LEVEL) {
            GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);
        } else {
            GPIO_SetBits(BUZZER_PORT, BUZZER_PIN);
        }
    }
}
