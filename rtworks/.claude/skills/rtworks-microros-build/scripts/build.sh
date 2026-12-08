#!/usr/bin/env bash
# build.sh — RTWORKS2 (stm32mp157d-ev1) 클론/설정/빌드 자동화
#
# 사용법:
#   build.sh setup          리포 3개 클론 + 기준 커밋 checkout + 서브모듈 + venv/의존성 설치 (idempotent)
#                           + micro-ROS overlay 적용 (rtworks/partition/apply.sh)
#   build.sh init           builder init.py (BSP=stm32mp157d-ev1)
#   build.sh build          builder build.py → /private/tftpboot 에 아티팩트 배포
#   build.sh all            setup → init → build
#   build.sh clean          builder clean.py
#   build.sh check-net      git 서버(VPN) 도달 가능 여부 확인
#
# 환경변수:
#   RTWORKS_ROOT          기본 rtworks/rtworks2
#   BSP                   기본 stm32mp157d-ev1
#   RTWORKS2_GIT_BASE     RTWORKS2 git 베이스 URL (env.local)
#   RTWORKS2_GIT_HOST_IP  git 서버 IP — 도달성 확인용 (env.local)
#   RTWORKS2_NO_PIN=1     기준 커밋(scripts/rtworks2.pin) checkout 생략
set -euo pipefail

RTWORKS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
RTWORKS_ROOT="${RTWORKS_ROOT:-$RTWORKS_DIR/rtworks2}"
BSP="${BSP:-stm32mp157d-ev1}"
GIT_BASE="${RTWORKS2_GIT_BASE:-git@git.example.internal:rtos/rtworks2}"
GIT_HOST_IP="${RTWORKS2_GIT_HOST_IP:-203.0.113.14}"
PIN_FILE="$RTWORKS_DIR/scripts/rtworks2.pin"
BUILDER="$RTWORKS_ROOT/builder"
PY="$BUILDER/venv/bin/python"

check_net() {
    if ! ping -c1 -W3 "$GIT_HOST_IP" >/dev/null 2>&1; then
        echo "ERROR: git 서버($GIT_BASE, $GIT_HOST_IP) 도달 불가 — VPN 확인 필요." >&2
        cat >&2 <<'EOF'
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
    if [ "${RTWORKS2_NO_PIN:-0}" != 1 ]; then
        while read -r r rev; do
            case "$r" in ""|\#*) continue ;; esac
            echo "== pin $r -> ${rev:0:9} =="
            git -C "$r" checkout -q "$rev"
        done < "$PIN_FILE"
    fi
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
    echo "== micro-ROS overlay =="
    bash "$RTWORKS_DIR/partition/apply.sh" "$RTWORKS_ROOT/partition"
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
