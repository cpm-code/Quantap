#!/bin/bash
# Build each Quantap/Audio/Native/<Domain> into an independent static archive.
set -euo pipefail
cd "$(dirname "$0")/.."

# shellcheck source=lib/macos-sdk.sh
source "$(dirname "$0")/lib/macos-sdk.sh"
SDK="$(resolve_macos_sdk)"
CXX="${CXX:-$(xcrun --find clang++)}"
CC="${CC:-$(xcrun --find clang)}"
OUT="build/native-modules"
rm -rf "$OUT"
mkdir -p "$OUT"

INC=(
  -IQuantap/Audio/Native
  -IQuantap/Audio/Native/Control
  -IQuantap/Audio/Native/DSP
  -IQuantap/Audio/Native/File
  -IQuantap/Audio/Native/Grid
  -IQuantap/Audio/Native/HAL
  -IQuantap/Audio/Native/Host
  -IQuantap/Audio/Native/Network
  -IQuantap/Audio/Native/SourceToSink
  -IQuantap/Audio/Native/Spectrum
  -IQuantap/Audio/Native/Support
  -IQuantap/Audio/Native/Tap
  -IQuantap/Audio/Native/ThirdParty
)

MANIFEST_OUT="$(python3 -c '
import json, subprocess, sys
m = json.loads(subprocess.check_output([sys.executable, "scripts/native-build-manifest.py"]))
print(m["cxx_std"])
print(" ".join(m["subdirs"]))
print(" ".join(m["objcxx_files"]))
')"
CXX_STD="$(echo "$MANIFEST_OUT" | sed -n '1p')"
read -ra DOMAINS <<< "$(echo "$MANIFEST_OUT" | sed -n '2p')"
OBJCXX_FILES=" $(echo "$MANIFEST_OUT" | sed -n '3p') "
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"

for dom in "${DOMAINS[@]}"; do
  dir="Quantap/Audio/Native/$dom"
  objdir="$OUT/$dom"
  mkdir -p "$objdir"
  objs=()
  pids=()
  while IFS= read -r src; do
    base="$(basename "$src")"
    obj="$objdir/${base%.*}.o"
    objs+=("$obj")
    if [[ "$src" == *.c ]]; then
      "$CC" -std=gnu23 -O2 -isysroot "$SDK" "${INC[@]}" -c "$src" -o "$obj" &
    elif [[ "$OBJCXX_FILES" == *" $base "* ]]; then
      "$CXX" -std="$CXX_STD" -O2 -fno-fast-math -x objective-c++ -fobjc-arc -isysroot "$SDK" "${INC[@]}" -Wno-nonnull -c "$src" -o "$obj" &
    else
      "$CXX" -std="$CXX_STD" -O2 -fno-fast-math -isysroot "$SDK" "${INC[@]}" -Wno-nonnull -c "$src" -o "$obj" &
    fi
    pids+=("$!")
    if [[ "${#pids[@]}" -ge "$JOBS" ]]; then
      wait "${pids[0]}"
      pids=("${pids[@]:1}")
    fi
  done < <(find "$dir" -maxdepth 1 \( -name '*.cpp' -o -name '*.c' \) | LC_ALL=C sort)
  for pid in "${pids[@]+"${pids[@]}"}"; do
    wait "$pid"
  done
  archive="$OUT/libquantap_${dom}.a"
  ar rcs "$archive" "${objs[@]}"
  echo "built $archive (${#objs[@]} objects)"
done
