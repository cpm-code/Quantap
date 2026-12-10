#!/bin/bash
# Report-only unused-declaration scan (Periphery).
# Findings, a missing binary, and a scan error are printed and saved.
# The process exit is always 0 so this cannot fail CI.
# CI sets PERIPHERY_REPORT and uploads that file.
set -u
cd "$(dirname "$0")/.."
out="${PERIPHERY_REPORT:-/tmp/periphery-report.txt}"
mkdir -p "$(dirname "$out")"
{
  echo "periphery: report-only (findings do not fail CI)"
  if ! command -v periphery >/dev/null 2>&1; then
    echo "periphery: binary not on PATH; scan skipped"
  else
    periphery version || true
    # After a test.sh build, skip a second Quantap compile and reuse
    # the same derived data (DERIVED_DATA, default build/DerivedData-ci).
    derived="${DERIVED_DATA:-$PWD/build/DerivedData-ci}"
    set +e
    if [[ "${QUANTAP_PERIPHERY_SKIP_BUILD:-0}" == "1" ]]; then
      echo "periphery: --skip-build derivedDataPath=${derived}"
      periphery scan \
        --project Quantap.xcodeproj \
        --schemes Quantap \
        --format xcode \
        --skip-build \
        -- \
        -derivedDataPath "$derived" \
        CODE_SIGNING_ALLOWED=NO \
        CODE_SIGNING_REQUIRED=NO \
        CODE_SIGN_IDENTITY=-
    else
      periphery scan \
        --project Quantap.xcodeproj \
        --schemes Quantap \
        --format xcode \
        -- \
        CODE_SIGNING_ALLOWED=NO \
        CODE_SIGNING_REQUIRED=NO \
        CODE_SIGN_IDENTITY=-
    fi
    status=$?
    set -e
    echo "periphery: scan exit ${status} (ignored)"
  fi
} >"$out" 2>&1
cat "$out"
exit 0
