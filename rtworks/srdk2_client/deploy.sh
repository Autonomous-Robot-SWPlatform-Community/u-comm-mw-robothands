#!/usr/bin/env bash
# deploy.sh — 평범한 ROS 2 client(rclpy relay) 빌드/배포/실행 (SRDK-II)
#
# agent/deploy.sh와 동일한 형태. micro-ROS/XRCE-DDS가 아니라 표준 ROS 2 노드다.
#
# 사용법:
#   deploy.sh build     호스트에서 arm64 이미지 빌드 (rtworks-client:pure)
#   deploy.sh push      docker save | ssh docker load 로 보드에 전송
#   deploy.sh run       보드에서 relay 컨테이너 기동 (--net host)
#   deploy.sh status    보드 컨테이너 상태
#   deploy.sh logs      relay 로그 (최근 50줄)
#   deploy.sh all       build → push → run → status
set -euo pipefail

RTWORKS_DIR="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
BOARD="${BOARD:-root@${SRDK2_HOST:-192.0.2.100}}"
IMAGE="${IMAGE:-rtworks-client:pure}"
NAME="${NAME:-rtworks-relay}"
HERE="$(cd "$(dirname "$0")" && pwd)"

build()  { docker build --platform linux/arm64 -t "$IMAGE" "$HERE"; }

push()   { docker save "$IMAGE" | ssh "$BOARD" docker load; }

run() {
    ssh "$BOARD" "docker rm -f $NAME >/dev/null 2>&1 || true
docker run -d --name $NAME --restart unless-stopped --net host \
  $IMAGE"
}

status() {
    ssh "$BOARD" "docker ps -a --filter name=$NAME --format '{{.Names}} {{.Image}} {{.Status}}'"
}

logs() { ssh "$BOARD" "docker logs --tail 50 $NAME"; }

case "${1:-all}" in
    build)  build ;;
    push)   push ;;
    run)    run ;;
    status) status ;;
    logs)   logs ;;
    all)    build; push; run; status ;;
    *) echo "usage: $0 {build|push|run|status|logs|all}" >&2; exit 2 ;;
esac
