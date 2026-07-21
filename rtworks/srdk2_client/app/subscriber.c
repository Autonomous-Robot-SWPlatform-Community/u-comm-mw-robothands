// SRDK-II micro-ROS client — /rtworks_ping (std_msgs/Int32) subscriber
// stm32mp1(RTWORKS) publisher의 카운터를 수신해 stdout으로 로그한다.
#include <rcl/rcl.h>
#include <rclc/rclc.h>
#include <rclc/executor.h>
#include <rmw_microros/rmw_microros.h>

#include <std_msgs/msg/int32.h>

#include <stdio.h>
#include <stdlib.h>

#define RCCHECK(fn) { rcl_ret_t rc = fn; if (rc != RCL_RET_OK) { \
    printf("[SUB] Failed status on line %d: %d. Aborting.\n", __LINE__, (int)rc); return 1; } }

static rcl_subscription_t subscriber;
static std_msgs__msg__Int32 msg;
static long count = 0;

static void subscription_callback(const void * msgin)
{
    const std_msgs__msg__Int32 * m = (const std_msgs__msg__Int32 *)msgin;
    count++;
    if (count == 1 || count % 10 == 0) {
        printf("[SUB] recv #%ld data=%d\n", count, (int)m->data);
    }
}

int main(int argc, char * argv[])
{
    const char * agent_ip = (argc > 1) ? argv[1] : "127.0.0.1";
    const char * agent_port = (argc > 2) ? argv[2] : "8888";

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("[SUB] agent %s:%s, topic /rtworks_ping (std_msgs/Int32, best_effort)\n",
           agent_ip, agent_port);

    rcl_allocator_t allocator = rcl_get_default_allocator();

    rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
    RCCHECK(rcl_init_options_init(&init_options, allocator));
    rmw_init_options_t * rmw_options = rcl_init_options_get_rmw_init_options(&init_options);
    RCCHECK(rmw_uros_options_set_udp_address(agent_ip, agent_port, rmw_options));

    rclc_support_t support;
    RCCHECK(rclc_support_init_with_options(&support, 0, NULL, &init_options, &allocator));

    rcl_node_t node;
    RCCHECK(rclc_node_init_default(&node, "srdk2_subscriber", "", &support));

    RCCHECK(rclc_subscription_init_best_effort(
        &subscriber, &node,
        ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int32),
        "rtworks_ping"));
    printf("[SUB] subscribed, waiting...\n");

    rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
    RCCHECK(rclc_executor_init(&executor, &support.context, 1, &allocator));
    RCCHECK(rclc_executor_add_subscription(&executor, &subscriber, &msg,
                                           &subscription_callback, ON_NEW_DATA));
    rclc_executor_spin(&executor);

    RCCHECK(rcl_subscription_fini(&subscriber, &node));
    RCCHECK(rcl_node_fini(&node));
    rclc_support_fini(&support);
    return 0;
}
