#!/bin/bash
set -e

# ROS2 환경 설정
source /opt/ros/$ROS_DISTRO/setup.bash

# 로컬 워크스페이스가 빌드되어 있으면 소싱
if [ -f /uros_ws/install/setup.bash ]; then
    source /uros_ws/install/setup.bash
fi

exec "$@"
