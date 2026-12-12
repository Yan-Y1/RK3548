#include "mqtt_client.h"
#include "logger.h"
#include "mongoose.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TX_QUEUE_CAP 16

typedef struct {
    char topic[128];
    char payload[512];
} MqttTxMsg;

static struct mg_mgr s_mgr;
static struct mg_connection *s_conn = NULL;
static pthread_t s_thread;
static volatile bool s_running = false;
static volatile bool s_connected = false;

static char s_url[256] = {0};
static char s_client_id[64] = {0};
static char s_user[64] = {0};
static char s_pass[64] = {0};
static char s_topic_up[128] = {0};
static char s_topic_down[128] = {0};
static mqtt_msg_cb_t s_cb = NULL;

static pthread_mutex_t s_tx_lock = PTHREAD_MUTEX_INITIALIZER;
static MqttTxMsg s_tx_queue[TX_QUEUE_CAP];
static int s_tx_head = 0;
static int s_tx_tail = 0;
static int s_tx_count = 0;

static void mqtt_ev_handler(struct mg_connection *c, int ev, void *ev_data)
{
    if (ev == MG_EV_MQTT_OPEN) {
        int status = ev_data ? *(int *)ev_data : -1;
        if (status == 0) {
            s_connected = true;
            logger_log("INFO", "MQTT broker connected (%s)", s_url);
            if (s_topic_up[0]) {
                struct mg_mqtt_opts sub_opts;
                memset(&sub_opts, 0, sizeof(sub_opts));
                sub_opts.topic = mg_str(s_topic_up);
                sub_opts.qos = 1;
                mg_mqtt_sub(c, &sub_opts);
            }
            if (s_topic_down[0]) {
                struct mg_mqtt_opts sub_opts;
                memset(&sub_opts, 0, sizeof(sub_opts));
                sub_opts.topic = mg_str(s_topic_down);
                sub_opts.qos = 1;
                mg_mqtt_sub(c, &sub_opts);
            }
            if (strcmp(s_topic_up, "downlink/cmd") != 0 && strcmp(s_topic_down, "downlink/cmd") != 0) {
                struct mg_mqtt_opts sub_opts;
                memset(&sub_opts, 0, sizeof(sub_opts));
                sub_opts.topic = mg_str("downlink/cmd");
                sub_opts.qos = 1;
                mg_mqtt_sub(c, &sub_opts);
            }
        } else {
            s_connected = false;
            logger_log("WARN", "MQTT connect error rc=%d", status);
        }
    } else if (ev == MG_EV_MQTT_MSG) {
        struct mg_mqtt_message *mm = (struct mg_mqtt_message *)ev_data;
        if (mm && mm->topic.len > 0 && mm->data.len > 0 && s_cb) {
            char *topic = (char *)malloc(mm->topic.len + 1);
            char *payload = (char *)malloc(mm->data.len + 1);
            if (topic && payload) {
                memcpy(topic, mm->topic.buf, mm->topic.len);
                topic[mm->topic.len] = '\0';
                memcpy(payload, mm->data.buf, mm->data.len);
                payload[mm->data.len] = '\0';
                s_cb(topic, payload);
            }
            free(topic);
            free(payload);
        }
    } else if (ev == MG_EV_ERROR) {
        logger_log("WARN", "MQTT error: %s", ev_data ? (const char *)ev_data : "unknown");
    } else if (ev == MG_EV_CLOSE) {
        if (s_connected) {
            logger_log("WARN", "MQTT disconnected");
        }
        s_connected = false;
        s_conn = NULL;
    }
}

static void start_connect(void)
{
    struct mg_mqtt_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.client_id = mg_str(s_client_id[0] ? s_client_id : "RK3568_Gateway");
    if (s_user[0]) {
        opts.user = mg_str(s_user);
    }
    if (s_pass[0]) {
        opts.pass = mg_str(s_pass);
    }
    opts.version = 4;
    opts.keepalive = 30;
    opts.clean = true;

    s_conn = mg_mqtt_connect(&s_mgr, s_url, &opts, mqtt_ev_handler, NULL);
    if (!s_conn) {
        logger_log("WARN", "MQTT connect init failed (%s)", s_url);
    }
}

static void *mqtt_loop(void *arg)
{
    time_t last_reconnect = 0;
    time_t last_ping = 0;
    (void)arg;

    mg_mgr_init(&s_mgr);
    start_connect();
    last_reconnect = time(NULL);
    last_ping = last_reconnect;

    while (s_running) {
        mg_mgr_poll(&s_mgr, 50);
        time_t now = time(NULL);

        if (!s_conn && (now - last_reconnect) >= 3) {
            last_reconnect = now;
            start_connect();
        }

        if (s_conn && s_connected) {
            if ((now - last_ping) >= 20) {
                last_ping = now;
                mg_mqtt_ping(s_conn);
            }

            for (;;) {
                MqttTxMsg msg;
                pthread_mutex_lock(&s_tx_lock);
                if (s_tx_count == 0) {
                    pthread_mutex_unlock(&s_tx_lock);
                    break;
                }
                msg = s_tx_queue[s_tx_head];
                s_tx_head = (s_tx_head + 1) % TX_QUEUE_CAP;
                s_tx_count--;
                pthread_mutex_unlock(&s_tx_lock);

                struct mg_mqtt_opts pub_opts;
                memset(&pub_opts, 0, sizeof(pub_opts));
                pub_opts.topic = mg_str(msg.topic);
                pub_opts.message = mg_str(msg.payload);
                pub_opts.qos = 1;
                mg_mqtt_pub(s_conn, &pub_opts);
            }
        }
    }

    mg_mgr_free(&s_mgr);
    s_conn = NULL;
    s_connected = false;
    return NULL;
}

int mqtt_client_start(const char *host, int port, const char *client_id,
                      const char *user, const char *pass,
                      const char *topic_up, const char *topic_down,
                      mqtt_msg_cb_t cb)
{
    s_cb = cb;
    snprintf(s_url, sizeof(s_url), "mqtt://%s:%d", host ? host : "127.0.0.1", port > 0 ? port : 1883);
    snprintf(s_client_id, sizeof(s_client_id), "%s", client_id ? client_id : "RK3568_Gateway");
    snprintf(s_user, sizeof(s_user), "%s", user ? user : "");
    snprintf(s_pass, sizeof(s_pass), "%s", pass ? pass : "");
    snprintf(s_topic_up, sizeof(s_topic_up), "%s", topic_up ? topic_up : "");
    snprintf(s_topic_down, sizeof(s_topic_down), "%s", topic_down ? topic_down : "");

    s_running = true;
    if (pthread_create(&s_thread, NULL, mqtt_loop, NULL) != 0) {
        s_running = false;
        logger_log("ERR", "MQTT thread create failed");
        return -1;
    }
    return 0;
}

void mqtt_client_stop(void)
{
    if (s_running) {
        s_running = false;
        pthread_join(s_thread, NULL);
    }
    s_connected = false;
}

int mqtt_client_publish(const char *topic, const char *payload)
{
    if (!s_running || !s_connected || !topic || !payload) {
        return -1;
    }
    pthread_mutex_lock(&s_tx_lock);
    if (s_tx_count == TX_QUEUE_CAP) {
        s_tx_head = (s_tx_head + 1) % TX_QUEUE_CAP;
        s_tx_count--;
    }
    snprintf(s_tx_queue[s_tx_tail].topic, sizeof(s_tx_queue[s_tx_tail].topic), "%s", topic);
    snprintf(s_tx_queue[s_tx_tail].payload, sizeof(s_tx_queue[s_tx_tail].payload), "%s", payload);
    s_tx_tail = (s_tx_tail + 1) % TX_QUEUE_CAP;
    s_tx_count++;
    pthread_mutex_unlock(&s_tx_lock);
    return 0;
}

bool mqtt_client_is_connected(void)
{
    return s_connected;
}
