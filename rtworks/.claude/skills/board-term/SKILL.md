---
name: board-term
description: |
  SRDK-II(=V920, ExynosAuto ARM64 Linux, micro-ROS Agent 호스트)와 STM32MP157D-EV1(RTWORKS2 ARM32,
  FTL/RTT 측정 클라이언트) 보드의 시리얼 콘솔을 tmux+minicom으로 제어하는 스킬. 두 보드의 UART
  출력 캡처와 명령 입력을 비대화형으로 수행한다. 사용자가 "보드 터미널", "시리얼 콘솔", "UART 출력",
  "보드에 명령 전송", "콘솔 열기", "부팅 로그", "minicom", "stm32mp1 콘솔", "srdk2 콘솔", "보드 로그
  확인" 등을 언급하면 이 스킬을 사용하라. FTL/RTT 측정 시 보드 로그 수집·명령 입력의 표준 경로다.
  보드 재부팅 "요청"이 필요하면 board-reboot 스킬과 함께 쓴다.
---

# board-term — SRDK-II / STM32MP157D-EV1 시리얼 콘솔 (tmux + minicom)

두 보드의 UART 콘솔을 각각 독립 tmux 세션에서 minicom으로 띄우고, Claude가 `capture-pane`으로
출력을 읽고 `send-keys`로 명령을 넣는다. 모든 조작은 `scripts/board.sh` 한 곳으로 한다.

## 보드 매핑 (`boards.conf`)

| 이름(board) | 보드 | 어댑터 / 장치(by-id) | baud |
|-------------|------|----------------------|------|
| `srdk2` | SRDK-II (V920, ARM64 Linux) | Silicon Labs **CP2108** if00 | 115200 8N1 |
| `stm32mp1` | STM32MP157D-EV1 (RTWORKS2 ARM32) | **FTDI FT232R** | 115200 8N1 |

- 장치는 `/dev/serial/by-id/...` **안정 경로**로 적혀 있어 `ttyUSB` 번호가 바뀌어도 그대로 동작한다.
- 매핑/보드레이트를 바꾸려면 `boards.conf`를 편집한다. 현재 연결 상태는 `board.sh list`로 확인.

## 사전 확인

```bash
command -v tmux minicom python3        # 모두 설치돼 있어야 함
groups | tr ' ' '\n' | grep -qx dialout && echo "dialout OK" || echo "dialout 그룹 필요"
bash scripts/board.sh list             # 보드 정의 + 장치/세션 상태
```

## 핵심 사용법 — `scripts/board.sh`

> 아래 예시는 스킬 디렉터리 기준. 절대경로로 부르면 어디서든 동작한다:
> `bash /home/swkim/robothands/.claude/skills/board-term/scripts/board.sh <cmd> ...`

| 명령 | 설명 |
|------|------|
| `board.sh list` | 보드 목록 + 장치 연결/세션 상태 |
| `board.sh start <board>` | tmux 세션 생성 + minicom 연결 (이미 있으면 재사용) |
| `board.sh read <board> [lines] [--clean]` | 화면/스크롤백 캡처(기본 200줄, `--clean`=ANSI·minicom UI 제거) |
| `board.sh send <board> "<cmd>"` | 한 줄 입력 전송(끝에 Enter 자동) |
| `board.sh key <board> <tmuxkey...>` | 특수키 전송: `C-c`, `C-a`, `Enter`, `Up`, `Escape` 등 |
| `board.sh watch <board> <sec> [pattern]` | pattern/timeout까지 연속 캡처 → `/tmp/board-<board>-*.log` |
| `board.sh wait-reboot <board> [rb_to] [boot_to] [done]` | 재부팅 감지 → 부팅완료까지 캡처 |
| `board.sh boot-check <board>` | 최근 콘솔로 부팅 결과 판정 — OK(`[FTL]`/`[RTT]`) / RETRY(PHY TIMEOUT·U-Boot 정지) / UNKNOWN (exit 0/10/20) |
| `board.sh clear <board>` | tmux 스크롤백 비우기(재부팅 전 권장 — 새 부팅 로그만 깨끗이 캡처) |
| `board.sh stop <board>` | minicom 종료(`C-a x`) + 세션 kill |
| `board.sh attach <board>` | 사람이 직접 볼 `tmux attach` 명령 안내 |

### 전형적 흐름 (예: STM32MP1 측정 로그 보기)

```bash
bash scripts/board.sh start stm32mp1            # 콘솔 연결
bash scripts/board.sh read  stm32mp1 80 --clean # 최근 80줄 (정리해서)
bash scripts/board.sh send  stm32mp1 ""         # 빈 Enter(프롬프트 깨우기)
bash scripts/board.sh watch stm32mp1 120 "FTL"  # [FTL] 결과 나올 때까지 캡처
```

### SRDK-II(V920) 리눅스 콘솔 예

```bash
bash scripts/board.sh start srdk2
bash scripts/board.sh send  srdk2 "docker ps | grep microros-agent"
sleep 1
bash scripts/board.sh read  srdk2 40 --clean
```

## Claude 작업 규칙

- **입력 전 항상 한 번 `read`로 현재 상태(프롬프트/로그인 여부)를 확인**하고 명령을 넣어라.
  엉뚱한 컨텍스트(부트로더 프롬프트, 로그인 대기)에 명령을 흘리지 않도록 한다.
- `send`는 일반 명령(자동 Enter), `key`는 제어키. 예: 인터럽트 `board.sh key <b> C-c`,
  minicom 메뉴 `board.sh key <b> C-a`.
- 캡처 출력이 길면 `--clean` 또는 `watch` 후 `parse_uart_log.py --filter "..."`로 줄여서 본다.
- **보드를 잘못 지정하면 다른 보드에 명령이 간다.** `stm32mp1`(측정 클라이언트)과 `srdk2`(Agent
  호스트)를 혼동하지 말 것. 확신이 없으면 `read`로 어느 보드인지 먼저 식별.
- 측정 결과 보존은 FTL.md §6 규칙을 따른다(`watch`가 만든 `/tmp` 로그를 적절한 results 경로로 복사).

## 문제 해결

| 증상 | 원인 / 해결 |
|------|-------------|
| `장치 없음: /dev/serial/by-id/...` | 케이블/전원 분리, 또는 by-id 변경 → `ls -l /dev/serial/by-id/` 후 `boards.conf` 수정 |
| `포트 점유 중` | 다른 minicom/스크린이 점유 → `fuser -v <real-dev>`로 PID 확인 후 종료, 또는 `board.sh stop` |
| 출력이 깨짐(이상 문자) | baud 불일치 → `boards.conf`의 baud 수정(115200/921600 등) |
| 빈 캡처 | minicom 연결 직후 → 1~2초 후 다시 `read`, 또는 `send <b> ""`로 Enter |
| `Permission denied` | `dialout` 그룹 누락 → `sudo usermod -aG dialout $USER` 후 재로그인 |
| `wait-reboot` 재부팅 미감지 | `reboot_marker`(기본 `U-Boot`)가 그 보드 부트로더와 다름 → `boards.conf`에서 조정 |

## 스크립트 파일

- `scripts/board.sh` — 멀티 보드 콘솔 멀티플렉서(이 스킬의 진입점)
- `scripts/parse_uart_log.py` — 캡처 로그 ANSI/minicom UI 제거·필터·하이라이트
- `boards.conf` — 보드 → 장치(by-id)/baud/리부트마커/부팅완료패턴 매핑

## 보안 주의

- `/dev/tty*`는 `dialout` 그룹만 접근 가능. `send`/`key`로 보낸 입력은 보드에 직접 전달된다.
- 측정용 보드 외 다른 장비가 같은 USB-UART 브리지에 물려 있을 수 있으니 보드 이름을 꼭 확인.
