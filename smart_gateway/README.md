# RK3568 + STM32F103 智能网关控制系统

基于 RK3568（上位机网关）+ STM32F103C8T6（FreeRTOS 下位机）+ ZigBee（DL-30 点对点透传）+ MQTT（ESP8266 + Mosquitto）+ GStreamer + Mongoose + SQLite + YAML + Web + QT5 的完整物联网监控与控制系统。

## 目录结构

- `rk3568_gateway/`：RK3568 Linux 上位机网关源码（C11 + CMake）
  - `src/http_server.c`：Mongoose HTTP/WebSocket 服务、静态网页托管、MJPEG 视频流、REST API
  - `src/video_gst.c`：GStreamer + OV5695（`NV12` / `mppjpegenc` 自动适配）采集、实时推流、JPEG 抓拍、AVI 录制
  - `src/db_sqlite.c`：SQLite3 传感器历史、控制日志、报警记录存储
  - `src/config_yaml.c` & `config/config.yaml`：YAML 阈值与系统参数读写
  - `src/logger.c`：文件日志与前端滚动日志环缓冲区
  - `src/zigbee_uart.c`：DL-30 ZigBee 串口通信
  - `src/mqtt_client.c` & `config/mosquitto_gateway.conf`：Mosquitto MQTT 客户端与 Broker 配置
  - `src/qt_server.c`：面向 QT 客户端的 TCP JSON 实时通道
- `stm32f103_node/`：STM32F103C8T6 + FreeRTOS 下位机源码（AHT30 温湿度、光敏 ADC、对射式光电传感器、LED PWM、TB6612 电机驱动、蜂鸣器、DL-30 ZigBee、ESP8266 MQTT）
- `web_client/`：网页端监控界面（`index.html` / `style.css` / `app.js`）
- `qt_client/`：Qt 5.14 桌面/嵌入式客户端工程（已验证 MinGW 编译通过）
- `tools/`：`pc_simulator_server.py`（PC 联调模拟网关）、`dl30_config_helper.py`（DL-30 配置与测通工具）
- `docs/硬件接线与连通测试指南.md`：完整引脚接线图、DL-30 配置步骤及 6 步联调测试方法

## 快速体验（Windows PC 模拟联调）

```powershell
python tools\pc_simulator_server.py
```
1. 浏览器访问 `http://127.0.0.1:8080`
2. 运行 `qt_client\build\release\SmartGatewayClient.exe`（或用 Qt Creator 打开 `qt_client\SmartGatewayClient.pro`），连接 `127.0.0.1`

## 双通道控制

Qt 和 Web 均可选择 MQTT、ZigBee 或双通道。部署前请在 rk3568_gateway/config/config.yaml 和 stm32f103_node/System/bsp_pinmap.h 配置自己的网络和 MQTT 参数。ZigBee 默认自动检测 USB 串口。
