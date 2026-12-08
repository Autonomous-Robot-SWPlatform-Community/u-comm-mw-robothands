#!/usr/bin/env bash
# export.sh — 빌드 산출물을 RTWORKS 파티션 lib/microros/로 복사
# 파티션 CMake는 lib/<name>/의 *.a를 자동 링크한다 (헤더 include 경로는
# partition/config/pre_include.cmake에서 lib/microros/include를 추가해야 함).
# 주의: 이 디렉토리에 .c 소스가 섞이면 파티션 빌드가 거부한다.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/install"
RTWORKS_DIR="$(cd "$HERE/.." && pwd)"
[ -f "$RTWORKS_DIR/env.local" ] && . "$RTWORKS_DIR/env.local"
DST="${PARTITION_DIR:-${RTWORKS_ROOT:-$RTWORKS_DIR/rtworks2}/partition}/lib/microros"

[ -f "$SRC/libmicroros.a" ] || { echo "[ERROR] $SRC/libmicroros.a 없음 — ./build.sh 먼저" >&2; exit 1; }

mkdir -p "$DST"
rsync -a --delete "$SRC/" "$DST/"
echo "exported to $DST:"
ls -la "$DST"
