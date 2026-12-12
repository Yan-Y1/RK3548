#ifndef GATEWAY_TYPES_H
#define GATEWAY_TYPES_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char http_listen[64];
    char web_root[256];
    char log_file[256];
    char db_file[256];

    bool zigbee_enabled;
    char zigbee_device[128];
    int  zigbee_baudrate;

    bool mqtt_enabled;
    char mqtt_host[128];
    int  mqtt_port;
    char mqtt_client_id[64];
    char mqtt_username[64];
    char mqtt_password[64];
    char mqtt_topic_up[128];
    char mqtt_topic_down[128];

    char video_device[128];
    char video_pixel_format[32];
    bool video_use_test_src;
    int  video_width;
    int  video_height;
    int  video_fps;
    char snapshot_dir[256];
    char record_dir[256];

    double temp_max;
    double humi_max;
    int    light_min;
    bool   ir_alarm;
    bool   auto_alarm;

    int qt_port;
} GatewayConfig;

typedef struct {
    double temp;
    double humi;
    int    light;
    int    ir;
    int    ir_trig;

    int led_on;
    int led_bri;
    int motor_on;
    int motor_spd;
    int motor_dir;
    int buzzer;
    int reported_led, reported_buzzer;
    long long last_actuator_ts;

    bool node_online;
    bool zigbee_online;
    bool mqtt_online;
    bool video_streaming;
    bool video_recording;
    bool alarm_active;
    char alarm_reason[128];
    char method[16];
    long long last_sensor_ts;
} GatewayState;

extern GatewayConfig g_cfg;
extern GatewayState  g_state;
extern pthread_mutex_t g_state_lock;

/* 统一调度接口：将控制指令按 method ("all"/"mqtt"/"zigbee") 下发并记录数据库 */
void gateway_dispatch_control(int led_on, int led_bri,
                              int motor_on, int motor_spd, int motor_dir,
                              int buzzer, const char *source);
int  gateway_dispatch_control_method(int led_on, int led_bri,
                                     int motor_on, int motor_spd, int motor_dir,
                                     int buzzer, const char *method, const char *source);
int  gateway_get_last_control_ret(void);

/* 处理从 ZigBee 或 MQTT 收到的一行传感器 JSON */
void gateway_on_sensor_json(const char *json_str, const char *channel);

/* 处理从任意客户端收到的控制 JSON */
void gateway_on_control_json(const char *json_str, const char *source);

#endif /* GATEWAY_TYPES_H */
