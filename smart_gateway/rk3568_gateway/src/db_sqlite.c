#include "db_sqlite.h"
#include "logger.h"
#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <string.h>

static sqlite3 *s_db = NULL;
static pthread_mutex_t s_db_lock = PTHREAD_MUTEX_INITIALIZER;

int db_sqlite_init(const char *db_path)
{
    const char *sql =
        "CREATE TABLE IF NOT EXISTS sensor_data ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  ts DATETIME DEFAULT (datetime('now','localtime')),"
        "  channel TEXT,"
        "  temp REAL, humi REAL, light INTEGER, ir INTEGER, ir_trig INTEGER DEFAULT 0"
        ");"
        "CREATE TABLE IF NOT EXISTS control_logs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  ts DATETIME DEFAULT (datetime('now','localtime')),"
        "  source TEXT, payload TEXT"
        ");"
        "CREATE TABLE IF NOT EXISTS alarm_records ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  ts DATETIME DEFAULT (datetime('now','localtime')),"
        "  reason TEXT, val REAL"
        ");";

    char *err = NULL;
    pthread_mutex_lock(&s_db_lock);
    if (sqlite3_open(db_path, &s_db) != SQLITE_OK) {
        logger_log("ERR", "SQLite open failed: %s", sqlite3_errmsg(s_db));
        pthread_mutex_unlock(&s_db_lock);
        return -1;
    }
    if (sqlite3_exec(s_db, sql, NULL, NULL, &err) != SQLITE_OK) {
        logger_log("ERR", "SQLite schema failed: %s", err ? err : "unknown");
        sqlite3_free(err);
        pthread_mutex_unlock(&s_db_lock);
        return -1;
    }
    /* 兼容旧库平滑迁移：补充 ir_trig 列（已存在则忽略） */
    sqlite3_exec(s_db, "ALTER TABLE sensor_data ADD COLUMN ir_trig INTEGER DEFAULT 0;", NULL, NULL, NULL);
    pthread_mutex_unlock(&s_db_lock);
    logger_log("INFO", "SQLite initialized: %s", db_path);
    return 0;
}

void db_sqlite_close(void)
{
    pthread_mutex_lock(&s_db_lock);
    if (s_db) {
        sqlite3_close(s_db);
        s_db = NULL;
    }
    pthread_mutex_unlock(&s_db_lock);
}

void db_sqlite_insert_sensor(const GatewayState *st, const char *channel)
{
    sqlite3_stmt *stmt = NULL;
    const char *sql = "INSERT INTO sensor_data(channel, temp, humi, light, ir, ir_trig) VALUES(?,?,?,?,?,?);";

    pthread_mutex_lock(&s_db_lock);
    if (!s_db) {
        pthread_mutex_unlock(&s_db_lock);
        return;
    }
    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, channel ? channel : "unknown", -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 2, st->temp);
        sqlite3_bind_double(stmt, 3, st->humi);
        sqlite3_bind_int(stmt, 4, st->light);
        sqlite3_bind_int(stmt, 5, st->ir);
        sqlite3_bind_int(stmt, 6, st->ir_trig);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&s_db_lock);
}

void db_sqlite_insert_control(const char *source, const char *payload)
{
    sqlite3_stmt *stmt = NULL;
    const char *sql = "INSERT INTO control_logs(source, payload) VALUES(?,?);";

    pthread_mutex_lock(&s_db_lock);
    if (!s_db) {
        pthread_mutex_unlock(&s_db_lock);
        return;
    }
    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, source ? source : "web", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, payload ? payload : "", -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&s_db_lock);
}

void db_sqlite_insert_alarm(const char *reason, double value)
{
    sqlite3_stmt *stmt = NULL;
    const char *sql = "INSERT INTO alarm_records(reason, val) VALUES(?,?);";

    pthread_mutex_lock(&s_db_lock);
    if (!s_db) {
        pthread_mutex_unlock(&s_db_lock);
        return;
    }
    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, reason ? reason : "alarm", -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 2, value);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&s_db_lock);
}

void db_sqlite_query_history_json(int limit, char *out_buf, size_t max_len)
{
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT ts, channel, temp, humi, light, ir, ir_trig FROM sensor_data "
        "ORDER BY id DESC LIMIT ?;";
    size_t pos = 0;
    int first = 1;

    if (max_len < 4) return;
    out_buf[pos++] = '[';

    pthread_mutex_lock(&s_db_lock);
    if (s_db && sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, limit > 0 ? limit : 20);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *ts = (const char *)sqlite3_column_text(stmt, 0);
            const char *ch = (const char *)sqlite3_column_text(stmt, 1);
            double t = sqlite3_column_double(stmt, 2);
            double h = sqlite3_column_double(stmt, 3);
            int l = sqlite3_column_int(stmt, 4);
            int ir = sqlite3_column_int(stmt, 5);
            int ir_trig = sqlite3_column_int(stmt, 6);
            char item[224];
            int n = snprintf(item, sizeof(item),
                             "%s{\"ts\":\"%s\",\"ch\":\"%s\",\"temp\":%.1f,\"humi\":%.1f,\"light\":%d,\"ir\":%d,\"ir_trig\":%d}",
                             first ? "" : ",",
                             ts ? ts : "", ch ? ch : "", t, h, l, ir, ir_trig);
            if (pos + (size_t)n + 2 >= max_len) break;
            memcpy(out_buf + pos, item, (size_t)n);
            pos += (size_t)n;
            first = 0;
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&s_db_lock);

    out_buf[pos++] = ']';
    out_buf[pos] = '\0';
}
