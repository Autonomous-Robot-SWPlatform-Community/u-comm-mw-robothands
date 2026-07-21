# micro-ROS client 라이브러리(libmicroros.a) 크로스빌드 환경
# - ros:humble-ros-base + colcon + vcstool. micro_ros_setup 불필요 (소스는 핀된 .repos로 vcs import).
FROM ros:humble-ros-base

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    python3-pip \
    python3-colcon-common-extensions \
    python3-vcstool \
    git \
    patch \
    python3-lxml \
    python3-setuptools \
    python3-catkin-pkg \
    python3-empy \
    && rm -rf /var/lib/apt/lists/*

COPY entrypoint.sh /entrypoint.sh
RUN chmod +x /entrypoint.sh

WORKDIR /work
ENTRYPOINT ["/entrypoint.sh"]
CMD ["build"]
