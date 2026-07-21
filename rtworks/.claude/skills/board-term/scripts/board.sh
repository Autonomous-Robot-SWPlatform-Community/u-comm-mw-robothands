#!/usr/bin/env bash
# board.sh — SRDK-II / STM32MP157D-EV1 시리얼 콘솔을 tmux+minicom 으로 제어
# (board-term 스킬의 핵심 멀티플렉서. 보드 정의는 ../boards.conf)
#
# 사용법: board.sh <command> [args]
#   list                                설정된 보드 + 장치/세션 상태
#   start  <board>                      tmux 세션 생성 + minicom 연결 (멱등)
#   send   <board> <text...>            한 줄 입력 전송 (끝에 Enter 자동)
#   key    <board> <tmuxkey...>         특수키 전송 (C-c, C-a, Enter, Up, Escape ...)
#   read   <board> [lines] [--clean]    화면/스크롤백 캡처 (기본 200줄, --clean=ANSI/UI 제거)
#   watch  <board> <sec> [pattern]      pattern/timeout 까지 연속 캡처 → /tmp 파일
#   wait-reboot <board> [rb_to] [boot_to] [done_pat]   재부팅 감지 → 부팅완료 캡처
#   boot-check <board>                  최근 콘솔로 부팅 결과 판정 (OK / RETRY / UNKNOWN)
#   clear  <board>                      tmux 스크롤백 비우기 (재부팅 전 권장)
#   stop   <board>                      minicom 종료(C-a x) + 세션 kill
#   attach <board>                      (사람이) 직접 보는 tmux attach 명령 안내
set -u

SKILL_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONF="${BOARDS_CONF:-$SKILL_DIR/boards.conf}"
PARSER="$SKILL_DIR/scripts/parse_uart_log.py"
HIST=100000
MINICOM="$(command -v minicom 2>/dev/null || echo /usr/bin/minicom)"

die(){ echo "[오류] $*" >&2; exit 1; }
[ -f "$CONF" ] || die "boards.conf 없음: $CONF"

# 보드 정의 한 줄 조회 (주석/공백 제외, 이름 양끝 공백 무시)
board_line(){
  grep -vE '^[[:space:]]*(#|$)' "$CONF" \
    | awk -F'|' -v b="$1" '{n=$1; gsub(/^[ \t]+|[ \t]+$/,"",n); if(n==b){print; exit}}'
}
# 필드 추출: field <board> <idx 1..5>
field(){ board_line "$1" | awk -F'|' -v i="$2" '{v=$i; gsub(/^[ \t]+|[ \t]+$/,"",v); print v}'; }
sess_of(){ echo "brd-$1"; }
need_sess(){ tmux has-session -t "$(sess_of "$1")" 2>/dev/null || die "세션 없음 — 먼저: board.sh start $1"; }

cmd_list(){
  echo "설정 파일: $CONF"
  echo ""
  grep -vE '^[[:space:]]*(#|$)' "$CONF" | while IFS='|' read -r name dev baud rb done; do
    name="$(echo "$name" | xargs)"; dev="$(echo "$dev" | xargs)"; baud="$(echo "$baud" | xargs)"
    local present sess s
    if [ -e "$dev" ]; then present="연결됨 → $(readlink -f "$dev" 2>/dev/null)"; else present="장치 없음"; fi
    s="$(sess_of "$name")"
    if tmux has-session -t "$s" 2>/dev/null; then sess="세션 up ($s)"; else sess="세션 down"; fi
    echo "● $name   [${baud} 8N1]"
    echo "    device : $dev"
    echo "    status : $present | $sess"
  done
  echo ""
  echo "연결된 시리얼 장치(by-id):"
  ls -l /dev/serial/by-id/ 2>/dev/null | sed 's/^/  /' || echo "  (없음)"
}

cmd_start(){
  local b="$1" dev baud sess real
  dev="$(field "$b" 2)"
  [ -n "$dev" ] || die "보드 '$b' 미정의. 목록: board.sh list"
  baud="$(field "$b" 3)"; [ -n "$baud" ] || baud=115200
  sess="$(sess_of "$b")"
  [ -e "$dev" ] || die "장치 없음: $dev  (board.sh list 로 확인, 케이블/전원 점검)"
  real="$(readlink -f "$dev" 2>/dev/null || echo "$dev")"
  if tmux has-session -t "$sess" 2>/dev/null; then
    echo "[정보] '$b' 세션($sess) 이미 실행 중 — 재사용."; return 0
  fi
  if command -v fuser >/dev/null 2>&1 && fuser "$real" >/dev/null 2>&1; then
    die "포트 점유 중: $real (다른 프로세스). 확인: fuser -v $real"
  fi
  tmux start-server 2>/dev/null || true
  tmux set-option -g history-limit "$HIST" 2>/dev/null || true
  # minicom 을 인터랙티브 셸 없이 tmux 세션 명령으로 "직접" 실행한다.
  # (셸을 거치면 ~/.bashrc 의 `sudo sysctl/ip ...` 가 비밀번호를 물어 콘솔이 막힘)
  tmux new-session -d -s "$sess" -x 240 -y 60 "$MINICOM --noinit --wrap -D $dev -b $baud"
  sleep 1.5
  if ! tmux has-session -t "$sess" 2>/dev/null; then
    echo "[경고] minicom 즉시 종료됨 — 포트/권한 확인: $dev"; return 1
  fi
  if tmux capture-pane -t "$sess" -p | grep -qiE 'cannot open|No such|resource busy|Permission denied|Device.*busy'; then
    echo "[경고] minicom 연결 실패 가능 — 현재 화면:"; tmux capture-pane -t "$sess" -p | tail -6
    tmux kill-session -t "$sess" 2>/dev/null || true
    return 1
  fi
  echo "[완료] '$b' 콘솔 연결: $dev @ ${baud} 8N1 (세션 $sess)"
  echo "  보기:  board.sh read $b   |  입력:  board.sh send $b \"<command>\""
}

cmd_send(){ local b="$1"; shift; need_sess "$b"
  tmux send-keys -t "$(sess_of "$b")" -l -- "$*"
  tmux send-keys -t "$(sess_of "$b")" Enter
  echo "[전송] $b ← '$*'"
}

cmd_key(){ local b="$1"; shift; need_sess "$b"
  tmux send-keys -t "$(sess_of "$b")" "$@"
  echo "[키] $b ← $*"
}

cmd_read(){
  local b="$1"; shift || true
  local lines=200 clean=0 a
  for a in "$@"; do
    case "$a" in
      --clean) clean=1 ;;
      ''|*[!0-9]*) : ;;
      *) lines="$a" ;;
    esac
  done
  need_sess "$b"
  if [ "$clean" = 1 ] && [ -f "$PARSER" ]; then
    tmux capture-pane -t "$(sess_of "$b")" -p -S "-$lines" \
      | python3 "$PARSER" /dev/stdin --clean 2>/dev/null \
      || tmux capture-pane -t "$(sess_of "$b")" -p -S "-$lines"
  else
    tmux capture-pane -t "$(sess_of "$b")" -p -S "-$lines"
  fi
}

cmd_watch(){
  local b="$1" timeout="${2:-15}" pat="${3:-}"
  need_sess "$b"
  local out="/tmp/board-${b}-$(date +%Y%m%d_%H%M%S).log"
  echo "[watch] $b ${timeout}s 패턴='${pat:-없음}' → $out"
  local start cur now
  start=$(date +%s)
  while :; do
    cur="$(tmux capture-pane -t "$(sess_of "$b")" -p -S "-$HIST")"
    printf '%s\n' "$cur" > "$out"
    if [ -n "$pat" ] && printf '%s' "$cur" | grep -qE "$pat"; then echo "[watch] 패턴 감지: '$pat'"; break; fi
    now=$(date +%s); [ $((now-start)) -ge "$timeout" ] && { echo "[watch] ${timeout}s 타임아웃"; break; }
    sleep 0.5
  done
  echo "[저장] $out"; echo "--- 마지막 40줄 ---"; tail -40 "$out"
}

cmd_wait_reboot(){
  local b="$1" rbto="${2:-180}" bootto="${3:-180}"
  need_sess "$b"
  local sess marker done out base start cur cnt now
  sess="$(sess_of "$b")"
  marker="$(field "$b" 4)"; [ -n "$marker" ] || marker="U-Boot"
  done="${4:-$(field "$b" 5)}"
  out="/tmp/board-${b}-reboot-$(date +%Y%m%d_%H%M%S).log"
  echo "[Phase1] '$b' 재부팅 대기 (marker='$marker', ${rbto}s)"
  base=$(tmux capture-pane -t "$sess" -p -S "-$HIST" | grep -c "$marker")
  start=$(date +%s)
  while :; do
    cnt=$(tmux capture-pane -t "$sess" -p -S "-$HIST" | grep -c "$marker")
    [ "$cnt" -gt "$base" ] && { echo "[Phase1] 재부팅 감지 ($(( $(date +%s)-start ))s)"; break; }
    now=$(date +%s); [ $((now-start)) -ge "$rbto" ] && { echo "[오류] ${rbto}s 내 재부팅 미감지 (marker 조정 필요?)" >&2; return 2; }
    sleep 0.5
  done
  echo "[Phase2] 부팅 완료 대기 (done='${done:-(미지정→타임아웃)}', ${bootto}s) → $out"
  start=$(date +%s)
  while :; do
    cur="$(tmux capture-pane -t "$sess" -p -S "-$HIST")"; printf '%s\n' "$cur" > "$out"
    if [ -n "$done" ] && printf '%s' "$cur" | grep -qE "$done"; then echo "[Phase2] 부팅 완료: '$done' ($(( $(date +%s)-start ))s)"; break; fi
    now=$(date +%s); [ $((now-start)) -ge "$bootto" ] && { echo "[Phase2] ${bootto}s 타임아웃"; break; }
    sleep 0.5
  done
  echo "[저장] $out"; echo "--- 마지막 50줄 ---"; tail -50 "$out"
}

cmd_stop(){
  local b="$1" sess dev real; sess="$(sess_of "$b")"
  tmux has-session -t "$sess" 2>/dev/null || { echo "[정보] 세션 없음: $sess"; return 0; }
  tmux send-keys -t "$sess" C-a;   sleep 0.3   # minicom 정상 종료: C-a x → Enter
  tmux send-keys -t "$sess" x;     sleep 0.3
  tmux send-keys -t "$sess" Enter; sleep 0.5
  tmux kill-session -t "$sess" 2>/dev/null || true
  # 포트가 아직 잡혀 있으면(lingering minicom) 정리
  dev="$(field "$b" 2)"; real="$(readlink -f "$dev" 2>/dev/null || echo "$dev")"
  if [ -n "$real" ] && command -v fuser >/dev/null 2>&1 && fuser "$real" >/dev/null 2>&1; then
    fuser -k -TERM "$real" >/dev/null 2>&1 || true; sleep 0.3
  fi
  echo "[종료] '$b' minicom 종료 + 세션 정리 ($sess)"
}

cmd_clear(){ local b="$1"; need_sess "$b"; tmux clear-history -t "$(sess_of "$b")"; echo "[clear] '$b' tmux 스크롤백 비움"; }

# 최근 콘솔 내용으로 부팅 결과를 판정한다.
#   exit 0  = OK    (RTWORKS 측정 출력 [FTL]/[RTT] 감지)
#   exit 10 = RETRY (PHY 자동협상 TIMEOUT / U-Boot STM32MP> 정지 → 재부팅 필요)
#   exit 20 = UNKNOWN (아직 부팅 중일 수 있음)
cmd_boot_check(){
  local b="$1"; need_sess "$b"
  local t
  t="$(tmux capture-pane -t "$(sess_of "$b")" -p -S -80 | grep -v '^[[:space:]]*$' | tail -25)"
  if printf '%s' "$t" | grep -qiE '\[(FTL|RTT)\]|FINAL (FTL|RTT) RESULT'; then
    echo "OK: RTWORKS 측정 동작/완료 감지 ([FTL]/[RTT])"; return 0
  fi
  if printf '%s' "$t" | grep -qiE 'phy_startup\(\) failed|PHY auto negotiation.*TIMEOUT'; then
    echo "RETRY: 이더넷 PHY 자동협상 TIMEOUT — TFTP 부팅 실패(간헐적). 다시 재부팅 권장."; return 10
  fi
  if printf '%s' "$t" | grep -qE 'STM32MP>'; then
    echo "RETRY: U-Boot 프롬프트(STM32MP>) 정지 — RTWORKS 미부팅. 다시 재부팅 권장."; return 10
  fi
  echo "UNKNOWN: 명확한 신호 없음(아직 부팅 중일 수 있음). 잠시 후 board.sh read/boot-check 재시도."; return 20
}

cmd_attach(){ local b="$1"; echo "사람이 직접 보려면:  tmux attach -t $(sess_of "$b")   (빠져나오기: Ctrl-b 누른 뒤 d)"; }

cmd="${1:-list}"; shift || true
case "$cmd" in
  list)        cmd_list "$@" ;;
  start)       [ $# -ge 1 ] || die "board.sh start <board>";               cmd_start "$@" ;;
  send)        [ $# -ge 2 ] || die "board.sh send <board> <text...>";       cmd_send "$@" ;;
  key)         [ $# -ge 2 ] || die "board.sh key <board> <tmuxkey...>";     cmd_key "$@" ;;
  read)        [ $# -ge 1 ] || die "board.sh read <board> [lines] [--clean]"; cmd_read "$@" ;;
  watch)       [ $# -ge 1 ] || die "board.sh watch <board> <sec> [pattern]"; cmd_watch "$@" ;;
  wait-reboot) [ $# -ge 1 ] || die "board.sh wait-reboot <board> [rb_to] [boot_to] [done]"; cmd_wait_reboot "$@" ;;
  boot-check)  [ $# -ge 1 ] || die "board.sh boot-check <board>";           cmd_boot_check "$@" ;;
  clear)       [ $# -ge 1 ] || die "board.sh clear <board>";                cmd_clear "$@" ;;
  stop)        [ $# -ge 1 ] || die "board.sh stop <board>";                 cmd_stop "$@" ;;
  attach)      [ $# -ge 1 ] || die "board.sh attach <board>";               cmd_attach "$@" ;;
  -h|--help|help) sed -n '2,30p' "${BASH_SOURCE[0]}" ;;
  *) die "알 수 없는 명령: '$cmd' (board.sh help)" ;;
esac
