#!/usr/bin/env python3
"""Live play-pack wipe/reset must use fanout barrier helpers.

Fanout copies the play pack ring into HTTP/DAC while the feeder runs. Wiping or
resetting that ring without ``quantap_fanout_begin_wipe_barrier`` can re-land stale
PCM in sink rings (``docs/fanout-flush-barrier.md``).

Fails when production Swift (excluding tests):

1. Calls ``packRing.wipe()`` / ``packRing.reset(`` outside
   ``PCMFanout.wipePlayPathWithBarrier`` / ``resetPlayPathWithBarrier``.
2. Calls ``fanout.wipePlayPathWithBarrier`` outside
   ``StreamSessionPostLock.swift`` (sole direct caller; hunt/off-tail uses
   ``wipePlayPath``).
3. Calls ``fanout.resetPlayPathWithBarrier`` outside
   ``SessionOutputControllerRings.swift`` (``resetPackedRings`` / ``attachOutputRings``).

Normative API names: ``FanoutCoordinator.barrierAPI`` /
``resetBarrierAPI``. C++ door: ``quantap_fanout_live_pack_wipe_requires_barrier``.

Usage:
  scripts/check-fanout-live-pack-wipe-barrier.py
  scripts/check-fanout-live-pack-wipe-barrier.py --list
  scripts/check-fanout-live-pack-wipe-barrier.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from gate_lib import ROOT, prod_swift_paths, rel_posix

PACK_RING_MUT_RE = re.compile(r"\bpackRing\.(?:wipe\(\)|reset\s*\()")
WIPE_BARRIER_CALL_RE = re.compile(r"\bfanout\.wipePlayPathWithBarrier\s*\(")
RESET_BARRIER_CALL_RE = re.compile(r"\bfanout\.resetPlayPathWithBarrier\s*\(")
FUNC_RE = re.compile(r"^\s*(?:@\w+\s+)*func\s+(\w+)\s*[\(<]")

PCMFANOUT = "Quantap/Audio/Output/PCMRingBufferRead.swift"
BARRIER_BODY_FUNCS = frozenset({"wipePlayPathWithBarrier", "resetPlayPathWithBarrier"})
WIPE_BARRIER_CALLERS = frozenset({"Quantap/App/Session/StreamSessionPostLock.swift"})
RESET_BARRIER_CALLERS = frozenset({"Quantap/App/Session/SessionOutputControllerRings.swift"})

@dataclass(frozen=True)
class Hit:
    path: str
    line: int
    text: str
    rule: str

def scan_file(path: Path) -> list[Hit]:
    rel = rel_posix(path)
    lines = path.read_text(encoding="utf-8").splitlines()
    hits: list[Hit] = []
    current_func = "<file>"

    for i, line in enumerate(lines, start=1):
        stripped = line.strip()
        if stripped.startswith("//"):
            continue
        m = FUNC_RE.match(line)
        if m:
            current_func = m.group(1)

        if PACK_RING_MUT_RE.search(line):
            if rel != PCMFANOUT or current_func not in BARRIER_BODY_FUNCS:
                hits.append(
                    Hit(
                        rel,
                        i,
                        stripped,
                        "packRing-mut",
                    )
                )

        if WIPE_BARRIER_CALL_RE.search(line):
            if rel not in WIPE_BARRIER_CALLERS:
                hits.append(Hit(rel, i, stripped, "wipe-barrier-caller"))

        if RESET_BARRIER_CALL_RE.search(line):
            if rel not in RESET_BARRIER_CALLERS:
                hits.append(Hit(rel, i, stripped, "reset-barrier-caller"))

    return hits

def run_scan() -> list[Hit]:
    all_hits: list[Hit] = []
    for path in prod_swift_paths():
        all_hits.extend(scan_file(path))
    return all_hits

def self_test() -> None:
    assert PACK_RING_MUT_RE.search("        packRing.wipe()")
    assert PACK_RING_MUT_RE.search("        packRing.reset(to: format)")
    assert FUNC_RE.match("    func wipePlayPathWithBarrier(")
    assert WIPE_BARRIER_CALL_RE.search("        fanout.wipePlayPathWithBarrier(")
    assert RESET_BARRIER_CALL_RE.search("            fanout.resetPlayPathWithBarrier(")

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true", help="print every violation")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        self_test()
        print("self-test ok")
        return 0

    hits = run_scan()
    if args.list or hits:
        if hits:
            print("check-fanout-live-pack-wipe-barrier: violation(s)")
            for h in hits:
                print(f"  [{h.rule}] {h.path}:{h.line}  {h.text}")
            return 1
        return 0

    print("check-fanout-live-pack-wipe-barrier: ok")
    return 0

if __name__ == "__main__":
    sys.exit(main())
