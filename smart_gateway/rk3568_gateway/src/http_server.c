#include "http_server.h"
#include "cJSON.h"
#include "config_yaml.h"
#include "db_sqlite.h"
#include "gateway_types.h"
#include "logger.h"
#include "mongoose.h"
#include "video_gst.h"

#include <ctype.h>
#include <time.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct mg_mgr s_mgr;
static char s_web_root[PATH_MAX] = "../web_client";

typedef struct {
    bool is_mjpeg;
    uint64_t last_seq;
} ConnTag;

static void build_status_json(char *out_buf, size_t max_len, bool compat_ir)
{
    GatewayState st;
    GatewayConfig cfg_copy;
    int ir_val;

    pthread_mutex_lock(&g_state_lock);
    st = g_state;
    cfg_copy = g_cfg;
    pthread_mutex_unlock(&g_state_lock);

    const bool fresh = st.last_actuator_ts && time(NULL) - st.last_actuator_ts <= 10;
    ir_val = compat_ir ? (st.ir > 1 ? st.ir : (st.ir ? 3000 : 0)) : st.ir;

    snprintf(out_buf, max_len,
             "{\"ok\":true,\"code\":0,\"temp\":%.1f,\"humi\":%.1f,\"light\":%d,\"ir\":%d,\"ir_trig\":%d,"
             "\"led_on\":%d,\"led_bri\":%d,\"led_br\":%d,"
             "\"motor_on\":%d,\"motor_spd\":%d,\"motor_sp\":%d,\"motor_dir\":%d,"
             "\"buzzer\":%d,\"method\":\"%s\","
             "\"reported_led\":%d,\"reported_buzzer\":%d,"
             "\"node_online\":%s,\"zigbee_online\":%s,\"mqtt_online\":%s,"
             "\"video_streaming\":%s,\"video_recording\":%s,"
             "\"camera_online\":%s,\"camera_device\":\"%s\",\"camera_name\":\"%s\","
             "\"alarm_active\":%s,\"alarm_reason\":\"%s\","
             "\"thresholds\":{\"temp_max\":%.1f,\"humi_max\":%.1f,\"light_min\":%d,\"ir_alarm\":%s,\"auto_alarm\":%s}}",
             st.temp, st.humi, st.light, ir_val, st.ir_trig,
             st.led_on, st.led_bri, st.led_bri,
             st.motor_on, st.motor_spd, st.motor_spd, st.motor_dir,
             st.buzzer, st.method[0] ? st.method : "all",
             fresh ? st.reported_led : -1, fresh ? st.reported_buzzer : -1,
             st.node_online ? "true" : "false",
             st.zigbee_online ? "true" : "false",
             st.mqtt_online ? "true" : "false",
             video_gst_is_streaming() ? "true" : "false",
             video_gst_is_recording() ? "true" : "false",
             video_gst_has_real_camera() ? "true" : "false",
             video_gst_get_camera_device(),
             video_gst_get_camera_name(),
             st.alarm_active ? "true" : "false",
             st.alarm_reason,
             cfg_copy.temp_max, cfg_copy.humi_max, cfg_copy.light_min,
             cfg_copy.ir_alarm ? "true" : "false",
             cfg_copy.auto_alarm ? "true" : "false");
}

static bool uri_eq(struct mg_http_message *hm, const char *path)
{
    return mg_strcmp(hm->uri, mg_str(path)) == 0;
}

static bool safe_stream_filename(struct mg_str uri, char *out_path, size_t max_len)
{
    const char *prefix = "/stream/";
    size_t plen = 8;
    size_t i;
    if (uri.len <= plen || memcmp(uri.buf, prefix, plen) != 0) {
        return false;
    }
    const char *name = uri.buf + plen;
    size_t nlen = uri.len - plen;
    if (nlen == 0 || nlen > 120) {
        return false;
    }
    for (i = 0; i < nlen; i++) {
        unsigned char ch = (unsigned char)name[i];
        if (!(isalnum(ch) || ch == '_' || ch == '-' || ch == '.')) {
            return false;
        }
        if (ch == '.' && i + 1 < nlen && name[i + 1] == '.') {
            return false;
        }
    }
    snprintf(out_path, max_len, "./stream/%.*s", (int)nlen, name);
    return true;
}

static void handle_http_msg(struct mg_connection *c, struct mg_http_message *hm)
{
    static const char *cors_json =
        "Content-Type: application/json\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n";

    if (mg_strcmp(hm->method, mg_str("OPTIONS")) == 0) {
        mg_http_reply(c, 204, cors_json, "");
        return;
    }

    if (uri_eq(hm, "/ws")) {
        mg_ws_upgrade(c, hm, NULL);
        return;
    }

    if (uri_eq(hm, "/api/sensors") || uri_eq(hm, "/api/status")) {
        char json[1024];
        build_status_json(json, sizeof(json), uri_eq(hm, "/api/status"));
        mg_http_reply(c, 200, cors_json, "%s", json);
        return;
    }

    if (uri_eq(hm, "/api/control") && mg_strcmp(hm->method, mg_str("POST")) == 0) {
        char body[512];
        size_t len = hm->body.len < sizeof(body) - 1 ? hm->body.len : sizeof(body) - 1;
        memcpy(body, hm->body.buf, len);
        body[len] = '\0';

        gateway_on_control_json(body, "web");
        if (gateway_get_last_control_ret() == 0) {
            char json[1024];
            build_status_json(json, sizeof(json), true);
            mg_http_reply(c, 200, cors_json, "%s", json);
        } else {
            mg_http_reply(c, 500, cors_json, "{\"ok\":false,\"code\":-1,\"error\":\"transport offline\"}");
        }
        return;
    }

    if (uri_eq(hm, "/api/temp") && mg_strcmp(hm->method, mg_str("POST")) == 0) {
        char body[256];
        size_t len = hm->body.len < sizeof(body) - 1 ? hm->body.len : sizeof(body) - 1;
        memcpy(body, hm->body.buf, len);
        body[len] = '\0';
        cJSON *root = cJSON_Parse(body);
        cJSON *t = root ? cJSON_GetObjectItem(root, "temp") : NULL;
        if (t && cJSON_IsNumber(t)) {
            pthread_mutex_lock(&g_state_lock);
            g_cfg.temp_max = t->valuedouble;
            pthread_mutex_unlock(&g_state_lock);
            logger_log("INFO", "Temp threshold updated via /api/temp: %.1f", t->valuedouble);
            cJSON_Delete(root);
            mg_http_reply(c, 200, cors_json, "{\"ok\":true,\"code\":0}");
        } else {
            if (root) cJSON_Delete(root);
            mg_http_reply(c, 400, cors_json, "{\"ok\":false,\"code\":-1,\"error\":\"invalid json\"}");
        }
        return;
    }

    if (uri_eq(hm, "/api/led") && mg_strcmp(hm->method, mg_str("POST")) == 0) {
        char body[512];
        size_t len = hm->body.len < sizeof(body) - 1 ? hm->body.len : sizeof(body) - 1;
        memcpy(body, hm->body.buf, len);
        body[len] = '\0';
        gateway_on_control_json(body, "web_led");
        char json[1024];
        build_status_json(json, sizeof(json), true);
        mg_http_reply(c, 200, cors_json, "%s", json);
        return;
    }

    if (uri_eq(hm, "/api/logs")) {
        char *logs_buf = (char *)malloc(16384);
        if (logs_buf) {
            logger_get_recent_json(logs_buf, 16384);
            mg_http_reply(c, 200, cors_json, "{\"logs\":%s}", logs_buf);
            free(logs_buf);
        } else {
            mg_http_reply(c, 500, cors_json, "{\"error\":\"oom\"}");
        }
        return;
    }

    if (uri_eq(hm, "/api/history")) {
        char *hist = (char *)malloc(16384);
        if (hist) {
            db_sqlite_query_history_json(30, hist, 16384);
            mg_http_reply(c, 200, cors_json, "{\"records\":%s}", hist);
            free(hist);
        } else {
            mg_http_reply(c, 500, cors_json, "{\"error\":\"oom\"}");
        }
        return;
    }

    if (uri_eq(hm, "/api/config")) {
        if (mg_strcmp(hm->method, mg_str("POST")) == 0) {
            char body[512];
            size_t len = hm->body.len < sizeof(body) - 1 ? hm->body.len : sizeof(body) - 1;
            memcpy(body, hm->body.buf, len);
            body[len] = '\0';
            cJSON *root = cJSON_Parse(body);
            if (root) {
                pthread_mutex_lock(&g_state_lock);
                cJSON *item;
                if ((item = cJSON_GetObjectItem(root, "temp_max"))) g_cfg.temp_max = item->valuedouble;
                if ((item = cJSON_GetObjectItem(root, "humi_max"))) g_cfg.humi_max = item->valuedouble;
                if ((item = cJSON_GetObjectItem(root, "light_min"))) g_cfg.light_min = item->valueint;
                if ((item = cJSON_GetObjectItem(root, "ir_alarm"))) g_cfg.ir_alarm = cJSON_IsTrue(item);
                if ((item = cJSON_GetObjectItem(root, "auto_alarm"))) g_cfg.auto_alarm = cJSON_IsTrue(item);
                config_yaml_save_thresholds("./config/config.yaml", &g_cfg);
                pthread_mutex_unlock(&g_state_lock);
                cJSON_Delete(root);
                logger_log("INFO", "YAML thresholds updated via Web UI");
            }
        }
        char json[1024];
        build_status_json(json, sizeof(json), false);
        mg_http_reply(c, 200, cors_json, "%s", json);
        return;
    }

    if (uri_eq(hm, "/api/camera/probe") || uri_eq(hm, "/api/video/probe")) {
        if (!video_gst_is_streaming()) {
            video_gst_detect_camera(g_cfg.video_device);
        }
        mg_http_reply(c, 200, cors_json,
                      "{\"ok\":true,\"camera_online\":%s,\"camera_device\":\"%s\",\"camera_name\":\"%s\"}",
                      video_gst_has_real_camera() ? "true" : "false",
                      video_gst_get_camera_device(),
                      video_gst_get_camera_name());
        return;
    }

    if (uri_eq(hm, "/api/video/start") || uri_eq(hm, "/api/camera/start_stream")) {
        int rc = video_gst_start_stream(g_cfg.video_device, g_cfg.video_pixel_format,
                                        g_cfg.video_use_test_src,
                                        g_cfg.video_width, g_cfg.video_height, g_cfg.video_fps);
        mg_http_reply(c, rc == 0 ? 200 : 500, cors_json,
                      "{\"ok\":%s,\"streaming\":%s,\"camera_online\":%s,\"camera_device\":\"%s\",\"camera_name\":\"%s\"}",
                      rc == 0 ? "true" : "false",
                      video_gst_is_streaming() ? "true" : "false",
                      video_gst_has_real_camera() ? "true" : "false",
                      video_gst_get_camera_device(),
                      video_gst_get_camera_name());
        return;
    }

    if (uri_eq(hm, "/api/video/stop") || uri_eq(hm, "/api/camera/stop_stream")) {
        video_gst_stop_stream();
        mg_http_reply(c, 200, cors_json, "{\"ok\":true,\"streaming\":false}");
        return;
    }

    if (uri_eq(hm, "/api/video/snapshot") || uri_eq(hm, "/api/camera/snapshot")) {
        char path[320] = {0};
        int rc = video_gst_take_snapshot(g_cfg.snapshot_dir, path, sizeof(path));
        mg_http_reply(c, rc == 0 ? 200 : 500, cors_json, "{\"ok\":%s,\"file\":\"%s\"}",
                      rc == 0 ? "true" : "false", path);
        return;
    }

    if (uri_eq(hm, "/api/video/record")) {
        char path[320] = {0};
        bool target = !video_gst_is_recording();
        int rc = video_gst_toggle_record(g_cfg.record_dir, target, path, sizeof(path));
        mg_http_reply(c, rc == 0 ? 200 : 500, cors_json, "{\"ok\":%s,\"recording\":%s,\"file\":\"%s\"}",
                      rc == 0 ? "true" : "false",
                      video_gst_is_recording() ? "true" : "false", path);
        return;
    }

    if (uri_eq(hm, "/api/camera/start_record") || uri_eq(hm, "/api/camera/stop_record")) {
        char path[320] = {0};
        bool start = uri_eq(hm, "/api/camera/start_record");
        int rc = video_gst_toggle_record(g_cfg.record_dir, start, path, sizeof(path));
        mg_http_reply(c, rc == 0 ? 200 : 500, cors_json, "{\"ok\":%s,\"recording\":%s,\"file\":\"%s\"}",
                      rc == 0 ? "true" : "false",
                      video_gst_is_recording() ? "true" : "false", path);
        return;
    }

    if (uri_eq(hm, "/api/video/stream")) {
        ConnTag *tag = (ConnTag *)c->data;
        tag->is_mjpeg = true;
        tag->last_seq = 0;
        mg_printf(c,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                  "Cache-Control: no-cache\r\n"
                  "Access-Control-Allow-Origin: *\r\n"
                  "Connection: close\r\n\r\n");
        return;
    }

    {
        char stream_path[256];
        if (safe_stream_filename(hm->uri, stream_path, sizeof(stream_path))) {
            struct mg_http_serve_opts sopts = {
                .root_dir = "./stream",
                .mime_types = "m3u8=application/vnd.apple.mpegurl,ts=video/mp2t",
                .extra_headers = "Cache-Control: no-cache, no-store\r\nAccess-Control-Allow-Origin: *\r\n",
            };
            mg_http_serve_file(c, hm, stream_path, &sopts);
            return;
        }
    }

    /* 静态网页服务 (../web_client) */
    struct mg_http_serve_opts opts = {.root_dir = s_web_root};
    mg_http_serve_dir(c, hm, &opts);
}

static void ev_handler(struct mg_connection *c, int ev, void *ev_data)
{
    if (ev == MG_EV_HTTP_MSG) {
        handle_http_msg(c, (struct mg_http_message *)ev_data);
    } else if (ev == MG_EV_WS_MSG) {
        struct mg_ws_message *wm = (struct mg_ws_message *)ev_data;
        char body[512];
        size_t len = wm->data.len < sizeof(body) - 1 ? wm->data.len : sizeof(body) - 1;
        memcpy(body, wm->data.buf, len);
        body[len] = '\0';
        gateway_on_control_json(body, "ws");
    } else if (ev == MG_EV_POLL) {
        ConnTag *tag = (ConnTag *)c->data;
        if (tag->is_mjpeg && video_gst_is_streaming()) {
            uint8_t *jpg = (uint8_t *)malloc(512 * 1024);
            if (jpg) {
                size_t jlen = video_gst_get_latest_frame(jpg, 512 * 1024, &tag->last_seq);
                if (jlen > 0) {
                    mg_printf(c,
                              "--frame\r\n"
                              "Content-Type: image/jpeg\r\n"
                              "Content-Length: %zu\r\n\r\n",
                              jlen);
                    mg_send(c, jpg, jlen);
                    mg_send(c, "\r\n", 2);
                }
                free(jpg);
            }
        }
    }
}

int http_server_start(const char *listen_addr, const char *web_root)
{
    const char *src_root = (web_root && web_root[0]) ? web_root : "../web_client";
    char resolved[PATH_MAX];
    if (realpath(src_root, resolved) != NULL) {
        snprintf(s_web_root, sizeof(s_web_root), "%s", resolved);
    } else {
        snprintf(s_web_root, sizeof(s_web_root), "%s", src_root);
    }
    mg_mgr_init(&s_mgr);
    if (!mg_http_listen(&s_mgr, listen_addr, ev_handler, NULL)) {
        logger_log("ERR", "Mongoose HTTP listen failed on %s", listen_addr);
        return -1;
    }
    logger_log("INFO", "Mongoose HTTP/WS server listening on %s (root=%s)", listen_addr, s_web_root);
    return 0;
}

void http_server_poll(int timeout_ms)
{
    mg_mgr_poll(&s_mgr, timeout_ms);
}

void http_server_broadcast_ws(const char *json_str)
{
    struct mg_connection *c;
    size_t len = strlen(json_str);
    for (c = s_mgr.conns; c != NULL; c = c->next) {
        if (c->is_websocket) {
            mg_ws_send(c, json_str, len, WEBSOCKET_OP_TEXT);
        }
    }
}

void http_server_stop(void)
{
    mg_mgr_free(&s_mgr);
}
