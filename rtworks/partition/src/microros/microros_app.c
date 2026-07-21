#include "microros_app.h"

#include <inttypes.h>
#include <stdio.h>

#include <arinc653/time.h>
#include <arinc653/types.h>

#include <rcl/rcl.h>
#include <rclc/rclc.h>
#include <rmw_microros/rmw_microros.h>
#include <std_msgs/msg/int32.h>

#include "microros_allocator.h"
#include "microros_transport.h"

#define AGENT_IP      "192.0.2.100"
#define AGENT_PORT    8888
#define CLIENT_KEY    0xCAFE0001u
#define TOPIC_NAME    "rtworks_ping"
#define PUBLISH_NS    (100LL * 1000 * 1000) /* 100ms = 10Hz */

#define APPCHECK(tag, cond)                                   \
  do {                                                        \
    if (!(cond)) {                                            \
      printf("[micro-ROS] %s FAILED (line %d)\n", tag, __LINE__); \
      return;                                                 \
    }                                                         \
    printf("[micro-ROS] %s OK\n", tag);                       \
  } while (0)

static microros_udp_args_t g_udp_args;

void microros_app_process(void) {
  printf("[micro-ROS] app process start (agent %s:%d)\n", AGENT_IP, AGENT_PORT);

  /* 1) custom transport — RMW 레벨 등록 (검증된 방식) */
  APPCHECK("udp_args_init",
           microros_udp_args_init(&g_udp_args, AGENT_IP, AGENT_PORT));
  APPCHECK("set_custom_transport",
           rmw_uros_set_custom_transport(false, (void *)&g_udp_args,
                                         microros_udp_open, microros_udp_close,
                                         microros_udp_write, microros_udp_read) == RMW_RET_OK);

  /* 2) agent 도달 게이트 */
  APPCHECK("ping_agent", rmw_uros_ping_agent(1000, 5) == RMW_RET_OK);

  /* 3) support/node */
  rcutils_allocator_t allocator = microros_get_allocator();
  rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
  APPCHECK("init_options",
           rcl_init_options_init(&init_options, allocator) == RCL_RET_OK);
  rmw_init_options_t *rmw_options =
      rcl_init_options_get_rmw_init_options(&init_options);
  APPCHECK("client_key",
           rmw_uros_options_set_client_key(CLIENT_KEY, rmw_options) == RMW_RET_OK);

  rclc_support_t support;
  APPCHECK("support_init",
           rclc_support_init_with_options(&support, 0, NULL, &init_options,
                                          &allocator) == RCL_RET_OK);

  rcl_node_t node;
  APPCHECK("node_init",
           rclc_node_init_default(&node, "rtworks_node", "", &support) == RCL_RET_OK);

  /* 4) publisher — QoS 명시 (bring-up: BEST_EFFORT / KEEP_LAST depth 1 / VOLATILE) */
  rmw_qos_profile_t qos = rmw_qos_profile_default;
  qos.reliability = RMW_QOS_POLICY_RELIABILITY_RELIABLE;
  qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  qos.depth = 10;
  qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  rcl_publisher_t publisher;
  APPCHECK("publisher_init",
           rclc_publisher_init(&publisher, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int32),
                               TOPIC_NAME, &qos) == RCL_RET_OK);

  /* 5) publish 루프 — 10Hz 카운터 */
  std_msgs__msg__Int32 msg;
  msg.data = 0;
  printf("[micro-ROS] publishing /%s at 10Hz...\n", TOPIC_NAME);

  RETURN_CODE_TYPE a653_ret = NO_ERROR;
  for (;;) {
    rcl_ret_t rc = rcl_publish(&publisher, &msg, NULL);
    if (msg.data % 50 == 0 || rc != RCL_RET_OK) {
      printf("[micro-ROS] pub #%" PRId32 " rc=%d\n", msg.data, (int)rc);
    }
    msg.data++;
    TIMED_WAIT(PUBLISH_NS, &a653_ret);
  }
}
