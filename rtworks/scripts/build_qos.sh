#!/usr/bin/env bash
# build_qos.sh — micro-ROS pong QoS 모드를 빌드타임에 고정해 RTWORKS2를 빌드한다.
#
# 사용법:
#   build_qos.sh best_effort         # MICROROS_QOS_MODE=0 -> BEST_EFFORT
#   build_qos.sh reliable            # MICROROS_QOS_MODE=1 -> RELIABLE
#   build_qos.sh best_effort_async   # MICROROS_QOS_MODE=2 -> BEST_EFFORT_ASYNC
#   build_qos.sh reliable_async      # MICROROS_QOS_MODE=3 -> RELIABLE_ASYNC
#
# partition/src/microros/microros_app.c 가 MICROROS_QOS_MODE 매크로 하나로
# pong subscription의 reliability(BEST_EFFORT/RELIABLE)와 async(bool)를
# 컴파일타임에 고정한다(reliability와 async는 독립된 두 축). 이 스크립트는
#   1) partition/apply.sh 로 micro-ROS overlay를 RTWORKS2 partition 클론에 적용하고
#   2) builder/build_config.json 의 part[0].cmake_opt 에 그 매크로를 CMAKE_C_FLAGS로
#      주입한 뒤 builder/build.py 를 실행한다.
#
# 대시보드(dashboard/server.py)가 이 스크립트를 서브프로세스로 호출하므로
# 인자/출력/exit code 계약을 바꾸지 말 것:
#   - 인자: best_effort | reliable | best_effort_async | reliable_async
#     (그 외는 usage 출력 후 exit 2)
#   - 성공 시 stdout에 "[build_qos] DONE mode=<mode>" 와 산출물 절대경로들을 출력, exit 0
#   - 실패 시 stderr에 원인을 남기고 exit 1 (또는 인자 오류 시 exit 2)
#
# 환경변수 (rtworks/env.local 에서도 읽음):
#   RTWORKS_ROOT  RTWORKS2 클론 위치 (기본 rtworks/rtworks2)
#   BSP           기본 stm32mp157d-ev1
#   TFTP_DIR      지정 시 build_config.json 의 tftpdir 를 이 값으로 바꾼다
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
RTWORKS_DIR="$(cd "$HERE/.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
RTWORKS_ROOT="${RTWORKS_ROOT:-$RTWORKS_DIR/rtworks2}"
BSP="${BSP:-stm32mp157d-ev1}"
BUILDER="$RTWORKS_ROOT/builder"
PY="$BUILDER/venv/bin/python"
CONFIG="$BUILDER/build_config.json"

MODE="${1:-}"
case "$MODE" in
    best_effort)
        CMAKE_OPT="-DCMAKE_C_FLAGS='-DPARTITION=1 -DMICROROS_QOS_MODE=0'"
        ;;
    reliable)
        CMAKE_OPT="-DCMAKE_C_FLAGS='-DPARTITION=1 -DMICROROS_QOS_MODE=1'"
        ;;
    best_effort_async)
        CMAKE_OPT="-DCMAKE_C_FLAGS='-DPARTITION=1 -DMICROROS_QOS_MODE=2'"
        ;;
    reliable_async)
        CMAKE_OPT="-DCMAKE_C_FLAGS='-DPARTITION=1 -DMICROROS_QOS_MODE=3'"
        ;;
    *)
        echo "usage: $0 {best_effort|reliable|best_effort_async|reliable_async}" >&2
        exit 2
        ;;
esac

command -v jq >/dev/null || { echo "ERROR: jq 필요" >&2; exit 1; }

echo "[build_qos] mode=$MODE"
echo "[build_qos] stage=overlay — partition/apply.sh"
if ! bash "$RTWORKS_DIR/partition/apply.sh" "$RTWORKS_ROOT/partition"; then
    echo "[build_qos] FAILED stage=overlay mode=$MODE" >&2
    exit 1
fi

echo "[build_qos] stage=configure — cmake_opt -> ${CMAKE_OPT}"

if [ ! -f "$CONFIG" ]; then
    echo "ERROR: $CONFIG 없음 — rtworks-microros-build 스킬의 build.sh setup/init 먼저" >&2
    exit 1
fi

TMP="$(mktemp)"
if [ -n "${TFTP_DIR:-}" ]; then
    jq --arg opt "$CMAKE_OPT" --arg tftp "$TFTP_DIR" \
        '.part[0].cmake_opt = $opt | .tftpdir = $tftp' "$CONFIG" > "$TMP"
else
    jq --arg opt "$CMAKE_OPT" '.part[0].cmake_opt = $opt' "$CONFIG" > "$TMP"
fi
mv "$TMP" "$CONFIG"

cd "$BUILDER"

if [ ! -f build_config_result.json ]; then
    echo "[build_qos] stage=init — builder not initialized yet, running init.py"
    if ! "$PY" init.py -b "$BSP" -k ../kernel; then
        echo "[build_qos] FAILED stage=init mode=$MODE" >&2
        exit 1
    fi
fi

echo "[build_qos] stage=build — running build.py"
if ! "$PY" build.py --ignore-compare; then
    echo "[build_qos] FAILED stage=build mode=$MODE" >&2
    exit 1
fi

TFTPDIR="$(jq -r '.tftpdir' "$CONFIG")"
MERGED_IMG="$(jq -r '.merged_img' "$CONFIG")"
LSCRIPT_IMG="$(jq -r '.lscript_img' "$CONFIG")"

MERGED_PATH="$TFTPDIR/$MERGED_IMG"
LSCRIPT_PATH="$TFTPDIR/$LSCRIPT_IMG"

if [ ! -f "$MERGED_PATH" ] || [ ! -f "$LSCRIPT_PATH" ]; then
    echo "[build_qos] FAILED stage=verify — expected artifacts missing ($MERGED_PATH / $LSCRIPT_PATH)" >&2
    exit 1
fi

echo "[build_qos] stage=verify — artifacts present"
echo "[build_qos] DONE mode=$MODE"
echo "[build_qos] merged_img=$MERGED_PATH"
echo "[build_qos] lscript_img=$LSCRIPT_PATH"
exit 0
