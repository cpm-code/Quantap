#!/usr/bin/env python3
"""Fail the known intermediate Swift peel mistakes.

When session-execution HAL moves off Swift, the runner should call one C++
door. These names were the last intermediate-wiring mistakes; they must not
return.

Usage:
  scripts/check-no-intermediate-swift-peel.py
  scripts/check-no-intermediate-swift-peel.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from gate_lib import ROOT, SOURCE_EXTS, iter_tree_files, rel_posix, run_gate_main

BANNED = re.compile(r"\b(huntPackHostCtx|sessionExecutionApply[A-Za-z0-9_]*)\b")


def scan(files: list[Path] | None = None) -> list[str]:
    errors: list[str] = []
    paths = files if files is not None else iter_tree_files(
        ("Quantap", "QuantapTests"), suffixes=SOURCE_EXTS, skip_dot_components=True
    )
    for path in paths:
        rel = rel_posix(path)
        for i, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            m = BANNED.search(line)
            if m:
                errors.append(f"{rel}:{i}: banned intermediate peel symbol {m.group(1)}")
    return errors


def self_test() -> int:
    assert BANNED.search("huntPackHostCtx")
    assert BANNED.search("sessionExecutionApplyHuntPackPlan")
    assert not BANNED.search("quantap_hunt_pack_flow_run")
    assert not BANNED.search("sessionExecutionControl")
    print("check-no-intermediate-swift-peel: self-test ok")
    return 0


def main() -> int:
    return run_gate_main("check-no-intermediate-swift-peel", scan, self_test_fn=self_test, description=__doc__)


if __name__ == "__main__":
    sys.exit(main())
