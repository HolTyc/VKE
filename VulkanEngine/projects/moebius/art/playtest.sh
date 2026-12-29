#!/bin/sh
# Packages the game and lets it play itself, without a window. Usage:
#     art/playtest.sh <folder for pictures> [folder with vke-editor]
set -e
project=$(cd "$(dirname "$0")/.." && pwd); shots=${1:?folder}; engine=${2:-$project/../../../build}; out=$(mktemp -d)
mkdir -p "$shots"
"$engine/vke-editor" --package "$project" "$out" > "$out/log" 2>&1 || { cat "$out/log"; exit 1; }
MOEBIUS_AUTOPLAY="$shots" VKE_HEADLESS=1 timeout 110 "$out/Moebius/Moebius" 2>&1 | grep --line-buffered -v "screenshot written"
rm -rf "$out"
