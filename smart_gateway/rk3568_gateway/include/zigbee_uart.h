#ifndef ZIGBEE_UART_H
#define ZIGBEE_UART_H

#include <stdbool.h>

typedef void (*zigbee_rx_cb_t)(const char *line);

int  zigbee_uart_start(const char *device, int baudrate, zigbee_rx_cb_t cb);
void zigbee_uart_stop(void);
int  zigbee_uart_send_line(const char *json_line);
bool zigbee_uart_is_ready(void);

#endif /* ZIGBEE_UART_H */
