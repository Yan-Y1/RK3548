#include "config_yaml.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_defaults(GatewayConfig *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->http_listen, sizeof(cfg->http_listen), "http://0.0.0.0:8080");
    snprintf(cfg->web_root, sizeof(cfg->web_root), "../web_client");
    snprintf(cfg->log_file, sizeof(cfg->log_file), "./logs/gateway.log");
    snprintf(cfg->db_file, sizeof(cfg->db_file), "./data/gateway.db");

    cfg->zigbee_enabled = true;
    snprintf(cfg->zigbee_device, sizeof(cfg->zigbee_device), "/dev/ttyS3");
    cfg->zigbee_baudrate = 115200;

    cfg->mqtt_enabled = true;
    snprintf(cfg->mqtt_host, sizeof(cfg->mqtt_host), "127.0.0.1");
    cfg->mqtt_port = 1883;
    snprintf(cfg->mqtt_client_id, sizeof(cfg->mqtt_client_id), "RK3568_Gateway");
    snprintf(cfg->mqtt_topic_up, sizeof(cfg->mqtt_topic_up), "smart_gateway/sensor/up");
    snprintf(cfg->mqtt_topic_down, sizeof(cfg->mqtt_topic_down), "smart_gateway/ctrl/down");

    snprintf(cfg->video_device, sizeof(cfg->video_device), "/dev/video0");
    snprintf(cfg->video_pixel_format, sizeof(cfg->video_pixel_format), "NV12");
    cfg->video_use_test_src = false;
    cfg->video_width = 640;
    cfg->video_height = 480;
    cfg->video_fps = 15;
    snprintf(cfg->snapshot_dir, sizeof(cfg->snapshot_dir), "./snapshots");
    snprintf(cfg->record_dir, sizeof(cfg->record_dir), "./records");

    cfg->temp_max = 35.0;
    cfg->humi_max = 85.0;
    cfg->light_min = 100;
    cfg->ir_alarm = true;
    cfg->auto_alarm = true;

    cfg->qt_port = 9000;
}

static char *trim_ws(char *s)
{
    char *end;
    while (*s && isspace((unsigned char)*s)) s++;
    if (*s == '\0') return s;
    end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = '\0';
    return s;
}

static void strip_quotes(char *s)
{
    size_t len = strlen(s);
    if (len >= 2 && ((s[0] == '"' && s[len - 1] == '"') ||
                     (s[0] == '\'' && s[len - 1] == '\''))) {
        memmove(s, s + 1, len - 2);
        s[len - 2] = '\0';
    }
}

static bool parse_bool_str(const char *s)
{
    return (strcmp(s, "true") == 0 || strcmp(s, "1") == 0 || strcmp(s, "yes") == 0);
}

int config_yaml_load(const char *path, GatewayConfig *cfg)
{
    FILE *fp;
    char line[512];
    char section[64] = "";

    set_defaults(cfg);
    fp = fopen(path, "r");
    if (!fp) {
        return -1;
    }

    while (fgets(line, sizeof(line), fp)) {
        char *hash = strchr(line, '#');
        char *colon;
        char *p;
        int indent = 0;

        if (hash) *hash = '\0';
        while (line[indent] == ' ') indent++;
        p = trim_ws(line);
        if (*p == '\0') continue;

        colon = strchr(p, ':');
        if (!colon) continue;
        *colon = '\0';

        char *key = trim_ws(p);
        char *val = trim_ws(colon + 1);
        strip_quotes(val);

        if (indent == 0 && *val == '\0') {
            snprintf(section, sizeof(section), "%s", key);
            continue;
        }

        if (strcmp(section, "gateway") == 0) {
            if (strcmp(key, "http_listen") == 0) snprintf(cfg->http_listen, sizeof(cfg->http_listen), "%s", val);
            else if (strcmp(key, "web_root") == 0) snprintf(cfg->web_root, sizeof(cfg->web_root), "%s", val);
            else if (strcmp(key, "log_file") == 0) snprintf(cfg->log_file, sizeof(cfg->log_file), "%s", val);
            else if (strcmp(key, "db_file") == 0) snprintf(cfg->db_file, sizeof(cfg->db_file), "%s", val);
        } else if (strcmp(section, "zigbee") == 0) {
            if (strcmp(key, "enabled") == 0) cfg->zigbee_enabled = parse_bool_str(val);
            else if (strcmp(key, "device") == 0) snprintf(cfg->zigbee_device, sizeof(cfg->zigbee_device), "%s", val);
            else if (strcmp(key, "baudrate") == 0) cfg->zigbee_baudrate = atoi(val);
        } else if (strcmp(section, "mqtt") == 0) {
            if (strcmp(key, "enabled") == 0) cfg->mqtt_enabled = parse_bool_str(val);
            else if (strcmp(key, "host") == 0) snprintf(cfg->mqtt_host, sizeof(cfg->mqtt_host), "%s", val);
            else if (strcmp(key, "port") == 0) cfg->mqtt_port = atoi(val);
            else if (strcmp(key, "client_id") == 0) snprintf(cfg->mqtt_client_id, sizeof(cfg->mqtt_client_id), "%s", val);
            else if (strcmp(key, "username") == 0) snprintf(cfg->mqtt_username, sizeof(cfg->mqtt_username), "%s", val);
            else if (strcmp(key, "password") == 0) snprintf(cfg->mqtt_password, sizeof(cfg->mqtt_password), "%s", val);
            else if (strcmp(key, "topic_up") == 0) snprintf(cfg->mqtt_topic_up, sizeof(cfg->mqtt_topic_up), "%s", val);
            else if (strcmp(key, "topic_down") == 0) snprintf(cfg->mqtt_topic_down, sizeof(cfg->mqtt_topic_down), "%s", val);
        } else if (strcmp(section, "video") == 0) {
            if (strcmp(key, "device") == 0) snprintf(cfg->video_device, sizeof(cfg->video_device), "%s", val);
            else if (strcmp(key, "pixel_format") == 0) snprintf(cfg->video_pixel_format, sizeof(cfg->video_pixel_format), "%s", val);
            else if (strcmp(key, "use_test_src") == 0) cfg->video_use_test_src = parse_bool_str(val);
            else if (strcmp(key, "width") == 0) cfg->video_width = atoi(val);
            else if (strcmp(key, "height") == 0) cfg->video_height = atoi(val);
            else if (strcmp(key, "fps") == 0) cfg->video_fps = atoi(val);
            else if (strcmp(key, "snapshot_dir") == 0) snprintf(cfg->snapshot_dir, sizeof(cfg->snapshot_dir), "%s", val);
            else if (strcmp(key, "record_dir") == 0) snprintf(cfg->record_dir, sizeof(cfg->record_dir), "%s", val);
        } else if (strcmp(section, "thresholds") == 0) {
            if (strcmp(key, "temp_max") == 0) cfg->temp_max = atof(val);
            else if (strcmp(key, "humi_max") == 0) cfg->humi_max = atof(val);
            else if (strcmp(key, "light_min") == 0) cfg->light_min = atoi(val);
            else if (strcmp(key, "ir_alarm") == 0) cfg->ir_alarm = parse_bool_str(val);
            else if (strcmp(key, "auto_alarm") == 0) cfg->auto_alarm = parse_bool_str(val);
        } else if (strcmp(section, "qt_server") == 0) {
            if (strcmp(key, "port") == 0) cfg->qt_port = atoi(val);
        }
    }

    fclose(fp);
    return 0;
}

int config_yaml_save_thresholds(const char *path, const GatewayConfig *cfg)
{
    FILE *fp = fopen(path, "w");
    if (!fp) {
        return -1;
    }

    fprintf(fp, "# RK3568 智能网关配置文件 (YAML)\n\n");
    fprintf(fp, "gateway:\n");
    fprintf(fp, "  http_listen: \"%s\"\n", cfg->http_listen);
    fprintf(fp, "  web_root: \"%s\"\n", cfg->web_root);
    fprintf(fp, "  log_file: \"%s\"\n", cfg->log_file);
    fprintf(fp, "  db_file: \"%s\"\n\n", cfg->db_file);

    fprintf(fp, "zigbee:\n");
    fprintf(fp, "  enabled: %s\n", cfg->zigbee_enabled ? "true" : "false");
    fprintf(fp, "  device: \"%s\"\n", cfg->zigbee_device);
    fprintf(fp, "  baudrate: %d\n\n", cfg->zigbee_baudrate);

    fprintf(fp, "mqtt:\n");
    fprintf(fp, "  enabled: %s\n", cfg->mqtt_enabled ? "true" : "false");
    fprintf(fp, "  host: \"%s\"\n", cfg->mqtt_host);
    fprintf(fp, "  port: %d\n", cfg->mqtt_port);
    fprintf(fp, "  client_id: \"%s\"\n", cfg->mqtt_client_id);
    fprintf(fp, "  username: \"%s\"\n", cfg->mqtt_username);
    fprintf(fp, "  password: \"%s\"\n", cfg->mqtt_password);
    fprintf(fp, "  topic_up: \"%s\"\n", cfg->mqtt_topic_up);
    fprintf(fp, "  topic_down: \"%s\"\n\n", cfg->mqtt_topic_down);

    fprintf(fp, "video:\n");
    fprintf(fp, "  device: \"%s\"\n", cfg->video_device);
    fprintf(fp, "  pixel_format: \"%s\"\n", cfg->video_pixel_format);
    fprintf(fp, "  use_test_src: %s\n", cfg->video_use_test_src ? "true" : "false");
    fprintf(fp, "  width: %d\n", cfg->video_width);
    fprintf(fp, "  height: %d\n", cfg->video_height);
    fprintf(fp, "  fps: %d\n", cfg->video_fps);
    fprintf(fp, "  snapshot_dir: \"%s\"\n", cfg->snapshot_dir);
    fprintf(fp, "  record_dir: \"%s\"\n\n", cfg->record_dir);

    fprintf(fp, "thresholds:\n");
    fprintf(fp, "  temp_max: %.1f\n", cfg->temp_max);
    fprintf(fp, "  humi_max: %.1f\n", cfg->humi_max);
    fprintf(fp, "  light_min: %d\n", cfg->light_min);
    fprintf(fp, "  ir_alarm: %s\n", cfg->ir_alarm ? "true" : "false");
    fprintf(fp, "  auto_alarm: %s\n\n", cfg->auto_alarm ? "true" : "false");

    fprintf(fp, "qt_server:\n");
    fprintf(fp, "  port: %d\n", cfg->qt_port);

    fclose(fp);
    return 0;
}
