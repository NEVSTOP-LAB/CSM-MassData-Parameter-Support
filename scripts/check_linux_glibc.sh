#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "usage: $0 <max-glibc-version> <shared-library>..." >&2
  exit 2
fi

limit="${1#GLIBC_}"
shift

collect_versions() {
  local library="$1"
  if command -v readelf >/dev/null 2>&1; then
    readelf --version-info "$library"
  elif command -v objdump >/dev/null 2>&1; then
    objdump -T "$library"
  else
    echo "neither readelf nor objdump is available" >&2
    exit 1
  fi
}

status=0
for library in "$@"; do
  if [ ! -f "$library" ]; then
    echo "missing shared library: $library" >&2
    exit 1
  fi
  versions="$(collect_versions "$library" | grep -o 'GLIBC_[0-9][0-9.]*' | sed 's/^GLIBC_//' | sort -uV || true)"
  if [ -z "$versions" ]; then
    echo "no GLIBC symbol versions found: $library" >&2
    exit 1
  fi
  maximum="$(printf '%s\n' "$versions" | tail -n 1)"
  highest="$(printf '%s\n' "$limit" "$maximum" | sort -V | tail -n 1)"
  printf '%s: max GLIBC_%s (baseline GLIBC_%s)\n' "$library" "$maximum" "$limit"
  if [ "$highest" != "$limit" ]; then
    echo "ERROR: $library requires GLIBC_$maximum, exceeding GLIBC_$limit" >&2
    status=1
  fi
done

exit "$status"
