#include "cJSON.h"
#include "config_yaml.h"
#include "db_sqlite.h"
#include "gateway_types.h"
#include "http_server.h"
#include "logger.h"
#include "mqtt_client.h"
#include "qt_server.h"
#include "video_gst.h"
#include "zigbee_uart.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

GatewayConfig g_cfg;
GatewayState  g_state;
pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER;

static volatile sig_atomic_t s_quit = 0;
static bool s_auto_alarm_buzzer = false;
static _Thread_local int s_last_control_ret = 0;

static void handle_sig(int sig)
{
    (void)sig;
    s_quit = 1;
}

static void broadcast_state_snapshot(void)
{
    char msg[512];
    GatewayState st;
    pthread_mutex_lock(&g_state_lock);
    st = g_state;
    pthread_mutex_unlock(&g_state_lock);

    snprintf(msg, sizeof(msg),
             "{\"type\":\"state\",\"temp\":%.1f,\"humi\":%.1f,\"light\":%d,\"ir\":%d,\"ir_trig\":%d,"
             "\"led_on\":%d,\"led_bri\":%d,\"motor_on\":%d,\"motor_spd\":%d,"
             "\"motor_dir\":%d,\"buzzer\":%d,\"method\":\"%s\",\"alarm_active\":%s,\"alarm_reason\":\"%s\"}",
             st.temp, st.humi, st.light, st.ir, st.ir_trig,
             st.led_on, st.led_bri, st.motor_on, st.motor_spd,
             st.motor_dir, st.buzzer, st.method[0] ? st.method : "all",
             st.alarm_active ? "true" : "false", st.alarm_reason);

    qt_server_broadcast_line(msg);
    http_server_broadcast_ws(msg);
}

int gateway_get_last_control_ret(void)
{
    return s_last_control_ret;
}

int gateway_dispatch_control_method(int led_on, int led_bri,
                                    int motor_on, int motor_spd, int motor_dir,
                                    int buzzer, const char *method, const char *source)
{
    char cmd_json[256];
    char eff_method[16];
    bool send_zigbee = false;
    bool send_mqtt = false;
    bool zigbee_ok = false;
    bool mqtt_ok = false;
    int ret = 0;

    if (method && (strcmp(method, "mqtt") == 0 || strcmp(method, "zigbee") == 0 || strcmp(method, "all") == 0)) {
        snprintf(eff_method, sizeof(eff_method), "%s", method);
    } else {
        snprintf(eff_method, sizeof(eff_method), "all");
    }

    send_zigbee = (strcmp(eff_method, "zigbee") == 0 || strcmp(eff_method, "all") == 0);
    send_mqtt   = (strcmp(eff_method, "mqtt") == 0 || strcmp(eff_method, "all") == 0);

    pthread_mutex_lock(&g_state_lock);
    led_bri = led_bri < 0 ? 0 : (led_bri > 100 ? 100 : led_bri);
    motor_spd = motor_spd < 0 ? 0 : (motor_spd > 100 ? 100 : motor_spd);
    led_on = !!led_on;
    motor_on = !!motor_on;
    motor_dir = !!motor_dir;
    buzzer = !!buzzer;
    snprintf(cmd_json, sizeof(cmd_json),
             "{\"type\":\"ctrl\",\"led_on\":%d,\"led_bri\":%d,"
             "\"motor_on\":%d,\"motor_spd\":%d,\"motor_dir\":%d,\"buzzer\":%d}",
             led_on, led_bri,
             motor_on, motor_spd, motor_dir, buzzer);


    if (send_zigbee && g_cfg.zigbee_enabled && zigbee_uart_is_ready()) {
        if (zigbee_uart_send_line(cmd_json) == 0) {
            zigbee_ok = true;
        }
    }
    if (send_mqtt && g_cfg.mqtt_enabled && mqtt_client_is_connected()) {
        if (mqtt_client_publish(g_cfg.mqtt_topic_down, cmd_json) == 0) {
            mqtt_ok = true;
        }
        if (strcmp(g_cfg.mqtt_topic_down, "downlink/control") != 0) {
            mqtt_client_publish("downlink/control", cmd_json);
        }
    }

    if (!mqtt_ok && !zigbee_ok) {
        ret = -1;
    } else {

        g_state.led_on    = led_on ? 1 : 0;
        g_state.led_bri   = led_bri < 0 ? 0 : (led_bri > 100 ? 100 : led_bri);
        g_state.motor_on  = motor_on ? 1 : 0;
        g_state.motor_spd = motor_spd < 0 ? 0 : (motor_spd > 100 ? 100 : motor_spd);
        g_state.motor_dir = motor_dir ? 1 : 0;
        g_state.buzzer    = buzzer ? 1 : 0;
        snprintf(g_state.method, sizeof(g_state.method), "%s", eff_method);
        if (source && strcmp(source, "auto_alarm") == 0) {
            s_auto_alarm_buzzer = (g_state.buzzer != 0);
        } else {
            s_auto_alarm_buzzer = false;
        }

    }
    pthread_mutex_unlock(&g_state_lock);
    s_last_control_ret = ret;

    db_sqlite_insert_control(source, cmd_json);
    logger_log("INFO", "Control [%s/%s] (ret=%d) -> %s",
               source ? source : "api", eff_method, ret, cmd_json);
    broadcast_state_snapshot();
    return ret;
}

void gateway_dispatch_control(int led_on, int led_bri,
                              int motor_on, int motor_spd, int motor_dir,
                              int buzzer, const char *source)
{
    (void)gateway_dispatch_control_method(led_on, led_bri, motor_on, motor_spd, motor_dir,
                                          buzzer, "all", source);
}

void gateway_on_control_json(const char *json_str, const char *source)
{
    cJSON *root = cJSON_Parse(json_str);
    if (!root) {
        return;
    }
    cJSON *method_item = cJSON_GetObjectItem(root, "method");
    char method_buf[16] = "all";
    if (method_item && cJSON_IsString(method_item) && method_item->valuestring[0]) {
        snprintf(method_buf, sizeof(method_buf), "%s", method_item->valuestring);
    }

    /* 兼容 {"type":"control","payload":{...}} 与扁平 JSON 两种格式 */
    cJSON *obj = cJSON_GetObjectItem(root, "payload");
    if (!obj || !cJSON_IsObject(obj)) {
        obj = root;
    }

    int led_on, led_bri, motor_on, motor_spd, motor_dir, buzzer;
    pthread_mutex_lock(&g_state_lock);
    led_on    = g_state.led_on;
    led_bri   = g_state.led_bri;
    motor_on  = g_state.motor_on;
    motor_spd = g_state.motor_spd;
    motor_dir = g_state.motor_dir;
    buzzer    = g_state.buzzer;
    pthread_mutex_unlock(&g_state_lock);

    cJSON *it;
    if ((it = cJSON_GetObjectItem(obj, "led_on")))    led_on = cJSON_IsBool(it) ? cJSON_IsTrue(it) : it->valueint;
    if ((it = cJSON_GetObjectItem(obj, "led_bri")) || (it = cJSON_GetObjectItem(obj, "led_br"))) {
        led_bri = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(obj, "motor_on")))  motor_on = cJSON_IsBool(it) ? cJSON_IsTrue(it) : it->valueint;
    if ((it = cJSON_GetObjectItem(obj, "motor_spd")) || (it = cJSON_GetObjectItem(obj, "motor_sp"))) {
        motor_spd = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(obj, "motor_dir"))) motor_dir = it->valueint;
    if ((it = cJSON_GetObjectItem(obj, "buzzer")))    buzzer = cJSON_IsBool(it) ? cJSON_IsTrue(it) : it->valueint;

    if (led_on && !led_bri && cJSON_GetObjectItem(obj, "led_on") &&
        !cJSON_GetObjectItem(obj, "led_bri") && !cJSON_GetObjectItem(obj, "led_br")) led_bri = 60;
    cJSON_Delete(root);
    (void)gateway_dispatch_control_method(led_on, led_bri, motor_on, motor_spd, motor_dir,
                                          buzzer, method_buf, source);
}

void gateway_on_sensor_json(const char *json_str, const char *channel)
{
    cJSON *root = cJSON_Parse(json_str);
    if (!root) {
        return;
    }

    /* 兼容扁平 JSON 与老师代码 {"data":{"temp":..,"humi":..,"ntc":..,"ir":..,"ir_trig":..}} */
    cJSON *data_obj = cJSON_GetObjectItem(root, "data");
    if (!data_obj || !cJSON_IsObject(data_obj)) {
        data_obj = root;
    }

    GatewayState snap;
    bool trigger_alarm = false;
    char reason[128] = "";
    double alarm_val = 0.0;

    pthread_mutex_lock(&g_state_lock);
    cJSON *it;
    if ((it = cJSON_GetObjectItem(data_obj, "temp")))  g_state.temp  = it->valuedouble;
    if ((it = cJSON_GetObjectItem(data_obj, "humi")))  g_state.humi  = it->valuedouble;
    if ((it = cJSON_GetObjectItem(data_obj, "light")) || (it = cJSON_GetObjectItem(data_obj, "ntc"))) {
        g_state.light = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(data_obj, "ir"))) {
        g_state.ir = it->valueint;
    }
    if ((it = cJSON_GetObjectItem(data_obj, "ir_trig"))) {
        g_state.ir_trig = it->valueint ? 1 : 0;
    } else {
        g_state.ir_trig = (g_state.ir == 1 || g_state.ir > 2000) ? 1 : 0;
    }

    cJSON *led = cJSON_GetObjectItem(data_obj, "led_on");
    cJSON *buzz = cJSON_GetObjectItem(data_obj, "buzzer");
    if (led && buzz && (cJSON_IsNumber(led) || cJSON_IsBool(led)) &&
        (cJSON_IsNumber(buzz) || cJSON_IsBool(buzz))) {
        int light_on = !!led->valueint;
        int sounding = !!buzz->valueint;
        if (!g_state.last_actuator_ts || light_on != g_state.reported_led ||
            sounding != g_state.reported_buzzer) {
            logger_log("INFO", "Node report [%s] led=%d buzzer=%d", channel, light_on, sounding);
        }
        g_state.reported_led = light_on;
        g_state.reported_buzzer = sounding;
        g_state.last_actuator_ts = time(NULL);
    }
    g_state.node_online = true;
    g_state.last_sensor_ts = (long long)time(NULL);
    if (strcmp(channel, "zigbee") == 0) g_state.zigbee_online = true;
    if (strcmp(channel, "mqtt") == 0)   g_state.mqtt_online = true;

    /* YAML 阈值越限判定 */
    if (g_state.temp > g_cfg.temp_max) {
        trigger_alarm = true;
        snprintf(reason, sizeof(reason), "温度超限(%.1f>%.1f)", g_state.temp, g_cfg.temp_max);
        alarm_val = g_state.temp;
    } else if (g_state.humi > g_cfg.humi_max) {
        trigger_alarm = true;
        snprintf(reason, sizeof(reason), "湿度超限(%.1f>%.1f)", g_state.humi, g_cfg.humi_max);
        alarm_val = g_state.humi;
    } else if (g_state.light < g_cfg.light_min) {
        trigger_alarm = true;
        snprintf(reason, sizeof(reason), "光照过低(%d<%d)", g_state.light, g_cfg.light_min);
        alarm_val = (double)g_state.light;
    } else if (g_cfg.ir_alarm && (g_state.ir_trig == 1 || g_state.ir == 1 || g_state.ir > 2000)) {
        trigger_alarm = true;
        snprintf(reason, sizeof(reason), "红外检测到人员活动");
        alarm_val = 1.0;
    }

    bool was_alarmed = g_state.alarm_active;
    bool newly_alarmed = (trigger_alarm && !was_alarmed);
    bool newly_cleared = (!trigger_alarm && was_alarmed);
    bool should_auto_on = (newly_alarmed && g_cfg.auto_alarm && !g_state.buzzer);
    bool should_auto_off = (newly_cleared && g_cfg.auto_alarm && s_auto_alarm_buzzer && g_state.buzzer);
    g_state.alarm_active = trigger_alarm;
    snprintf(g_state.alarm_reason, sizeof(g_state.alarm_reason), "%s", reason);
    snap = g_state;
    pthread_mutex_unlock(&g_state_lock);

    cJSON_Delete(root);

    db_sqlite_insert_sensor(&snap, channel);
    if (newly_alarmed) {
        logger_log("WARN", "Threshold alarm: %s", reason);
        db_sqlite_insert_alarm(reason, alarm_val);
        if (should_auto_on) {
            gateway_dispatch_control(snap.led_on, snap.led_bri,
                                     snap.motor_on, snap.motor_spd, snap.motor_dir,
                                     1, "auto_alarm");
            return;
        }
    } else if (newly_cleared) {
        logger_log("INFO", "Threshold alarm cleared");
        if (should_auto_off) {
            gateway_dispatch_control(snap.led_on, snap.led_bri,
                                     snap.motor_on, snap.motor_spd, snap.motor_dir,
                                     0, "auto_alarm_clear");
            return;
        }
    }

    broadcast_state_snapshot();
}

static void on_zigbee_rx(const char *line)
{
    gateway_on_sensor_json(line, "zigbee");
}

static void on_mqtt_rx(const char *topic, const char *payload)
{
    if (strcmp(topic, g_cfg.mqtt_topic_up) == 0 || strcmp(topic, "downlink/cmd") == 0) {
        gateway_on_sensor_json(payload, "mqtt");
    } else if (strcmp(topic, g_cfg.mqtt_topic_down) == 0) {
        /* 避免自身回环，仅解析带 client 来源或外部直接发来的控制 */
        if (strstr(payload, "\"src\":\"qt\"") != NULL || strstr(payload, "\"src\":\"ext\"") != NULL) {
            gateway_on_control_json(payload, "mqtt_ext");
        }
    }
}

int main(int argc, char **argv)
{
    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    mkdir("./logs", 0755);
    mkdir("./data", 0755);
    mkdir("./snapshots", 0755);
    mkdir("./records", 0755);
    mkdir("./stream", 0755);

    if (config_yaml_load("./config/config.yaml", &g_cfg) != 0) {
        printf("Warning: failed to load ./config/config.yaml, using defaults\n");
    }

    memset(&g_state, 0, sizeof(g_state));
    g_state.led_bri = 60;
    g_state.motor_spd = 50;
    g_state.motor_dir = 1;
    snprintf(g_state.method, sizeof(g_state.method), "all");

    logger_init(g_cfg.log_file);
    logger_log("INFO", "=== RK3568 Smart Gateway Starting ===");

    db_sqlite_init(g_cfg.db_file);
    video_gst_init(&argc, &argv);

    if (g_cfg.zigbee_enabled) {
        zigbee_uart_start(g_cfg.zigbee_device, g_cfg.zigbee_baudrate, on_zigbee_rx);
    }
    if (g_cfg.mqtt_enabled) {
        mqtt_client_start(g_cfg.mqtt_host, g_cfg.mqtt_port, g_cfg.mqtt_client_id,
                          g_cfg.mqtt_username, g_cfg.mqtt_password,
                          g_cfg.mqtt_topic_up, g_cfg.mqtt_topic_down,
                          on_mqtt_rx);
    }

    qt_server_start(g_cfg.qt_port);
    if (http_server_start(g_cfg.http_listen, g_cfg.web_root) != 0) {
        return 1;
    }

    while (!s_quit) {
        http_server_poll(20);
        pthread_mutex_lock(&g_state_lock);
        g_state.zigbee_online = zigbee_uart_is_ready();
        g_state.mqtt_online = mqtt_client_is_connected();
        if (g_state.last_sensor_ts > 0 && ((long long)time(NULL) - g_state.last_sensor_ts) > 10) {
            g_state.node_online = false;
        }
        pthread_mutex_unlock(&g_state_lock);
    }

    logger_log("INFO", "Shutting down RK3568 Smart Gateway...");
    http_server_stop();
    qt_server_stop();
    video_gst_stop_stream();
    mqtt_client_stop();
    zigbee_uart_stop();
    db_sqlite_close();
    logger_close();
    return 0;
}
