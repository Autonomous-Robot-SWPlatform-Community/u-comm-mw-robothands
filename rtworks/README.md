# rtworks — RTWORKS2 micro-ROS client ↔ SRDK-II micro-ROS Agent

STM32MP157D-EV1 보드의 RTWORKS2(ARINC653) 파티션에서 micro-ROS client를 돌리고,
SRDK-II(V920, ARM64 Linux)의 micro-ROS Agent를 거쳐 ROS 2 네트워크와 통신하는 구성이다.
통신 지연(RTT / FTL) 측정 하니스와 웹 대시보드를 함께 담았다.

```
STM32MP157D-EV1 (RTWORKS2)              SRDK-II (Linux, docker)                ROS 2
 partition: micro-ROS client  ──UDP──▶  micro-ROS Agent (XRCE-DDS) ──DDS──▶  srdk2_client relay
  /rtworks_ping ─────────────────────────────────────────────────────────────▶ echo
  /rtworks_pong ◀───────────────────────────────────────────────────────────── (RELIABLE pub)
```

## 디렉터리

| 경로 | 내용 |
|---|---|
| `agent/` | SRDK-II용 micro-ROS Agent(eProsima Micro-XRCE-DDS-Agent v2.4.2) arm64 크로스 빌드 Docker, 배포/통신 점검 스크립트, 패치 시리즈(`patches/`: 0001·0002·0004 async QoS, 0003 Fast-DDS EDP 지연) |
| `srdk2_client/` | SRDK-II 위 ROS 2(rclpy) ping→pong 릴레이 |
| `microros_client/` | RTWORKS용 `libmicroros.a` 크로스 빌드(docker) — 버전 고정 repos, rmw 패치, 커스텀 메시지(`rtworks_msgs`) |
| `partition/` | RTWORKS2 partition 에 얹는 micro-ROS 앱 overlay (`src/microros/`) + 통합 패치 + `apply.sh` |
| `scripts/` | `build_qos.sh`(QoS 모드 고정 빌드), `rtworks2.pin`(RTWORKS2 기준 커밋) |
| `dashboard/` | 상태 모니터·원격 리부트·QoS 빌드/측정 웹 UI (표준 라이브러리만, 포트 8787) |
| `.claude/` | Claude Code 스킬/에이전트 (보드 시리얼 콘솔, Sonoff 전원, RTWORKS2 빌드) — `rtworks/` 에서 `claude` 실행 시 인식. 문서 속 경로는 `rtworks/` 기준 상대경로 |
| `STEP1.md`~`STEP3.md`, `ARCHITECTURE.md` | 구축/측정 기록 |

## 준비

1. **랩 설정**: `cp env.example env.local` 후 실제 주소로 수정한다 (`env.local` 은 커밋되지 않음).
   모든 스크립트·대시보드·펌웨어 빌드가 이 값을 읽는다.
2. **RTWORKS2 소스 접근**: kernel/builder/partition 은 사내 리포라 이 리포에 포함되지 않는다.
   접근 권한과 `env.local` 의 `RTWORKS2_GIT_BASE` 가 필요하다.
3. 도구: docker(buildx, arm64 에뮬레이션), `jq`, `rsync`, ARM 툴체인
   `/opt/rtst/arm-none-eabi-13.2.0` (RTWORKS2 빌드용).

## 빌드·배포 순서

### 1) SRDK-II: micro-ROS Agent

```bash
agent/deploy.sh all          # build → push(docker save | ssh docker load) → run → status
agent/check_comm.sh          # agent 컨테이너/UDP 포트 점검 (--smoke: XRCE 세션 스모크)
```

### 2) SRDK-II: ROS 2 릴레이

```bash
srdk2_client/deploy.sh all
```

### 3) STM32MP157D-EV1: RTWORKS2 펌웨어

```bash
# RTWORKS2 3개 리포 클론 → rtworks2.pin 커밋 checkout → 서브모듈/venv → micro-ROS overlay 적용
.claude/skills/rtworks-microros-build/scripts/build.sh setup
.claude/skills/rtworks-microros-build/scripts/build.sh init

# libmicroros.a 빌드 후 partition/lib/microros/ 로 export (Linux 호스트 + /opt/rtst 툴체인)
microros_client/build.sh
microros_client/export.sh

# QoS 모드를 고정해 빌드 → TFTP 디렉터리에 rtworks_merged.elf / loadscr.img
scripts/build_qos.sh best_effort     # reliable | best_effort_async | reliable_async
```

`build_qos.sh` 는 매번 `partition/apply.sh` 를 먼저 실행하므로 overlay 수정이나 `env.local`
주소 변경이 바로 반영된다. 보드는 TFTP 부팅한다 (전원: `.claude/skills/sonoff-power`,
콘솔: `.claude/skills/board-term`).

### 4) 대시보드

```bash
python3 dashboard/server.py          # http://<host>:8787  (DASHBOARD_PORT 로 변경)
```

## partition overlay

RTWORKS2 partition 원본 파일은 리포에 넣지 않고, micro-ROS 에 필요한 부분만 관리한다.

- `partition/src/microros/` — micro-ROS 앱, LWIP UDP custom transport, allocator (전부 신규 파일)
- `partition/patches/0001-*.patch` — `src/main.c`(네트워크 초기화·ARINC 프로세스 spawn),
  `config/pre_include.cmake`(libmicroros include), `.gitignore` 통합 hunk.
  기준 커밋은 `scripts/rtworks2.pin` 의 partition 커밋
- `partition/apply.sh [PARTITION_DIR]` — 패치 적용(멱등) + `src/microros` 동기화 +
  `env.local` 로 `microros_netcfg.h`(보드 IP, agent 주소/포트) 생성

## QoS 모드

`MICROROS_QOS_MODE` 빌드타임 매크로로 pong 구독 QoS 를 고정한다. reliability 와
async(agent 가 READ_DATA 요청 없이 데이터를 push) 는 독립된 두 축이다 (STEP2.md 참조).

| 모드 | 값 | `build_qos.sh` 인자 |
|---|---|---|
| BEST_EFFORT | 0 | `best_effort` |
| RELIABLE | 1 | `reliable` |
| BEST_EFFORT_ASYNC | 2 | `best_effort_async` |
| RELIABLE_ASYNC | 3 | `reliable_async` |

async 모드는 Agent 쪽 패치(`agent/patches/0001·0002·0004`)와 client 쪽 rmw 패치
(`microros_client/patches/0002`)가 모두 적용된 이미지/라이브러리에서 동작한다.

부팅 시 `[micro-ROS] QoS mode: ...` 배너 뒤 FULL-RTT 150회 측정 결과를
`[<MODE>-STAT]` 라인으로 UART 에 출력하고, 대시보드가 이를 파싱해 보여준다.
