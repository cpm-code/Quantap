#!/usr/bin/env python3
"""Spectrum ring feeder publish must not take os_unfair_lock.

Utility gather copies under seqlock only. ``spectrumRingMutate`` on the TAP/DSP
publish path must not call ``os_unfair_lock_*`` (priority inversion vs utility).

Usage:
  scripts/check-spectrum-ring-publish-no-writer-lock.py
  scripts/check-spectrum-ring-publish-no-writer-lock.py --self-test
"""

from __future__ import annotations

import sys
from pathlib import Path

from gate_lib import run_gate_main

ROOT = Path(__file__).resolve().parent.parent
SEQLOCK_HPP = ROOT / "Quantap/Audio/Native/Spectrum/SpectrumFFTInternalRingSeqlock.hpp"
RING_HPP = ROOT / "Quantap/Audio/Native/Spectrum/SpectrumFFTInternal.hpp"

BANNED = (
    "os_unfair_lock_lock",
    "os_unfair_lock_unlock",
    "os_unfair_lock_trylock",
    "writerLock",
    "UnfairLock",
    "UnfairLockGuard",
    "UnfairLock.hpp",
)
BANNED_RE = __import__("re").compile(r"[.>]lock\s*\(")

def scan_text(label: str, text: str) -> list[str]:
    hits: list[str] = []
    for token in BANNED:
        if token in text:
            hits.append(f"{label}: contains {token!r}")
    if BANNED_RE.search(text):
        hits.append(f"{label}: contains '.lock(' or '->lock('")
    return hits

def scan(path: Path) -> list[str]:
    return scan_text(str(path.relative_to(ROOT)), path.read_text(encoding="utf-8"))

def self_test() -> int:
    ok = scan(SEQLOCK_HPP)
    if ok:
        print("self-test: expected clean seqlock header", file=sys.stderr)
        return 1
    bad = scan_text("fixture.hpp", "quantap::support::UnfairLockGuard g(mu);")
    if not bad:
        print("self-test: expected UnfairLockGuard fixture to fail", file=sys.stderr)
        return 1
    return 0

def main() -> int:
    return run_gate_main(
        "check-spectrum-ring-publish-no-writer-lock",
        lambda: scan(SEQLOCK_HPP) + scan(RING_HPP),
        self_test_fn=self_test,
    )

if __name__ == "__main__":
    raise SystemExit(main())
