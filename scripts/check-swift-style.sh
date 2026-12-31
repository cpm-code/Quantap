#!/bin/bash
# SwiftLint + SwiftFormat gate for./scripts/test.sh (CI and local Mac).
# SwiftLint --strict: warnings are errors (one style, fail-on-warning).
# Install: brew install swiftlint swiftformat
# Local runs format Swift in place first (scripts/format-sources.sh).
# CI stays --lint so an unformatted commit still fails.
set -euo pipefail
cd "$(dirname "$0")/.."

ensure_tools() {
  if command -v swiftformat >/dev/null 2>&1 && command -v swiftlint >/dev/null 2>&1; then
    return 0
  fi
  if [[ -n "${CI:-}${GITHUB_ACTIONS:-}" ]] && command -v brew >/dev/null 2>&1; then
    echo "swift-style: installing swiftlint + swiftformat via Homebrew (CI)"
    brew install swiftlint swiftformat
    return 0
  fi
  echo "error: swiftlint/swiftformat not on PATH — brew install swiftlint swiftformat" >&2
  exit 1
}

ensure_tools
command -v swiftformat >/dev/null 2>&1 || { echo "error: swiftformat missing after install" >&2; exit 1; }
command -v swiftlint >/dev/null 2>&1 || { echo "error: swiftlint missing after install" >&2; exit 1; }

echo "swiftformat $(swiftformat --version 2>/dev/null | head -1)"
if [[ -z "${CI:-}${GITHUB_ACTIONS:-}" && "${QUANTAP_FORMAT_CHECK_ONLY:-0}" != "1" ]]; then
  ./scripts/format-sources.sh --swift --require-clean
fi
swiftformat Quantap QuantapCore QuantapTests QuantapCoreTests --lint --config .swiftformat

echo "swiftlint $(swiftlint version 2>/dev/null | head -1)"
swiftlint lint --config .swiftlint.yml --strict --quiet
