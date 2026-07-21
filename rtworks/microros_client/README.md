# microros_client — RTWORKS용 micro-ROS client 라이브러리 빌드

STM32MP157D-EV1(Cortex-A7, arm-none-eabi)에서 RTWORKS2 파티션에 링크할
`libmicroros.a`(+ 헤더)를 재현 가능하게 크로스빌드한다. micro-ROS **Humble** 세대,
상대 Agent는 stock eProsima Micro-XRCE-DDS-Agent v2.4.2 (SRDK-II, UDP 8888).

구 시도(/home/swkim/rtworks_microros/micro_ros_build)의 문제를 수정한 재설계:

| 구 구조 문제 | 이 리포의 해법 |
|---|---|
| 소스 스냅샷 벤더링 (재현 불가) | `repos/*.repos` SHA 핀 + `vcs import` |
| 손 패치가 트리에 매몰 | `patches/*.patch` 명시 시리즈 (entrypoint가 적용 로그 출력) |
| 빌드 레시피 2개가 모순 | 단일 진입점 `./build.sh` |
| 불투명한 단일 .a | `BUILD_MANIFEST.txt` (구성 패키지·리비전·패치 기록) |
| Cortex-A9 플래그 (i.MX6 잔재) | Cortex-A7 (`-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`) |

## 사용법

```bash
./build.sh              # 전체: vcs import → patch → colcon 크로스빌드 → 병합 → install/
./build.sh build-only   # 패치·meta 변경 후 재빌드 (소스 재사용)
./export.sh             # install/ → ../rtworks2/partition/lib/microros/ 반영
./build.sh clean        # 빌드 결과만 정리 / purge: 소스까지 전부
```

산출물: `install/libmicroros.a`, `install/include/`, `install/BUILD_MANIFEST.txt`

## 설계 요점

- **툴체인 공유**: 파티션 빌드와 동일한 `/opt/rtst/arm-none-eabi-13.2.0*`를 docker에 마운트
  → ABI 불일치 차단. `config/toolchain.cmake`의 CPU 플래그는 파티션
  `misc/cmake/stm32mp157d-ev1.cmake`의 `BSP_ARCH_FLAGS`와 일치해야 한다.
- **`-DCLOCK_MONOTONIC=4`**: RTWORKS POSIX clock id. 빠지면 rcl 타이머 init TIMEOUT.
- transport는 라이브러리에 포함하지 않는다(`RMW_UXRCE_TRANSPORT=custom`) —
  LWIP UDP 글루는 파티션 쪽 `src/microros/`에 있고 RMW 레벨로 등록한다.
- 스레딩: `UCLIENT_PROFILE_MULTITHREAD=OFF` (publisher 단일 스레드).
  멀티스레드가 필요해지면 구 락 패치가 아니라 POSIX 브랜치 강제를 검토
  (`patches/optional/` 참조).

## 생성 모드: bin ↔ xml 전환

Humble rmw_microxrcedds에는 xml 생성 모드가 없다(bin/refs만). 이 리포는 단계 적용:

1. **bin (기본, 무패치)** — `config/colcon.meta`의 `-DRMW_UXRCE_CREATION_MODE=bin`.
   QoS는 앱 코드의 `rmw_qos_profile_t`로 명시 전달된다.
2. **xml (목표)** — `patches/0001-rmw-microxrcedds-xml-creation-mode.patch`가 xml 모드를
   복원하고 datawriter XML에 reliability/durability/history(depth)를 명시 주입한다.
   meta를 `-DRMW_UXRCE_CREATION_MODE=xml`로 바꾸고 `./build.sh build-only`.
   롤백은 meta를 bin으로 되돌리면 끝.

## 검증 루프 (요약)

1. `bash /home/swkim/robothands/agent/check_comm.sh --smoke` — agent 상시 게이트
2. `./build.sh && ./export.sh` → rtworks-microros-build 스킬로 파티션 링크
3. sonoff-power `cycle` → board-term `boot-check` → UART 로그
4. agent 로그 `session established`/`create_datawriter` → SRDK-II subscriber 컨테이너 수신 확인

실패 시그니처: rcl init TIMEOUT→CLOCK_MONOTONIC 누락 / 링크 에러→툴체인·플래그 불일치 /
세션 OK인데 무수신→QoS 불일치.
