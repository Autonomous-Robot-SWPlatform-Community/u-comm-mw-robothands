#!/usr/bin/env bash
# deploy.sh — pure micro-ROS Agent 빌드/배포/실행 (SRDK-II)
#
# 사용법:
#   deploy.sh build     호스트에서 arm64 이미지 빌드 (microros-agent:pure)
#   deploy.sh push      docker save | ssh docker load 로 보드에 전송
#   deploy.sh run       보드에서 agent 컨테이너 기동 (--net host, udp4:8888)
#   deploy.sh status    보드 컨테이너/포트 상태
#   deploy.sh logs      agent 로그 (최근 50줄)
#   deploy.sh all       build → push → run → status
set -euo pipefail

RTWORKS_DIR="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
BOARD="${BOARD:-root@${SRDK2_HOST:-192.0.2.100}}"
IMAGE="${IMAGE:-microros-agent:async}"
PORT="${PORT:-${AGENT_PORT:-8888}}"
NAME="${NAME:-microros-agent-pure}"
HERE="$(cd "$(dirname "$0")" && pwd)"

build()  { docker build -t "$IMAGE" "$HERE"; }

push()   { docker save "$IMAGE" | ssh "$BOARD" docker load; }

run() {
    ssh "$BOARD" "docker rm -f $NAME >/dev/null 2>&1 || true
docker run -d --name $NAME --restart unless-stopped --net host \
  $IMAGE udp4 --port $PORT -v4"
}

status() {
    ssh "$BOARD" "docker ps --filter name=$NAME --format '{{.Names}} {{.Image}} {{.Status}}'
ss -ulpn | grep -w $PORT || netstat -ulpn 2>/dev/null | grep -w $PORT || echo 'UDP $PORT not listening'"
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
