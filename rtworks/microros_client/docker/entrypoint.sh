#!/bin/bash
# libmicroros.a 빌드 파이프라인 (컨테이너 내부)
#
# 마운트 규약 (build.sh가 설정):
#   /opt/toolchain  (ro) RTWORKS arm-none-eabi 툴체인 (파티션 빌드와 동일)
#   /mnt/ws              작업공간(영속): dev_ws/ mcu_ws/ 가 여기 생김
#   /mnt/config     (ro) repos/ config/ patches/ (microros_client 리포 루트)
#   /mnt/output          산출물: libmicroros.a, include/, BUILD_MANIFEST.txt
set -eo pipefail

source /opt/ros/humble/setup.bash

WS="/mnt/ws"
CFG="/mnt/config"
OUT="/mnt/output"
TOOLCHAIN_FILE="$CFG/config/toolchain.cmake"
COLCON_META="$CFG/config/colcon.meta"

# ── 소스 준비: 핀된 .repos로 vcs import + 명시적 패치 적용 ──────────────
init_dev_ws() {
  local dev_ws="$WS/dev_ws"
  if [ -d "$dev_ws/install" ]; then
    echo "[init] dev_ws already built, skipping"
    return 0
  fi
  echo "[init] dev_ws: vcs import (ament tooling)"
  mkdir -p "$dev_ws"
  pushd "$dev_ws" >/dev/null
  vcs import --input "$CFG/repos/dev_ws.repos" --skip-existing .
  colcon build
  popd >/dev/null
}

init_mcu_ws() {
  local mcu_ws="$WS/mcu_ws"
  if [ -d "$mcu_ws/uros" ]; then
    echo "[init] mcu_ws sources already present, skipping import"
  else
    echo "[init] mcu_ws: vcs import (micro-ROS sources, pinned SHAs)"
    mkdir -p "$mcu_ws"
    pushd "$mcu_ws" >/dev/null
    vcs import --input "$CFG/repos/mcu_ws.repos" --skip-existing .
    popd >/dev/null

    # 빌드 제외 패키지 (구 빌드에서 검증된 목록)
    touch "$mcu_ws/ros2/rcl_logging/rcl_logging_spdlog/COLCON_IGNORE"
    touch "$mcu_ws/ros2/rcl/COLCON_IGNORE"                      # uros/rcl 사용
    touch "$mcu_ws/ros2/rosidl/rosidl_typesupport_introspection_cpp/COLCON_IGNORE"
    touch "$mcu_ws/ros2/rcpputils/COLCON_IGNORE"
    touch "$mcu_ws/uros/rcl/rcl_yaml_param_parser/COLCON_IGNORE"
    touch "$mcu_ws/uros/rclc/rclc_examples/COLCON_IGNORE"
  fi

  # 커스텀 메시지 패키지 편입 (msgs/* → mcu_ws/uros/, 매번 동기화)
  shopt -s nullglob
  for m in "$CFG"/msgs/*/; do
    name=$(basename "$m")
    echo "[init] custom msgs package: $name"
    rm -rf "$WS/mcu_ws/uros/$name"
    cp -r "$m" "$WS/mcu_ws/uros/$name"
  done
  shopt -u nullglob

  # 패치 시리즈 적용 (idempotent: 이미 적용된 패치는 건너뜀)
  shopt -s nullglob
  for p in "$CFG"/patches/*.patch; do
    echo "[init] applying patch: $(basename "$p")"
    if patch -p1 -d "$WS/mcu_ws" --dry-run --forward -s <"$p" >/dev/null 2>&1; then
      patch -p1 -d "$WS/mcu_ws" --forward <"$p"
    else
      echo "[init]   (already applied or not applicable — skipped)"
    fi
  done
  shopt -u nullglob
}

# ── 크로스 빌드 ─────────────────────────────────────────────────────────
build_firmware() {
  local mcu_ws="$WS/mcu_ws"
  [ -d "$mcu_ws" ] || { echo "[ERROR] mcu_ws not found — run init"; exit 1; }

  echo "[build] cleaning host ROS 2 paths for cross-compilation"
  if [ -n "${AMENT_PREFIX_PATH:-}" ]; then
    PREFIXES_TO_CLEAN="$AMENT_PREFIX_PATH"
    clean_path() {
      echo "$(echo "$1" | tr ':' '\n' | \
        grep -v -E "($(echo "$PREFIXES_TO_CLEAN" | sed 's/:/|/g'))" | \
        tr '\n' ':' | sed 's/:$//')"
    }
    [ -n "${LD_LIBRARY_PATH:-}" ] && { LD_LIBRARY_PATH=$(clean_path "$LD_LIBRARY_PATH"); [ -z "$LD_LIBRARY_PATH" ] && unset LD_LIBRARY_PATH; }
    [ -n "${CMAKE_PREFIX_PATH:-}" ] && { CMAKE_PREFIX_PATH=$(clean_path "$CMAKE_PREFIX_PATH"); [ -z "$CMAKE_PREFIX_PATH" ] && unset CMAKE_PREFIX_PATH; }
    [ -n "${PYTHONPATH:-}" ] && { PYTHONPATH=$(clean_path "$PYTHONPATH"); [ -z "$PYTHONPATH" ] && unset PYTHONPATH; }
    export PATH=$(clean_path "$PATH")
    unset AMENT_PREFIX_PATH COLCON_PREFIX_PATH
  fi

  # dev_ws 툴링 복구 (local_setup만 — setup.bash는 호스트 경로를 다시 끌어옴)
  if [ -f "$WS/dev_ws/install/local_setup.bash" ]; then
    set +o nounset
    source "$WS/dev_ws/install/local_setup.bash"
    set -o nounset
  fi

  echo "[build] colcon cross-build (toolchain: $TOOLCHAIN_FILE)"
  pushd "$mcu_ws" >/dev/null
  rm -rf build install log
  colcon build \
    --merge-install \
    --packages-ignore-regex=.*_cpp \
    --metas "$COLCON_META" \
    --cmake-args \
    "--no-warn-unused-cli" \
    -DCMAKE_POSITION_INDEPENDENT_CODE:BOOL=OFF \
    -DTHIRDPARTY=ON \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_TESTING=OFF \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE"
  popd >/dev/null
}

# ── 병합 + 헤더 평탄화 + 산출물/manifest ────────────────────────────────
extract_artifacts() {
  local mcu_ws="$WS/mcu_ws"
  local merge_dir="$WS/.merge"
  echo "[extract] merging per-package archives into libmicroros.a"
  rm -rf "$merge_dir"; mkdir -p "$merge_dir"

  local manifest="$OUT/BUILD_MANIFEST.txt"
  mkdir -p "$OUT/include"
  {
    echo "# libmicroros.a build manifest — $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# toolchain: $(/opt/toolchain/bin/arm-none-eabi-gcc --version | head -1)"
    echo ""
    echo "## constituent archives"
  } > "$manifest"

  pushd "$merge_dir" >/dev/null
  for file in $(find "$mcu_ws/install/lib/" -maxdepth 1 -name '*.a' | sort); do
    printf '%-60s %8d bytes\n' "$(basename "$file")" "$(stat -c%s "$file")" >> "$manifest"
    folder=$(basename "$file" .a)
    mkdir -p "$folder"; cd "$folder"; ar x "$file"
    for f in *; do mv "$f" "../${folder}-${f}"; done
    cd ..; rm -rf "$folder"
  done
  ar rc libmicroros.a $(ls *.o *.obj 2>/dev/null)
  ranlib libmicroros.a
  cp libmicroros.a "$OUT/"
  popd >/dev/null

  echo "[extract] collecting + flattening headers"
  rm -rf "$OUT/include"; cp -R "$mcu_ws/install/include" "$OUT/"
  find "$OUT/include" -type f -not -name "*.h" -not -name "*.hpp" -delete 2>/dev/null || true
  find "$OUT/include" -type d -empty -delete 2>/dev/null || true
  pushd "$mcu_ws" >/dev/null
  for var in $(colcon list | awk '{print $1}'); do
    if [ -d "$OUT/include/${var}/${var}" ]; then
      cp -a "$OUT/include/${var}/${var}/." "$OUT/include/${var}/"
      rm -rf "$OUT/include/${var}/${var}"
    fi
  done
  popd >/dev/null

  {
    echo ""
    echo "## exact source revisions (vcs export)"
    (cd "$mcu_ws" && vcs export --exact 2>/dev/null || echo "(vcs export failed)")
    echo ""
    echo "## applied patches"
    ls "$CFG"/patches/*.patch 2>/dev/null | xargs -rn1 basename || echo "(none)"
  } >> "$manifest"

  rm -rf "$merge_dir"
  echo "[extract] done:"
  echo "  libmicroros.a : $(du -h "$OUT/libmicroros.a" | cut -f1)"
  echo "  headers       : $(find "$OUT/include" -name '*.h' | wc -l)"
  /opt/toolchain/bin/arm-none-eabi-readelf -h "$OUT/libmicroros.a" 2>/dev/null | head -5 || true
}

case "${1:-build}" in
  init)       init_dev_ws; init_mcu_ws ;;
  build)      init_dev_ws; init_mcu_ws; build_firmware; extract_artifacts ;;
  build-only) init_mcu_ws; build_firmware; extract_artifacts ;;
  extract)    extract_artifacts ;;
  shell)      exec /bin/bash ;;
  *) echo "Usage: <init|build|build-only|extract|shell>"; exit 1 ;;
esac
