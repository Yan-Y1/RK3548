#include "protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t parse_int_field(const char *json, const char *key, int *out_val)
{
    char pattern[32];
    const char *p;
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    p = strstr(json, pattern);
    if (!p) {
        return 0;
    }
    p = strchr(p + strlen(pattern), ':');
    if (!p) {
        return 0;
    }
    p++;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == 't' || *p == 'T') {
        *out_val = 1;
        return 1;
    }
    if (*p == 'f' || *p == 'F') {
        *out_val = 0;
        return 1;
    }
    *out_val = atoi(p);
    return 1;
}

void Protocol_BuildSensorJson(const DeviceState_t *st, char *buf, uint16_t max_len)
{
    snprintf(buf, max_len,
             "{\"type\":\"sensor\",\"temp\":%.1f,\"humi\":%.1f,\"light\":%u,"
             "\"ir\":%u,\"led_on\":%u,\"led_bri\":%u,"
             "\"motor_on\":%u,\"motor_spd\":%u,\"motor_dir\":%u,\"buzzer\":%u}",
             st->temp, st->humi, st->light,
             st->ir, st->led_on, st->led_bri,
             st->motor_on, st->motor_spd, st->motor_dir, st->buzzer);
}

uint8_t Protocol_ParseControlJson(const char *json, DeviceState_t *st)
{
    int val = 0;
    uint8_t updated = 0;

    if (parse_int_field(json, "led_on", &val)) {
        st->led_on = val ? 1 : 0;
        updated = 1;
    }
    if (parse_int_field(json, "led_bri", &val) || parse_int_field(json, "led_br", &val)) {
        if (val < 0) val = 0;
        if (val > 100) val = 100;
        st->led_bri = (uint8_t)val;
        updated = 1;
    }
    if (parse_int_field(json, "motor_on", &val)) {
        st->motor_on = val ? 1 : 0;
        updated = 1;
    }
    if (parse_int_field(json, "motor_spd", &val) || parse_int_field(json, "motor_sp", &val)) {
        if (val < 0) val = 0;
        if (val > 100) val = 100;
        st->motor_spd = (uint8_t)val;
        updated = 1;
    }
    if (parse_int_field(json, "motor_dir", &val)) {
        st->motor_dir = val ? 1 : 0;
        updated = 1;
    }
    if (parse_int_field(json, "buzzer", &val)) {
        st->buzzer = val ? 1 : 0;
        updated = 1;
    }
    return updated;
}
