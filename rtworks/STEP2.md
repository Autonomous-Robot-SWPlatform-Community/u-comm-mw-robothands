# STEP 2 — AUTOREAD_EFFORT QoS: agent 자동 push로 구독 반응성 개선

> 2026-07-22. 표준 XRCE 구독은 client가 `READ_DATA` 요청을 보내야 agent가 데이터를 전달한다
> (핸드셰이크 왕복 1회 + agent 쪽 read 기동 대기). **AUTOREAD_EFFORT**는 agent가 datareader
> 생성 즉시 스스로 push를 시작하게 하는 새로운 reliability kind로, 실시간성(반응성)을 높인다.

## 1. 사용법 — QoS 값 하나

```c
#include <rmw_microros/rmw_microros.h>   // RMW_UXRCE_QOS_RELIABILITY_AUTOREAD_EFFORT

rmw_qos_profile_t qos = rmw_qos_profile_default;
qos.reliability = RMW_UXRCE_QOS_RELIABILITY_AUTOREAD_EFFORT;  // ← 이 구독만 auto-push
rclc_subscription_init(&sub, &node, TS, "hand_state", &qos);
```

- **토픽(구독)마다 개별 지정** — 기존 QoS 프로파일 방식 그대로
- 와이어 DDS QoS는 BEST_EFFORT (재전송 지연 없음)
- 이 값 하나에서 ① datareader XML의 `<auto_read>` 태그 생성과 ② READ_DATA 생략이
  **모두 파생** — 구 구현(트리거 2곳 수동 동기화)의 결함 제거

## 2. 구현 구조 (패치 4개, 전부 파일로 가시화)

```
[client]  microros_client/patches/
  0001-...xml-creation-mode.patch      (STEP1) XML 모드 + QoS 명시
  0002-rmw-autoread-effort.patch       (STEP2) AUTOREAD_EFFORT kind 추가:
        rmw_microros/qos.h(공개 상수) · datareader XML에 <auto_read> 태그 ·
        READ_DATA 생략 · bin 모드 폴백(일반 BEST_EFFORT로 강등)

[agent]   agent/patches/               (agent도 이제 패치 시리즈 관리)
  0001-fastdds-autoread-qos.patch      Fast-DDS v2.12.2에 <auto_read> reader QoS
                                       정의+XML 파서 (구 프로젝트 패치 재사용)
  0002-agent-autoread.patch            datareader 생성 시 플래그 캡처(ref+xml 경로)
                                       → 생성 직후 agent가 무제한 read 자동 기동
```

- agent 이미지: `microros-agent:autoread` (기본값으로 승격, `deploy.sh`).
  일반 구독은 완전히 동일하게 동작하므로 상위호환.
- 데이터 전달 기계는 일반 READ_DATA와 100% 동일 — 바뀐 것은 "누가 read를 트리거하나"뿐.

## 3. 검증 결과

**A/B (같은 부팅에서 BEST_EFFORT 30회 → AUTOREAD 30회, 구독생성→첫콜백):**

| run | A: BEST_EFFORT p50/p90/max | B: AUTOREAD p50/p90/max |
|---|---|---|
| 1 | 2359 / 2391 / **7850** µs | 2067 / 2088 / **2091** µs |
| 2 | 1327 / 2369 / **2593** µs | 1714 / 2112 / **2210** µs |

- p50은 이봉분포(즉시수신 ~50µs vs discovery주기 ~2ms) 탓에 런 간 노이즈가 있으나,
  **꼬리(p90/max)는 일관되게 AUTOREAD가 좁다** — max 7.9ms→2.1ms. 반응성·결정성 개선이 본질.
- READ_DATA 왕복 제거분(~0.3ms)은 우리 저지연 링크에서는 작지만, 링크가 느릴수록 커진다
  (구 프로젝트 32ms 링크에서는 36ms 개선).

**음성 대조군 (무패치 pure agent):** BEST_EFFORT 30/30 정상 / AUTOREAD는 `sub_init FAILED`
— 태그를 모르는 agent가 XML 파싱에서 즉시 거부. **조용한 무수신이 아니라 fail-fast.**

**FTL-FULL 기준 A/B (세션 수립부터 첫 메시지까지 전체 창, 각 30회):**

| | FULLA (일반) | FULLR (AUTOREAD) |
|---|---|---|
| total p50 | 77,858 µs | 77,855 µs |
| p50 분해 | session 357 + node 3,236 + sub 2,109 + **first 72,118** | 358 + 3,225 + 2,114 + **72,171** |

→ **전체 콜드스타트 기준으로는 두 방식이 사실상 동일(77.9ms).** 지배 요인이 participant
discovery announcement 주기(~72ms)라서, AUTOREAD가 없애는 READ_DATA 왕복(~0.3ms)은
그 안에 묻힌다. AUTOREAD의 개선은 **participant가 이미 있는 상태에서 구독을 만들 때**
(3절 표: max 7.9→2.1ms)에 나타난다. FTL-FULL 자체를 줄이려면 discovery 주기 튜닝
(agent Fast-DDS initial announcements)이 다음 지렛대 — STEP3 후보.

**양성 증명:** AUTOREAD 30/30 수신 자체가 auto-push의 증거 (client는 READ_DATA를 보낸 적 없음).

## 3-1. 최종 검증 지표 — FULL-RTT A/B (콜드스타트 왕복, 각 300회)

측정 창: 세션 수립 → participant → ping pub + pong sub 생성 → /rtworks_ping(10ms 주기
재송신) → SRDK-II echo 반사 → 첫 /rtworks_pong 수신. 변형은 pong 구독 QoS만
(A=BEST_EFFORT/READ_DATA, R=AUTOREAD_EFFORT). STEP3의 discovery 패치 적용 상태.

| total (콜드스타트→첫 pong) | RTTA (일반) | **RTTR (AUTOREAD)** |
|---|---|---|
| p50 | 19,666 µs | **19,345 µs (-321)** |
| p90 | 20,518 µs | **20,000 µs (-518)** |
| p99 | 20,910 µs | **20,497 µs (-413)** |
| max | 22,094 µs | **20,630 µs (-1,464)** |
| first_pong p50 / max | 11,307 / 11,608 µs | **11,001 / 11,176 µs** |
| wire-rtt(성공 ping 순수 왕복) p50 | 594 µs | 594 µs (동일 — 정상상태 경로 무변) |

→ n=300/300 양쪽 전수 성공, 아웃라이어 0. **READ_DATA 제거분(~0.3ms)이 p50부터 max까지
일관되게 나타나고**, 정상상태 왕복(wire-rtt)은 동일 — 이론과 정확히 일치.
과거 "R의 max가 더 컸다"는 관측은 위상 충돌 아웃라이어 1개가 R 구간에 우연히 떨어진
표본 효과였음이 확정됨 (분포는 p99까지 동일했음).

## 4. 제약/주의

- **xml 모드 전용.** bin/refs에서는 일반 BEST_EFFORT + READ_DATA로 자동 폴백 (동작은 하나 auto-push 아님).
- 와이어는 BEST_EFFORT 고정 — RELIABLE auto-push가 필요해지면 v2 (agent 스트림 선택 확장 필요).
- 무패치 agent와 조합하면 구독 생성이 실패한다 (의도된 fail-fast). agent는 `:autoread` 태그 사용.
- `rmw_subscription_get_actual_qos`는 reliability로 0x20을 그대로 보고 (식별에 오히려 유용).

## 5. 하니스/재실행

- stm32 A/B 하니스: `partition/src/microros/microros_app.c` (FTLA/FTLR 30회씩 + 통계)
- 실행: 파티션 빌드 → sonoff cycle → UART에서 `[FTLA-STAT]`/`[FTLR-STAT]`
- agent 전환: `docker run ... microros-agent:{pure|autoread}` 로 음성 대조군 재현 가능
