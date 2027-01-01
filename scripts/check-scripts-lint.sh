#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."

shopt -s nullglob

if command -v shellcheck >/dev/null 2>&1; then
  shell_files=(scripts/*.sh scripts/lib/*.sh)
  if ((${#shell_files[@]} > 0)); then
    shellcheck -x -S warning "${shell_files[@]}"
    echo "check-scripts-lint: shellcheck OK (${#shell_files[@]} files)"
  fi
else
  echo "check-scripts-lint: shellcheck not installed; skipped"
fi

if command -v ruff >/dev/null 2>&1; then
  py_files=(scripts/*.py scripts/lib/*.py)
  if ((${#py_files[@]} > 0)); then
    ruff check "${py_files[@]}"
    echo "check-scripts-lint: ruff OK (${#py_files[@]} files)"
  fi
else
  echo "check-scripts-lint: ruff not installed; skipped"
fi

if command -v actionlint >/dev/null 2>&1; then
  wf_files=(.github/workflows/*.yml .github/workflows/*.yaml)
  if ((${#wf_files[@]} > 0)); then
    actionlint "${wf_files[@]}"
    echo "check-scripts-lint: actionlint OK (${#wf_files[@]} files)"
  fi
else
  echo "check-scripts-lint: actionlint not installed; skipped"
fi

./scripts/lib/ci-progress.sh --self-test
./scripts/test-load-schedule.sh --self-test
python3 scripts/check-periphery-baseline.py --self-test
python3 scripts/check-source-boundary.py --self-test
python3 scripts/check-localization.py --self-test
