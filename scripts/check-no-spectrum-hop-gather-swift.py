#!/usr/bin/env python3
"""Legacy Swift spectrum hop gather must stay deleted.

C++ ``AnalyserUtilityGatherDoor`` owns hop gate decide and append* feed copies
(``quantap_spectrum_pump_context_utility_tick``). Production Swift must not
reintroduce the peeled append TU or a second ``hopGates()`` decide path.

Fails when:

1. Any banned append filename exists under ``Quantap/Audio/Spectrum/``.
2. Production Swift defines ``append*Hop`` gather helpers or ``func hopGates()``.
3. Production Swift calls ``quantap_spectrum_hop_gates_decide`` (C++ only).

Usage:
  scripts/check-no-spectrum-hop-gather-swift.py
  scripts/check-no-spectrum-hop-gather-swift.py --self-test
"""

from __future__ import annotations

import re
import sys

from gate_lib import run_gate_main
from pathlib import Path

from gate_lib import ROOT, prod_swift_paths, rel_posix

SPECTRUM = ROOT / "Quantap" / "Audio" / "Spectrum"

BANNED_BASENAMES = frozenset(
    {
        "SpectrumPumpHopAppendDS.swift",
        "SpectrumPumpHopAppendTapHop.swift",
        "SpectrumPumpHopAppendDSAppendToneHop.swift",
    }
)

APPEND_HOP_RE = re.compile(r"\bfunc\s+append(?:Tap|DSP|Hold|Shaped|Compare|Tone|Solo)Hop\b")
HOP_GATES_RE = re.compile(r"\bfunc\s+hopGates\s*\(")
GATES_DECIDE_RE = re.compile(r"\bquantap_spectrum_hop_gates_decide\b")

def scan() -> list[str]:
    errors: list[str] = []
    for name in sorted(BANNED_BASENAMES):
        path = SPECTRUM / name
        if path.is_file():
            errors.append(f"{rel_posix(path)}: banned legacy hop gather file — delete")
    for path in prod_swift_paths(under=SPECTRUM):
        rel = rel_posix(path)
        for i, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
            stripped = line.strip()
            if stripped.startswith("//"):
                continue
            if APPEND_HOP_RE.search(line):
                errors.append(f"{rel}:{i}: append*Hop gather helper — use AnalyserUtilityGatherDoor")
            if HOP_GATES_RE.search(line):
                errors.append(f"{rel}:{i}: Swift hopGates() decide — use utility tick out")
            if GATES_DECIDE_RE.search(line):
                errors.append(
                    f"{rel}:{i}: quantap_spectrum_hop_gates_decide in Swift — C++ gather only"
                )
    return errors

def self_test() -> None:
    assert APPEND_HOP_RE.search("    func appendTapHop(_ gates:")
    assert HOP_GATES_RE.search("    func hopGates() -> HopGates? {")
    assert GATES_DECIDE_RE.search("quantap_spectrum_hop_gates_decide(&in, &out)")

def main() -> int:
    return run_gate_main("check-no-spectrum-hop-gather-swift", scan, self_test_fn=self_test, description=__doc__)

if __name__ == "__main__":
    sys.exit(main())
