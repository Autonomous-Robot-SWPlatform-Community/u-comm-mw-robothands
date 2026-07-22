#include "microros_app.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <arinc653/time.h>
#include <arinc653/types.h>

#include <rcl/rcl.h>
#include <rclc/rclc.h>
#include <rclc/executor.h>
#include <rmw_microros/rmw_microros.h>
#include <std_msgs/msg/int64.h>

#include "microros_allocator.h"
#include "microros_transport.h"

/* ── AUTOREAD A/B 하니스 ─────────────────────────────────────────────────
 * 같은 세션에서 구독 생성↔삭제를 반복하며 (생성완료→첫콜백)을 측정.
 *   A: reliability = BEST_EFFORT        (일반 경로: client가 READ_DATA 요청)
 *   B: reliability = AUTOREAD_EFFORT    (agent가 즉시 자동 push, 왕복 제거)
 * 측정 대상: SRDK-II ftl 컨테이너가 /ftl_a 를 100Hz 지속 발행.
 * 끝나면 /ftl_b 지속 발행 유지. */

#define AGENT_IP        "192.0.2.100"
#define AGENT_PORT      8888
#define CLIENT_KEY_BASE 0xCA000000u

#define SUB_TOPIC       "ftl_a"
#define PUB_TOPIC       "ftl_b"
#define PUB_PERIOD_MS   10
#define AB_ITERS        30
#define AB_TIMEOUT_NS   (10LL * 1000 * 1000 * 1000)
#define AB_GAP_NS       (500LL * 1000 * 1000)

#define APPCHECK(tag, cond)                                   \
  do {                                                        \
    if (!(cond)) {                                            \
      printf("[micro-ROS] %s FAILED (line %d)\n", tag, __LINE__); \
      return;                                                 \
    }                                                         \
  } while (0)

static microros_udp_args_t g_udp_args;
static rcl_publisher_t g_pub;
static std_msgs__msg__Int64 g_pub_msg;
static std_msgs__msg__Int64 g_sub_msg;
static int64_t g_pub_count = 0;

static volatile int g_got_first = 0;
static volatile int64_t g_first_ns = 0;

static int64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void pub_timer_cb(rcl_timer_t *timer, int64_t last_call) {
  (void)last_call;
  if (timer == NULL) {
    return;
  }
  g_pub_msg.data = now_ns();
  if (rcl_publish(&g_pub, &g_pub_msg, NULL) == RCL_RET_OK) {
    g_pub_count++;
    if (g_pub_count % 1000 == 0) {
      printf("[micro-ROS] pub #%" PRId64 " rc=0\n", g_pub_count);
    }
  }
}

static void sub_cb(const void *msgin) {
  (void)msgin;
  if (!g_got_first) {
    g_first_ns = now_ns();
    g_got_first = 1;
  }
}

static int cmp_i64(const void *a, const void *b) {
  int64_t va = *(const int64_t *)a, vb = *(const int64_t *)b;
  return (va > vb) - (va < vb);
}

/* 한 QoS 변형으로 AB_ITERS회 구독 반복 측정 */
static void run_variant(const char *tag, rmw_qos_reliability_policy_t rel,
                        rcl_node_t *node, rclc_executor_t *executor) {
  rmw_qos_profile_t qos = rmw_qos_profile_default;
  qos.reliability = rel;
  qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  qos.depth = 1;
  qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  static int64_t create_us[AB_ITERS];
  static int64_t first_us[AB_ITERS];
  int ok = 0;

  for (int iter = 1; iter <= AB_ITERS; iter++) {
    rcl_subscription_t sub;
    int64_t c0 = now_ns();
    if (rclc_subscription_init(&sub, node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                               SUB_TOPIC, &qos) != RCL_RET_OK) {
      printf("[%s] iter=%d sub_init FAILED\n", tag, iter);
      continue;
    }
    int64_t c1 = now_ns();

    g_got_first = 0;
    if (rclc_executor_add_subscription(executor, &sub, &g_sub_msg, &sub_cb,
                                       ON_NEW_DATA) != RCL_RET_OK) {
      printf("[%s] iter=%d executor_add FAILED\n", tag, iter);
      rcl_ret_t rcf = rcl_subscription_fini(&sub, node); (void)rcf;
      continue;
    }

    int64_t deadline = c1 + AB_TIMEOUT_NS;
    while (!g_got_first && now_ns() < deadline) {
      rclc_executor_spin_some(executor, RCL_MS_TO_NS(2));
    }

    rcl_ret_t rc_rm = rclc_executor_remove_subscription(executor, &sub);
    rcl_ret_t rc_fini = rcl_subscription_fini(&sub, node);
    (void)rc_rm; (void)rc_fini;

    if (g_got_first) {
      create_us[ok] = (c1 - c0) / 1000;
      first_us[ok] = (g_first_ns - c1) / 1000;
      printf("[%s] iter=%d sub_create=%" PRId64 "us first_msg=%" PRId64
             "us total=%" PRId64 "us\n",
             tag, iter, create_us[ok], first_us[ok], create_us[ok] + first_us[ok]);
      ok++;
    } else {
      printf("[%s] iter=%d TIMEOUT (10s)\n", tag, iter);
    }

    int64_t gap_end = now_ns() + AB_GAP_NS;
    while (now_ns() < gap_end) {
      rclc_executor_spin_some(executor, RCL_MS_TO_NS(5));
    }
  }

  if (ok > 0) {
    int64_t sum = 0;
    for (int i = 0; i < ok; i++) sum += first_us[i];
    qsort(first_us, ok, sizeof(int64_t), cmp_i64);
    qsort(create_us, ok, sizeof(int64_t), cmp_i64);
    printf("[%s-STAT] n=%d/%d first_msg avg=%" PRId64 "us min=%" PRId64
           "us p50=%" PRId64 "us p90=%" PRId64 "us max=%" PRId64
           "us | sub_create p50=%" PRId64 "us\n",
           tag, ok, AB_ITERS, sum / ok, first_us[0], first_us[ok / 2],
           first_us[(ok * 9) / 10], first_us[ok - 1], create_us[ok / 2]);
  } else {
    printf("[%s-STAT] no successful samples\n", tag);
  }
}

void microros_app_process(void) {
  printf("[micro-ROS] AUTOREAD A/B harness start (agent %s:%d)\n",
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

  rmw_qos_profile_t pub_qos = rmw_qos_profile_default;
  pub_qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  pub_qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  pub_qos.depth = 1;
  pub_qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;
  APPCHECK("pub_init",
           rclc_publisher_init(&g_pub, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                               PUB_TOPIC, &pub_qos) == RCL_RET_OK);

  rcl_timer_t timer;
  APPCHECK("timer_init",
           rclc_timer_init_default(&timer, &support,
                                   RCL_MS_TO_NS(PUB_PERIOD_MS),
                                   pub_timer_cb) == RCL_RET_OK);

  rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
  APPCHECK("executor_init",
           rclc_executor_init(&executor, &support.context, 2, &allocator) == RCL_RET_OK);
  APPCHECK("executor_add_timer",
           rclc_executor_add_timer(&executor, &timer) == RCL_RET_OK);

  /* 상대편(SRDK-II) 발행 워밍업 */
  int64_t warm_end = now_ns() + 2000000000LL;
  while (now_ns() < warm_end) {
    rclc_executor_spin_some(&executor, RCL_MS_TO_NS(5));
  }

  printf("[micro-ROS] A: BEST_EFFORT (READ_DATA 경로) x%d\n", AB_ITERS);
  run_variant("FTLA", RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT, &node, &executor);

  printf("[micro-ROS] B: AUTOREAD_EFFORT (agent auto-push) x%d\n", AB_ITERS);
  run_variant("FTLR", RMW_UXRCE_QOS_RELIABILITY_AUTOREAD_EFFORT, &node, &executor);

  printf("[micro-ROS] A/B done; keep publishing /%s\n", PUB_TOPIC);
  rclc_executor_spin(&executor);
}
