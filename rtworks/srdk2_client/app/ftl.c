// SRDK-II FTL 하니스 — stm32 펌웨어와 대칭 구조.
// /ftl_a 를 100Hz 지속 발행 (stm32의 FTL-A 측정 대상),
// /ftl_b 구독을 반복 생성/삭제하며 (생성완료→첫콜백) = FTL-B 를 자기 시계로 측정.
#include <rcl/rcl.h>
#include <rclc/rclc.h>
#include <rclc/executor.h>
#include <rmw_microros/rmw_microros.h>

#include <std_msgs/msg/int64.h>

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define PUB_TOPIC     "ftl_a"
#define SUB_TOPIC     "ftl_b"
#define PUB_PERIOD_MS 10
#define FTL_ITERS     30
#define FTL_TIMEOUT_NS (10LL * 1000 * 1000 * 1000)
#define FTL_GAP_NS     (500LL * 1000 * 1000)

#define RCCHECK(fn) { rcl_ret_t rc = fn; if (rc != RCL_RET_OK) { \
    printf("[FTLB] Failed status on line %d: %d. Aborting.\n", __LINE__, (int)rc); return 1; } }

static rcl_publisher_t g_pub;
static std_msgs__msg__Int64 g_pub_msg;
static std_msgs__msg__Int64 g_sub_msg;
static long g_pub_count = 0;

static volatile int g_got_first = 0;
static volatile int64_t g_first_ns = 0;

static int64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void pub_timer_cb(rcl_timer_t * timer, int64_t last_call) {
    (void)last_call;
    if (timer != NULL) {
        g_pub_msg.data = now_ns();
        (void)rcl_publish(&g_pub, &g_pub_msg, NULL);
        if (++g_pub_count % 1000 == 0) {
            printf("[FTLB] pub #%ld\n", g_pub_count);
        }
    }
}

static void ftl_sub_cb(const void * msgin) {
    (void)msgin;
    if (!g_got_first) {
        g_first_ns = now_ns();
        g_got_first = 1;
    }
}

static int cmp_i64(const void * a, const void * b) {
    int64_t va = *(const int64_t *)a, vb = *(const int64_t *)b;
    return (va > vb) - (va < vb);
}

int main(int argc, char * argv[])
{
    const char * agent_ip = (argc > 1) ? argv[1] : "127.0.0.1";
    const char * agent_port = (argc > 2) ? argv[2] : "8888";

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("[FTLB] harness: pub /%s@100Hz, measure sub /%s x%d, agent %s:%s\n",
           PUB_TOPIC, SUB_TOPIC, FTL_ITERS, agent_ip, agent_port);

    rcl_allocator_t allocator = rcl_get_default_allocator();

    rcl_init_options_t init_options = rcl_get_zero_initialized_init_options();
    RCCHECK(rcl_init_options_init(&init_options, allocator));
    rmw_init_options_t * rmw_options = rcl_init_options_get_rmw_init_options(&init_options);
    RCCHECK(rmw_uros_options_set_udp_address(agent_ip, agent_port, rmw_options));

    rclc_support_t support;
    RCCHECK(rclc_support_init_with_options(&support, 0, NULL, &init_options, &allocator));

    rcl_node_t node;
    RCCHECK(rclc_node_init_default(&node, "srdk2_ftl", "", &support));

    rmw_qos_profile_t qos = rmw_qos_profile_default;
    qos.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
    qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
    qos.depth = 1;
    qos.durability = RMW_QOS_POLICY_DURABILITY_VOLATILE;

    RCCHECK(rclc_publisher_init(&g_pub, &node,
                                ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                                PUB_TOPIC, &qos));

    rcl_timer_t timer;
    RCCHECK(rclc_timer_init_default(&timer, &support, RCL_MS_TO_NS(PUB_PERIOD_MS),
                                    pub_timer_cb));

    rclc_executor_t executor = rclc_executor_get_zero_initialized_executor();
    RCCHECK(rclc_executor_init(&executor, &support.context, 2, &allocator));
    RCCHECK(rclc_executor_add_timer(&executor, &timer));

    /* stm32 쪽 발행 워밍업 대기 (~3초) */
    int64_t warm_end = now_ns() + 3000000000LL;
    while (now_ns() < warm_end) {
        rclc_executor_spin_some(&executor, RCL_MS_TO_NS(5));
    }

    static int64_t create_us[FTL_ITERS];
    static int64_t ftl_us[FTL_ITERS];
    int ok = 0;

    for (int iter = 1; iter <= FTL_ITERS; iter++) {
        rcl_subscription_t sub;
        int64_t c0 = now_ns();
        if (rclc_subscription_init(&sub, &node,
                                   ROSIDL_GET_MSG_TYPE_SUPPORT(std_msgs, msg, Int64),
                                   SUB_TOPIC, &qos) != RCL_RET_OK) {
            printf("[FTLB] iter=%d sub_init FAILED\n", iter);
            continue;
        }
        int64_t c1 = now_ns();

        g_got_first = 0;
        if (rclc_executor_add_subscription(&executor, &sub, &g_sub_msg,
                                           &ftl_sub_cb, ON_NEW_DATA) != RCL_RET_OK) {
            printf("[FTLB] iter=%d executor_add FAILED\n", iter);
            (void)rcl_subscription_fini(&sub, &node);
            continue;
        }

        int64_t deadline = c1 + FTL_TIMEOUT_NS;
        while (!g_got_first && now_ns() < deadline) {
            rclc_executor_spin_some(&executor, RCL_MS_TO_NS(2));
        }

        (void)rclc_executor_remove_subscription(&executor, &sub);
        (void)rcl_subscription_fini(&sub, &node);

        if (g_got_first) {
            create_us[ok] = (c1 - c0) / 1000;
            ftl_us[ok] = (g_first_ns - c1) / 1000;
            printf("[FTLB] iter=%d sub_create=%lldus first_msg=%lldus total=%lldus\n",
                   iter, (long long)create_us[ok], (long long)ftl_us[ok],
                   (long long)(create_us[ok] + ftl_us[ok]));
            ok++;
        } else {
            printf("[FTLB] iter=%d TIMEOUT (10s)\n", iter);
        }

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
        printf("[FTLB-STAT] n=%d/%d first_msg avg=%lldus min=%lldus p50=%lldus "
               "p90=%lldus max=%lldus | sub_create p50=%lldus\n",
               ok, FTL_ITERS, (long long)(sum / ok), (long long)ftl_us[0],
               (long long)ftl_us[ok / 2], (long long)ftl_us[(ok * 9) / 10],
               (long long)ftl_us[ok - 1], (long long)create_us[ok / 2]);
    } else {
        printf("[FTLB-STAT] no successful samples\n");
    }

    printf("[FTLB] done; keep publishing /%s for FTL-A\n", PUB_TOPIC);
    rclc_executor_spin(&executor);
    return 0;
}
