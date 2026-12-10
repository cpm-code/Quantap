#!/usr/bin/env python3
"""NSLock must stay off RT / Native / ring paths.

Production Swift under Quantap/Audio may use NSLock on utility/DB/log paths.
Fails when NSLock appears in:
  - Quantap/Audio/Native/** (C++ SoT; should be atomics / unfair only)
  - Quantap/Audio/Output/** ring / fanout owners
  - Any *IOProc* / *Handoff* / *RingBuffer* Swift file under Quantap/

Usage:
  scripts/check-nslock-off-rt-paths.py
  scripts/check-nslock-off-rt-paths.py --self-test
"""

from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

from gate_lib import ROOT, rel_posix, run_gate_main
AUDIO = ROOT / "Quantap" / "Audio"

BANNED = "NSLock"

def hits(root: Path = ROOT) -> list[str]:
    out: list[str] = []
    audio = root / "Quantap" / "Audio"
    native = audio / "Native"
    if native.is_dir():
        for p in native.rglob("*"):
            if p.suffix.lower() in {".swift", ".cpp", ".h", ".hpp", ".mm", ".m"}:
                text = p.read_text(encoding="utf-8", errors="replace")
                if BANNED in text:
                    out.append(f"{p.relative_to(root).as_posix()}: contains {BANNED}")
    output = audio / "Output"
    if output.is_dir():
        for p in output.rglob("*.swift"):
            text = p.read_text(encoding="utf-8", errors="replace")
            if BANNED in text:
                out.append(f"{p.relative_to(root).as_posix()}: contains {BANNED}")
    prod = root / "Quantap"
    if prod.is_dir():
        for p in prod.rglob("*.swift"):
            name = p.name
            if any(tok in name for tok in ("IOProc", "Handoff", "RingBuffer", "PCMRing")):
                text = p.read_text(encoding="utf-8", errors="replace")
                if BANNED in text:
                    out.append(f"{p.relative_to(root).as_posix()}: contains {BANNED}")
    return out

def self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        allowed = root / "Quantap" / "Audio" / "Grid" / "TrackRateStore.swift"
        allowed.parent.mkdir(parents=True)
        allowed.write_text("let lock = NSLock()\n", encoding="utf-8")

        bad_out = root / "Quantap" / "Audio" / "Output" / "Ring.swift"
        bad_out.parent.mkdir(parents=True)
        bad_out.write_text("let lock = NSLock()\n", encoding="utf-8")

        bad_nat = root / "Quantap" / "Audio" / "Native" / "Foo.cpp"
        bad_nat.parent.mkdir(parents=True)
        bad_nat.write_text("// NSLock\n", encoding="utf-8")

        found = hits(root)
        if any("TrackRateStore" in h for h in found):
            print("self-test: TrackRateStore incorrectly banned", file=sys.stderr)
            return 1
        if not any("Ring.swift" in h for h in found) or not any("Foo.cpp" in h for h in found):
            print("self-test: expected Output/Native NSLock hits", file=sys.stderr)
            return 1
    return 0

def main() -> int:
    return run_gate_main("check-nslock-off-rt-paths", hits, self_test_fn=self_test)

if __name__ == "__main__":
    raise SystemExit(main())
