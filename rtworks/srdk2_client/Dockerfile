# SRDK-II용 평범한 ROS 2 client (arm64) — rtworks_ping subscriber + rtworks_pong publisher
#
# micro-ROS/XRCE-DDS 클라이언트가 아니다. SRDK-II는 리소스 제약이 없는 Linux 보드라
# micro-ROS Agent가 이미 stm32mp1 클라이언트의 토픽을 네이티브 DDS에 올려두는 것으로 충분하고,
# 이 컨테이너는 그냥 표준 rclpy 노드(기본 rmw_fastrtps_cpp)로 그 DDS 그래프에 붙는다.
#
# 빌드:  docker build --platform linux/arm64 -t rtworks-client:pure .
# 배포:  docker save rtworks-client:pure | ssh root@192.0.2.100 docker load
FROM --platform=linux/arm64 ros:humble-ros-base

COPY relay.py /relay.py

ENV ROS_DOMAIN_ID=0
ENV RMW_IMPLEMENTATION=rmw_fastrtps_cpp

ENTRYPOINT ["/bin/bash", "-c", "source /opt/ros/humble/setup.bash && exec python3 /relay.py"]
