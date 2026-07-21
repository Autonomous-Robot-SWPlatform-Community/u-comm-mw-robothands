#!/usr/bin/env bash
# request_reboot.sh — 사용자(사람)에게 보드 물리 재부팅을 "요청"한다.
#   - 데스크톱 알림(notify-send) + 터미널 배너 + 벨(\a)
#   - REBOOT_NOTIFY_CMD 환경변수가 있으면 사용자 정의 푸시(텔레그램/디스코드 등)도 호출
#
# 사용법: request_reboot.sh <board> ["사유"]
#
# 주의: 이 스크립트는 재부팅을 자동 수행하지 않는다. "요청"만 한다.
#   - 사용자 확인은 Claude가 AskUserQuestion으로 받는다.
#   - 재부팅 검증은 board-term의 `board.sh wait-reboot <board>`로 한다.
set -u

BOARD="${1:?사용법: request_reboot.sh <board> [\"사유\"]}"
REASON="${2:-FTL/RTT 측정을 위해 보드를 초기 상태로 되돌립니다.}"
TS="$(date '+%Y-%m-%d %H:%M:%S')"

# 1) 데스크톱 알림 (헤드리스면 조용히 실패)
if command -v notify-send >/dev/null 2>&1; then
  notify-send -u critical "🔌 보드 재부팅 요청: ${BOARD}" "${REASON}" >/dev/null 2>&1 || true
fi

# 2) 사용자 정의 푸시 채널 (있으면)
if [ -n "${REBOOT_NOTIFY_CMD:-}" ]; then
  REBOOT_BOARD="$BOARD" REBOOT_REASON="$REASON" bash -c "$REBOOT_NOTIFY_CMD" >/dev/null 2>&1 || true
fi

# 3) 터미널 배너 + 벨
printf '\a' 2>/dev/null || true
cat <<BANNER

================================================================
  🔌  보드 재부팅 요청  ($TS)
----------------------------------------------------------------
  보드 : $BOARD
  사유 : $REASON
  방법 : 보드의 리셋 버튼 또는 전원으로 재부팅하세요.
         (재부팅 후 부팅 로그 확인:
            board.sh wait-reboot $BOARD )
================================================================

BANNER
