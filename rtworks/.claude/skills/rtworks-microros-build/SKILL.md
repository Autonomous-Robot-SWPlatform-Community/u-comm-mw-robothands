---
name: rtworks-microros-build
description: |
  RTWORKS2(ARINC653 RTOS)를 진짜 시초 리포 3개(rtos/rtworks2/{kernel,builder,partition})에서
  클론·빌드해 stm32mp157d-ev1(micro-ROS client 보드)용 TFTP 부팅 이미지를 만드는 스킬.
  사용자가 "rtworks 빌드", "rtworks 클론", "커널/파티션 빌드", "builder 돌려줘", "stm32mp1 이미지
  만들어줘", "micro-ROS client 빌드" 등을 말하거나 보드에 올릴 새 이미지가 필요할 때 사용하라.
  빌드 산출물은 /private/tftpboot 로 배포되고, 보드 부팅은 sonoff-power(전원) + board-term(콘솔
  검증) 스킬과 이어진다. VPN(git.example.internal) 필요.
---

# rtworks-microros-build — RTWORKS2 클론/빌드 (stm32mp157d-ev1)

RTWORKS2의 진짜 소스는 우산 리포가 아니라 아래 **3개 리포**다 (2026-07-21 사용자 확인):

| 리포 | 역할 |
|------|------|
| `git@git.example.internal:rtos/rtworks2/kernel.git` | ARINC653 커널 (BSP 포함) |
| `git@git.example.internal:rtos/rtworks2/builder.git` | 통합 빌드 도구 (init.py/build.py) |
| `git@git.example.internal:rtos/rtworks2/partition.git` | 파티션(앱) + 라이브러리(LWIP, mbedtls 등 서브모듈) |

표준 위치: `/home/swkim/robothands/rtworks2/{kernel,builder,partition}`
BSP: **`stm32mp157d-ev1`** (STM32MP157D-EV1, ARM32) / 툴체인: `/opt/rtst/arm-none-eabi-13.2.0` (설치됨)

## 빠른 사용법

```bash
BK=/home/swkim/robothands/.claude/skills/rtworks-microros-build/scripts/build.sh
bash "$BK" all          # 클론+서브모듈+venv → init → build (idempotent)
bash "$BK" build        # 소스만 고쳤을 때 재빌드
bash "$BK" clean        # 클린 (이후 init부터 다시)
bash "$BK" check-net    # git 서버(VPN) 도달 확인
```

성공 시: `[RTWORKS Build Done: stm32mp157d-ev1]` 출력, `/private/tftpboot/`에
`rtworks_merged.elf` + `loadscr.img` 배포 (TFTP 서버 루트, 호스트 192.0.2.1).

## 선행 조건 (한 번만)

1. **VPN** — git.example.internal(203.0.113.14)은 사내망. 게이트웨이가 직접 접근을 차단하므로
   openvpn이 떠 있어야 한다. **sudo가 필요해 Claude가 직접 못 올린다 — 사용자에게 요청하라:**
   ```
   ! sudo openvpn --config /etc/openvpn/client/vpn-client.ovpn \
       --auth-user-pass /etc/openvpn/client/vpn-client.creds --daemon
   ```
   ⚠️ VPN이 `198.18.0.0/16` 라우트만 푸시하는 경우가 있다. `ping 203.0.113.14`가 안 되면:
   ```
   ! sudo ip route add 203.0.113.0/16 via 198.18.0.1 dev tun0
   ```
2. **시스템 패키지**: `sudo apt install -y u-boot-tools` (mkimage). CMake/Ninja/Python3도 필요.
3. **TFTP 디렉토리**: `/private/tftpboot` (root 소유, o+w). 없으면
   `sudo mkdir -p /private/tftpboot && sudo chmod o+w /private/tftpboot`.

## Configure — rtworks.json / build_config.json

`builder/` 안에 두 설정 파일이 필요하다 (git 미추적):

- **`rtworks.json`** — ARINC653 구성 벡터(파티션/스케줄/HM 테이블). 검증된 단일 파티션 구성은
  구 리포 `/home/swkim/rtworks_microros/rtworks/builder/rtworks.json` 을 복사해서 시작
  (`rtworks.json.example_p1` 기반, part1 1개·1초 major frame). 새 QoS/포트 구성은 여기서 수정.
- **`build_config.json`** — `init.py`가 생성/갱신. 핵심 값:
  `bsp=stm32mp157d-ev1`, partition `addr=0xC8000000 size=0x08000000`, `tftpdir=/private/tftpboot`.
  구 리포의 같은 파일을 복사하면 init이 그대로 이어받는다.

## 빌드 절차 (스크립트가 하는 일)

```bash
cd /home/swkim/robothands/rtworks2
git clone git@git.example.internal:rtos/rtworks2/{partition,builder,kernel}.git   # 각각
git -C partition submodule update --init --recursive   # ⚠️ 필수 — 없으면 cmake가 mbedtls 타깃 오류
cd builder
python3 -m venv venv && ./venv/bin/pip install -r requirements.txt jinja2
python3 -m pip install --user jinja2 jsonschema        # ⚠️ 아래 "함정" 참조
./venv/bin/python init.py -b stm32mp157d-ev1 -k ../kernel
./venv/bin/python build.py
```

## ⚠️ 알려진 함정

- **`Cannot specify sources for target "mbedtls"`** → partition 서브모듈 미초기화. `--recursive` 필수.
- **`ModuleNotFoundError: No module named 'jinja2'`** (psa_crypto_driver_wrappers 생성 단계) →
  mbedtls/tf-psa-crypto 코드 생성이 CMake가 캡처한 **시스템 python**(`/usr/bin/python3.10`)을
  하드코딩해 쓰므로, venv가 아니라 **시스템 python user-site에** jinja2/jsonschema를 설치해야 한다.
- **ssh clone 실패 "Network is unreachable"** → VPN 다운 또는 203.0.113.0/16 라우트 누락 (위 선행 조건 1).
- https://git.example.internal (443) 은 VPN 없이는 차단 — clone은 ssh(git@) 사용.

## 보드 부팅/검증 (다른 스킬과 연계)

1. 빌드 → `/private/tftpboot` 자동 배포 (이 스킬)
2. 전원 사이클: **sonoff-power** `sonoff.sh cycle 5`
3. 콘솔 검증: **board-term** `board.sh boot-check stm32mp1` (PHY TIMEOUT이면 재사이클, 최대 3회)

## micro-ROS 통합 (다음 단계 — 아직 이 빌드에 미포함)

현재 검증된 범위는 **pure RTWORKS 빌드**까지다. micro-ROS client(LWIP UDP + XRCE-DDS)를
partition에 통합하는 작업은 새 구조로 재설계 예정 (ARCHITECTURE.md: refs 대신 XML, 새 QoS).
구현 참고자료: 구 리포 `/home/swkim/rtworks_microros/micro_ros_build/` (이전 시도, 구조는 폐기).
통합이 확정되면 이 스킬에 절차를 추가할 것.

## 파일

- `scripts/build.sh` — setup/init/build/all/clean/check-net 래퍼
