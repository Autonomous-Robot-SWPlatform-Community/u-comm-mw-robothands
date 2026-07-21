#!/bin/bash
# 컨테이너 엔트리포인트: subscriber|publisher <agent_ip> <agent_port>
set -e
source /opt/ros/humble/setup.bash
source /uros_ws/install/local_setup.bash

BIN="${1:-subscriber}"
shift || true
exec "/uros_ws/install/srdk2_client/lib/srdk2_client/$BIN" "$@"
