# STEP 1 — micro-ROS over RTWORKS 재구축: 통신 기반 완성

> 2026-07-21 작업 정리. 목표는 ARCHITECTURE.md의 그림을 **처음부터, 깨끗한 구조로** 다시
> 세우는 것이었고, 이 문서가 끝나는 시점에 아래 삼자 통신이 실제 하드웨어에서 동작한다.

```
┌─────────────────────┐         ┌──────────────────────────────────────┐
│  STM32MP157D-EV1    │         │  SRDK-II (V920, ARM64 Linux)         │
│  RTWORKS2 (ARINC653)│         │                                      │
│                     │  UDP    │  ┌──────────────┐   ┌─────────────┐  │
│  micro-ROS client ──┼─:8888──▶│  │ micro-ROS    │──▶│ micro-ROS   │  │
│  /rtworks_ping      │  XRCE   │  │ Agent (pure) │DDS│ client(sub) │  │
│  10Hz publish       │  -DDS   │  │ docker       │   │ docker      │  │
│  192.0.2.50       │         │  └──────────────┘   └─────────────┘  │
└─────────────────────┘         │  192.0.2.100                       │
        ▲ 전원                   └──────────────────────────────────────┘
        │
   Sonoff 플러그 (198.51.100.3, HTTP로 on/off)
```

---

## 1. 무엇이 문제였나 (Before)

기존 시도(`~/rtworks_microros`, `~/microros-demo`)는 **동작은 했지만 구조가 나빴다**:

| 문제 | 증상 |
|---|---|
| 소스 스냅샷 벤더링 | micro-ROS 소스를 통째로 복사해둠 → 어디서 왔는지, 재현 불가 |
| 손 패치가 트리에 매몰 | 수정 사항이 벤더 트리 안에 숨어 있어 보이지 않음 |
| 빌드 레시피 2개가 모순 | README 절차와 실제 Docker 절차가 다르고 한쪽은 깨짐 |
| 글루 코드가 15MB 패치 | 파티션 앱 코드를 `git am` 거대 패치로 적용 |
| 잘못된 CPU 플래그 | Cortex-A9(i.MX6용) 플래그로 빌드 — 실제 보드는 Cortex-A7 |
| Agent에 비공식 패치 | auto-read 등 커스텀이 섞인 Agent 이미지 |
| refs 모드 | agent에 refs 파일이 있어야만 동작, QoS가 agent 쪽에 묶임 |

## 2. 무엇으로 바꿨나 (After) — 핵심 원칙

1. **모든 소스는 출처와 리비전이 보이게** — SHA 핀 `.repos` + `vcs import`
2. **모든 수정은 patch 파일로** — 뭘 바꿨는지 `patches/0001-*.patch` 한 파일이 전부
3. **Agent/클라이언트 이미지는 호스트에서 빌드 → `docker save | ssh docker load`** (보드에서 빌드 금지)
4. **refs 대신 XML 모드 + QoS 명시** — Fast-DDS 기본값에 의존하지 않음
5. **각 단계는 테스트 게이트를 통과해야 다음으로** — 매 단계 agent 통신 확인

## 3. 새 디렉토리 구조

```
rtworks/                               ← 프로젝트 루트 (이 리포의 rtworks/)
├── ARCHITECTURE.md                    # 시스템 목표
├── STEP1.md                           # 이 문서
├── rtworks2/                          # RTWORKS2 시초 리포 3개 (fresh clone)
│   ├── kernel/                        #   git.example.internal:rtos/rtworks2/kernel
│   ├── builder/                       #   〃 /builder  (init.py → build.py)
│   └── partition/                     #   〃 /partition — 앱은 feature/microros-publisher 브랜치
│       └── src/microros/              #   ★ micro-ROS 글루 (transport/allocator/app)
├── microros_client/                   # ★ libmicroros.a 빌드 (자체 git)
│   ├── repos/*.repos                  #   micro-ROS Humble 소스, SHA 핀
│   ├── patches/0001-...xml....patch   #   XML 모드 복원 + QoS 명시 (유일한 소스 수정)
│   ├── config/{colcon.meta,toolchain.cmake}
│   └── build.sh / export.sh           #   빌드 → partition/lib/microros/ 로 복사
├── agent/                             # ★ pure Agent (stock v2.4.2, 무패치)
│   ├── Dockerfile / deploy.sh         #   크로스빌드 → save|ssh load → 실행
│   └── check_comm.sh                  #   통신 상시 게이트
├── srdk2_client/                      # ★ SRDK-II용 micro-ROS client (docker)
│   ├── app/{subscriber,publisher}.c   #   /rtworks_ping 수신(+테스트 송신)
│   └── Dockerfile / deploy.sh
└── dashboard/                         # ★ 웹 모니터링 + 원격 리부트
    └── server.py / index.html         #   http://198.18.1.150:8787
```

## 4. 구현 내용 (시간 순)

### 4-1. 전원/빌드 인프라 (스킬)
- **sonoff-power 스킬**: Sonoff 플러그 HTTP API로 stm32 보드 전원 `on/off/state/cycle`.
  이전엔 사람이 직접 리부트해야 했던 것이 완전 자동화됨.
- **rtworks-microros-build 스킬**: 리포 3개 클론 → 서브모듈 → venv → `init.py`/`build.py`
  → `/private/tftpboot`에 TFTP 부팅 이미지 배포까지 한 명령.
  - 함정 2개 문서화: partition 서브모듈 `--recursive` 필수 / mbedtls 코드생성은
    시스템 python이라 user-site에 jinja2 필요.

### 4-2. pure Agent (SRDK-II)
- stock **eProsima Micro-XRCE-DDS-Agent v2.4.2** 를 무패치로 aarch64 크로스빌드 (92MB).
  유일한 수정: upstream에서 삭제된 Fast-DDS `2.12.x` 브랜치 → `v2.12.2` 태그 핀 (동작 동일).
- 보드에서 `microros-agent-pure` 컨테이너, UDP 8888, 로그레벨 `-v4`.

### 4-3. libmicroros.a (stm32용 micro-ROS 라이브러리)
- micro-ROS **Humble** 67개 패키지를 arm-none-eabi(파티션과 **동일 툴체인** 마운트)로
  크로스빌드해 단일 `libmicroros.a`(7.1MB) + 헤더로 병합. `BUILD_MANIFEST.txt`에
  구성 패키지·리비전·패치 기록.
- CPU 플래그를 **Cortex-A7**(`-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`)로 교정,
  `readelf`로 파티션 오브젝트와 ABI 태그 일치 검증.
- `-DCLOCK_MONOTONIC=4` (RTWORKS clock id — 빠지면 rcl 타이머가 TIMEOUT) 유지.

### 4-4. 파티션 통합 (stm32 client)
`partition` 리포 `feature/microros-publisher` 브랜치, 새 파일 6개 + main.c:
- `microros_transport.c` — LWIP UDP 소켓 4콜백. **RMW 레벨로 등록**
  (`rmw_uros_set_custom_transport`) — XRCE 레벨 등록은 PAGE_FAULT 이력 있어 금지.
- `microros_app.c` — net_init → transport → `ping_agent` → node → **명시 QoS** publisher
  → 10Hz 루프. ARINC 프로세스로 spawn되어 NORMAL 모드에서 동작.
- 라이브러리는 `lib/microros/`에 두면 파티션 CMake가 자동 링크 (gitignore, export.sh가 채움).

### 4-5. SRDK-II client (삼자 통신의 반대쪽 끝)
- 무패치 micro-ROS Humble host 빌드 + `/rtworks_ping` subscriber를 docker(arm64)로.
  호스트에서 qemu로 빌드(최초 1회 느림, 이후 앱 수정은 레이어 캐시로 1~3분).
- 보드에서 `microros-sub` 컨테이너 — stm32가 보내는 카운터를 수신·로그.

### 4-6. XML 모드 + QoS 명시 (ARCHITECTURE.md의 목표)
- 조사 결과 **Humble rmw_microxrcedds에는 xml 모드가 없음**(bin/refs만). XML 헬퍼가
  트리에 남아 있어 `patches/0001`(7파일, +110줄)로 복원:
  - `CREATION_MODE=xml` 허용, participant/topic/publisher/subscription의 XML 분기 추가
  - datawriter/datareader XML에 **reliability + durability + historyQos(kind/depth)를
    rmw QoS 프로파일 값으로 완전 명시** (기존: reliability만, history는 KEEP_ALL 하드코딩)
- 안전한 순서로 적용: **bin 모드로 하드웨어 브링업 먼저**(변수 격리) → xml 플립.
  롤백은 `colcon.meta`의 플래그 하나.
- QoS 사용법: `microros_app.c`의 `rmw_qos_profile_t`만 수정 → 파티션 재빌드 → 리부트.
  (XML은 client가 런타임 생성하므로 라이브러리 재빌드 불필요)

### 4-7. 웹 대시보드
- `http://198.18.1.150:8787` (막히면 `ssh -L 8787:localhost:8787 swkim@198.18.1.150` 후 localhost)
- 화면 3분할: **stm32 client(UART 누적 로그) / Agent(이벤트 로그) / SRDK-II client(수신 로그)**
- **WebSocket 실시간 푸시**(3초, 리부트 중 1.5초), 끊기면 자동 재연결
- **⟳ stm32 보드 리부트** 버튼 = sonoff 파워 사이클
- 구현: Python 표준 라이브러리만 (의존성 0). REST(`/api/status`, `/api/reboot`)도 병행.

## 5. 검증 결과 (전부 실제 하드웨어)

| 게이트 | 내용 | 결과 |
|---|---|---|
| 링크 게이트 | libmicroros + 파티션 링크, ABI 태그 일치, 미해결 심볼 0 | ✅ |
| Gate 1 (bin) | stm32 부팅 → ping_agent → datawriter 생성 → 10Hz publish → **SRDK-II subscriber 수신** | ✅ 첫 부팅에 성공 |
| Gate 2 (xml) | xml 모드 전환 후 동일 검증 + XMLPARSER 에러 0 | ✅ |
| QoS 입증 | 앱 QoS를 RELIABLE/depth10으로 변경 → RELIABLE 전용 reader(`ros2 topic echo` 기본값)가 수신 성공 | ✅ QoS가 client 제어임을 행동으로 증명 |
| 리부트 자동화 | 대시보드 버튼 → 파워 사이클 → `pub #0` 재시작 → subscriber 자동 재수신 | ✅ |

## 6. 자주 쓰는 명령 모음

```bash
# ── 상태 확인 ──
http://198.18.1.150:8787                                  # 대시보드 (웹)
bash agent/check_comm.sh --smoke                         # agent 통신 게이트 (CLI)

# ── stm32 앱/QoS 수정 후 ──
bash .claude/skills/rtworks-microros-build/scripts/build.sh build   # 파티션 재빌드 → TFTP
bash .claude/skills/sonoff-power/scripts/sonoff.sh cycle 5          # 보드 리부트

# ── micro-ROS 라이브러리(패치/meta) 수정 후 ──
cd microros_client && ./build.sh build-only && ./export.sh          # 그 다음 위의 파티션 재빌드

# ── SRDK-II 쪽 ──
bash agent/deploy.sh {build|push|run|logs|status}        # Agent
bash srdk2_client/deploy.sh {build|push|run-sub|logs}    # client(subscriber)
```

## 7. 알려진 함정 (겪고 문서화한 것)

- **VPN**: git.example.internal은 openvpn 필요. 라우트가 `198.18.0.0/16`만 잡히면
  `sudo ip route add 203.0.113.0/16 via 198.18.0.1 dev tun0` 추가.
- **BEST_EFFORT pub + RELIABLE sub = 조용한 매칭 실패** — "세션은 붙는데 데이터가 없다"의 주범.
- **stm32 PHY auto-negotiation 간헐 실패** — U-Boot에서 멈추면 파워 사이클 재시도(최대 3회).
- **tmux clear는 스크롤백만 지움** — 리부트 직후 UART 캡처에 이전 부팅 잔상이 섞일 수 있음.
- **arm64 docker 빌드는 qemu라 느림**(최초 20분+) — 앱 수정은 캐시로 1~3분.

## 8. 지연시간 측정 (STEP 1 추가분)

클럭이 다른 두 보드라 단방향 직접 측정은 불가 → **ping-pong RTT를 stm32 시계 하나로 측정,
단방향 = RTT/2** (표준 관례):

```
stm32 ── t1 담아 /rtworks_ping ──▶ agent ──▶ SRDK-II echo (즉시 반사)
stm32 ◀── /rtworks_pong ◀── agent ◀──┘        RTT = now − t1
```

- stm32에 **구독 방향 추가** (executor + timer + subscription) — 이 과정에서 함정 2개 해결:
  - transport read `timeout=0` → `SO_RCVTIMEO(0)`은 무한 대기라 executor 영구 블록
    → **MSG_DONTWAIT 폴링**으로 수정
  - **고정 client key는 재부팅 시 agent의 이전 엔티티(타입/QoS)와 충돌** → 부팅마다 변화하는 key
- UART `[RTT]` 라인으로 실시간 통계 (대시보드에서도 보임):

**실측 결과 (BEST_EFFORT/KEEP_LAST(1), 10Hz, XML 모드):**

| 항목 | 값 |
|---|---|
| RTT 평균 | **494 µs** |
| RTT 최소/최대 | 406 µs / 1.15 ms(첫 샘플, cold path) |
| **단방향 (RTT/2)** | **~247 µs** |
| 손실 | 0 / 350 |

## 8-1. FTL(First-Time Latency) — discovery 포함 첫 메시지 지연

정상상태가 아니라 **구독이 새로 생겨 discovery/매칭을 거쳐 첫 메시지가 도착할 때까지**를
측정. 구독자 쪽 시계 하나로 `구독 생성 완료 → 첫 콜백` 차분 (동기화 불필요).
양쪽이 서로 100Hz 지속 발행 + 구독 30회 생성/삭제 반복하는 대칭 하니스.

**실측 (30/30 성공, BEST_EFFORT/KEEP_LAST(1), XML 모드):**

| 방향 (구독자) | 구독 생성 p50 | first_msg avg | p50 | p90 | max |
|---|---|---|---|---|---|
| **FTL-A: stm32** | 2.05 ms | **986 µs** | 1.37 ms | 1.51 ms | 2.37 ms |
| **FTL-B: SRDK-II** | 758 µs | **1.56 ms** | 2.20 ms | 2.25 ms | 2.29 ms |

- 초기화 구간(stm32, 부팅당 1회): transport 5µs / ping_agent 569µs / support 399µs /
  node_init 5.1ms / pub_init 2.3ms → **총 설정 ~8.4ms**
- 분포가 이봉(bimodal): ~20–60µs(구독 완료 직후 100Hz 샘플이 바로 도착)와
  ~1.4–2.2ms(discovery/매칭 후 다음 샘플) 두 무리
- 하니스: partition `src/microros/microros_app.c`(FTL 모드), srdk2_client `app/ftl.c`,
  실행은 `deploy.sh run-ftl` + 보드 리부트. ⚠️ FTL-B는 stm32 발행이 안정된 뒤
  컨테이너를 재시작해야 클린 샘플 (부팅 대기시간이 섞이면 avg 오염)

## 8-2. FTL 심화 — 등록·discovery를 측정 창에 포함하면

"왜 이렇게 빠른가?"라는 질문에서 출발한 3단계 비교. **어디까지를 '처음'으로 보느냐**에
따라 첫 메시지 지연은 두 자릿수 배로 달라진다:

| 측정 창 | first p50 | total p50 | 비고 |
|---|---|---|---|
| ① 구독 등록만 반복 (8-1절) | 1.4–2.2 ms | ~3 ms | participant/세션은 기존 것 재사용 — discovery **퇴화** |
| ② **세션부터 전부** (FTL-FULL, stm32) | **71.2 ms** | **77.6 ms** (min 7.5 / max 103) | 새 participant → agent 내부 Fast-DDS discovery 처음부터 |
| ③ **host PC 네이티브 구독자** (FTL-D, 네트워크 discovery) | **4.2 ms** (max 74) | ~9.6 ms | host↔SRDK-II 멀티캐스트 PDP/EDP 실측 |

②의 p50 분해: session 370µs → participant 등록 3.6ms → 구독 등록 2.4ms → **첫 수신 71.2ms**.
first가 지배적이며 ~71ms에 몰려 있는 것은 Fast-DDS discovery announcement 주기에 걸리는
시간(주기 미스 시 max ~100ms대). ①이 ms 수준으로 빨랐던 이유가 정확히 이 비용의 부재였다.

- 하니스: ② partition `microros_app.c`(FTL-FULL 모드), ③ `dashboard/host_ftl_discovery.py`
  (`docker run --net host ros:humble`로 실행, stm32의 /ftl_b 지속 발행 필요)

## 8-3. 커스텀 메시지 (rtworks_msgs) — 검증 완료

`.msg` 파일 하나로 커스텀 타입을 추가하는 경로가 구축·검증됨. **agent와 XML 패치는 무변경**
(agent는 CDR 중계만, dataType 이름은 자동 생성).

```
microros_client/msgs/rtworks_msgs/msg/HandCmd.msg   ← 여기에 .msg 추가가 전부
  ├─ entrypoint가 mcu_ws에 자동 편입 → rosidl 생성 → libmicroros.a
  └─ srdk2_client/deploy.sh build 가 동일 패키지를 이미지에 동기화
```

- 샘플: `HandCmd{finger_id, position, effort, stamp_ns}` — **고정 크기 필드만** 사용
  (문자열/가변배열은 수신측 메모리 할당 필요 → 실시간 관점에서도 고정 크기 권장)
- 검증: stm32가 /hand_cmd 10Hz 발행 → SRDK-II 네이티브 reader 수신 확인
- 사용법: stm32 앱에서 `ROSIDL_GET_MSG_TYPE_SUPPORT(rtworks_msgs, msg, HandCmd)`
- ⚠️ 함정: microros-client:pure 이미지는 `ENV RMW_IMPLEMENTATION=rmw_microxrcedds`라서
  그 안에서 네이티브 ros2 CLI를 쓰려면 `-e RMW_IMPLEMENTATION=rmw_fastrtps_cpp` 오버라이드 필요

## 9. 남은 항목 (STEP 2 후보)

- [ ] SRDK-II의 **구 docker 이미지/컨테이너 정리** (microros-agent:* 7개 등 — 사용자 확인 대기)
- [ ] 지연 측정 확장: RELIABLE 비교, 고주기(100Hz~), 백분위(p99), 장시간 안정성
- [ ] 파티션 브랜치 사내 git push 여부 결정
- [ ] 대시보드 systemd 서비스 등록 (현재 수동 실행)
- [ ] QoS 확장 (deadline/lifespan 등 — utils.c 포맷 문자열에 태그 추가 방식)

## 9. 커밋 지도

| 리포 | 브랜치/커밋 | 내용 |
|---|---|---|
| robothands (루트) | `6e9dc4d`→`fa55327` | agent/client 인프라, 스킬, 대시보드 |
| microros_client | `fe9d13b`, `d42fb98` | 스캐폴드, XML 모드+QoS 패치 |
| rtworks2/partition | `feature/microros-publisher` `8420df0` | micro-ROS publisher 파티션 |
| rtworks2/{kernel,builder} | develop/master (무수정) | 순정 유지 ✅ |
