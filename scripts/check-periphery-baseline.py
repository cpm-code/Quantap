#!/usr/bin/env python3
"""Ratchet-only Periphery warning baseline gate.

Reads a Periphery report produced by scripts/periphery-report.sh and fails if
the warning count exceeds scripts/periphery-warnings-baseline.txt. Skips cleanly
when the report notes that Periphery is not installed.

Usage:
  scripts/check-periphery-baseline.py --log <path>
  scripts/check-periphery-baseline.py --log <path> --write-baseline
  scripts/check-periphery-baseline.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from pathlib import Path

from gate_lib import (
    ROOT,
    check_numeric_ratchet,
    read_numeric_baseline,
    write_numeric_baseline,
)

BASELINE_PATH = ROOT / "scripts" / "periphery-warnings-baseline.txt"
SKIP_MARKER = "periphery: binary not on PATH; scan skipped"
SCAN_EXIT_RE = re.compile(r"periphery:\s*scan exit\s+(\d+)")
WARNING_RE = re.compile(r":\d+:\d+:\s*warning:\s")
BASELINE_HEADER = (
    "# Ratchet-only ceiling for Periphery warnings (scripts/periphery-report.sh).",
    "# Update downward when dead code is removed; never raise without review.",
)


def parse_scan_exit(text: str) -> int | None:
    m = SCAN_EXIT_RE.search(text)
    return int(m.group(1)) if m else None


def parse_warning_count(text: str) -> tuple[int, bool]:
    """Return (warning_count, skipped)."""
    if SKIP_MARKER in text:
        return 0, True
    count = sum(1 for line in text.splitlines() if WARNING_RE.search(line))
    return count, False


def read_baseline(path: Path = BASELINE_PATH) -> int:
    return read_numeric_baseline(path)


def write_baseline(count: int, path: Path = BASELINE_PATH) -> None:
    write_numeric_baseline(path, count, BASELINE_HEADER)


def evaluate(log_path: Path, baseline_path: Path = BASELINE_PATH) -> int:
    if not log_path.is_file():
        print(f"check-periphery-baseline: missing log {log_path}", file=sys.stderr)
        return 1
    text = log_path.read_text(encoding="utf-8", errors="replace")
    count, skipped = parse_warning_count(text)
    if skipped:
        print("check-periphery-baseline: skipped (periphery not installed)")
        return 0
    scan_exit = parse_scan_exit(text)
    # `None` is intentionally accepted for synthetic/fixture logs that omit the exit trailer.
    if scan_exit is not None and scan_exit != 0:
        print(
            f"check-periphery-baseline: FAIL (periphery scan exited {scan_exit})",
            file=sys.stderr,
        )
        return 1
    baseline = read_baseline(baseline_path)
    return check_numeric_ratchet(
        count,
        baseline,
        gate_name="check-periphery-baseline",
        unit="warnings",
        exact=False,
    )


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        base = tmp_path / "baseline.txt"
        write_baseline(2, base)

        skipped_log = tmp_path / "skipped.txt"
        skipped_log.write_text(f"periphery: report-only\n{SKIP_MARKER}\n", encoding="utf-8")
        assert evaluate(skipped_log, base) == 0

        at_log = tmp_path / "at.txt"
        at_log.write_text(
            "/a/Foo.swift:10:5: warning: Unused function 'a()'\n"
            "/a/Bar.swift:20:5: warning: Unused property 'b'\n",
            encoding="utf-8",
        )
        assert evaluate(at_log, base) == 0

        below_log = tmp_path / "below.txt"
        below_log.write_text("/a/Foo.swift:10:5: warning: Unused function 'a()'\n", encoding="utf-8")
        assert evaluate(below_log, base) == 0

        above_log = tmp_path / "above.txt"
        above_log.write_text(
            "/a/Foo.swift:10:5: warning: Unused function 'a()'\n"
            "/a/Bar.swift:20:5: warning: Unused property 'b'\n"
            "/a/Baz.swift:30:5: warning: Unused type 'C'\n",
            encoding="utf-8",
        )
        assert evaluate(above_log, base) == 1

        crash_log = tmp_path / "crash.txt"
        crash_log.write_text("periphery: report-only\nperiphery: scan exit 1 (ignored)\n", encoding="utf-8")
        assert evaluate(crash_log, base) == 1
        assert main_write_baseline_rejects_crash(crash_log, base)
    print("check-periphery-baseline: self-test ok")
    return 0


def main_write_baseline_rejects_crash(log_path: Path, baseline_path: Path) -> bool:
    import subprocess

    proc = subprocess.run(
        [sys.executable, __file__, "--log", str(log_path), "--baseline", str(baseline_path), "--write-baseline"],
        capture_output=True,
        text=True,
        check=False,
    )
    return proc.returncode == 1 and read_baseline(baseline_path) == 2


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--log", type=Path, help="Path to periphery-report.sh output log")
    parser.add_argument("--baseline", type=Path, default=BASELINE_PATH)
    parser.add_argument("--write-baseline", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()
    if args.log is None:
        parser.error("--log is required unless --self-test is passed")
    if args.write_baseline:
        text = args.log.read_text(encoding="utf-8", errors="replace")
        count, skipped = parse_warning_count(text)
        if skipped:
            print("check-periphery-baseline: cannot write baseline (periphery skipped)", file=sys.stderr)
            return 1
        scan_exit = parse_scan_exit(text)
        if scan_exit is not None and scan_exit != 0:
            print(
                f"check-periphery-baseline: cannot write baseline (periphery scan exited {scan_exit})",
                file=sys.stderr,
            )
            return 1
        write_baseline(count, args.baseline)
        print(f"check-periphery-baseline: wrote baseline {count} -> {args.baseline}")
        return 0
    return evaluate(args.log, args.baseline)


if __name__ == "__main__":
    sys.exit(main())
