---
name: board-reboot
description: |
  FTL/RTT 측정 중 보드(STM32MP157D-EV1 또는 SRDK-II/V920)를 물리적으로 재부팅해야 할 때, 사용자(사람)
  에게 재부팅 요청 알림을 보내고 확인을 받은 뒤 부팅을 검증하는 스킬. 사용자가 "보드 재부팅", "보드
  리셋", "reboot 요청", "리부트해줘", "보드 다시 켜줘", "측정 전에 보드 초기화" 등을 말하거나, 측정/빌드
  절차상 보드 재시작이 필요할 때 이 스킬을 사용하라. 재부팅은 자동화하지 않고 사용자에게 요청한다(리셋
  버튼/전원). 재부팅 후 콘솔 검증은 board-term 스킬(`board.sh wait-reboot`)을 사용한다.
---

# board-reboot — 사용자에게 보드 재부팅 요청

이 보드들은 원격 전원 제어가 없어 **재부팅은 사람이 직접** 한다(리셋 버튼/전원). 이 스킬은
그 수동 단계를 표준화한다: **요청 알림 → 사용자 확인 → (콘솔로) 부팅 검증**.

> **업데이트(2026-07):** `stm32mp1`은 이제 **sonoff-power 스킬**로 원격 파워 사이클이 가능하다
> (`sonoff.sh cycle`). stm32mp1 재부팅은 sonoff-power를 우선 사용하고, 이 스킬(사람 요청)은
> srdk2 또는 sonoff가 응답하지 않을 때의 폴백으로 쓴다.

## 대상 보드

| board | 설명 | 재부팅 의미 |
|-------|------|-------------|
| `stm32mp1` | STM32MP157D-EV1 (RTWORKS2 ARM32, 측정 클라이언트) | 새 파티션 이미지 부팅, 측정 반복 전 초기화 |
| `srdk2` | SRDK-II (V920, ARM64 Linux, Agent 호스트) | Agent/네트워크 상태 초기화 |

## 워크플로우 (Claude가 따를 순서)

**1) 요청 알림 발송** — 어느 보드를, 왜 재부팅하는지 명시한다.

```bash
bash scripts/request_reboot.sh stm32mp1 "새 FTL 파티션 이미지 TFTP 부팅"
```

→ 데스크톱 알림(notify-send) + 터미널 배너 + 벨. (외부 푸시는 아래 "알림 채널" 참조)

**2) 사용자 확인 받기 — 반드시 `AskUserQuestion` 사용.**
질문: "‘stm32mp1’ 보드를 재부팅하셨나요?" / 선택지 예:
- "재부팅 완료 — 계속" 
- "콘솔로 부팅 검증까지 해줘"
- "취소/건너뛰기"

> 사용자가 확인하기 **전에는** 다음 단계로 진행하지 않는다. 알림을 보낸 직후 곧바로 검증 루프를
> 돌리지 말 것(사용자가 버튼을 누를 시간을 준다).

**3) (선택·권장) 콘솔로 부팅 검증** — board-term 세션이 있으면 재부팅을 실제로 확인한다.

```bash
# board-term 스킬의 board.sh 사용 (세션이 없으면 먼저 start)
BT=/home/swkim/robothands/.claude/skills/board-term/scripts/board.sh
bash "$BT" start stm32mp1
bash "$BT" wait-reboot stm32mp1 180 180     # 재부팅 마커 감지 → 부팅 완료까지 캡처
```

- `wait-reboot`는 부트로더 마커(`boards.conf`의 `reboot_marker`, 기본 `U-Boot`)가 **새로** 나타나면
  재부팅으로 판정하고, 이후 부팅 완료 패턴/타임아웃까지 로그를 모은다.
- SRDK-II(리눅스)는 완료 패턴 `login:`이 기본. STM32MP1(RTWORKS)은 배너를 모르면 타임아웃 기반이며,
  실제 신호는 측정 출력(`[FTL]`/`[RTT]`)이므로 `board.sh watch stm32mp1 <sec> "FTL|RTT"`로 이어가도 된다.

## ⚠️ 규칙 — 재부팅 검증 & 실패 시 자동 재시도 (stm32mp1)

stm32mp1(STM32MP157D-EV1)은 부팅 시 **이더넷 PHY 자동협상이 간헐적으로 실패**(`Waiting for PHY
auto negotiation to complete ... TIMEOUT`, `phy_startup() failed: -110`)해 TFTP 부팅이 안 되고
U-Boot 프롬프트(`STM32MP>`)에서 멈추는 일이 있다. **이건 간헐적 현상이라 대개 다시 재부팅하면 된다.**
따라서 재부팅 후에는 **반드시 결과를 판정하고, 실패면 자동으로 다시 재부팅을 요청한다.**

판정·재시도 절차:
1. (재부팅 전, 권장) `board.sh clear stm32mp1` — 이전 로그를 비워 새 부팅만 깨끗이 캡처.
2. 재부팅 요청(`request_reboot.sh`) → 사용자 확인(위 워크플로) → 부팅 대기(수 초~수십 초).
3. `board.sh boot-check stm32mp1` 로 판정:
   - **OK** (exit 0, `[FTL]`/`[RTT]` 감지) → 정상. 계속 진행.
   - **RETRY** (exit 10, PHY TIMEOUT 또는 `STM32MP>` 정지) → **1)로 돌아가 다시 재부팅을 요청**한다.
   - **UNKNOWN** (exit 20) → 아직 부팅 중일 수 있으니 잠시 후 `board.sh read`/`boot-check` 재시도.
4. 재시도는 **최대 3회**. 3회 모두 RETRY면 멈추고 네트워크를 점검하라고 안내한다:
   보드↔호스트 이더넷 케이블, 호스트 인터페이스(`enp3s0f0`, `192.0.2.1/24`) 업, TFTP 서버 동작.

> **요약 규칙:** stm32mp1 재부팅이 RTWORKS까지 못 가면(특히 PHY auto-negotiation TIMEOUT으로
> `STM32MP>`에 정지) **다음부터 자동으로 다시 재부팅한다(최대 3회).** 사용자에게 매번 일일이
> "또 재부팅할까요?" 묻지 말고, RETRY 판정이면 곧장 재부팅 요청 단계를 다시 실행한다.

## 알림 채널

- 기본: **`notify-send`(데스크톱)** + 터미널 배너 + 벨. (헤드리스 환경이면 데스크톱 알림은 조용히 생략)
- 외부 푸시(텔레그램/디스코드/슬랙 등)를 쓰려면 `REBOOT_NOTIFY_CMD` 환경변수에 명령을 넣는다.
  스크립트가 `REBOOT_BOARD`, `REBOOT_REASON`을 환경으로 넘긴다. 예:

```bash
export REBOOT_NOTIFY_CMD='curl -s -X POST "$TG_API/sendMessage" \
  -d chat_id="$TG_CHAT" --data-urlencode text="🔌 [$REBOOT_BOARD] 재부팅 요청: $REBOOT_REASON" >/dev/null'
```

## 주의

- **재부팅을 자동 실행하지 않는다.** 이 스킬은 "요청"과 "검증"만 한다. (원격 전원/`ssh reboot` 자동화가
  필요하면 별도 요청 시 추가 가능 — 단 SRDK-II는 `ssh`로 `sudo reboot`가 가능할 수 있다.)
- 어느 보드인지 항상 명시한다. `stm32mp1`과 `srdk2`를 혼동하면 엉뚱한 장비를 재부팅하게 된다.
- 검증·로그 수집은 **board-term 스킬**과 한 쌍으로 동작하도록 설계되었다.

## 파일

- `scripts/request_reboot.sh` — 재부팅 요청 알림(데스크톱/푸시/배너)
- (검증은 board-term의 `scripts/board.sh wait-reboot` 사용)
