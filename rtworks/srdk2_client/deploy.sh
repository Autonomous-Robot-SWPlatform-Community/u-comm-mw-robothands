#!/usr/bin/env bash
# deploy.sh — SRDK-II pure micro-ROS client 빌드/배포/실행
#
#   deploy.sh build            호스트에서 arm64 이미지 빌드 (microros-client:pure)
#   deploy.sh push             docker save | ssh docker load
#   deploy.sh run-sub          보드에서 subscriber 컨테이너 기동 (localhost:8888)
#   deploy.sh run-pub          보드에서 테스트 publisher 기동
#   deploy.sh host-pub         호스트 PC에서 테스트 publisher 실행 (agent 원격 접속)
#   deploy.sh logs [name]      컨테이너 로그 (기본 microros-sub)
#   deploy.sh status           보드 클라이언트 컨테이너 상태
set -euo pipefail

BOARD="${BOARD:-root@192.0.2.100}"
IMAGE="${IMAGE:-microros-client:pure}"
AGENT_IP="${AGENT_IP:-192.0.2.100}"
PORT="${PORT:-8888}"
HERE="$(cd "$(dirname "$0")" && pwd)"

case "${1:-}" in
    build)
        rsync -a --delete "$HERE/../microros_client/msgs/" "$HERE/msgs/"
        docker build -t "$IMAGE" "$HERE" ;;
    push)
        docker save "$IMAGE" | ssh "$BOARD" docker load ;;
    run-sub)
        ssh "$BOARD" "docker rm -f microros-sub >/dev/null 2>&1 || true
docker run -d --name microros-sub --restart unless-stopped --net host \
  $IMAGE subscriber 127.0.0.1 $PORT"
        echo "subscriber started (topic /rtworks_ping)" ;;
    run-ftl)
        ssh "$BOARD" "docker rm -f microros-ftl >/dev/null 2>&1 || true
docker run -d --name microros-ftl --net host $IMAGE ftl 127.0.0.1 $PORT"
        echo "FTL harness started (pub /ftl_a @100Hz, measure sub /ftl_b x30)" ;;
    run-pub)
        ssh "$BOARD" "docker rm -f microros-pub >/dev/null 2>&1 || true
docker run -d --name microros-pub --net host $IMAGE publisher 127.0.0.1 $PORT"
        echo "test publisher started" ;;
    host-pub)
        docker run --rm --net host "$IMAGE" publisher "$AGENT_IP" "$PORT" ;;
    logs)
        ssh "$BOARD" "docker logs --tail 30 ${2:-microros-sub}" ;;
    status)
        ssh "$BOARD" "docker ps --filter name=microros- --format '{{.Names}} {{.Image}} {{.Status}}'" ;;
    *)
        echo "usage: $0 {build|push|run-sub|run-pub|run-ftl|host-pub|logs [name]|status}" >&2; exit 2 ;;
esac
