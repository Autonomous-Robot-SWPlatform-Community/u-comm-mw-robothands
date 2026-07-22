# STEP 3 — FTL-FULL 78ms → 18ms: 70ms discovery 벽의 규명과 제거

> 2026-07-22. 목표: 콜드스타트 첫 메시지(FTL-FULL)를 구 프로젝트 최고 기록(~64ms) 이하로.
> 결과: **total p50 77.9ms → 17.8ms** (구 기록 대비 3.6배 개선).

## 1. 결과 요약

| FTL-FULL (세션→participant→구독→첫수신) | Before | After |
|---|---|---|
| total p50 | 77,9xx µs | **17,8xx µs** |
| total p90 | 78,0xx µs | 18,0~20,3xx µs |
| first (구독완료→첫수신) p50 | 71,2xx µs | **11,5~12,0xx µs** |
| 미해결 | — | ~720ms 아웃라이어 2/30 (아래 §4) |

잔여 first ~11.5ms의 구성: EDP acknack 5ms + 교환/매칭 + **100Hz 발행 양자화(≤10ms)** —
즉 이제 측정 하한은 상대 발행 주기가 지배한다.

## 2. 규명 과정 (교훈 포함)

1. **표준 노브는 전부 무효였다**: initialAnnouncements(client XML/agent 프로파일 양쪽),
   UDP 전용 transport(SHM 배제) — first 71ms 부동. (tcpdump로 client XML 튜닝이
   실제 적용됨은 확인 — 5ms 간격 announce 관측)
2. **RTPS 패킷 타임라인**이 결정타: PDP(participant 상호 발견)는 1ms 내 완료.
   → 병목은 EDP(reader/writer 매칭 정보 교환) 이후.
3. Fast-DDS v2.12.2 소스에서 발견: `ReaderAttributes.h:45`
   **`initialAcknackDelay = 70ms` 기본값**. builtin EDP reader(TRANSIENT_LOCAL/RELIABLE)가
   상대 EDP writer의 heartbeat에 첫 ACKNACK을 보내기까지 70ms를 기다린다 —
   `PDP::create_builtin_reader_attributes()`가 이 값을 오버라이드하지 않음.
   71.2ms±0.1의 소름 돋는 일관성이 이 고정 타이머로 설명됨.
4. **구 프로젝트의 '64ms'도 같은 벽이었다**: 그들의 100→64ms는 auto-read로 READ_DATA
   왕복(~32ms)을 제거한 것이고, 잔여 64ms가 바로 이 initialAcknackDelay 대기.
   refs 모드라서 빨랐던 것이 아님.

## 3. 수정 (agent/patches/0003-fastdds-edp-initial-acknack.patch)

```cpp
// EDPSimple::set_builtin_reader_attributes()
attributes.times.initialAcknackDelay.nanosec = 5 * 1000 * 1000;   // 70ms → 5ms
// EDP builtin writer heartbeat 주기
edp_heartbeat_period{0, 100 * 1000 * 1000};                        // 1s → 100ms
```

- agent Dockerfile이 fastdds 패치(0001+0003)를 결합해 SuperBuild에 적용.
- 두 participant가 모두 agent 프로세스 안에 살므로 **agent만 고치면 양방향 적용**.
- AUTOREAD와 독립·상보적: AUTOREAD는 READ_DATA 제거(재연결/구독 생성 경로),
  이 패치는 discovery 매칭 지연 제거(콜드스타트 경로).

## 4. 미해결 — ~720ms 아웃라이어 (2/30)

- iter 4/19 부근에서 재현(절대시간 ~8초 주기성 의심). EDP heartbeat 1s→100ms로도
  안 잡힘 → heartbeat 재전송 경로가 아님. 후보: PDP 초기 announce 유실 후 재시도 위상,
  agent 내부 다른 주기 이벤트와의 충돌.
- 추적 방법: 아웃라이어 발생 반복의 RTPS 캡처 + agent 디버그 로그 대조.
- 실운영 관점: 콜드스타트는 부팅당 1회이므로 p50/p90이 실효 지표. 단 hard real-time
  요건이 생기면 반드시 해결 필요.

## 5. 재실행

베이스라인/패치 A/B는 agent 이미지 태그로 전환: `microros-agent:{pure|autoread}`
(autoread 태그에 EDP 패치 포함). 측정은 FTL-FULL A/B 하니스(partition 펌웨어) + sonoff cycle.
