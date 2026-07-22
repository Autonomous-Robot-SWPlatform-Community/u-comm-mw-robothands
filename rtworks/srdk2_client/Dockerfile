# SRDK-II용 pure micro-ROS client (arm64) — /rtworks_ping subscriber + 테스트 publisher
#
# 무패치 stock micro-ROS Humble host 빌드 (micro_ros_setup create_firmware_ws.sh host).
# 빌드:  docker build -t microros-client:pure .   (호스트에서 qemu-aarch64로 빌드)
# 배포:  docker save microros-client:pure | ssh root@192.0.2.100 docker load
FROM --platform=linux/arm64 ros:humble

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    python3-pip python3-colcon-common-extensions python3-vcstool \
    git cmake build-essential \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /uros_ws

RUN mkdir -p src && \
    git clone -b humble https://github.com/micro-ROS/micro_ros_setup.git src/micro_ros_setup && \
    apt-get update && \
    rosdep update && \
    rosdep install --from-paths src --ignore-src -y && \
    . /opt/ros/humble/setup.sh && \
    colcon build --packages-select micro_ros_setup && \
    rm -rf /var/lib/apt/lists/*

RUN apt-get update && \
    . /opt/ros/humble/setup.sh && \
    . install/local_setup.sh && \
    ros2 run micro_ros_setup create_firmware_ws.sh host && \
    rm -rf /var/lib/apt/lists/*

RUN . /opt/ros/humble/setup.sh && \
    . install/local_setup.sh && \
    ros2 run micro_ros_setup build_firmware.sh

# 커스텀 메시지 (원본: ../microros_client/msgs — deploy.sh build가 동기화)
COPY msgs/ /uros_ws/src/
COPY app/ /uros_ws/src/srdk2_client/

RUN . /opt/ros/humble/setup.sh && \
    . /uros_ws/install/local_setup.sh && \
    colcon build --packages-select rtworks_msgs srdk2_client \
        --cmake-args -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=ON

ENV RMW_IMPLEMENTATION=rmw_microxrcedds
COPY run_client.sh /run_client.sh
RUN chmod +x /run_client.sh

ENTRYPOINT ["/run_client.sh"]
CMD ["subscriber", "127.0.0.1", "8888"]
