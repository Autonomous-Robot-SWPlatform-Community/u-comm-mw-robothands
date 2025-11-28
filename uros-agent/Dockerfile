FROM ros:humble

# 필요한 패키지 설치
RUN apt-get update && apt-get install -y \
    python3-pip \
    git \
    && rm -rf /var/lib/apt/lists/*

# micro-ROS 빌드 도구 설치
RUN pip3 install -U colcon-common-extensions

# 작업 디렉토리 설정
WORKDIR /uros_ws

# micro-ROS agent 소스 다운로드 (초기 설정)
RUN mkdir src && \
    cd src && \
    git clone -b $ROS_DISTRO https://github.com/micro-ROS/micro-ROS-Agent.git

# 의존성 설치
RUN apt-get update && \
    rosdep update && \
    rosdep install --from-paths src --ignore-src -y && \
    rm -rf /var/lib/apt/lists/*

# 빌드 (선택사항 - 초기 빌드)
RUN . /opt/ros/$ROS_DISTRO/setup.sh && \
    colcon build

# # FastDDS 프로파일 복사
# COPY fastdds_profile.xml /fastdds_profile.xml

# entrypoint 설정
COPY entrypoint.sh /entrypoint.sh
RUN chmod +x /entrypoint.sh

ENTRYPOINT ["/entrypoint.sh"]
CMD ["ros2", "run", "micro_ros_agent", "micro_ros_agent", "udp4", "--port", "8888"]
