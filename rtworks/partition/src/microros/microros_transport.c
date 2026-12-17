#include "microros_transport.h"

#include <stdio.h>
#include <string.h>

bool microros_udp_open(uxrCustomTransport *transport) {
  microros_udp_args_t *args = (microros_udp_args_t *)transport->args;

  args->fd = lwip_socket(AF_INET, SOCK_DGRAM, 0);
  if (args->fd < 0) {
    (void)printf("[micro-ROS] UDP socket creation failed\n");
    return false;
  }
  return true;
}

bool microros_udp_close(uxrCustomTransport *transport) {
  microros_udp_args_t *args = (microros_udp_args_t *)transport->args;

  if (args->fd >= 0) {
    int ret = lwip_close(args->fd);
    args->fd = -1;
    return (ret == 0);
  }
  return true;
}

size_t microros_udp_write(uxrCustomTransport *transport, const uint8_t *buffer,
                          size_t length, uint8_t *error_code) {
  microros_udp_args_t *args = (microros_udp_args_t *)transport->args;

  ssize_t ret = lwip_sendto(args->fd, buffer, length, 0,
                            (struct sockaddr *)&args->agent_addr,
                            sizeof(args->agent_addr));
  if (ret <= 0) {
    *error_code = 1;
    return 0;
  }
  return (size_t)ret;
}

size_t microros_udp_read(uxrCustomTransport *transport, uint8_t *buffer,
                         size_t length, int timeout, uint8_t *error_code) {
  microros_udp_args_t *args = (microros_udp_args_t *)transport->args;

  /* lwip_select는 lock-spam 이력 → recvfrom 사용.
   * 주의: timeout==0에서 SO_RCVTIMEO(0)은 "무한 대기"라 executor가 영구 블록됨
   * → 논블로킹(MSG_DONTWAIT) 폴링으로 처리 (구 프로젝트에서 검증된 최종 방식) */
  ssize_t ret;
  if (timeout <= 0) {
    ret = lwip_recvfrom(args->fd, buffer, length, MSG_DONTWAIT, NULL, NULL);
  } else {
    struct timeval tv;
    tv.tv_sec = timeout / 1000;
    tv.tv_usec = (timeout % 1000) * 1000;
    (void)lwip_setsockopt(args->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ret = lwip_recvfrom(args->fd, buffer, length, 0, NULL, NULL);
  }
  if (ret > 0) {
    return (size_t)ret;
  }
  *error_code = 0; /* timeout or error */
  return 0;
}

bool microros_udp_args_init(microros_udp_args_t *args, const char *agent_ip,
                            uint16_t agent_port) {
  (void)memset(&args->agent_addr, 0, sizeof(args->agent_addr));
  args->agent_addr.sin_family = AF_INET;
  args->agent_addr.sin_port = lwip_htons(agent_port);
  args->fd = -1;

  if (lwip_inet_pton(AF_INET, agent_ip, &args->agent_addr.sin_addr) != 1) {
    (void)printf("[micro-ROS] Invalid agent IP: %s\n", agent_ip);
    return false;
  }
  return true;
}
