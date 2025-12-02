// micro-ROS application using custom UDP transport
#include <stdio.h>
#include <unistd.h>
#include <inttypes.h>
#include <string.h> //strcmp
#include <stdlib.h> //atoi
#include <sys/time.h> //gettimeofday
#include <rcl/rcl.h>
#include <rcl/error_handling.h>
#include <rclc/rclc.h>
#include <rclc/executor.h>
#include <builtin_interfaces/msg/time.h>
#include <rmw_microros/rmw_microros.h>
#include <rcutils/error_handling.h>
#include <net.h>

#include "microros_custom_transport.h"

// Custom error checking that avoids calling rcutils_get_error_string
// This works around a bug in rcutils error formatting on PowerPC
#define RCCHECK(fn) { \
    rcl_ret_t temp_rc = fn; \
    if((temp_rc != RCL_RET_OK)){ \
        printf("Failed status on line %d: %d. Aborting.\n",__LINE__,(int)temp_rc); \
        fflush(stdout); \
        rcutils_reset_error(); \
        return 1; \
    } \
}

#define RCSOFTCHECK(fn) { \
    rcl_ret_t temp_rc = fn; \
    if((temp_rc != RCL_RET_OK)){ \
        printf("Failed status on line %d: %d. Continuing.\n",__LINE__,(int)temp_rc); \
        fflush(stdout); \
        rcutils_reset_error(); \
    } \
}

rcl_publisher_t publisher;
rcl_subscription_t subscriber;
builtin_interfaces__msg__Time msg;
builtin_interfaces__msg__Time echo_msg;
struct timeval publish_time;

// Latency measurement variables
#define MAX_MEASUREMENTS 300
double latency_measurements[MAX_MEASUREMENTS];
int measurement_count = 0;

void timer_callback(rcl_timer_t * timer, int64_t last_call_time)
{
	(void) last_call_time;
	if (timer != NULL) {
		RCSOFTCHECK(rcl_publish(&publisher, &msg, NULL));
		printf("Sent: %ld.%09ld\n", (long)msg.sec, (long)msg.nanosec);
	}
}

void network_init (void) {
  net_display_devices();
  ethernet_config_t ethernet_config;
  ethernet_config.eth_interface = 1;
  ethernet_config.ip_addr = "10.10.0.224";
  ethernet_config.netmask = "255.255.255.0";
  ethernet_config.gateway = "10.10.0.1";
  ethernet_config.mac_addr = "02:0A:0B:0C:0D:0E";
  int ret = net_init(&ethernet_config);
  printf("net_init ret : %d\n", ret);
  if (ret != 0) {
    (void)printf("Unexpected net_init ret=%d, errno=%d(%s)\n", ret, errno, strerror(errno));
    return;
  }
}

void get_current_time(builtin_interfaces__msg__Time *time_msg) {
    struct timeval tv;
    gettimeofday(&tv, NULL);

    time_msg->sec = tv.tv_sec;
    time_msg->nanosec = tv.tv_usec * 1000; // microseconds to nanoseconds
}

void echo_callback(const void * msgin)
{
    const builtin_interfaces__msg__Time * echo = (const builtin_interfaces__msg__Time *)msgin;
    (void)echo;
    struct timeval current_time;
    gettimeofday(&current_time, NULL);

    // Calculate time difference
    long sec_diff = current_time.tv_sec - publish_time.tv_sec;
    long usec_diff = current_time.tv_usec - publish_time.tv_usec;

    if (usec_diff < 0) {
        sec_diff--;
        usec_diff += 1000000;
    }

    double latency_ms = sec_diff * 1000.0 + usec_diff / 1000.0;

    // Store measurement
    if (measurement_count < MAX_MEASUREMENTS) {
        latency_measurements[measurement_count] = latency_ms;
        measurement_count++;
        printf("[%d/%d] Round-trip latency: %.3f ms\n", measurement_count, MAX_MEASUREMENTS, latency_ms);
    }
}

int main(int argc, char *argv[])
{
    printf("Starting micro-ROS application with custom UDP transport\n");
    printf("WORKAROUND: Error formatting disabled to avoid PowerPC bug\n");
    network_init();

    // Skip error handling initialization on PowerPC to avoid bugs
    // rcutils_reset_error() is called in macros instead
    printf("Skipping error handling initialization (PowerPC workaround)\n");

    // Configure custom transport parameters
    static microros_transport_params_t transport_params = {
        .agent_ip = "10.8.0.162",
        .agent_port = "8888",
        .socket_fd = -1
    };

    // Set custom transport
    rmw_uros_set_custom_transport(
        false,  // framing disabled for UDP
        (void *) &transport_params,
        microros_custom_transport_open,
        microros_custom_transport_close,
        microros_custom_transport_write,
        microros_custom_transport_read
    );
    printf("Custom transport configured\n");
    rcl_allocator_t allocator = rcl_get_default_allocator();
	rclc_support_t support;

	// create init_options
	RCCHECK(rclc_support_init(&support, 0, NULL, &allocator));

	// create node
	rcl_node_t node;
	RCCHECK(rclc_node_init_default(&node, "time_publisher_rclc", "", &support));

	// create publisher
	RCCHECK(rclc_publisher_init_default(
		&publisher,
		&node,
		ROSIDL_GET_MSG_TYPE_SUPPORT(builtin_interfaces, msg, Time),
		"current_time"));

	// create subscriber
	RCCHECK(rclc_subscription_init_default(
		&subscriber,
		&node,
		ROSIDL_GET_MSG_TYPE_SUPPORT(builtin_interfaces, msg, Time),
		"echo"));

	// create executor
	rclc_executor_t executor;
	RCCHECK(rclc_executor_init(&executor, &support.context, 1, &allocator));
	RCCHECK(rclc_executor_add_subscription(&executor, &subscriber, &echo_msg, &echo_callback, ON_NEW_DATA));

	// Initialize message
	msg.sec = 0;
	msg.nanosec = 0;
	echo_msg.sec = 0;
	echo_msg.nanosec = 0;

	while(measurement_count < MAX_MEASUREMENTS) {
		// Get current time using gettimeofday
		get_current_time(&msg);

		// Save publish time for latency calculation
		gettimeofday(&publish_time, NULL);

		rcl_ret_t rc = rcl_publish(&publisher, &msg, NULL);
		if (rc != RCL_RET_OK) {
			printf("OOPS!!\n");
			break;
		}
		printf("Sent: %ld.%09ld (sec.nanosec)\n", (long)msg.sec, (long)msg.nanosec);

		// Spin executor to process incoming messages
		rclc_executor_spin_some(&executor, RCL_MS_TO_NS(100));

		sleep(1);
	}

	// Calculate and print statistics
	if (measurement_count > 0) {
		double sum = 0.0;
		double min_latency = latency_measurements[0];
		double max_latency = latency_measurements[0];

		for (int i = 0; i < measurement_count; i++) {
			sum += latency_measurements[i];
			if (latency_measurements[i] < min_latency) {
				min_latency = latency_measurements[i];
			}
			if (latency_measurements[i] > max_latency) {
				max_latency = latency_measurements[i];
			}
		}

		double avg_latency = sum / measurement_count;

		printf("\n========== Latency Statistics ==========\n");
		printf("Total measurements: %d\n", measurement_count);
		printf("Average latency: %.3f ms\n", avg_latency);
		printf("Min latency: %.3f ms\n", min_latency);
		printf("Max latency: %.3f ms\n", max_latency);
		printf("=========================================\n");
	}

	// Cleanup executor
	RCCHECK(rclc_executor_fini(&executor));
	RCCHECK(rcl_subscription_fini(&subscriber, &node));
	RCCHECK(rcl_publisher_fini(&publisher, &node));
	RCCHECK(rcl_node_fini(&node));
    return 0;
}
