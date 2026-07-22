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
#include <rtworks_msgs/msg/hand_cmd.h>
#include <std_msgs/msg/int64.h>

#include "microros_allocator.h"
#include "microros_transport.h"

/* ── FTL-FULL: 세션 수립부터 첫 메시지까지 전 구간 반복 측정 ──────────────
 * 반복마다 (새 client key로) 세션→participant 등록→구독 등록→첫 콜백 전체를
 * 새로 수행하고 각 구간을 자기 시계로 기록한다. 완전 콜드스타트(전원 리부트)에서
 * 빠지는 것은 net_init/lwip 기동뿐.
 *   [FTLF] iter=i session=..us node=..us sub=..us first=..us total=..us
 * 측정 대상: SRDK-II ftl 컨테이너가 지속 발행하는 /ftl_a (100Hz).
 * 측정이 끝나면 통계를 출력하고, /ftl_b 지속 발행 세션을 열어 유지한다
 * (host PC native discovery 측정 및 FTL-B의 발행원). */

#define AGENT_IP        "192.0.2.100"
#define AGENT_PORT      8888
#define CLIENT_KEY_BASE 0xCA000000u

#define SUB_TOPIC       "ftl_a"
#define PUB_TOPIC       "ftl_b"
#define PUB_PERIOD_MS   10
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
static std_msgs__msg__Int64 g_sub_msg;
static std_msgs__msg__Int64 g_pub_msg;

static volatile int g_got_first = 0;
static volatile int64_t g_first_ns = 0;

static int64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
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

/* 한 번의 풀 콜드스타트 측정. 성공 시 0, 실패 단계 번호 반환. */
static int ftl_full_once(rcutils_allocator_t *alloc, int iter,
                         int64_t *o_session, int64_t *o_node,
                         int64_t *o_sub, int64_t *o_first) {
  rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
  if (rcl_init_options_init(&init_options, *alloc) != RCL_RET_OK) return 1;
  rmw_init_options_t *rmw_options =
      rcl_init_options_get_rmw_init_options(&init_options);
  uint32_t key = CLIENT_KEY_BASE | ((uint32_t)now_ns() & 0x00FFFFFFu);
  if (rmw_uros_options_set_client_key(key, rmw_options) != RMW_RET_OK) return 1;

  int ret = 0;
  rclc_support_t support;
  rcl_node_t node;
  rcl_subscription_t sub;
  rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
  int has_support = 0, has_node = 0, has_sub = 0, has_exec = 0;

  rmw_qos_profile_t qos = rmw_qos_profile_default;
  qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  qos.depth = 1;
  qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  int64_t k0 = now_ns();

  /* 1) 세션 수립 (CREATE_CLIENT 핸드셰이크 포함) */
  if (rclc_support_init_with_options(&support, 0, NULL, &init_options,
                                     alloc) != RCL_RET_OK) { ret = 1; goto out; }
  has_support = 1;
  int64_t k1 = now_ns();

  /* 2) participant 등록 */
  if (rclc_node_init_default(&node, "ftl_node", "", &support) != RCL_RET_OK) {
    ret = 2; goto out;
  }
  has_node = 1;
  int64_t k2 = now_ns();

  /* 3) 구독 등록 (subscriber + datareader) */
  if (rclc_subscription_init(&sub, &node,
                             ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                             SUB_TOPIC, &qos) != RCL_RET_OK) { ret = 3; goto out; }
  has_sub = 1;
  int64_t k3 = now_ns();

  /* 4) 첫 메시지 대기 */
  if (rclc_executor_init(&executor, &support.context, 1, alloc) != RCL_RET_OK) {
    ret = 4; goto out;
  }
  has_exec = 1;
  if (rclc_executor_add_subscription(&executor, &sub, &g_sub_msg, &ftl_sub_cb,
                                     ON_NEW_DATA) != RCL_RET_OK) { ret = 4; goto out; }
  g_got_first = 0;
  int64_t deadline = k3 + FTL_TIMEOUT_NS;
  while (!g_got_first && now_ns() < deadline) {
    rclc_executor_spin_some(&executor, RCL_MS_TO_NS(2));
  }
  if (!g_got_first) { ret = 5; goto out; }

  *o_session = (k1 - k0) / 1000;
  *o_node = (k2 - k1) / 1000;
  *o_sub = (k3 - k2) / 1000;
  *o_first = (g_first_ns - k3) / 1000;

out:
  if (has_exec) {
    rcl_ret_t rc = rclc_executor_fini(&executor); (void)rc;
  }
  if (has_sub) {
    rcl_ret_t rc = rcl_subscription_fini(&sub, &node); (void)rc;
  }
  if (has_node) {
    rcl_ret_t rc = rcl_node_fini(&node); (void)rc;
  }
  if (has_support) {
    rcl_ret_t rc = rclc_support_fini(&support); (void)rc;
  }
  {
    rcl_ret_t rc = rcl_init_options_fini(&init_options); (void)rc;
  }
  if (ret != 0) {
    printf("[FTLF] iter=%d FAILED at step %d\n", iter, ret);
  }
  return ret;
}

void microros_app_process(void) {
  printf("[micro-ROS] FTL-FULL harness start (agent %s:%d)\n",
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

  /* ── 풀 콜드스타트 FTL 반복 ── */
  static int64_t s_session[FTL_ITERS], s_node[FTL_ITERS], s_sub[FTL_ITERS],
      s_first[FTL_ITERS], s_total[FTL_ITERS];
  int ok = 0;

  for (int iter = 1; iter <= FTL_ITERS; iter++) {
    int64_t v_session = 0, v_node = 0, v_sub = 0, v_first = 0;
    if (ftl_full_once(&allocator, iter, &v_session, &v_node, &v_sub,
                      &v_first) == 0) {
      s_session[ok] = v_session;
      s_node[ok] = v_node;
      s_sub[ok] = v_sub;
      s_first[ok] = v_first;
      s_total[ok] = v_session + v_node + v_sub + v_first;
      printf("[FTLF] iter=%d session=%" PRId64 "us node=%" PRId64
             "us sub=%" PRId64 "us first=%" PRId64 "us total=%" PRId64 "us\n",
             iter, v_session, v_node, v_sub, v_first, s_total[ok]);
      ok++;
    }
    TIMED_WAIT(FTL_GAP_NS, &a653_ret);
  }

  if (ok > 0) {
    int64_t sum = 0;
    for (int i = 0; i < ok; i++) sum += s_total[i];
    qsort(s_total, ok, sizeof(int64_t), cmp_i64);
    qsort(s_session, ok, sizeof(int64_t), cmp_i64);
    qsort(s_node, ok, sizeof(int64_t), cmp_i64);
    qsort(s_sub, ok, sizeof(int64_t), cmp_i64);
    qsort(s_first, ok, sizeof(int64_t), cmp_i64);
    printf("[FTLF-STAT] n=%d/%d total avg=%" PRId64 "us min=%" PRId64
           "us p50=%" PRId64 "us p90=%" PRId64 "us max=%" PRId64 "us\n",
           ok, FTL_ITERS, sum / ok, s_total[0], s_total[ok / 2],
           s_total[(ok * 9) / 10], s_total[ok - 1]);
    printf("[FTLF-STAT] p50 breakdown: session=%" PRId64 "us node=%" PRId64
           "us sub=%" PRId64 "us first=%" PRId64 "us\n",
           s_session[ok / 2], s_node[ok / 2], s_sub[ok / 2], s_first[ok / 2]);
  } else {
    printf("[FTLF-STAT] no successful samples\n");
  }

  /* ── 측정 후: /ftl_b 지속 발행 세션 유지 (host discovery/FTL-B 발행원) ── */
  printf("[micro-ROS] FTL-FULL done; starting steady publisher /%s\n", PUB_TOPIC);

  rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
  APPCHECK("pub_init_options",
           rcl_init_options_init(&init_options, allocator) == RCL_RET_OK);
  rmw_init_options_t *rmw_options =
      rcl_init_options_get_rmw_init_options(&init_options);
  uint32_t key = CLIENT_KEY_BASE | ((uint32_t)now_ns() & 0x00FFFFFFu);
  APPCHECK("pub_client_key",
           rmw_uros_options_set_client_key(key, rmw_options) == RMW_RET_OK);

  rclc_support_t support;
  APPCHECK("pub_support",
           rclc_support_init_with_options(&support, 0, NULL, &init_options,
                                          &allocator) == RCL_RET_OK);
  rcl_node_t node;
  APPCHECK("pub_node",
           rclc_node_init_default(&node, "rtworks_node", "", &support) == RCL_RET_OK);

  rmw_qos_profile_t qos = rmw_qos_profile_default;
  qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  qos.depth = 1;
  qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

  rcl_publisher_t pub;
  APPCHECK("pub_pub",
           rclc_publisher_init(&pub, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                               PUB_TOPIC, &qos) == RCL_RET_OK);

  /* 커스텀 메시지 publisher — rtworks_msgs/HandCmd (고정 크기 필드만) */
  rcl_publisher_t hand_pub;
  APPCHECK("hand_pub",
           rclc_publisher_init(&hand_pub, &node,
                               ROSIDL_GET_MSG_TYPE_SUPPORT(rtworks_msgs, msg, HandCmd),
                               "hand_cmd", &qos) == RCL_RET_OK);
  rtworks_msgs__msg__HandCmd hand_msg;

  int64_t count = 0;
  for (;;) {
    g_pub_msg.data = now_ns();
    if (rcl_publish(&pub, &g_pub_msg, NULL) == RCL_RET_OK) {
      count++;
      if (count % 1000 == 0) {
        printf("[micro-ROS] pub #%" PRId64 " rc=0\n", count);
      }
    }
    /* 10Hz로 손가락 0-4를 순회하며 사인파 위치 명령 흉내 */
    if (count % 10 == 0) {
      hand_msg.finger_id = (int32_t)((count / 10) % 5);
      hand_msg.position = 0.5f + 0.01f * (float)(count % 100);
      hand_msg.effort = 0.3f;
      hand_msg.stamp_ns = now_ns();
      if (rcl_publish(&hand_pub, &hand_msg, NULL) != RCL_RET_OK) {
        printf("[micro-ROS] hand_cmd publish failed\n");
      }
    }
    TIMED_WAIT((int64_t)PUB_PERIOD_MS * 1000000LL, &a653_ret);
  }
}
