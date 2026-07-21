#ifndef MICROROS_TRANSPORT_H
#define MICROROS_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <lwip/sockets.h>
#include <uxr/client/profile/transport/custom/custom_transport.h>

typedef struct {
  int fd;
  struct sockaddr_in agent_addr;
} microros_udp_args_t;

/* LWIP UDP custom transport 콜백 — 반드시 RMW 레벨로 등록할 것:
 *   rmw_uros_set_custom_transport(false, &args, open, close, write, read)
 * (XRCE 레벨 uxr_set_custom_transport_callbacks 등록은 PAGE_FAULT 이력 있음) */
bool microros_udp_open(uxrCustomTransport *transport);
bool microros_udp_close(uxrCustomTransport *transport);
size_t microros_udp_write(uxrCustomTransport *transport, const uint8_t *buffer,
                          size_t length, uint8_t *error_code);
size_t microros_udp_read(uxrCustomTransport *transport, uint8_t *buffer,
                         size_t length, int timeout, uint8_t *error_code);

/* args에 agent 주소를 채운다 (등록 전 1회) */
bool microros_udp_args_init(microros_udp_args_t *args, const char *agent_ip,
                            uint16_t agent_port);

#endif /* MICROROS_TRANSPORT_H */
