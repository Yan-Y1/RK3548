#ifndef LOGGER_H
#define LOGGER_H

#include <stddef.h>

void logger_init(const char *file_path);
void logger_close(void);
void logger_log(const char *level, const char *fmt, ...);
/* 返回 JSON 数组字符串，如 ["[10:30:01] ...", ...] */
void logger_get_recent_json(char *out_buf, size_t max_len);

#endif /* LOGGER_H */
