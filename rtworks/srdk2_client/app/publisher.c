// 테스트용 publisher — /rtworks_ping (std_msgs/Int32) 카운터 10Hz.
// stm32mp1 publisher가 준비되기 전 client↔agent↔client 경로 검증에 사용 (Gate 0.5).
#include <rcl/rcl.h>
#include <rclc/rclc.h>
#include <rclc/executor.h>
#include <rmw_microros/rmw_microros.h>

#include <std_msgs/msg/int32.h>

#include <stdio.h>
#include <stdlib.h>

#define RCCHECK(fn) { rcl_ret_t rc = fn; if (rc != RCL_RET_OK) { \
    printf("[PUB] Failed status on line %d: %d. Aborting.\n", __LINE__, (int)rc); return 1; } }
#define RCSOFTCHECK(fn) { rcl_ret_t rc = fn; if (rc != RCL_RET_OK) { \
    printf("[PUB] Failed status on line %d: %d. Continuing.\n", __LINE__, (int)rc); } }

static rcl_publisher_t publisher;
static std_msgs__msg__Int32 msg;

static void timer_callback(rcl_timer_t * timer, int64_t last_call_time)
{
    (void)last_call_time;
    if (timer != NULL) {
        RCSOFTCHECK(rcl_publish(&publisher, &msg, NULL));
        if (msg.data % 10 == 0) {
            printf("[PUB] sent data=%d\n", (int)msg.data);
        }
        msg.data++;
    }
}

int main(int argc, char * argv[])
{
    const char * agent_ip = (argc > 1) ? argv[1] : "127.0.0.1";
    const char * agent_port = (argc > 2) ? argv[2] : "8888";

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("[PUB] agent %s:%s, topic /rtworks_ping (std_msgs/Int32, best_effort, 10Hz)\n",
           agent_ip, agent_port);

    rcl_allocator_t allocator = rcl_get_default_allocator();

    rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
    RCCHECK(rcl_init_options_init(&init_options, allocator));
    rmw_init_options_t * rmw_options = rcl_init_options_get_rmw_init_options(&init_options);
    RCCHECK(rmw_uros_options_set_udp_address(agent_ip, agent_port, rmw_options));

    rclc_support_t support;
    RCCHECK(rclc_support_init_with_options(&support, 0, NULL, &init_options, &allocator));

    rcl_node_t node;
    RCCHECK(rclc_node_init_default(&node, "srdk2_publisher", "", &support));

    RCCHECK(rclc_publisher_init_best_effort(
        &publisher, &node,
        ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int32),
        "rtworks_ping"));

    rcl_timer_t timer;
    RCCHECK(rclc_timer_init_default(&timer, &support, RCL_MS_TO_NS(100), timer_callback));

    rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
    RCCHECK(rclc_executor_init(&executor, &support.context, 1, &allocator));
    RCCHECK(rclc_executor_add_timer(&executor, &timer));

    msg.data = 0;
    rclc_executor_spin(&executor);

    RCCHECK(rcl_publisher_fini(&publisher, &node));
    RCCHECK(rcl_node_fini(&node));
    rclc_support_fini(&support);
    return 0;
}
