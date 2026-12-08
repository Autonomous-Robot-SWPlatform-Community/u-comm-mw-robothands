#!/usr/bin/env bash
# apply.sh — micro-ROS 앱 overlay 를 RTWORKS2 partition 클론에 적용
#
# 사용법:  partition/apply.sh [PARTITION_DIR]      (기본: $RTWORKS_ROOT/partition)
#
#   1) patches/*.patch 적용 — RTWORKS2 원본 파일(main.c, pre_include.cmake, .gitignore)
#      에 micro-ROS 통합 부분만 더한다. 이미 적용돼 있으면 건너뛴다.
#      기준 커밋: partition 3bba2a458 (scripts/rtworks2.pin 참조)
#   2) src/microros/ 를 partition/src/microros/ 로 동기화
#   3) env.local 값으로 src/microros/microros_netcfg.h 생성 (보드 IP / agent 주소)
#
# libmicroros.a 는 별도로 microros_client/ 에서 빌드 후 export.sh 로 넣는다.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
RTWORKS_DIR="$(cd "$HERE/.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
RTWORKS_ROOT="${RTWORKS_ROOT:-$RTWORKS_DIR/rtworks2}"
DST="${1:-$RTWORKS_ROOT/partition}"
[ -d "$DST/src" ] || { echo "ERROR: RTWORKS2 partition 클론이 없음: $DST" >&2; exit 1; }

for p in "$HERE"/patches/*.patch; do
    name="$(basename "$p")"
    if git -C "$DST" apply --check "$p" 2>/dev/null; then
        git -C "$DST" apply "$p"
        echo "[apply] patched: $name"
    elif git -C "$DST" apply --reverse --check "$p" 2>/dev/null; then
        echo "[apply] already applied: $name"
    else
        echo "ERROR: $name 적용 실패 — partition 이 기준 커밋(scripts/rtworks2.pin)인지 확인" >&2
        exit 1
    fi
done

mkdir -p "$DST/src/microros"
rsync -a --delete --exclude microros_netcfg.h "$HERE/src/microros/" "$DST/src/microros/"
cat > "$DST/src/microros/microros_netcfg.h" <<EOT
/* 자동 생성 — rtworks/partition/apply.sh 가 env.local 로부터 만든다. 직접 수정하지 말 것. */
#ifndef MICROROS_NETCFG_H
#define MICROROS_NETCFG_H
#define MICROROS_CLIENT_IP      "${STM32_IP:-192.0.2.50}"
#define MICROROS_CLIENT_NETMASK "${STM32_NETMASK:-255.255.255.0}"
#define MICROROS_CLIENT_GW      "${STM32_GW:-192.0.2.1}"
#define MICROROS_AGENT_IP       "${SRDK2_HOST:-192.0.2.100}"
#define MICROROS_AGENT_PORT     ${AGENT_PORT:-8888}
#endif /* MICROROS_NETCFG_H */
EOT
echo "[apply] src/microros -> $DST/src/microros (client ${STM32_IP:-192.0.2.50}, agent ${SRDK2_HOST:-192.0.2.100}:${AGENT_PORT:-8888})"
