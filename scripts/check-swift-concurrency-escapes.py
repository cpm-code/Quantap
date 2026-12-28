#!/usr/bin/env python3
"""Ratchet gate for ``@unchecked Sendable``, ``nonisolated(unsafe)``, and ``MainActor.assumeIsolated`` in Quantap/.

Fails if the live count rises above scripts/swift-concurrency-escapes-baseline.txt
or scripts/main-actor-assume-isolated-baseline.txt, OR drops below either
(requiring ``--write-baseline`` to lock in the lower count).

Usage:
  scripts/check-swift-concurrency-escapes.py
  scripts/check-swift-concurrency-escapes.py --list
  scripts/check-swift-concurrency-escapes.py --write-baseline
  scripts/check-swift-concurrency-escapes.py --self-test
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
    line_of,
    prod_swift_paths,
    read_numeric_baseline,
    rel_posix,
    strip_swift,
    write_numeric_baseline,
)

BASELINE_PATH = ROOT / "scripts" / "swift-concurrency-escapes-baseline.txt"
ASSUME_ISOLATED_BASELINE_PATH = ROOT / "scripts" / "main-actor-assume-isolated-baseline.txt"
ESCAPES_HEADER = (
    "# Ratchet baseline for @unchecked Sendable and nonisolated(unsafe) in Quantap/.",
    "# Update downward with: python3 scripts/check-swift-concurrency-escapes.py --write-baseline",
)
ASSUME_ISOLATED_HEADER = (
    "# Ratchet baseline for MainActor.assumeIsolated in Quantap/.",
    "# Update downward with: python3 scripts/check-swift-concurrency-escapes.py --write-baseline",
)
ESCAPE_RE = re.compile(r"@unchecked\s+Sendable\b|\bnonisolated\s*\(\s*unsafe\s*\)")
ASSUME_ISOLATED_RE = re.compile(r"\bMainActor\s*\.\s*assumeIsolated\b")


def scan_text(text: str, rel: str) -> list[str]:
    stripped = strip_swift(text)
    hits: list[str] = []
    for m in ESCAPE_RE.finditer(stripped):
        kind = "nonisolated(unsafe)" if m.group(0).startswith("nonisolated") else "@unchecked Sendable"
        hits.append(f"  [{kind}] {rel}:{line_of(text, m.start())}")
    return hits


def scan_assume_isolated_text(text: str, rel: str) -> list[str]:
    stripped = strip_swift(text)
    hits: list[str] = []
    for m in ASSUME_ISOLATED_RE.finditer(stripped):
        hits.append(f"  [MainActor.assumeIsolated] {rel}:{line_of(text, m.start())}")
    return hits


def scan_all(paths: list[Path] | None = None) -> list[str]:
    targets = paths if paths is not None else prod_swift_paths()
    hits: list[str] = []
    for path in targets:
        rel = rel_posix(path)
        hits.extend(scan_text(path.read_text(encoding="utf-8"), rel))
    return hits


def scan_assume_isolated(paths: list[Path] | None = None) -> list[str]:
    targets = paths if paths is not None else prod_swift_paths()
    hits: list[str] = []
    for path in targets:
        rel = rel_posix(path)
        hits.extend(scan_assume_isolated_text(path.read_text(encoding="utf-8"), rel))
    return hits


def load_baseline(path: Path = BASELINE_PATH) -> int:
    return read_numeric_baseline(path)


def write_baseline(count: int, path: Path = BASELINE_PATH) -> None:
    write_numeric_baseline(path, count, ESCAPES_HEADER)


def write_assume_isolated_baseline(count: int, path: Path = ASSUME_ISOLATED_BASELINE_PATH) -> None:
    write_numeric_baseline(path, count, ASSUME_ISOLATED_HEADER)


def check_ratchet(hits: list[str], baseline: int, label: str = "escapes") -> int:
    return check_numeric_ratchet(
        len(hits),
        baseline,
        gate_name="check-swift-concurrency-escapes",
        label=label,
        hits=hits,
        exact=True,
        above_hint="remove new escapes",
        lower_hint="run python3 scripts/check-swift-concurrency-escapes.py --write-baseline to lock in the reduction",
    )


def self_test() -> int:
    sample = """
// @unchecked Sendable
let s = "nonisolated(unsafe)"
let foo_nonisolated(unsafe) = 1
final class A: @unchecked Sendable {}
final class B {
    nonisolated(unsafe) let ptr: Int = 0
}
"""
    hits = scan_text(sample, "Quantap/App/Sample.swift")
    assert len(hits) == 2, hits
    assert "[@unchecked Sendable]" in hits[0] and ":5" in hits[0], hits[0]
    assert "[nonisolated(unsafe)]" in hits[1] and ":7" in hits[1], hits[1]
    assert check_ratchet(hits, 2) == 0
    assert check_ratchet(hits, 1) == 1
    assert check_ratchet(hits, 3) == 1
    ai_sample = """
// MainActor.assumeIsolated {}
let s = "MainActor.assumeIsolated {}"
func f() {
    MainActor.assumeIsolated { }
}
"""
    ai_hits = scan_assume_isolated_text(ai_sample, "Quantap/App/Sample.swift")
    assert len(ai_hits) == 1 and "[MainActor.assumeIsolated]" in ai_hits[0] and ":5" in ai_hits[0], ai_hits
    assert check_ratchet(ai_hits, 1, "MainActor.assumeIsolated") == 0
    assert check_ratchet(ai_hits, 0, "MainActor.assumeIsolated") == 1
    assert check_ratchet(ai_hits, 2, "MainActor.assumeIsolated") == 1
    with tempfile.TemporaryDirectory() as tmp:
        bp = Path(tmp) / "baseline.txt"
        write_baseline(2, bp)
        assert load_baseline(bp) == 2
        ap = Path(tmp) / "assume.txt"
        write_assume_isolated_baseline(1, ap)
        assert load_baseline(ap) == 1
    print("check-swift-concurrency-escapes: self-test ok")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--write-baseline", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return self_test()

    targets = prod_swift_paths()
    hits = scan_all(targets)
    ai_hits = scan_assume_isolated(targets)
    if args.write_baseline:
        write_baseline(len(hits))
        write_assume_isolated_baseline(len(ai_hits))
        print(f"check-swift-concurrency-escapes: wrote baseline {len(hits)} (escapes), {len(ai_hits)} (MainActor.assumeIsolated)")
        return 0
    if args.list:
        for line in hits:
            print(line)
        print(f"check-swift-concurrency-escapes: {len(hits)} escape(s)")
        for line in ai_hits:
            print(line)
        print(f"check-swift-concurrency-escapes: {len(ai_hits)} MainActor.assumeIsolated site(s)")
        return 0

    rc1 = check_ratchet(hits, load_baseline(BASELINE_PATH), "escapes")
    rc2 = check_ratchet(ai_hits, load_baseline(ASSUME_ISOLATED_BASELINE_PATH), "MainActor.assumeIsolated")
    return 1 if (rc1 or rc2) else 0


if __name__ == "__main__":
    sys.exit(main())
