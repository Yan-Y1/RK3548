#ifndef MQTT_CLIENT_H
#define MQTT_CLIENT_H

#include <stdbool.h>

typedef void (*mqtt_msg_cb_t)(const char *topic, const char *payload);

int  mqtt_client_start(const char *host, int port, const char *client_id,
                       const char *user, const char *pass,
                       const char *topic_up, const char *topic_down,
                       mqtt_msg_cb_t cb);
void mqtt_client_stop(void);
int  mqtt_client_publish(const char *topic, const char *payload);
bool mqtt_client_is_connected(void);

#endif /* MQTT_CLIENT_H */
