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

/* ── FTL(First-Time Latency) 측정 하니스 ──────────────────────────────────
 * 목적: 정상상태 지연이 아니라 "구독이 새로 생겨 discovery/매칭을 거쳐
 *       첫 메시지가 도착할 때까지"의 시간을 측정한다.
 * 방향 A: SRDK-II가 /ftl_a 를 100Hz 지속 발행 → stm32가 구독을 반복
 *         생성/삭제하며 (생성완료→첫콜백) 차분을 자기 시계로 측정.
 * 방향 B: stm32가 /ftl_b 를 100Hz 지속 발행 (SRDK-II 쪽이 같은 방식으로 측정).
 * 시계는 항상 구독자 쪽 하나만 사용 → 동기화 불필요. */

#define AGENT_IP        "192.0.2.100"
#define AGENT_PORT      8888
#define CLIENT_KEY_BASE 0xCA000000u

#define PUB_TOPIC       "ftl_b"   /* stm32 → SRDK-II 지속 발행 */
#define SUB_TOPIC       "ftl_a"   /* SRDK-II → stm32 (FTL-A 측정 대상) */
#define PUB_PERIOD_MS   10        /* 100Hz → FTL 양자화 오차 ≤10ms */
#define FTL_ITERS       30
#define FTL_TIMEOUT_NS  (10LL * 1000 * 1000 * 1000)
#define FTL_GAP_NS      (500LL * 1000 * 1000)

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
    if (g_pub_count % 1000 == 0) { /* 10초마다 생존 신호 */
      printf("[micro-ROS] pub #%" PRId64 " rc=0\n", g_pub_count);
    }
  }
}

static void ftl_sub_cb(const void *msgin) {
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

void microros_app_process(void) {
  printf("[micro-ROS] FTL harness start (agent %s:%d)\n", AGENT_IP, AGENT_PORT);

  /* ── 초기화 구간별 소요시간 (부팅당 1회) ── */
  int64_t t0 = now_ns();
  APPCHECK("udp_args_init",
           microros_udp_args_init(&g_udp_args, AGENT_IP, AGENT_PORT));
  APPCHECK("set_custom_transport",
           rmw_uros_set_custom_transport(false, (void *)&g_udp_args,
                                         microros_udp_open, microros_udp_close,
                                         microros_udp_write, microros_udp_read) == RMW_RET_OK);
  int64_t t_transport = now_ns();
  APPCHECK("ping_agent", rmw_uros_ping_agent(1000, 5) == RMW_RET_OK);
  int64_t t_ping = now_ns();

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
  int64_t t_support = now_ns();

  rcl_node_t node;
  APPCHECK("node_init",
           rclc_node_init_default(&node, "rtworks_node", "", &support) == RCL_RET_OK);
  int64_t t_node = now_ns();

  rmw_qos_profile_t qos = rmw_qos_profile_default;
  qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  qos.depth = 1;
  qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  APPCHECK("pub_init",
           rclc_publisher_init(&g_pub, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                               PUB_TOPIC, &qos) == RCL_RET_OK);
  int64_t t_pub = now_ns();

  printf("[PHASE] transport=%" PRId64 "us ping_agent=%" PRId64
         "us support_init=%" PRId64 "us node_init=%" PRId64
         "us pub_init=%" PRId64 "us\n",
         (t_transport - t0) / 1000, (t_ping - t_transport) / 1000,
         (t_support - t_ping) / 1000, (t_node - t_support) / 1000,
         (t_pub - t_node) / 1000);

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

  printf("[micro-ROS] publishing /%s at 100Hz; FTL-A: %d iterations on /%s\n",
         PUB_TOPIC, FTL_ITERS, SUB_TOPIC);

  /* SRDK-II 쪽 발행자가 뜰 시간 + 발행 워밍업 */
  RETURN_CODE_TYPE a653_ret = NO_ERROR;
  for (int i = 0; i < 200; i++) { /* ~2초 */
    rclc_executor_spin_some(&executor, RCL_MS_TO_NS(5));
    TIMED_WAIT(5LL * 1000 * 1000, &a653_ret);
  }

  /* ── FTL-A 반복 측정: 구독 생성↔삭제 ── */
  static int64_t create_us[FTL_ITERS];
  static int64_t ftl_us[FTL_ITERS];
  int ok = 0;

  for (int iter = 1; iter <= FTL_ITERS; iter++) {
    rcl_subscription_t sub;
    int64_t c0 = now_ns();
    if (rclc_subscription_init(&sub, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                               SUB_TOPIC, &qos) != RCL_RET_OK) {
      printf("[FTLA] iter=%d sub_init FAILED\n", iter);
      continue;
    }
    int64_t c1 = now_ns();

    g_got_first = 0;
    if (rclc_executor_add_subscription(&executor, &sub, &g_sub_msg,
                                       &ftl_sub_cb, ON_NEW_DATA) != RCL_RET_OK) {
      printf("[FTLA] iter=%d executor_add FAILED\n", iter);
      rcl_ret_t rc_fini = rcl_subscription_fini(&sub, &node);
      (void)rc_fini;
      continue;
    }

    int64_t deadline = c1 + FTL_TIMEOUT_NS;
    while (!g_got_first && now_ns() < deadline) {
      rclc_executor_spin_some(&executor, RCL_MS_TO_NS(2));
    }

    rcl_ret_t rc_rm = rclc_executor_remove_subscription(&executor, &sub);
    rcl_ret_t rc_fini = rcl_subscription_fini(&sub, &node);
    if (rc_rm != RCL_RET_OK || rc_fini != RCL_RET_OK) {
      printf("[FTLA] iter=%d cleanup warn rm=%d fini=%d\n", iter, (int)rc_rm,
             (int)rc_fini);
    }

    if (g_got_first) {
      create_us[ok] = (c1 - c0) / 1000;
      ftl_us[ok] = (g_first_ns - c1) / 1000;
      printf("[FTLA] iter=%d sub_create=%" PRId64 "us first_msg=%" PRId64
             "us total=%" PRId64 "us\n",
             iter, create_us[ok], ftl_us[ok], create_us[ok] + ftl_us[ok]);
      ok++;
    } else {
      printf("[FTLA] iter=%d TIMEOUT (10s)\n", iter);
    }

    /* 다음 반복 전 간격 (발행 타이머는 계속 돌림) */
    int64_t gap_end = now_ns() + FTL_GAP_NS;
    while (now_ns() < gap_end) {
      rclc_executor_spin_some(&executor, RCL_MS_TO_NS(5));
    }
  }

  if (ok > 0) {
    int64_t sum = 0;
    for (int i = 0; i < ok; i++) sum += ftl_us[i];
    qsort(ftl_us, ok, sizeof(int64_t), cmp_i64);
    qsort(create_us, ok, sizeof(int64_t), cmp_i64);
    printf("[FTLA-STAT] n=%d/%d first_msg avg=%" PRId64 "us min=%" PRId64
           "us p50=%" PRId64 "us p90=%" PRId64 "us max=%" PRId64
           "us | sub_create p50=%" PRId64 "us\n",
           ok, FTL_ITERS, sum / ok, ftl_us[0], ftl_us[ok / 2],
           ftl_us[(ok * 9) / 10], ftl_us[ok - 1], create_us[ok / 2]);
  } else {
    printf("[FTLA-STAT] no successful samples\n");
  }

  /* 측정 종료 후에도 /ftl_b 발행은 유지 (SRDK-II 쪽 FTL-B 측정용) */
  printf("[micro-ROS] FTL-A done; keep publishing /%s for FTL-B\n", PUB_TOPIC);
  rclc_executor_spin(&executor);
}
