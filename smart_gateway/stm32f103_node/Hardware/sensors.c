#include "sensors.h"
#include "bsp_pinmap.h"
#include "aht30.h"

static volatile uint8_t s_beam_latched = 0;

void Sensors_Init(void)
{
    GPIO_InitTypeDef gpio;
    ADC_InitTypeDef adc;
    EXTI_InitTypeDef exti;
    NVIC_InitTypeDef nvic;

    RCC_APB2PeriphClockCmd(LIGHT_RCC | BEAM_RCC | RCC_APB2Periph_AFIO | RCC_APB2Periph_ADC1, ENABLE);
    RCC_ADCCLKConfig(RCC_PCLK2_Div6); /* 72MHz / 6 = 12MHz */

    /* PA7: 光敏传感器模拟输入 (AO -> ADC1_CH7) */
    gpio.GPIO_Pin = LIGHT_PIN;
    gpio.GPIO_Mode = GPIO_Mode_AIN;
    GPIO_Init(LIGHT_PORT, &gpio);

    /* PB14: 对射式光电传感器数字输入 (OUT, 上拉输入, 下降沿触发) */
    gpio.GPIO_Pin = BEAM_PIN;
    gpio.GPIO_Mode = BEAM_ACTIVE_LEVEL ? GPIO_Mode_IPD : GPIO_Mode_IPU;
    GPIO_Init(BEAM_PORT, &gpio);

    /* 配置 PB14 -> EXTI14 边沿中断锁存，防止物体快速穿过光路漏检 */
    GPIO_EXTILineConfig(BEAM_PORT_SOURCE, BEAM_PIN_SOURCE);
    exti.EXTI_Line = BEAM_EXTI_LINE;
    exti.EXTI_Mode = EXTI_Mode_Interrupt;
    exti.EXTI_Trigger = BEAM_ACTIVE_LEVEL ? EXTI_Trigger_Rising : EXTI_Trigger_Falling;
    exti.EXTI_LineCmd = ENABLE;
    EXTI_Init(&exti);
    EXTI_ClearITPendingBit(BEAM_EXTI_LINE);
    s_beam_latched = 0;

    nvic.NVIC_IRQChannel = EXTI15_10_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 7;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    ADC_DeInit(ADC1);
    adc.ADC_Mode = ADC_Mode_Independent;
    adc.ADC_ScanConvMode = DISABLE;
    adc.ADC_ContinuousConvMode = DISABLE;
    adc.ADC_ExternalTrigConv = ADC_ExternalTrigConv_None;
    adc.ADC_DataAlign = ADC_DataAlign_Right;
    adc.ADC_NbrOfChannel = 1;
    ADC_Init(ADC1, &adc);

    ADC_Cmd(ADC1, ENABLE);
    ADC_ResetCalibration(ADC1);
    while (ADC_GetResetCalibrationStatus(ADC1));
    ADC_StartCalibration(ADC1);
    while (ADC_GetCalibrationStatus(ADC1));

    AHT30_Init();
}

static uint16_t ADC1_ReadChannel(uint8_t ch)
{
    ADC_RegularChannelConfig(ADC1, ch, 1, ADC_SampleTime_239Cycles5);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
    while (ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET);
    return ADC_GetConversionValue(ADC1);
}

/* 光敏传感器模块：光照越强阻值越小、AO 电压越低，换算并平滑滤波为 0~1000 Lux */
uint16_t Sensor_ReadLightLux(void)
{
    static uint16_t s_filtered = 300;
    uint32_t sum = 0;
    uint8_t i;
    uint16_t avg, lux;

    for (i = 0; i < 8; i++) {
        sum += ADC1_ReadChannel(LIGHT_ADC_CH);
    }
    avg = (uint16_t)(sum / 8U);
    if (avg > 4095U) {
        avg = 4095U;
    }
#if LIGHT_INVERT
    lux = (uint16_t)((avg * 1000UL) / 4095UL);
#else
    lux = (uint16_t)(((4095U - avg) * 1000UL) / 4095UL);
#endif
    s_filtered = (uint16_t)((s_filtered * 3U + lux) / 4U);
    return s_filtered;
}

/* 对射式光电传感器：实时电平或中断锁存任意一项触发均返回 1 */
uint8_t Sensor_ReadIR(void)
{
    uint8_t level = GPIO_ReadInputDataBit(BEAM_PORT, BEAM_PIN);
    uint8_t active_now = (level == BEAM_ACTIVE_LEVEL) ? 1 : 0;
    uint8_t latched = s_beam_latched;
    s_beam_latched = 0;
    return (active_now || latched) ? 1 : 0;
}

void EXTI15_10_IRQHandler(void)
{
    if (EXTI_GetITStatus(BEAM_EXTI_LINE) != RESET) {
        s_beam_latched = 1;
        EXTI_ClearITPendingBit(BEAM_EXTI_LINE);
    }
}
