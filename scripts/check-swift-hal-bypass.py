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

import re
import sys
from pathlib import Path

from gate_lib import prod_swift_paths, rel_posix, run_gate_main, strip_swift

# Production paths still allowed to call AudioObject* directly. Shrink only.
HAL_ALLOW: frozenset[str] = frozenset()

# Production paths still allowed to call socket/NWConnection/URLSession directly. Shrink only.
NETWORK_ALLOW: frozenset[str] = frozenset()

# Known vDSP bypass (processing chunk). Shrink only.
# DSPToneDesign: doc comments only (no live vDSP calls); not listed.
VDSP_ALLOW: frozenset[str] = frozenset()

HAL_RE = re.compile(r"AudioObject(?:Get|Set|Add|Remove|Has|Is)Property")
NETWORK_SOCKET_RE = re.compile(r"\bsocket\s*\(")
NETWORK_TYPE_RE = re.compile(r"\b(?:NWConnection|URLSession)\b")
VDSP_RE = re.compile(r"\bvDSP_")


def scan_file(path: Path) -> list[str]:
    rel = rel_posix(path)
    raw_lines = path.read_text(encoding="utf-8").splitlines()
    code_lines = strip_swift("\n".join(raw_lines)).splitlines()
    hits: list[str] = []
    for i, (raw, code) in enumerate(zip(raw_lines, code_lines), start=1):
        shown = raw.strip()
        if HAL_RE.search(code) and rel not in HAL_ALLOW:
            hits.append(f"hal\t{rel}:{i}\t{shown}")
        if rel not in NETWORK_ALLOW and (NETWORK_SOCKET_RE.search(code) or NETWORK_TYPE_RE.search(code)):
            hits.append(f"network\t{rel}:{i}\t{shown}")
        if VDSP_RE.search(code) and rel not in VDSP_ALLOW:
            hits.append(f"vdsp\t{rel}:{i}\t{shown}")
    return hits


def run_scan() -> list[str]:
    all_hits: list[str] = []
    for path in prod_swift_paths():
        all_hits.extend(scan_file(path))
    return all_hits


def self_test() -> int:
    samples = [
        ("AudioObjectGetPropertyData(x", "hal"),
        ("AudioObjectAddPropertyListenerBlock(", "hal"),
        ("socket(AF_INET", "network"),
        ("NWConnection(host:", "network"),
        ("URLSession.shared", "network"),
        ("vDSP_maxmgv(", "vdsp"),
    ]
    for snippet, kind in samples:
        if kind == "hal":
            assert HAL_RE.search(snippet), snippet
        elif kind == "network":
            assert NETWORK_SOCKET_RE.search(snippet) or NETWORK_TYPE_RE.search(snippet), snippet
        else:
            assert VDSP_RE.search(snippet), snippet
    return 0


def main() -> int:
    return run_gate_main(
        "check-swift-hal-bypass",
        run_scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
        ok_message=(
            "check-swift-hal-bypass: HAL ok; "
            f"network allow-list covers {len(NETWORK_ALLOW)} paths; "
            f"vDSP allow-list covers {len(VDSP_ALLOW)} paths"
        ),
    )


if __name__ == "__main__":
    sys.exit(main())
