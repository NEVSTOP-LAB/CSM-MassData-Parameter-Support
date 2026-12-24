#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
source_dir="${1-core}"
if [[ -z "$source_dir" || ! -f "$source_dir/CMakeLists.txt" ]]; then
  echo "Expected a NILRT CMake source directory, got: $source_dir" >&2
  exit 1
fi

workdir="$(mktemp -d)"
trap 'rm -rf -- "$workdir"' EXIT

archive="$workdir/nilrt-2017.tar.bz2"
curl --fail --location --retry 2 --max-time 180 --proto '=https' --proto-redir '=https' \
  --output "$archive" \
  'https://download.ni.com/support/softlib/labview/labview_rt/2017/Linux%20Toolchains/win32/oecore-i686-core2-64-toolchain-5.0.tar.bz2'
printf '%s  %s\n' 57eb8bc613cad9b34fc377860ee472999a92b7fd1d76bc100fe78a38ac8133ac "$archive" | sha256sum --check

members="$workdir/nilrt-2017-members"
tar -tjf "$archive" > "$members"
mapfile -t roots < <(grep -E '(^|/)sysroots/core2-64-nilrt-linux/$' "$members")
if [[ ${#roots[@]} != 1 ]]; then
  echo 'Expected exactly one 2017 NILRT target sysroot in the SDK.' >&2
  exit 1
fi
extracted="$workdir/nilrt-2017"
mkdir "$extracted"
tar -xjf "$archive" -C "$extracted" "${roots[0]}"
sysroot="$(realpath "$extracted/${roots[0]}")"
if [[ ! -f "$sysroot/usr/include/features.h" ]]; then
  echo 'The extracted NILRT sysroot is missing usr/include/features.h.' >&2
  exit 1
fi

mapfile -t startup_objects < <(find "$sysroot" -name crti.o)
if [[ ${#startup_objects[@]} != 1 ]]; then
  echo 'Expected exactly one target crti.o in the NILRT sysroot.' >&2
  exit 1
fi
crt_dir="$(dirname "${startup_objects[0]}")"
gcc=/usr/bin/gcc
"$gcc" --version
if [[ "$("$gcc" --sysroot="$sysroot" "-B$crt_dir/" -print-file-name=crti.o)" != "${startup_objects[0]}" ]]; then
  echo 'GCC did not select the NILRT startup object.' >&2
  exit 1
fi
cmake -S "$source_dir" -B "$workdir/build" -G Ninja \
  -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
  "-DCMAKE_C_COMPILER=$gcc" "-DCMAKE_SYSROOT=$sysroot" \
  "-DCMAKE_C_FLAGS=-B$crt_dir/" -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-t \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCSM_BUILD_FEATURE_EXAMPLE=OFF
cmake --build "$workdir/build" --parallel --verbose | tee "$workdir/nilrt-link.log"
if ! grep -F "$sysroot/" "$workdir/nilrt-link.log" | grep -E '/libc\.so\.6$'; then
  echo 'The shared library link did not show libc.so.6 from the NILRT sysroot.' >&2
  exit 1
fi
cmake --install "$workdir/build" --prefix "$workdir/install"

candidate="$workdir/candidate"
mkdir "$candidate"
prefix="$workdir/install/linux64/libcsm_massdata.x64.so"
cp -L "$prefix" "$prefix.1" "$candidate/"
lib="$candidate/libcsm_massdata.x64.so"
cmp "$lib" "$lib.1"
header="$(readelf -h "$lib")"
grep -E 'Class:[[:space:]]+ELF64$' <<< "$header"
grep -E 'Type:[[:space:]]+DYN([[:space:]]|$)' <<< "$header"
grep -E 'Machine:[[:space:]]+Advanced Micro Devices X86-64$' <<< "$header"
dynamic="$(readelf -d "$lib")"
grep -E '\(SONAME\).*\[libcsm_massdata\.x64\.so\.1\]' <<< "$dynamic"
bash "$script_dir/check_linux_glibc.sh" 2.17 "$lib"
bash "$script_dir/check_linux_runtime_deps.sh" "$lib"
docker run --rm -v "$candidate:/candidate:ro" \
  quay.io/pypa/manylinux2014_x86_64 \
  /opt/python/cp311-cp311/bin/python -c '
import ctypes
import os
lib = ctypes.CDLL("/candidate/libcsm_massdata.x64.so", mode=os.RTLD_NOW)
lib.CSM_ConvertMassDataToArgument
lib.CSM_ConvertArgumentToMassData
lib.CSM_MassDataGetAbiVersion.restype = ctypes.c_uint32
print("Loaded NILRT candidate; C ABI version:", lib.CSM_MassDataGetAbiVersion())
'

mkdir -p package/include package/nilinuxrt64
cp "$workdir/install/include/csm_massdata.h" package/include/
cp "$lib" "$lib.1" package/nilinuxrt64/
