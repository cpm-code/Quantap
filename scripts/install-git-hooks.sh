#!/usr/bin/env bash
# Point this clone at repo-tracked hooks under .githooks/ (pre-commit formats
# staged Native C/C++ and Swift; commit-msg and pre-push enforce fail-closed
# privacy preflight, cpm-only identity, zero trailers, and SSH commit
# signatures before push). Run once after clone.
set -euo pipefail
cd "$(dirname "$0")/.."
git config core.hooksPath .githooks
echo "core.hooksPath=.githooks (pre-commit format + commit-msg + pre-push privacy/identity gates active)"
