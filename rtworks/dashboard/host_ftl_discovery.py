#!/usr/bin/env python3
"""host PC native ROS2 구독자로 '진짜 네트워크 discovery 포함 FTL' 측정.

반복마다 rclpy context를 새로 만들므로(새 DDS participant) 매 반복이
host PC ↔ SRDK-II(agent의 Fast-DDS) 간 멀티캐스트 PDP/EDP를 처음부터 수행한다.
측정: init/node/sub 생성 구간 + sub 생성완료→첫 콜백(discovery+매칭+첫 전달).

실행 (host PC, stm32가 /ftl_b 지속 발행 중이어야 함):
  docker run --rm --net host -v $PWD:/w ros:humble \
      bash -c "source /opt/ros/humble/setup.bash && python3 /w/host_ftl_discovery.py"
"""
import time

import rclpy
from rclpy.node import Node
from rclpy.qos import (DurabilityPolicy, HistoryPolicy, QoSProfile,
                       ReliabilityPolicy)
from std_msgs.msg import Int64

ITERS = 10
TIMEOUT_S = 30
GAP_S = 1.0

def ns():
    return time.monotonic_ns()

samples = []
for i in range(1, ITERS + 1):
    t0 = ns()
    rclpy.init()
    t1 = ns()
    node = Node(f"host_ftl_{i}")
    t2 = ns()

    got = {}
    def cb(msg, got=got):
        if "t" not in got:
            got["t"] = ns()

    qos = QoSProfile(depth=1,
                     reliability=ReliabilityPolicy.BEST_EFFORT,
                     history=HistoryPolicy.KEEP_LAST,
                     durability=DurabilityPolicy.VOLATILE)
    sub = node.create_subscription(Int64, "ftl_b", cb, qos)
    t3 = ns()

    deadline = time.monotonic() + TIMEOUT_S
    while "t" not in got and time.monotonic() < deadline:
        rclpy.spin_once(node, timeout_sec=0.02)

    if "t" in got:
        init_us = (t1 - t0) // 1000
        node_us = (t2 - t1) // 1000
        sub_us = (t3 - t2) // 1000
        first_us = (got["t"] - t3) // 1000
        total_us = (got["t"] - t0) // 1000
        samples.append(first_us)
        print(f"[FTLD] iter={i} init={init_us}us node={node_us}us "
              f"sub={sub_us}us first={first_us}us total={total_us}us", flush=True)
    else:
        print(f"[FTLD] iter={i} TIMEOUT({TIMEOUT_S}s)", flush=True)

    node.destroy_node()
    rclpy.shutdown()
    time.sleep(GAP_S)

if samples:
    s = sorted(samples)
    n = len(s)
    print(f"[FTLD-STAT] n={n}/{ITERS} first(discovery포함) "
          f"avg={sum(s)//n}us min={s[0]}us p50={s[n//2]}us max={s[-1]}us", flush=True)
else:
    print("[FTLD-STAT] no successful samples", flush=True)
