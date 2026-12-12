#include "logger.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define LOG_RING_SIZE 80
#define LOG_LINE_MAX  256

static FILE *s_fp = NULL;
static pthread_mutex_t s_log_lock = PTHREAD_MUTEX_INITIALIZER;
static char s_ring[LOG_RING_SIZE][LOG_LINE_MAX];
static int s_ring_head = 0;
static int s_ring_count = 0;

void logger_init(const char *file_path)
{
    pthread_mutex_lock(&s_log_lock);
    if (s_fp) {
        fclose(s_fp);
        s_fp = NULL;
    }
    if (file_path && file_path[0]) {
        s_fp = fopen(file_path, "a");
    }
    pthread_mutex_unlock(&s_log_lock);
}

void logger_close(void)
{
    pthread_mutex_lock(&s_log_lock);
    if (s_fp) {
        fflush(s_fp);
        fclose(s_fp);
        s_fp = NULL;
    }
    pthread_mutex_unlock(&s_log_lock);
}

void logger_log(const char *level, const char *fmt, ...)
{
    time_t now = time(NULL);
    struct tm tm_now;
    char msg[200];
    char line_ui[LOG_LINE_MAX];
    char line_file[300];
    va_list ap;

    localtime_r(&now, &tm_now);

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    snprintf(line_ui, sizeof(line_ui), "[%02d:%02d:%02d] %s",
             tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, msg);

    snprintf(line_file, sizeof(line_file),
             "[%04d-%02d-%02d %02d:%02d:%02d] [%s] %s",
             tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
             tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
             level ? level : "INFO", msg);

    pthread_mutex_lock(&s_log_lock);
    printf("%s\n", line_file);
    fflush(stdout);
    if (s_fp) {
        fprintf(s_fp, "%s\n", line_file);
        fflush(s_fp);
    }

    snprintf(s_ring[s_ring_head], LOG_LINE_MAX, "%s", line_ui);
    s_ring_head = (s_ring_head + 1) % LOG_RING_SIZE;
    if (s_ring_count < LOG_RING_SIZE) {
        s_ring_count++;
    }
    pthread_mutex_unlock(&s_log_lock);
}

static void json_escape_append(char *dst, size_t max_len, size_t *pos, const char *src)
{
    while (*src && *pos + 2 < max_len) {
        char c = *src++;
        if (c == '"' || c == '\\') {
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = c;
        } else if ((unsigned char)c >= 0x20) {
            dst[(*pos)++] = c;
        }
    }
}

void logger_get_recent_json(char *out_buf, size_t max_len)
{
    size_t pos = 0;
    int start, i;

    if (max_len < 4) {
        return;
    }

    pthread_mutex_lock(&s_log_lock);
    out_buf[pos++] = '[';
    start = (s_ring_count == LOG_RING_SIZE) ? s_ring_head : 0;
    for (i = 0; i < s_ring_count; i++) {
        int idx = (start + i) % LOG_RING_SIZE;
        if (pos + 16 >= max_len) {
            break;
        }
        if (i > 0) {
            out_buf[pos++] = ',';
        }
        out_buf[pos++] = '"';
        json_escape_append(out_buf, max_len - 4, &pos, s_ring[idx]);
        out_buf[pos++] = '"';
    }
    out_buf[pos++] = ']';
    out_buf[pos] = '\0';
    pthread_mutex_unlock(&s_log_lock);
}
