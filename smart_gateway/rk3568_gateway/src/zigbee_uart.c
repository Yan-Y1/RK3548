#include "zigbee_uart.h"
#include "logger.h"
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <stdatomic.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

#define MAX_ZIGBEE_PORTS 4

typedef struct {
    int  fd;
    char dev[64];
    char line[512];
    size_t len;
} ZigBeePort;

static ZigBeePort s_ports[MAX_ZIGBEE_PORTS];
static atomic_int s_port_count = 0;
static int s_baud;
static bool s_auto;
static atomic_bool s_running = false;
static pthread_t s_rx_thread;
static pthread_mutex_t s_tx_lock = PTHREAD_MUTEX_INITIALIZER;
static zigbee_rx_cb_t s_rx_cb = NULL;

static speed_t map_baudrate(int baud)
{
    switch (baud) {
    case 2400:   return B2400;
    case 4800:   return B4800;
    case 9600:   return B9600;
    case 19200:  return B19200;
    case 38400:  return B38400;
    case 57600:  return B57600;
    case 115200:
    default:     return B115200;
    }
}

static bool port_already_added(const char *dev)
{
    for (int i = 0; i < s_port_count; i++) {
        if (strcmp(s_ports[i].dev, dev) == 0) {
            return true;
        }
    }
    return false;
}

static int open_serial_port(const char *device, int baudrate)
{
    struct termios tty;
    speed_t spd = map_baudrate(baudrate);

    if (!device || !device[0] || s_port_count >= MAX_ZIGBEE_PORTS || port_already_added(device)) {
        return -1;
    }

    int fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        return -1;
    }

    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        close(fd);
        return -1;
    }

    cfsetospeed(&tty, spd);
    cfsetispeed(&tty, spd);

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_iflag &= ~(IGNBRK | IXON | IXOFF | IXANY);
    tty.c_lflag = 0;
    tty.c_oflag = 0;
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 1;
    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~(PARENB | PARODD | CSTOPB | CRTSCTS);

    tcsetattr(fd, TCSANOW, &tty);
    tcflush(fd, TCIOFLUSH);

    int idx = s_port_count;
    s_ports[idx].fd = fd;
    snprintf(s_ports[idx].dev, sizeof(s_ports[idx].dev), "%s", device);
    s_ports[idx].len = 0;

    s_port_count++;
    logger_log("INFO", "ZigBee DL-30 UART opened: %s @ %d bps", device, baudrate);
    return 0;
}

static void detect_usb_zigbee_ports(int baudrate)
{
    DIR *dir = opendir("/sys/class/tty");
    if (!dir) return;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && s_port_count < MAX_ZIGBEE_PORTS) {
        if (strncmp(ent->d_name, "ttyUSB", 6) != 0) {
            continue;
        }
        char link_path[256];
        char target[256];
        snprintf(link_path, sizeof(link_path), "/sys/class/tty/%s/device/driver", ent->d_name);
        ssize_t r = readlink(link_path, target, sizeof(target) - 1);
        if (r <= 0) continue;
        target[r] = '\0';

        /* 仅自动挂载 USB 转串口芯片 (CH340/CP210x/FTDI/PL2303)，跳过 4G 模块 option1 */
        if (strstr(target, "ch341") || strstr(target, "cp210x") ||
            strstr(target, "ftdi_sio") || strstr(target, "pl2303")) {
            char dev_path[64];
            snprintf(dev_path, sizeof(dev_path), "/dev/%s", ent->d_name);
            if (open_serial_port(dev_path, baudrate) == 0) break;
        }
    }
    closedir(dir);
}

static void process_port_bytes(ZigBeePort *p)
{
    char buf[128];
    for (;;) {
        ssize_t n = read(p->fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        for (ssize_t i = 0; i < n; i++) {
            char ch = buf[i];
            if (ch == '\n') {
                if (p->len > 0) {
                    p->line[p->len] = '\0';
                    char *json_start = strchr(p->line, '{');
                    if (json_start && s_rx_cb) {
                        s_rx_cb(json_start);
                    }
                    p->len = 0;
                }
            } else if (ch != '\r') {
                if (p->len < sizeof(p->line) - 1) {
                    p->line[p->len++] = ch;
                } else {
                    p->len = 0;
                }
            }
        }
    }
}

static void *zigbee_rx_loop(void *arg)
{
    (void)arg;
    time_t last_scan = 0;
    while (s_running) {
        if (s_auto && time(NULL) != last_scan) {
            last_scan = time(NULL);
            pthread_mutex_lock(&s_tx_lock);
            for (int i = s_port_count - 1; i >= 0; --i) {
                struct pollfd check = {.fd = s_ports[i].fd, .events = POLLIN};
                if (poll(&check, 1, 0) > 0 && (check.revents & (POLLHUP | POLLERR | POLLNVAL))) {
                    logger_log("WARN", "ZigBee disconnected: %s", s_ports[i].dev);
                    close(s_ports[i].fd);
                    s_ports[i] = s_ports[s_port_count - 1];
                    --s_port_count;
                }
            }
            if (!s_port_count) detect_usb_zigbee_ports(s_baud);
            pthread_mutex_unlock(&s_tx_lock);
        }
        fd_set rfds;
        FD_ZERO(&rfds);
        int maxfd = -1;
        for (int i = 0; i < s_port_count; i++) {
            if (s_ports[i].fd >= 0) {
                FD_SET(s_ports[i].fd, &rfds);
                if (s_ports[i].fd > maxfd) maxfd = s_ports[i].fd;
            }
        }
        if (maxfd < 0) {
            usleep(50000);
            continue;
        }
        struct timeval tv = {0, 100000};
        int r = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (r > 0) {
            for (int i = 0; i < s_port_count; i++) {
                if (s_ports[i].fd >= 0 && FD_ISSET(s_ports[i].fd, &rfds)) {
                    process_port_bytes(&s_ports[i]);
                }
            }
        }
    }
    return NULL;
}

int zigbee_uart_start(const char *device, int baudrate, zigbee_rx_cb_t cb)
{
    s_rx_cb = cb;
    s_port_count = 0;
    for (int i = 0; i < MAX_ZIGBEE_PORTS; i++) {
        s_ports[i].fd = -1;
        s_ports[i].dev[0] = '\0';
        s_ports[i].len = 0;
    }

    s_auto = !device || !device[0] || strcmp(device, "auto") == 0;
    s_baud = baudrate;
    if (!s_auto && open_serial_port(device, baudrate) < 0) {
        logger_log("WARN", "ZigBee UART open %s failed: %s", device, strerror(errno));
        return -1;
    }
    if (s_auto) detect_usb_zigbee_ports(baudrate);

    s_running = true;
    pthread_create(&s_rx_thread, NULL, zigbee_rx_loop, NULL);
    return 0;
}

void zigbee_uart_stop(void)
{
    if (s_running) {
        s_running = false;
        pthread_join(s_rx_thread, NULL);
    }
    for (int i = 0; i < s_port_count; i++) {
        if (s_ports[i].fd >= 0) {
            close(s_ports[i].fd);
            s_ports[i].fd = -1;
        }
    }
    s_port_count = 0;
}

int zigbee_uart_send_line(const char *json_line)
{
    char buf[512];
    int len;
    int sent_ok = 0;

    if (s_port_count == 0 || !json_line) {
        return -1;
    }
    len = snprintf(buf, sizeof(buf), "%s\r\n", json_line);
    if (len <= 0 || len >= (int)sizeof(buf)) {
        return -1;
    }

    pthread_mutex_lock(&s_tx_lock);
    for (int i = 0; i < s_port_count; i++) {
        if (s_ports[i].fd >= 0) {
            ssize_t w = write(s_ports[i].fd, buf, (size_t)len);
            if (w == len) {
                sent_ok++;
            }
        }
    }
    pthread_mutex_unlock(&s_tx_lock);
    return (sent_ok > 0) ? 0 : -1;
}

bool zigbee_uart_is_ready(void)
{
    return s_port_count > 0;
}
