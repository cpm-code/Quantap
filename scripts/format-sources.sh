#!/bin/bash
# Format Quantap sources in place (clang-format + swiftformat).
#
#   scripts/format-sources.sh                 # Native C/C++ and app/test Swift
#   scripts/format-sources.sh --cxx           # Quantap/Audio/Native only
#   scripts/format-sources.sh --swift         # Quantap and QuantapTests Swift
#   scripts/format-sources.sh --require-clean # after formatting, exit 1 if the
#                                             # tree diff changed (commit the result)
#   scripts/format-sources.sh path...         # those files only
#
# CI keeps the dry-run / --lint gates. This script is the local rewrite.
set -euo pipefail
cd "$(dirname "$0")/.."

mode=all
require_clean=0
files=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    --cxx) mode=cxx ;;
    --swift) mode=swift ;;
    --require-clean) require_clean=1 ;;
    --) shift; files+=("$@"); break ;;
    -*) echo "error: unknown option $1" >&2; exit 2 ;;
    *) files+=("$1") ;;
  esac
  shift
done
if [[ ${#files[@]} -gt 0 ]]; then
  mode=files
fi

cxx_files=()
swift_files=()

add_cxx() {
  case "$1" in
    Quantap/Audio/Native/*.c|Quantap/Audio/Native/*.cpp|Quantap/Audio/Native/*.h|Quantap/Audio/Native/*.hpp)
      cxx_files+=("$1")
      ;;
  esac
}

add_swift() {
  case "$1" in
    Quantap/*.swift|QuantapTests/*.swift)
      swift_files+=("$1")
      ;;
  esac
}

if [[ "$mode" == files ]]; then
  for path in "${files[@]}"; do
    [[ -f "$path" ]] || continue
    add_cxx "$path"
    add_swift "$path"
  done
else
  if [[ "$mode" == all || "$mode" == cxx ]]; then
    while IFS= read -r -d '' path; do
      cxx_files+=("$path")
    done < <(find Quantap/Audio/Native -path Quantap/Audio/Native/ThirdParty -prune -o -type f \( -name '*.c' -o -name '*.cpp' -o -name '*.h' -o -name '*.hpp' \) -print0)
  fi
  if [[ "$mode" == all || "$mode" == swift ]]; then
    while IFS= read -r -d '' path; do
      swift_files+=("$path")
    done < <(find Quantap QuantapTests -type f -name '*.swift' -print0)
  fi
fi

diff_hash() {
  git diff -- "$@" | shasum -a 256 | awk '{print $1}'
}

before=""
if [[ "$require_clean" -eq 1 ]]; then
  before="$(diff_hash Quantap QuantapTests)"
fi

if [[ ${#cxx_files[@]} -gt 0 ]]; then
  if ! command -v clang-format >/dev/null 2>&1; then
    echo "error: clang-format not on PATH — brew install clang-format" >&2
    exit 1
  fi
  printf '%s\0' "${cxx_files[@]}" | xargs -0 clang-format -i -style=file
  echo "clang-format: ${#cxx_files[@]} file(s)"
fi

if [[ ${#swift_files[@]} -gt 0 ]]; then
  if ! command -v swiftformat >/dev/null 2>&1; then
    echo "error: swiftformat not on PATH — brew install swiftformat" >&2
    exit 1
  fi
  swiftformat --config .swiftformat "${swift_files[@]}"
  echo "swiftformat: ${#swift_files[@]} file(s)"
fi

if [[ "$require_clean" -eq 1 ]]; then
  after="$(diff_hash Quantap QuantapTests)"
  if [[ "$before" != "$after" ]]; then
    echo "format-sources: wrote changes; commit the formatted files" >&2
    git diff --stat -- Quantap QuantapTests >&2
    exit 1
  fi
fi
