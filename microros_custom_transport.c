// Custom transport implementation for micro-ROS using UDP sockets
// This wraps lwIP UDP socket API into micro-ROS custom transport interface

#include "microros_custom_transport.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <net.h>
#include <lwip/sockets.h>

bool microros_custom_transport_open(struct uxrCustomTransport* transport)
{
    if (transport == NULL || transport->args == NULL) {
        printf("Error: Invalid transport or args\n");
        return false;
    }

    microros_transport_params_t* params = (microros_transport_params_t*)transport->args;

    // Create UDP socket
    params->socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (params->socket_fd < 0) {
        printf("Error: Failed to create socket, errno=%d (%s)\n", errno, strerror(errno));
        return false;
    }

    printf("Socket created successfully: fd=%d\n", params->socket_fd);

    // Note: We use select() for timeout handling in read function,
    // so non-blocking mode is not required

    // Set up agent address
    memset(&params->agent_addr, 0, sizeof(params->agent_addr));
    params->agent_addr.sin_family = AF_INET;
    params->agent_addr.sin_port = htons(atoi(params->agent_port));
    if (inet_aton(params->agent_ip, &params->agent_addr.sin_addr) == 0) {
        printf("Error: Invalid agent IP address: %s\n", params->agent_ip);
        close(params->socket_fd);
        return false;
    }

    printf("Custom transport opened: socket_fd=%d, agent=%s:%s\n",
           params->socket_fd, params->agent_ip, params->agent_port);

    return true;
}

bool microros_custom_transport_close(struct uxrCustomTransport* transport)
{
    if (transport == NULL || transport->args == NULL) {
        return false;
    }

    microros_transport_params_t* params = (microros_transport_params_t*)transport->args;

    if (params->socket_fd >= 0) {
        close(params->socket_fd);
        params->socket_fd = -1;
        printf("Custom transport closed\n");
    }

    return true;
}

size_t microros_custom_transport_write(struct uxrCustomTransport* transport,
                                       const uint8_t* buf,
                                       size_t len,
                                       uint8_t* err)
{
    if (transport == NULL || transport->args == NULL) {
        printf("[WRITE] Error: Invalid transport or args\n");
        if (err != NULL) {
            *err = -1;
        }
        return 0;
    }

    microros_transport_params_t* params = (microros_transport_params_t*)transport->args;

    ssize_t bytes_sent = sendto(params->socket_fd, buf, len, 0,
                                 (struct sockaddr*)&params->agent_addr,
                                 sizeof(params->agent_addr));

    if (bytes_sent < 0) {
        printf("[WRITE] sendto failed: errno=%d\n", errno);
        if (err != NULL) {
            printf("[WRITE] Setting err to %d\n", errno);
            *err = (uint8_t)errno;
        }
        return 0;
    }

    if (err != NULL) {
        *err = 0;
    }
    return (size_t)bytes_sent;
}

size_t microros_custom_transport_read(struct uxrCustomTransport* transport,
                                      uint8_t* buf,
                                      size_t len,
                                      int timeout,
                                      uint8_t* err)
{
    if (transport == NULL || transport->args == NULL) {
        if (err != NULL) {
            *err = -1;
        }
        return 0;
    }

    microros_transport_params_t* params = (microros_transport_params_t*)transport->args;

    // Set socket receive timeout using setsockopt (like in iperf_test.c:175-181)
    struct timeval tv;
    tv.tv_sec = timeout / 1000;           // seconds
    tv.tv_usec = (timeout % 1000) * 1000; // microseconds

    if (setsockopt(params->socket_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        printf("Warning: Failed to set SO_RCVTIMEO, errno=%d (%s)\n", errno, strerror(errno));
        // Continue anyway - socket might have default timeout
    }

    // Receive data from socket
    struct sockaddr_in src_addr;
    socklen_t src_addr_len = sizeof(src_addr);

    ssize_t bytes_received = recvfrom(params->socket_fd, buf, len, 0,
                                      (struct sockaddr*)&src_addr,
                                      &src_addr_len);
    if (bytes_received < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            // Timeout occurred - this is normal, not an error
            if (err != NULL) {
                *err = 0;
            }
            return 0;
        }
        if (err != NULL) {
            *err = (uint8_t)errno;
        }
        printf("Error: recvfrom failed, errno=%d (%s)\n", errno, strerror(errno));
        return 0;
    }

    if (err != NULL) {
        *err = 0;
    }
    return (size_t)bytes_received;
}
