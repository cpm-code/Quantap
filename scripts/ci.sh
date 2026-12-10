#!/bin/bash
# Usage: ./scripts/ci.sh [--coverage]
set -euo pipefail
cd "$(dirname "$0")/.."

coverage=0
for arg in "$@"; do
  case "$arg" in
    --coverage) coverage=1 ;;
    -h|--help)
      echo "Usage: ./scripts/ci.sh [--coverage]"
      exit 0
      ;;
    *)
      echo "error: unknown flag '$arg'" >&2
      echo "Usage: ./scripts/ci.sh [--coverage]" >&2
      exit 2
      ;;
  esac
done

./scripts/coverage.sh --tsan
./scripts/coverage.sh --leaks
if [[ "$coverage" -eq 1 ]]; then
  ./scripts/coverage.sh --native
fi
./scripts/test.sh
