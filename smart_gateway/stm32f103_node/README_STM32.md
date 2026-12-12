# STM32F103C8T6 + FreeRTOS 下位机工程说明

## 1. 目录结构
- `User/`: `main.c`（4 个 FreeRTOS 任务）、`FreeRTOSConfig.h`、`protocol.c/h`（JSON 上报与下行解析）、`stm32f10x_it.c`
- `Hardware/`: `soft_i2c.c/h`、`aht30.c/h`（AHT30 温湿度）、`sensors.c/h`（光敏 ADC + 对射式光电传感器 EXTI4）、`actuators.c/h`（LED PWM + TB6612 电机驱动 + 蜂鸣器）、`esp8266_mqtt.c/h`
- `System/`: `bsp_pinmap.h`（所有引脚与 Wi-Fi/MQTT 参数集中配置）、`usart_comm.c/h`、`delay.c/h`

## 2. Keil MDK 建工程步骤
1. 在 Keil5 中新建工程，芯片选择 `STM32F103C8`。
2. 导入 ST 标准外设库（`STM32F10x_StdPeriph_Driver`：`rcc`, `gpio`, `usart`, `adc`, `tim`, `exti`, `misc`）和启动文件 `startup_stm32f10x_md.s`。
3. 导入 FreeRTOS 内核源码（`tasks.c`, `queue.c`, `list.c`, `timers.c`, `heap_4.c`）以及 `portable/RVDS/ARM_CM3/port.c`。
4. 添加头文件包含路径：`User`、`System`、`Hardware`、`FreeRTOS/inc`、`Library/inc`、`Start`。
5. 在 C/C++ Define 中加入：`USE_STDPERIPH_DRIVER, STM32F10X_MD`。
6. 编译前请修改 `System/bsp_pinmap.h` 中的 `WIFI_SSID`、`WIFI_PASSWORD` 和 `MQTT_BROKER_IP`（设为 RK3568 的局域网 IP）。
7. 如果暂时只测试 ZigBee 通信（不接 ESP8266），可将 `ENABLE_ESP8266_MQTT` 设为 `0`。
