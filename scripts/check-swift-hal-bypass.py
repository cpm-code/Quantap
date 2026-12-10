#!/usr/bin/env python3
"""Fail when production Swift bypasses the C layer.

Scans ``Quantap/**/*.swift`` excluding tests for:

1. ``AudioObject(Get|Set|Add|Remove|Has|Is)Property*`` outside a shrinking HAL allow-list.
2. ``socket(`` / ``NWConnection`` / ``URLSession`` outside a shrinking network allow-list.
3. ``vDSP_`` outside a shrinking processing allow-list.

HAL allow-list shrinks as OS HIGH peels land. Network / vDSP lists document known
leftovers until later belt chunks.

Usage:
  scripts/check-swift-hal-bypass.py            # self-test + scan
  scripts/check-swift-hal-bypass.py --list     # print every hit
  scripts/check-swift-hal-bypass.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from gate_lib import ROOT, prod_swift_paths, rel_posix

# Production paths still allowed to call AudioObject* directly. Shrink only.
HAL_ALLOW: frozenset[str] = frozenset()

# Production paths still allowed to call socket/NWConnection/URLSession directly. Shrink only.
NETWORK_ALLOW: frozenset[str] = frozenset()

# Known vDSP bypass (processing chunk). Shrink only.
# DSPToneDesign: doc comments only (no live vDSP calls); not listed.
VDSP_ALLOW: frozenset[str] = frozenset()

HAL_RE = re.compile(
    r"AudioObject(?:Get|Set|Add|Remove|Has|Is)Property"
)
NETWORK_SOCKET_RE = re.compile(r"\bsocket\s*\(")
NETWORK_TYPE_RE = re.compile(r"\b(?:NWConnection|URLSession)\b")
VDSP_RE = re.compile(r"\bvDSP_")

@dataclass(frozen=True)
class Hit:
    rule: str
    path: str
    line: int
    text: str

def scan_file(path: Path) -> list[Hit]:
    rel = rel_posix(path)
    text = path.read_text(encoding="utf-8")
    hits: list[Hit] = []
    for i, line in enumerate(text.splitlines(), start=1):
        stripped = line.strip()
        if stripped.startswith("//"):
            continue
        if HAL_RE.search(line) and rel not in HAL_ALLOW:
            hits.append(Hit("hal", rel, i, stripped))
        if rel not in NETWORK_ALLOW:
            if NETWORK_SOCKET_RE.search(line) or NETWORK_TYPE_RE.search(line):
                hits.append(Hit("network", rel, i, stripped))
        if VDSP_RE.search(line) and rel not in VDSP_ALLOW:
            hits.append(Hit("vdsp", rel, i, stripped))
    return hits

def run_scan() -> list[Hit]:
    all_hits: list[Hit] = []
    for path in prod_swift_paths():
        all_hits.extend(scan_file(path))
    return all_hits

def self_test() -> None:
    samples = [
        ('AudioObjectGetPropertyData(x', "hal"),
        ('AudioObjectAddPropertyListenerBlock(', "hal"),
        ('socket(AF_INET', "network"),
        ('NWConnection(host:', "network"),
        ('URLSession.shared', "network"),
        ('vDSP_maxmgv(', "vdsp"),
    ]
    for snippet, kind in samples:
        if kind == "hal":
            assert HAL_RE.search(snippet), snippet
        elif kind == "network":
            assert NETWORK_SOCKET_RE.search(snippet) or NETWORK_TYPE_RE.search(snippet), snippet
        else:
            assert VDSP_RE.search(snippet), snippet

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
    hal = [h for h in hits if h.rule == "hal"]
    net = [h for h in hits if h.rule == "network"]
    vdsp = [h for h in hits if h.rule == "vdsp"]

    if args.list:
        for h in hits:
            print(f"{h.rule}\t{h.path}:{h.line}\t{h.text}")
        return 1 if hal else 0

    if hal:
        print(f"HAL bypass: {len(hal)} hit(s) outside allow-list (expected 0 after OS HIGH peel)")
        for h in hal[:20]:
            print(f"  {h.path}:{h.line}  {h.text}")
        if len(hal) > 20:
            print(f"  … and {len(hal) - 20} more (use --list)")
        return 1

    # Network / vDSP are documented allow-lists — warn-only counts for visibility.
    print(
        "check-swift-hal-bypass: HAL ok; "
        f"network allow-list covers {len(NETWORK_ALLOW)} paths; "
        f"vDSP allow-list covers {len(VDSP_ALLOW)} paths"
    )
    uncovered_net = len(net)
    uncovered_vdsp = len(vdsp)
    if uncovered_net or uncovered_vdsp:
        print(
            f"  note: {uncovered_net} network + {uncovered_vdsp} vDSP hit(s) outside allow-list "
            "(later belt chunks)"
        )
        return 1
    return 0

if __name__ == "__main__":
    sys.exit(main())
