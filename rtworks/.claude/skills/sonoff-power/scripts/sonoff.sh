#!/usr/bin/env bash
# sonoff.sh — Sonoff(Tasmota) 스마트플러그로 stm32mp1(STM32MP157D-EV1) 보드 전원 제어
#
# 사용법:
#   sonoff.sh on            전원 켜기
#   sonoff.sh off           전원 끄기
#   sonoff.sh state         현재 전원 상태만 (ON/OFF 한 줄)
#   sonoff.sh status        Tasmota 전체 Status JSON
#   sonoff.sh cycle [초]    전원 리부팅: off → 대기(기본 5초) → on
#
# 환경변수:
#   SONOFF_HOST   Sonoff IP (기본: rtworks/env.local 의 SONOFF_HOST)
set -euo pipefail

RTWORKS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local" || true

SONOFF_HOST="${SONOFF_HOST:-198.51.100.3}"
BASE="http://${SONOFF_HOST}/cm"

tasmota() {
    # $1: Tasmota 명령 (예: "Power on")
    local out
    if ! out=$(curl -s --max-time 5 --get "$BASE" --data-urlencode "cmnd=$1"); then
        echo "ERROR: Sonoff(${SONOFF_HOST}) 응답 없음" >&2
        return 1
    fi
    echo "$out"
}

power_state() {
    # {"POWER":"ON"} → ON
    tasmota "Power" | sed -n 's/.*"POWER":"\([A-Z]*\)".*/\1/p'
}

cmd="${1:-state}"
case "$cmd" in
    on)
        tasmota "Power on"
        ;;
    off)
        tasmota "Power off"
        ;;
    state)
        power_state
        ;;
    status)
        tasmota "Status"
        ;;
    cycle)
        delay="${2:-5}"
        echo "power off..."
        tasmota "Power off" >/dev/null
        sleep "$delay"
        echo "power on..."
        tasmota "Power on" >/dev/null
        echo "cycled (off ${delay}s → on), state: $(power_state)"
        ;;
    *)
        echo "usage: $0 {on|off|state|status|cycle [delay_sec]}" >&2
        exit 2
        ;;
esac
