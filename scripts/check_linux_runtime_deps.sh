#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -eq 0 ]; then
  echo "usage: $0 <shared-library>..." >&2
  exit 2
fi

for library in "$@"; do
  echo "Dependencies: $library"
  dynamic="$(readelf -d "$library")"
  dependencies="$(printf '%s\n' "$dynamic" | sed -n 's/.*(NEEDED).*\[\([^]]*\)\].*/\1/p')"
  if [ -z "$dependencies" ]; then
    echo "No dynamic dependencies found: $library" >&2
    exit 1
  fi
  while IFS= read -r dependency; do
    echo "  $dependency"
    case "$dependency" in
      libc.so.6|libm.so.6|libpthread.so.0|librt.so.1|libdl.so.2) ;;
      *) echo "Unexpected runtime dependency: $dependency" >&2; exit 1 ;;
    esac
  done <<< "$dependencies"
done