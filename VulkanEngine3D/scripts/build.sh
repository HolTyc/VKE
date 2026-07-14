#!/usr/bin/env bash
# Configure and build VKE from any working directory.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${VKE_BUILD_DIR:-$ROOT/build}"
BUILD_TYPE="${VKE_BUILD_TYPE:-Release}"
JOBS="${VKE_JOBS:-$(nproc)}"

cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build "$BUILD_DIR" -j"$JOBS"
