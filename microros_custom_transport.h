// Custom transport implementation for micro-ROS using UDP sockets
// This wraps lwIP UDP socket API into micro-ROS custom transport interface

#ifndef MICROROS_CUSTOM_TRANSPORT_H
#define MICROROS_CUSTOM_TRANSPORT_H

#include <uxr/client/profile/transport/custom/custom_transport.h>
#include <lwip/sockets.h>

#ifdef __cplusplus
extern "C" {
#endif

// Transport arguments structure
typedef struct {
    char* agent_ip;
    char* agent_port;
    int socket_fd;
    struct sockaddr_in agent_addr;
} microros_transport_params_t;

// Custom transport callbacks
bool microros_custom_transport_open(struct uxrCustomTransport* transport);
bool microros_custom_transport_close(struct uxrCustomTransport* transport);
size_t microros_custom_transport_write(struct uxrCustomTransport* transport,
                                       const uint8_t* buf,
                                       size_t len,
                                       uint8_t* err);
size_t microros_custom_transport_read(struct uxrCustomTransport* transport,
                                      uint8_t* buf,
                                      size_t len,
                                      int timeout,
                                      uint8_t* err);

#ifdef __cplusplus
}
#endif

#endif // MICROROS_CUSTOM_TRANSPORT_H
