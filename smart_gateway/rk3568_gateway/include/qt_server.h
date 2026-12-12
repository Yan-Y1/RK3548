#ifndef QT_SERVER_H
#define QT_SERVER_H

int  qt_server_start(int port);
void qt_server_stop(void);
void qt_server_broadcast_line(const char *json_line);

#endif /* QT_SERVER_H */
