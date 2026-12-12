#include "qt_server.h"
#include "gateway_types.h"
#include "logger.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_QT_CLIENTS 16

static int s_listen_fd = -1;
static volatile bool s_running = false;
static pthread_t s_accept_thread;
static int s_clients[MAX_QT_CLIENTS];
static pthread_mutex_t s_cli_lock = PTHREAD_MUTEX_INITIALIZER;

static void *qt_client_rx_thread(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char line[512];
    size_t pos = 0;
    char ch;

    while (s_running) {
        ssize_t n = recv(fd, &ch, 1, 0);
        if (n > 0) {
            if (ch == '\n') {
                if (pos > 0) {
                    line[pos] = '\0';
                    gateway_on_control_json(line, "qt");
                    pos = 0;
                }
            } else if (ch != '\r') {
                if (pos < sizeof(line) - 1) {
                    line[pos++] = ch;
                } else {
                    pos = 0;
                }
            }
        } else if (n == 0 || (n < 0 && errno != EINTR)) {
            break;
        }
    }

    pthread_mutex_lock(&s_cli_lock);
    for (int i = 0; i < MAX_QT_CLIENTS; i++) {
        if (s_clients[i] == fd) {
            s_clients[i] = -1;
            break;
        }
    }
    pthread_mutex_unlock(&s_cli_lock);
    close(fd);
    logger_log("INFO", "Qt client disconnected");
    return NULL;
}

static void *qt_accept_loop(void *arg)
{
    (void)arg;
    while (s_running && s_listen_fd >= 0) {
        struct sockaddr_in cli_addr;
        socklen_t len = sizeof(cli_addr);
        int cfd = accept(s_listen_fd, (struct sockaddr *)&cli_addr, &len);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            usleep(20000);
            continue;
        }

        pthread_mutex_lock(&s_cli_lock);
        int added = 0;
        for (int i = 0; i < MAX_QT_CLIENTS; i++) {
            if (s_clients[i] < 0) {
                s_clients[i] = cfd;
                added = 1;
                break;
            }
        }
        pthread_mutex_unlock(&s_cli_lock);

        if (added) {
            pthread_t th;
            pthread_create(&th, NULL, qt_client_rx_thread, (void *)(intptr_t)cfd);
            pthread_detach(th);
            logger_log("INFO", "Qt client connected from %s:%d",
                       inet_ntoa(cli_addr.sin_addr), ntohs(cli_addr.sin_port));
        } else {
            close(cfd);
        }
    }
    return NULL;
}

int qt_server_start(int port)
{
    struct sockaddr_in addr;
    int opt = 1;

    for (int i = 0; i < MAX_QT_CLIENTS; i++) {
        s_clients[i] = -1;
    }

    s_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (s_listen_fd < 0) {
        logger_log("ERR", "Qt TCP socket failed");
        return -1;
    }

    setsockopt(s_listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(s_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        logger_log("ERR", "Qt TCP bind port %d failed: %s", port, strerror(errno));
        close(s_listen_fd);
        s_listen_fd = -1;
        return -1;
    }

    listen(s_listen_fd, 8);
    s_running = true;
    pthread_create(&s_accept_thread, NULL, qt_accept_loop, NULL);
    logger_log("INFO", "Qt TCP server listening on port %d", port);
    return 0;
}

void qt_server_stop(void)
{
    s_running = false;
    if (s_listen_fd >= 0) {
        shutdown(s_listen_fd, SHUT_RDWR);
        close(s_listen_fd);
        s_listen_fd = -1;
        pthread_join(s_accept_thread, NULL);
    }
    pthread_mutex_lock(&s_cli_lock);
    for (int i = 0; i < MAX_QT_CLIENTS; i++) {
        if (s_clients[i] >= 0) {
            close(s_clients[i]);
            s_clients[i] = -1;
        }
    }
    pthread_mutex_unlock(&s_cli_lock);
}

void qt_server_broadcast_line(const char *json_line)
{
    char buf[1024];
    int len;
    if (!json_line) return;
    len = snprintf(buf, sizeof(buf), "%s\n", json_line);
    if (len <= 0 || len >= (int)sizeof(buf)) return;

    pthread_mutex_lock(&s_cli_lock);
    for (int i = 0; i < MAX_QT_CLIENTS; i++) {
        if (s_clients[i] >= 0) {
            send(s_clients[i], buf, (size_t)len, MSG_NOSIGNAL);
        }
    }
    pthread_mutex_unlock(&s_cli_lock);
}
