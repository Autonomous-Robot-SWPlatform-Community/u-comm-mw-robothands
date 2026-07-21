#!/usr/bin/env bash
# build.sh — libmicroros.a 크로스빌드 (docker)
#
#   ./build.sh              전체 빌드 (init + build + extract) → install/
#   ./build.sh build-only   소스 재사용 재빌드 (패치/meta 변경 후)
#   ./build.sh init         소스 준비만 (vcs import + patch)
#   ./build.sh shell        컨테이너 셸 (디버깅)
#   ./build.sh clean        빌드 산출물 정리 (소스 유지)
#   ./build.sh purge        작업공간 전체 삭제
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
IMAGE="microros-client-builder"
WS_DIR="$HERE/ws"
OUT_DIR="$HERE/install"

detect_toolchain() {
    local tc
    tc="$(find /opt/rtst -maxdepth 1 -type d -name 'arm-none-eabi-13.2.0*' | sort | tail -1)"
    [ -n "$tc" ] && [ -f "$tc/bin/arm-none-eabi-gcc" ] || {
        echo "[ERROR] toolchain not found under /opt/rtst/arm-none-eabi-13.2.0*" >&2; exit 1; }
    echo "$tc"
}
TOOLCHAIN_DIR="${TOOLCHAIN_DIR:-$(detect_toolchain)}"

run() {
    mkdir -p "$WS_DIR" "$OUT_DIR"
    docker build -q -t "$IMAGE" "$HERE/docker" >/dev/null
    docker run --rm \
        -v "$TOOLCHAIN_DIR:/opt/toolchain:ro" \
        -v "$WS_DIR:/mnt/ws" \
        -v "$HERE:/mnt/config:ro" \
        -v "$OUT_DIR:/mnt/output" \
        ${EXTRA_DOCKER_ARGS:-} \
        "$IMAGE" "$@"
}

case "${1:-build}" in
    build|build-only|init|extract)
        echo "[microros_client] toolchain: $TOOLCHAIN_DIR"
        run "$1" ;;
    shell)
        EXTRA_DOCKER_ARGS="-it" run shell ;;
    clean)
        docker run --rm -v "$WS_DIR:/ws" alpine sh -c \
            'rm -rf /ws/mcu_ws/build /ws/mcu_ws/install /ws/mcu_ws/log /ws/.merge' 2>/dev/null || true
        rm -rf "$OUT_DIR"
        echo "clean done" ;;
    purge)
        docker run --rm -v "$WS_DIR:/ws" alpine sh -c 'rm -rf /ws/*' 2>/dev/null || true
        rm -rf "$WS_DIR" "$OUT_DIR"
        echo "purge done" ;;
    *) echo "usage: $0 {build|build-only|init|extract|shell|clean|purge}" >&2; exit 2 ;;
esac
