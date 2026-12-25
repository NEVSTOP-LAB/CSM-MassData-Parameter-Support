#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

if [[ $# -ne 1 || ! -f "$1" ]]; then
  echo "usage: $0 <NILRT CMake toolchain file>" >&2
  exit 2
fi

workdir="$(mktemp -d)"
trap 'rm -rf -- "$workdir"' EXIT

cmake -S core -B "$workdir/build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$1" -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF -DCSM_BUILD_FEATURE_EXAMPLE=OFF
cmake --build "$workdir/build" --parallel
cmake --install "$workdir/build" --prefix "$workdir/install"

candidate="$workdir/candidate"
mkdir "$candidate"
source="$workdir/install/linux64/libcsm_massdata.x64.so"
cp -L "$source" "$source.1" "$candidate/"
lib="$candidate/libcsm_massdata.x64.so"
cmp "$lib" "$lib.1"
header="$(readelf -h "$lib")"
grep -E 'Class:[[:space:]]+ELF64$' <<< "$header"
grep -E 'Type:[[:space:]]+DYN([[:space:]]|$)' <<< "$header"
grep -E 'Machine:[[:space:]]+Advanced Micro Devices X86-64$' <<< "$header"
dynamic="$(readelf -d "$lib")"
grep -E '\(SONAME\).*\[libcsm_massdata\.x64\.so\.1\]' <<< "$dynamic"
bash scripts/check_linux_glibc.sh 2.17 "$lib"
bash scripts/check_linux_runtime_deps.sh "$lib"
docker run --rm -v "$candidate:/candidate:ro" \
  quay.io/pypa/manylinux2014_x86_64 /opt/python/cp311-cp311/bin/python -c '
import ctypes
import os

assert os.confstr("CS_GNU_LIBC_VERSION") == "glibc 2.17"
lib = ctypes.CDLL("/candidate/libcsm_massdata.x64.so", mode=os.RTLD_NOW)
lib.CSM_ConvertMassDataToArgument
lib.CSM_ConvertArgumentToMassData
lib.CSM_MassDataGetAbiVersion.restype = ctypes.c_uint32
assert lib.CSM_MassDataGetAbiVersion() == 2
print("Loaded NILRT MassData; C ABI version: 2")
'

mkdir -p package/include package/nilinuxrt64
cp "$workdir/install/include/csm_massdata.h" package/include/
cp "$lib" "$lib.1" package/nilinuxrt64/
