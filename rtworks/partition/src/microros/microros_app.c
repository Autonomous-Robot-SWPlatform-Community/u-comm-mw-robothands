#include "microros_app.h"

#include <inttypes.h>
#include <stdio.h>
#include <time.h>

#include <rcl/rcl.h>
#include <rclc/rclc.h>
#include <rclc/executor.h>
#include <rmw_microros/rmw_microros.h>
#include <std_msgs/msg/int64.h>

#include "microros_allocator.h"
#include "microros_transport.h"

#define AGENT_IP      "192.0.2.100"
#define AGENT_PORT    8888
/* client key 상위 8비트는 stm32 식별용(0xCA), 하위 24비트는 부팅마다 변화.
 * 고정 key를 쓰면 리부트 시 agent가 이전 세션을 재사용해 이전 펌웨어의
 * 엔티티 정의(타입/QoS)와 충돌할 수 있다 (실측: Int32→Int64 변경 시 생성 실패). */
#define CLIENT_KEY_BASE 0xCA000000u
#define PING_TOPIC    "rtworks_ping"
#define PONG_TOPIC    "rtworks_pong"
#define PING_PERIOD_MS 100 /* 10Hz */

#define APPCHECK(tag, cond)                                   \
  do {                                                        \
    if (!(cond)) {                                            \
      printf("[micro-ROS] %s FAILED (line %d)\n", tag, __LINE__); \
      return;                                                 \
    }                                                         \
    printf("[micro-ROS] %s OK\n", tag);                       \
  } while (0)

static microros_udp_args_t g_udp_args;
static rcl_publisher_t g_ping_pub;
static rcl_subscription_t g_pong_sub;
static std_msgs__msg__Int64 g_ping_msg;
static std_msgs__msg__Int64 g_pong_msg;

/* RTT 통계 — stm32 시계(CLOCK_MONOTONIC) 하나로만 측정하므로 시계 동기화 불필요.
 * 단방향 지연 ≈ RTT / 2 (경로 대칭 가정) */
static int64_t g_sent = 0;
static int64_t g_rcvd = 0;
static int64_t g_rtt_sum_us = 0;
static int64_t g_rtt_min_us = INT64_MAX;
static int64_t g_rtt_max_us = 0;

static int64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void ping_timer_cb(rcl_timer_t *timer, int64_t last_call) {
  (void)last_call;
  if (timer == NULL) {
    return;
  }
  g_ping_msg.data = now_ns();
  if (rcl_publish(&g_ping_pub, &g_ping_msg, NULL) == RCL_RET_OK) {
    g_sent++;
    if (g_sent % 100 == 0) {
      printf("[micro-ROS] pub #%" PRId64 " rc=0\n", g_sent);
    }
  }
}

static void pong_cb(const void *msgin) {
  const std_msgs__msg__Int64 *m = (const std_msgs__msg__Int64 *)msgin;
  int64_t rtt_us = (now_ns() - m->data) / 1000;
  if (rtt_us < 0) {
    return; /* 리부트 직전 패킷 등 비정상 샘플 */
  }
  g_rcvd++;
  g_rtt_sum_us += rtt_us;
  if (rtt_us < g_rtt_min_us) g_rtt_min_us = rtt_us;
  if (rtt_us > g_rtt_max_us) g_rtt_max_us = rtt_us;

  if (g_rcvd == 1 || g_rcvd % 50 == 0) {
    int64_t avg = g_rtt_sum_us / g_rcvd;
    printf("[RTT] n=%" PRId64 " last=%" PRId64 "us avg=%" PRId64
           "us min=%" PRId64 "us max=%" PRId64 "us oneway~%" PRId64
           "us loss=%" PRId64 "/%" PRId64 "\n",
           g_rcvd, rtt_us, avg, g_rtt_min_us, g_rtt_max_us, avg / 2,
           g_sent - g_rcvd, g_sent);
  }
}

void microros_app_process(void) {
  printf("[micro-ROS] ping-pong RTT app start (agent %s:%d)\n",
         AGENT_IP, AGENT_PORT);

  APPCHECK("udp_args_init",
           microros_udp_args_init(&g_udp_args, AGENT_IP, AGENT_PORT));
  APPCHECK("set_custom_transport",
           rmw_uros_set_custom_transport(false, (void *)&g_udp_args,
                                         microros_udp_open, microros_udp_close,
                                         microros_udp_write, microros_udp_read) == RMW_RET_OK);
  APPCHECK("ping_agent", rmw_uros_ping_agent(1000, 5) == RMW_RET_OK);

  rcutils_allocator_t allocator = microros_get_allocator();
  rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
  APPCHECK("init_options",
           rcl_init_options_init(&init_options, allocator) == RCL_RET_OK);
  rmw_init_options_t *rmw_options =
      rcl_init_options_get_rmw_init_options(&init_options);
  uint32_t client_key = CLIENT_KEY_BASE | ((uint32_t)now_ns() & 0x00FFFFFFu);
  printf("[micro-ROS] client_key=0x%08lX\n", (unsigned long)client_key);
  APPCHECK("client_key",
           rmw_uros_options_set_client_key(client_key, rmw_options) == RMW_RET_OK);

  rclc_support_t support;
  APPCHECK("support_init",
           rclc_support_init_with_options(&support, 0, NULL, &init_options,
                                          &allocator) == RCL_RET_OK);

  rcl_node_t node;
  APPCHECK("node_init",
           rclc_node_init_default(&node, "rtworks_node", "", &support) == RCL_RET_OK);

  /* 지연 측정용 QoS 명시: BEST_EFFORT / KEEP_LAST(1) / VOLATILE
   * (재전송이 지연 분포를 오염시키지 않도록) */
  rmw_qos_profile_t qos = rmw_qos_profile_default;
  qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  qos.depth = 1;
  qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  APPCHECK("ping_pub_init",
           rclc_publisher_init(&g_ping_pub, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                               PING_TOPIC, &qos) == RCL_RET_OK);
  APPCHECK("pong_sub_init",
           rclc_subscription_init(&g_pong_sub, &node,
                                  ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                                  PONG_TOPIC, &qos) == RCL_RET_OK);

  rcl_timer_t timer;
  APPCHECK("timer_init",
           rclc_timer_init_default(&timer, &support,
                                   RCL_MS_TO_NS(PING_PERIOD_MS),
                                   ping_timer_cb) == RCL_RET_OK);

  rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
  APPCHECK("executor_init",
           rclc_executor_init(&executor, &support.context, 2, &allocator) == RCL_RET_OK);
  APPCHECK("executor_add_timer",
           rclc_executor_add_timer(&executor, &timer) == RCL_RET_OK);
  APPCHECK("executor_add_sub",
           rclc_executor_add_subscription(&executor, &g_pong_sub, &g_pong_msg,
                                          &pong_cb, ON_NEW_DATA) == RCL_RET_OK);

  printf("[micro-ROS] publishing /%s at 10Hz, measuring RTT via /%s...\n",
         PING_TOPIC, PONG_TOPIC);
  rclc_executor_spin(&executor);
}
