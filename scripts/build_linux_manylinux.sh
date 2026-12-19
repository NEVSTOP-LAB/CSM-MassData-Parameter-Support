#!/usr/bin/env bash
set -euo pipefail

lib_dir="${CSM_LIB_DIR:?CSM_LIB_DIR is required}"
arch_tag="${CSM_ARCH_TAG:?CSM_ARCH_TAG is required}"
python="${CSM_PYTHON:-/opt/python/cp311-cp311/bin/python3}"
build_dir="${CSM_BUILD_DIR:-build/core-manylinux}"
install_dir="${CSM_INSTALL_DIR:-build/core-manylinux-install}"
glibc_baseline="${CSM_GLIBC_BASELINE:-2.17}"

cleanup() {
  if [ -n "${HOST_UID:-}" ] && [ -n "${HOST_GID:-}" ]; then
    for path in build package; do
      if [ -e "$path" ]; then
        chown -R "$HOST_UID:$HOST_GID" "$path" 2>/dev/null || true
      fi
    done
  fi
}
trap cleanup EXIT

cmake -S core -B "$build_dir" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON \
  -DCSM_BUILD_FEATURE_EXAMPLE=ON \
  -DPython3_EXECUTABLE="$python"

cmake --build "$build_dir" --parallel

ctest --test-dir "$build_dir" \
  -R '^(core_behavior|native_cpp|example_feature|multiple_libraries_native)$' \
  --output-on-failure
ctest --test-dir "$build_dir" -R '^multiple_libraries$' --output-on-failure

cmake --install "$build_dir" --prefix "$install_dir"

mkdir -p package/include "package/$lib_dir"
cp "$install_dir/include/csm_massdata.h" package/include/
cp -L "$install_dir/linux64/libcsm_massdata.$arch_tag.so" "package/$lib_dir/"
cp -L "$install_dir/linux64/libcsm_massdata.$arch_tag.so.1" "package/$lib_dir/"

bash scripts/check_linux_glibc.sh "$glibc_baseline" \
  "package/$lib_dir/libcsm_massdata.$arch_tag.so" \
  "package/$lib_dir/libcsm_massdata.$arch_tag.so.1"
