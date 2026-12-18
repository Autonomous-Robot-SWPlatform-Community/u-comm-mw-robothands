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

/* ── FULL-RTT A/B 하니스 (STEP2 지표) ────────────────────────────────────
 * 반복마다 완전 콜드스타트로 왕복 경로 전체를 측정한다:
 *   세션 수립 → participant 등록 → ping publisher + pong subscription 생성
 *   → /rtworks_ping(t1) 을 10ms 주기로 발행 (매칭 전 유실 대비 반복 송신)
 *   → SRDK-II echo가 /rtworks_pong 으로 반사 → 첫 pong 수신까지.
 * 변형: pong 구독 QoS의 reliability(BEST_EFFORT/RELIABLE)와 async(bool)는
 * 독립된 두 축 — 4가지 모드:
 *   0 BEST_EFFORT       — 일반: client가 READ_DATA 요청, wire BEST_EFFORT
 *   1 RELIABLE          — 일반: client가 READ_DATA 요청, wire RELIABLE
 *   2 BEST_EFFORT_ASYNC — agent 자동 push, wire BEST_EFFORT
 *   3 RELIABLE_ASYNC    — agent 자동 push, wire RELIABLE
 * 기록: session/node/ent(엔티티 생성)/first_pong(엔티티완료→첫pong)/total,
 *       rtt(성공 ping의 실제 왕복 = 수신시각 − pong 페이로드의 t1), pings(송신 수) */

#ifndef MICROROS_QOS_MODE
#define MICROROS_QOS_MODE 0  // 0=BEST_EFFORT 1=RELIABLE 2=BEST_EFFORT_ASYNC 3=RELIABLE_ASYNC
#endif

#if MICROROS_QOS_MODE == 0
#define QOS_MODE_NAME "BEST_EFFORT"
#define QOS_MODE_REL  RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT
#define QOS_MODE_ASYNC false
#elif MICROROS_QOS_MODE == 1
#define QOS_MODE_NAME "RELIABLE"
#define QOS_MODE_REL  RMW_QOS_POLICY_RELIABILITY_RELIABLE
#define QOS_MODE_ASYNC false
#elif MICROROS_QOS_MODE == 2
#define QOS_MODE_NAME "BEST_EFFORT_ASYNC"
#define QOS_MODE_REL  RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT
#define QOS_MODE_ASYNC true
#elif MICROROS_QOS_MODE == 3
#define QOS_MODE_NAME "RELIABLE_ASYNC"
#define QOS_MODE_REL  RMW_QOS_POLICY_RELIABILITY_RELIABLE
#define QOS_MODE_ASYNC true
#else
#error "MICROROS_QOS_MODE must be 0..3"
#endif

#define AGENT_IP        MICROROS_AGENT_IP
#define AGENT_PORT      MICROROS_AGENT_PORT
#define CLIENT_KEY_BASE 0xCA000000u

#define PING_TOPIC      "rtworks_ping"
#define PONG_TOPIC      "rtworks_pong"
#define PING_PERIOD_NS  (10LL * 1000 * 1000)
#define RTT_ITERS       150
#define RTT_TIMEOUT_NS  (10LL * 1000 * 1000 * 1000)
#define RTT_GAP_NS      (300LL * 1000 * 1000)

#define APPCHECK(tag, cond)                                             \
  do {                                                                  \
    if (!(cond)) {                                                      \
      (void)printf("[micro-ROS] %s FAILED (line %d)\n", tag, __LINE__); \
      return;                                                           \
    }                                                                   \
  } while (0)

static microros_udp_args_t g_udp_args;
static std_msgs__msg__Int64 g_sub_msg;
static std_msgs__msg__Int64 g_ping_msg;

static volatile int g_got_pong = 0;
static volatile int64_t g_pong_ns = 0;
static volatile int64_t g_pong_t1 = 0;

static int64_t now_ns(void) {
  struct timespec ts;
  (void)clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void pong_cb(const void *msgin) {
  const std_msgs__msg__Int64 *m = (const std_msgs__msg__Int64 *)msgin;
  if (!g_got_pong) {
    g_pong_ns = now_ns();
    g_pong_t1 = m->data;
    g_got_pong = 1;
  }
}

static int cmp_i64(const void *a, const void *b) {
  int64_t va = *(const int64_t *)a, vb = *(const int64_t *)b;
  return (va > vb) - (va < vb);
}

/* 완전 콜드스타트 왕복 1회. 성공 0, 실패 시 단계번호. */
static int rtt_full_once(rcutils_allocator_t *alloc, int iter,
                         rmw_qos_reliability_policy_t pong_rel,
                         bool pong_async,
                         int64_t *o_session, int64_t *o_node, int64_t *o_ent,
                         int64_t *o_first, int64_t *o_rtt, int *o_pings) {
  rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
  if (rcl_init_options_init(&init_options, *alloc) != RCL_RET_OK) {
    return 1;
  }
  rmw_init_options_t *rmw_options =
      rcl_init_options_get_rmw_init_options(&init_options);
  uint32_t key = CLIENT_KEY_BASE | ((uint32_t)now_ns() & 0x00FFFFFFu);
  if (rmw_uros_options_set_client_key(key, rmw_options) != RMW_RET_OK) {
    return 1;
  }

  int ret = 0;
  rclc_support_t support;
  rcl_node_t node;
  rcl_publisher_t ping_pub;
  rcl_subscription_t pong_sub;
  rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
  int has_support = 0, has_node = 0, has_pub = 0, has_sub = 0, has_exec = 0;

  rmw_qos_profile_t pub_qos = rmw_qos_profile_default;
  pub_qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  pub_qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  pub_qos.depth = 1;
  pub_qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  rmw_qos_profile_t sub_qos = pub_qos;
  sub_qos.reliability = pong_rel;
  sub_qos.async = pong_async;

  int64_t k0 = now_ns();

  if (rclc_support_init_with_options(&support, 0, NULL, &init_options,
                                     alloc) != RCL_RET_OK) { ret = 1; goto out; }
  has_support = 1;
  int64_t k1 = now_ns();

  if (rclc_node_init_default(&node, "rtt_node", "", &support) != RCL_RET_OK) {
    ret = 2; goto out;
  }
  has_node = 1;
  int64_t k2 = now_ns();

  if (rclc_publisher_init(&ping_pub, &node,
                          ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                          PING_TOPIC, &pub_qos) != RCL_RET_OK) { ret = 3; goto out; }
  has_pub = 1;
  if (rclc_subscription_init(&pong_sub, &node,
                             ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                             PONG_TOPIC, &sub_qos) != RCL_RET_OK) { ret = 3; goto out; }
  has_sub = 1;
  int64_t k3 = now_ns();

  if (rclc_executor_init(&executor, &support.context, 1, alloc) != RCL_RET_OK) {
    ret = 4; goto out;
  }
  has_exec = 1;
  if (rclc_executor_add_subscription(&executor, &pong_sub, &g_sub_msg, &pong_cb,
                                     ON_NEW_DATA) != RCL_RET_OK) { ret = 4; goto out; }

  /* ping 반복 송신 + 첫 pong 대기 */
  g_got_pong = 0;
  int pings = 0;
  int64_t deadline = k3 + RTT_TIMEOUT_NS;
  int64_t next_ping = 0;
  while (!g_got_pong && now_ns() < deadline) {
    int64_t t = now_ns();
    if (t >= next_ping) {
      g_ping_msg.data = t;
      if (rcl_publish(&ping_pub, &g_ping_msg, NULL) == RCL_RET_OK) {
        pings++;
      }
      next_ping = t + PING_PERIOD_NS;
    }
    (void)rclc_executor_spin_some(&executor, RCL_MS_TO_NS(1));
  }
  if (!g_got_pong) { ret = 5; goto out; }

  *o_session = (k1 - k0) / 1000;
  *o_node = (k2 - k1) / 1000;
  *o_ent = (k3 - k2) / 1000;
  *o_first = (g_pong_ns - k3) / 1000;
  *o_rtt = (g_pong_ns - g_pong_t1) / 1000;
  *o_pings = pings;

out:
  if (has_exec) { rcl_ret_t rc = rclc_executor_fini(&executor); (void)rc; }
  if (has_sub) { rcl_ret_t rc = rcl_subscription_fini(&pong_sub, &node); (void)rc; }
  if (has_pub) { rcl_ret_t rc = rcl_publisher_fini(&ping_pub, &node); (void)rc; }
  if (has_node) { rcl_ret_t rc = rcl_node_fini(&node); (void)rc; }
  if (has_support) { rcl_ret_t rc = rclc_support_fini(&support); (void)rc; }
  { rcl_ret_t rc = rcl_init_options_fini(&init_options); (void)rc; }
  if (ret != 0) {
    (void)printf("[RTTF] iter=%d FAILED at step %d\n", iter, ret);
  }
  return ret;
}

static void run_rtt_variant(const char *tag, rmw_qos_reliability_policy_t rel,
                            bool async,
                            rcutils_allocator_t *alloc,
                            RETURN_CODE_TYPE *a653_ret) {
  static int64_t s_total[RTT_ITERS], s_first[RTT_ITERS], s_rtt[RTT_ITERS];
  int64_t sum_pings = 0;
  int ok = 0;

  for (int iter = 1; iter <= RTT_ITERS; iter++) {
    int64_t v_s = 0, v_n = 0, v_e = 0, v_f = 0, v_r = 0;
    int v_p = 0;
    if (rtt_full_once(alloc, iter, rel, async, &v_s, &v_n, &v_e, &v_f, &v_r,
                      &v_p) == 0) {
      s_total[ok] = v_s + v_n + v_e + v_f;
      s_first[ok] = v_f;
      s_rtt[ok] = v_r;
      sum_pings += v_p;
      (void)printf("[%s] iter=%d session=%" PRId64 "us node=%" PRId64
                   "us ent=%" PRId64 "us first_pong=%" PRId64 "us rtt=%" PRId64
                   "us pings=%d total=%" PRId64 "us\n",
                   tag, iter, v_s, v_n, v_e, v_f, v_r, v_p, s_total[ok]);
      ok++;
    }
    TIMED_WAIT(RTT_GAP_NS, a653_ret);
  }

  if (ok > 0) {
    int64_t sum = 0;
    for (int i = 0; i < ok; i++) {
      sum += s_total[i];
    }
    qsort(s_total, ok, sizeof(int64_t), cmp_i64);
    qsort(s_first, ok, sizeof(int64_t), cmp_i64);
    qsort(s_rtt, ok, sizeof(int64_t), cmp_i64);
    (void)printf("[%s-STAT] n=%d/%d total avg=%" PRId64 "us min=%" PRId64
                 "us p50=%" PRId64 "us p90=%" PRId64 "us p99=%" PRId64
                 "us max=%" PRId64 "us\n",
                 tag, ok, RTT_ITERS, sum / ok, s_total[0], s_total[ok / 2],
                 s_total[(ok * 9) / 10], s_total[(ok * 99) / 100], s_total[ok - 1]);
    (void)printf("[%s-STAT] first_pong p50=%" PRId64 "us max=%" PRId64
                 "us | wire-rtt p50=%" PRId64 "us max=%" PRId64
                 "us | avg_pings=%" PRId64 "\n",
                 tag, s_first[ok / 2], s_first[ok - 1], s_rtt[ok / 2], s_rtt[ok - 1],
                 sum_pings / ok);
  } else {
    (void)printf("[%s-STAT] no successful samples\n", tag);
  }
}

void microros_app_process(void) {
  (void)printf("[micro-ROS] QoS mode: %s\n", QOS_MODE_NAME);
  (void)printf("[micro-ROS] FULL-RTT harness start (agent %s:%d)\n",
               AGENT_IP, AGENT_PORT);

  APPCHECK("udp_args_init",
           microros_udp_args_init(&g_udp_args, AGENT_IP, AGENT_PORT));
  APPCHECK("set_custom_transport",
           rmw_uros_set_custom_transport(false, (void *)&g_udp_args,
                                         microros_udp_open, microros_udp_close,
                                         microros_udp_write, microros_udp_read) == RMW_RET_OK);
  APPCHECK("ping_agent", rmw_uros_ping_agent(1000, 5) == RMW_RET_OK);

  rcutils_allocator_t allocator = microros_get_allocator();
  RETURN_CODE_TYPE a653_ret = NO_ERROR;

  (void)printf("[micro-ROS] pong sub %s x%d\n", QOS_MODE_NAME, RTT_ITERS);
  run_rtt_variant(QOS_MODE_NAME, QOS_MODE_REL, QOS_MODE_ASYNC, &allocator,
                  &a653_ret);

  (void)printf("[micro-ROS] FULL-RTT done\n");
  for (;;) {
    TIMED_WAIT(1000000000LL, &a653_ret);
  }
}
