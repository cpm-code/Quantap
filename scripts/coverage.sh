#!/bin/bash
# Code coverage, ThreadSanitizer, and leaks tooling for Quantap.
# Usage: ./scripts/coverage.sh [--native] [--swift] [--tsan] [--leaks]
set -euo pipefail
cd "$(dirname "$0")/.."

DO_NATIVE=0
DO_SWIFT=0
DO_TSAN=0
DO_LEAKS=0

if [[ "$#" -eq 0 ]]; then
  DO_NATIVE=1
fi

for arg in "$@"; do
  case "$arg" in
    --native) DO_NATIVE=1 ;;
    --swift) DO_SWIFT=1 ;;
    --tsan) DO_TSAN=1 ;;
    --leaks) DO_LEAKS=1 ;;
    -h|--help)
      echo "Usage: $0 [--native] [--swift] [--tsan] [--leaks]"
      exit 0
      ;;
    *)
      echo "error: unknown flag '$arg'" >&2
      echo "Usage: $0 [--native] [--swift] [--tsan] [--leaks]" >&2
      exit 2
      ;;
  esac
done

if [[ "$DO_NATIVE" -eq 1 ]]; then
  COV_DIR="$PWD/build/native-cpp-tests-cov"
  mkdir -p "$COV_DIR"
  rm -f "$COV_DIR"/*.profraw "$COV_DIR"/*.profdata
  echo "---- coverage: native C++ (--skip-deadline) ----"
  QUANTAP_NATIVE_COV=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip ./scripts/run-native-cpp-tests.sh
  shopt -s nullglob
  _profraw=("$COV_DIR"/profraw-*.profraw)
  shopt -u nullglob
  if [[ "${#_profraw[@]}" -eq 0 ]]; then
    echo "error: no profraw files generated in $COV_DIR" >&2
    exit 1
  fi
  xcrun llvm-profdata merge -sparse "${_profraw[@]}" -o "$COV_DIR/native.profdata"
  xcrun llvm-cov report "$COV_DIR/quantap-native-cpp-tests" \
    -instr-profile="$COV_DIR/native.profdata" \
    --ignore-filename-regex='NativeTests/'
fi

if [[ "$DO_SWIFT" -eq 1 ]]; then
  RESULT_BUNDLE="$PWD/build/coverage-swift.xcresult"
  rm -rf "$RESULT_BUNDLE"
  echo "---- coverage: Swift (xcodebuild -enableCodeCoverage YES) ----"
  xcodebuild test -project Quantap.xcodeproj -scheme Quantap -enableCodeCoverage YES -resultBundlePath "$RESULT_BUNDLE"
  xcrun xccov view --report --only-targets "$RESULT_BUNDLE"
fi

if [[ "$DO_TSAN" -eq 1 ]]; then
  echo "---- tsan: native C++ (--skip-deadline) ----"
  QUANTAP_NATIVE_TSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip ./scripts/run-native-cpp-tests.sh
fi

if [[ "$DO_LEAKS" -eq 1 ]]; then
  echo "---- leaks: native C++ (--skip-deadline) ----"
  QUANTAP_NATIVE_BUILD_ONLY=1 ./scripts/run-native-cpp-tests.sh
  QUANTAP_NATIVE_DEADLINE_PHASE=skip leaks --atExit -- ./build/native-cpp-tests/quantap-native-cpp-tests
fi
