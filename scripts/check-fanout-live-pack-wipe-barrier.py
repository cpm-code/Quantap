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
``resetBarrierAPI``. C++ bridge: ``quantap_fanout_live_pack_wipe_requires_barrier``.

Usage:
  scripts/check-fanout-live-pack-wipe-barrier.py
  scripts/check-fanout-live-pack-wipe-barrier.py --list
  scripts/check-fanout-live-pack-wipe-barrier.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import prod_swift_paths, rel_posix, run_gate_main, strip_swift

PACK_RING_MUT_RE = re.compile(r"\bpackRing\.(?:wipe\(\)|reset\s*\()")
WIPE_BARRIER_CALL_RE = re.compile(r"\bfanout\.wipePlayPathWithBarrier\s*\(")
RESET_BARRIER_CALL_RE = re.compile(r"\bfanout\.resetPlayPathWithBarrier\s*\(")
FUNC_RE = re.compile(r"^\s*(?:@\w+\s+)*func\s+(\w+)\s*[\(<]")

PCMFANOUT = "Quantap/Audio/Output/PCMRingBufferRead.swift"
BARRIER_BODY_FUNCS = frozenset({"wipePlayPathWithBarrier", "resetPlayPathWithBarrier"})
WIPE_BARRIER_CALLERS = frozenset({"Quantap/App/Session/StreamSessionPostLock.swift"})
RESET_BARRIER_CALLERS = frozenset({"Quantap/App/Session/SessionOutputControllerRings.swift"})


def scan_file(path: Path) -> list[str]:
    rel = rel_posix(path)
    raw_lines = path.read_text(encoding="utf-8").splitlines()
    code_lines = strip_swift("\n".join(raw_lines)).splitlines()
    hits: list[str] = []
    current_func = "<file>"

    for i, (raw, code) in enumerate(zip(raw_lines, code_lines), start=1):
        shown = raw.strip()
        m = FUNC_RE.match(code)
        if m:
            current_func = m.group(1)

        if PACK_RING_MUT_RE.search(code) and (rel != PCMFANOUT or current_func not in BARRIER_BODY_FUNCS):
            hits.append(f"  [packRing-mut] {rel}:{i}  {shown}")

        if WIPE_BARRIER_CALL_RE.search(code) and rel not in WIPE_BARRIER_CALLERS:
            hits.append(f"  [wipe-barrier-caller] {rel}:{i}  {shown}")

        if RESET_BARRIER_CALL_RE.search(code) and rel not in RESET_BARRIER_CALLERS:
            hits.append(f"  [reset-barrier-caller] {rel}:{i}  {shown}")

    return hits


def run_scan() -> list[str]:
    all_hits: list[str] = []
    for path in prod_swift_paths():
        all_hits.extend(scan_file(path))
    return all_hits


def self_test() -> int:
    assert PACK_RING_MUT_RE.search("        packRing.wipe()")
    assert PACK_RING_MUT_RE.search("        packRing.reset(to: format)")
    assert FUNC_RE.match("    func wipePlayPathWithBarrier(")
    assert WIPE_BARRIER_CALL_RE.search("        fanout.wipePlayPathWithBarrier(")
    assert RESET_BARRIER_CALL_RE.search("            fanout.resetPlayPathWithBarrier(")
    return 0


def main() -> int:
    return run_gate_main(
        "check-fanout-live-pack-wipe-barrier",
        run_scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
    )


if __name__ == "__main__":
    sys.exit(main())
