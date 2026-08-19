# ============================================================
# Pure micro-ROS Agent (eProsima Micro-XRCE-DDS-Agent, 무패치)
#
# Stage 1: x86_64에서 stock v2.4.2 소스를 클론해 aarch64로 크로스컴파일
# Stage 2: arm64 런타임 이미지 (SRDK-II/V920용)
#
# 빌드:  docker build -t microros-agent:pure .
# 배포:  docker save microros-agent:pure | ssh root@192.0.2.100 docker load
# ============================================================
FROM --platform=linux/amd64 ubuntu:22.04 AS builder

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake git python3 patch \
    gcc-11-aarch64-linux-gnu g++-11-aarch64-linux-gnu libc6-dev-arm64-cross \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && ln -sf /usr/bin/aarch64-linux-gnu-gcc-11 /usr/bin/aarch64-linux-gnu-gcc \
    && ln -sf /usr/bin/aarch64-linux-gnu-g++-11 /usr/bin/aarch64-linux-gnu-g++

COPY aarch64-linux-gnu.cmake /opt/toolchain.cmake

ARG AGENT_VERSION=v2.4.2
RUN git clone --depth 1 -b ${AGENT_VERSION} \
    https://github.com/eProsima/Micro-XRCE-DDS-Agent.git /agent

WORKDIR /agent

# ── AUTOREAD/RELIABLE QoS 패치 시리즈 (STEP2) ──
# 0001: Fast-DDS에 <auto_read> reader QoS 정의+XML 파싱 (SuperBuild가 fastdds 클론 후 적용)
# 0002: agent가 auto_read 플래그를 캡처하고 datareader 생성 즉시 자동 push
# 0004: auto-read의 마지막 hop 스트림을 reader의 실제 reliability(BEST_EFFORT/RELIABLE)에 따라 선택
#       (0002가 항상 BEST_EFFORT로 고정했던 것을 리더 QoS 기준으로 분리)
COPY patches/0001-fastdds-autoread-qos.patch /tmp/p1.patch
COPY patches/0003-fastdds-edp-initial-acknack.patch /tmp/p3.patch
COPY patches/0002-agent-autoread.patch /tmp/0002-agent-autoread.patch
COPY patches/0004-agent-reliable-autoread.patch /tmp/0004-agent-reliable-autoread.patch
# SuperBuild PATCH_COMMAND는 파일 하나만 참조 → fastdds 패치들을 결합
RUN cat /tmp/p1.patch /tmp/p3.patch > /tmp/fastdds-auto-read.patch && \
    patch -p1 < /tmp/0002-agent-autoread.patch && \
    patch -p1 < /tmp/0004-agent-reliable-autoread.patch && \
    echo "agent autoread+reliable patches applied"

# Fast-DDS의 2.12.x 브랜치가 upstream에서 삭제되어 동일 시점의 릴리스 태그로 핀 (동작 변경 없음)
RUN sed -i 's/set(_fastdds_tag 2\.12\.x)/set(_fastdds_tag v2.12.2)/' CMakeLists.txt

# 크로스컴파일용 SuperBuild 보정 (동작 변경 없음):
# 1) foonathan_memory 호스트 툴 비활성 (x86_64에서 ARM64 바이너리 실행 불가)
# 2) uagent ExternalProject에 툴체인 전파
RUN sed -i 's/FOONATHAN_MEMORY_BUILD_TOOLS:BOOL=ON/FOONATHAN_MEMORY_BUILD_TOOLS:BOOL=OFF/' \
        cmake/SuperBuild.cmake && \
    sed -i '/-DUAGENT_SUPERBUILD:BOOL=OFF/a\            -DCMAKE_TOOLCHAIN_FILE:PATH=${CMAKE_TOOLCHAIN_FILE}\n            -DCMAKE_C_COMPILER:FILEPATH=${CMAKE_C_COMPILER}\n            -DCMAKE_CXX_COMPILER:FILEPATH=${CMAKE_CXX_COMPILER}' \
        cmake/SuperBuild.cmake

RUN mkdir -p build && cd build && \
    cmake \
        -DCMAKE_TOOLCHAIN_FILE=/opt/toolchain.cmake \
        -DCMAKE_INSTALL_PREFIX=/agent/install \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=ON \
        -DUAGENT_FAST_PROFILE=ON \
        -DUAGENT_CED_PROFILE=ON \
        -DUAGENT_P2P_PROFILE=OFF \
        -DUAGENT_SOCKETCAN_PROFILE=OFF \
        -DUAGENT_BUILD_TESTS=OFF \
        -DUAGENT_BUILD_EXAMPLES=OFF \
        .. && \
    make -j$(nproc) && \
    make install

# ============================================================
FROM --platform=linux/arm64 ubuntu:22.04

RUN apt-get update && apt-get install -y --no-install-recommends \
    libstdc++6 \
    && rm -rf /var/lib/apt/lists/*

COPY --from=builder /agent/install/ /usr/local/

RUN ln -sf /usr/local/bin/MicroXRCEAgent /usr/local/bin/micro_ros_agent && \
    ldconfig

ENTRYPOINT ["/usr/local/bin/MicroXRCEAgent"]
CMD ["udp4", "--port", "8888", "-v4"]
