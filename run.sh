#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "$0")" && pwd)"
cmake -S "$root" -B "$root/build"
cmake --build "$root/build" --target vke-editor vke-cli -j"$(nproc)"
exec "$root/build/vke-editor" "$@"
