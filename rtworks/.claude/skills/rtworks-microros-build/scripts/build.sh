#!/usr/bin/env bash
# build.sh — RTWORKS2 (stm32mp157d-ev1) 클론/설정/빌드 자동화
#
# 사용법:
#   build.sh setup          리포 3개 클론 + 서브모듈 + venv/의존성 설치 (idempotent)
#   build.sh init           builder init.py (BSP=stm32mp157d-ev1)
#   build.sh build          builder build.py → /private/tftpboot 에 아티팩트 배포
#   build.sh all            setup → init → build
#   build.sh clean          builder clean.py
#   build.sh check-net      git 서버(VPN) 도달 가능 여부 확인
#
# 환경변수:
#   RTWORKS_ROOT   기본 /home/swkim/robothands/rtworks2
#   BSP            기본 stm32mp157d-ev1
set -euo pipefail

RTWORKS_ROOT="${RTWORKS_ROOT:-/home/swkim/robothands/rtworks2}"
BSP="${BSP:-stm32mp157d-ev1}"
GIT_BASE="git@git.example.internal:rtos/rtworks2"
GIT_HOST_IP="203.0.113.14"
BUILDER="$RTWORKS_ROOT/builder"
PY="$BUILDER/venv/bin/python"

check_net() {
    if ! ping -c1 -W3 "$GIT_HOST_IP" >/dev/null 2>&1; then
        cat >&2 <<'EOF'
ERROR: git.example.internal(203.0.113.14) 도달 불가 — VPN 확인 필요.
  1) VPN 기동(사용자가 직접):
     sudo openvpn --config /etc/openvpn/client/vpn-client.ovpn \
       --auth-user-pass /etc/openvpn/client/vpn-client.creds --daemon
  2) 라우트가 198.18.0.0/16만 있으면 git 대역 라우트 추가(사용자가 직접):
     sudo ip route add 203.0.113.0/16 via 198.18.0.1 dev tun0
EOF
        return 1
    fi
    echo "OK: git server reachable"
}

setup() {
    check_net
    mkdir -p "$RTWORKS_ROOT"
    cd "$RTWORKS_ROOT"
    for r in partition builder kernel; do
        if [ ! -d "$r/.git" ]; then
            echo "== clone $r =="
            git clone "$GIT_BASE/$r.git"
        else
            echo "== $r: already cloned =="
        fi
    done
    echo "== partition submodules =="
    git -C partition submodule update --init --recursive

    echo "== builder venv =="
    cd "$BUILDER"
    [ -d venv ] || python3 -m venv venv
    ./venv/bin/pip install -q -r requirements.txt jinja2
    # mbedtls(tf-psa-crypto) 코드 생성은 CMake가 캡처한 시스템 python을 쓰므로
    # 시스템 python user-site에도 필요하다.
    python3 -m pip install --user -q jinja2 jsonschema

    sudo -n true 2>/dev/null && sudo mkdir -p /private/tftpboot && sudo chmod o+w /private/tftpboot || true
    [ -w /private/tftpboot ] || { echo "ERROR: /private/tftpboot 쓰기 불가 — sudo mkdir -p /private/tftpboot && sudo chmod o+w /private/tftpboot" >&2; exit 1; }
    echo "setup done"
}

init() {
    cd "$BUILDER"
    [ -f rtworks.json ] || { echo "ERROR: $BUILDER/rtworks.json 없음 — SKILL.md의 Configure 절 참조" >&2; exit 1; }
    "$PY" init.py -b "$BSP" -k ../kernel
}

build() {
    cd "$BUILDER"
    "$PY" build.py
    echo "== artifacts =="
    ls -la /private/tftpboot/
}

case "${1:-all}" in
    setup)      setup ;;
    init)       init ;;
    build)      build ;;
    all)        setup; init; build ;;
    clean)      cd "$BUILDER" && "$PY" clean.py ;;
    check-net)  check_net ;;
    *) echo "usage: $0 {setup|init|build|all|clean|check-net}" >&2; exit 2 ;;
esac
