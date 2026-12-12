#ifndef DB_SQLITE_H
#define DB_SQLITE_H

#include "gateway_types.h"
#include <stddef.h>

int  db_sqlite_init(const char *db_path);
void db_sqlite_close(void);
void db_sqlite_insert_sensor(const GatewayState *st, const char *channel);
void db_sqlite_insert_control(const char *source, const char *payload);
void db_sqlite_insert_alarm(const char *reason, double value);
void db_sqlite_query_history_json(int limit, char *out_buf, size_t max_len);

#endif /* DB_SQLITE_H */
