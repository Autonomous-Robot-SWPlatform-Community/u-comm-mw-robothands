---
name: sonoff-power
description: |
  Sonoff(Tasmota, 198.51.100.3) 스마트플러그로 micro-ROS client 보드(STM32MP157D-EV1, stm32mp1)의
  전원을 원격 제어하는 스킬. 사용자가 "보드 전원 켜/꺼줘", "stm32mp1 전원", "sonoff", "파워 온/오프",
  "전원 상태 확인", "보드 전원 리부팅(파워 사이클)" 등을 말하거나, 측정/빌드 절차상 stm32mp1의
  전원 재투입이 필요할 때 이 스킬을 사용하라. srdk2(SRDK-II)는 이 플러그에 연결되어 있지 않으므로
  대상이 아니다. 전원 인가 후 부팅 검증은 board-term 스킬(`board.sh wait-reboot`/`boot-check`)을 쓴다.
---

# sonoff-power — stm32mp1 보드 원격 전원 제어

STM32MP157D-EV1(micro-ROS client) 보드는 Sonoff(Tasmota) 스마트플러그를 통해 전원이 공급된다.
HTTP API로 켜기/끄기/상태 조회/파워 사이클이 가능하다. **srdk2는 대상이 아님.**

- Sonoff IP: `198.51.100.3` (환경변수 `SONOFF_HOST`로 변경 가능)

## 사용법

```bash
SK=/home/swkim/robothands/.claude/skills/sonoff-power/scripts/sonoff.sh
bash "$SK" on            # 전원 켜기
bash "$SK" off           # 전원 끄기
bash "$SK" state         # 현재 상태 한 줄 (ON / OFF)
bash "$SK" status        # Tasmota 전체 Status JSON
bash "$SK" cycle 5       # 파워 사이클: off → 5초 대기 → on (재부팅 용)
```

원시 API (스크립트가 내부에서 쓰는 것과 동일):

```bash
curl "http://198.51.100.3/cm?cmnd=Power%20on"    # → {"POWER":"ON"}
curl "http://198.51.100.3/cm?cmnd=Power%20off"   # → {"POWER":"OFF"}
curl "http://198.51.100.3/cm?cmnd=Status"        # → {"Status":{...,"Power":0|1,...}}
```

## 워크플로우 (Claude가 따를 순서)

1. **켜기/재부팅 전 상태 확인**: `sonoff.sh state` — 이미 ON인데 재부팅이 목적이면 `cycle`을 쓴다.
2. **전원 조작**: `on` / `off` / `cycle <초>`. cycle 기본 대기는 5초(잔류 전하 방전용).
3. **부팅 검증 (권장)**: 전원 인가만으로 끝내지 말고 board-term 스킬로 부팅을 확인한다.

```bash
BT=/home/swkim/robothands/.claude/skills/board-term/scripts/board.sh
bash "$BT" start stm32mp1
bash "$BT" clear stm32mp1          # (cycle 전에) 이전 로그 비우기
bash "$SK" cycle 5
bash "$BT" boot-check stm32mp1     # OK / RETRY(PHY TIMEOUT) / UNKNOWN 판정
```

## 주의

- **stm32mp1 전용.** srdk2(SRDK-II) 재부팅이 필요하면 board-reboot 스킬(사용자 요청) 또는 ssh를 쓴다.
- `off`는 진행 중인 측정/플래시 작업을 즉시 끊는다. 보드에서 쓰기 작업(플래시 등)이 진행 중일 수
  있는 상황이면 끄기 전에 사용자에게 확인한다.
- stm32mp1은 부팅 시 이더넷 PHY auto-negotiation이 간헐적으로 실패한다(board-reboot 스킬의 규칙 참조).
  `boot-check`가 RETRY면 `cycle`로 자동 재시도(최대 3회)한다 — 이제 전원 제어가 자동화되었으므로
  사용자에게 재부팅을 요청할 필요 없이 이 스킬로 직접 파워 사이클하면 된다.
- Sonoff가 응답하지 않으면(타임아웃) 네트워크(198.51.100.x 대역 도달 가능 여부)를 먼저 점검한다.

## 파일

- `scripts/sonoff.sh` — on/off/state/status/cycle 명령 래퍼
