#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

int  http_server_start(const char *listen_addr, const char *web_root);
void http_server_poll(int timeout_ms);
void http_server_broadcast_ws(const char *json_str);
void http_server_stop(void);

#endif /* HTTP_SERVER_H */
