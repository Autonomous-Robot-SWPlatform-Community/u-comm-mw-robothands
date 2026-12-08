#!/usr/bin/env bash
# check_comm.sh — SRDK-II micro-ROS Agent 통신 상시 게이트
#
# 모든 작업 Phase의 검증 첫 항목으로 실행한다. 확인 내용:
#   1) agent 컨테이너 Up + UDP 포트 리슨
#   2) agent 로그에 최근 에러 없음
#   3) (--smoke) 호스트에서 XRCE 세션 수립 스모크 → "session established" 확인
#
# 종료 코드: 0=OK, 1=agent 다운/포트 미리슨, 2=세션 스모크 실패
set -uo pipefail

RTWORKS_DIR="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
SRDK2_HOST="${SRDK2_HOST:-192.0.2.100}"
BOARD="${BOARD:-root@$SRDK2_HOST}"
PORT="${PORT:-${AGENT_PORT:-8888}}"
NAME="${NAME:-microros-agent-pure}"
SMOKE_IMAGE="${SMOKE_IMAGE:-microros-demo:source}"

echo "== [1/3] agent container/port =="
st=$(ssh -o ConnectTimeout=5 -o BatchMode=yes "$BOARD" \
    "docker ps --filter name=$NAME --format '{{.Status}}'; \
     (ss -ulpn 2>/dev/null || netstat -ulpn 2>/dev/null) | grep -w $PORT >/dev/null && echo LISTEN || echo NOLISTEN")
echo "$st"
grep -q "^Up" <<<"$st" && grep -q LISTEN <<<"$st" || { echo "FAIL: agent down or UDP $PORT not listening"; exit 1; }

echo "== [2/3] recent agent log errors =="
ssh -o BatchMode=yes "$BOARD" "docker logs --tail 20 $NAME 2>&1" | grep -aiE 'error|fail' && echo "(위 로그 확인 필요)" || echo "no recent errors"

if [ "${1:-}" = "--smoke" ]; then
    echo "== [3/3] XRCE session smoke =="
    before=$(ssh -o BatchMode=yes "$BOARD" "docker logs $NAME 2>&1 | grep -ac 'session established'")
    timeout 10 docker run --rm --network host -e RMW_IMPLEMENTATION=rmw_microxrcedds "$SMOKE_IMAGE" \
        bash -c "source /uros_ws/install/local_setup.sh && /uros_ws/install/microros_demo/lib/microros_demo/publisher $SRDK2_HOST $PORT" \
        >/dev/null 2>&1
    after=$(ssh -o BatchMode=yes "$BOARD" "docker logs $NAME 2>&1 | grep -ac 'session established'")
    if [ "${after:-0}" -gt "${before:-0}" ]; then
        echo "OK: new session established ($before -> $after)"
    else
        echo "FAIL: no new session (before=$before after=$after)"; exit 2
    fi
else
    echo "== [3/3] session smoke skipped (use --smoke) =="
fi
echo "COMM GATE: OK"
