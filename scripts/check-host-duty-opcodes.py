#!/usr/bin/env python3
"""Fail if two host-perform duty ids share the same integer (blocks routed dispatch)."""
from __future__ import annotations

import re
from pathlib import Path

from gate_lib import ROOT, run_gate_main

NATIVE = ROOT / "Quantap" / "Audio" / "Native"
PAT = re.compile(r"quantap\w+\s*=\s*(\d+)")


def duty_symbols(path: Path) -> list[tuple[str, int]]:
    text = path.read_text()
    out: list[tuple[str, int]] = []
    for line in text.splitlines():
        if "Host" not in line and "TapStart" not in line:
            continue
        m = PAT.search(line)
        if not m:
            continue
        sym = line.split("=")[0].strip()
        val = int(m.group(1))
        if val == 0:
            continue
        out.append((sym, val))
    return out


def scan() -> list[str]:
    by_val: dict[int, list[str]] = {}
    files = sorted(p for p in NATIVE.rglob("*Session.h") if "NativeTests" not in p.parts) + [
        NATIVE / "Host" / "PipeModeExecApply.h",
        NATIVE / "Tap" / "TapHALBridge.h",
        NATIVE / "HAL" / "EgressRateBridge.h",
    ]
    for path in files:
        if not path.is_file():
            continue
        for sym, val in duty_symbols(path):
            by_val.setdefault(val, []).append(f"{path.name}:{sym}")
    return [
        f"  duplicate duty id {val}: {syms}"
        for val, syms in sorted(by_val.items())
        if len(syms) > 1
    ]


def main() -> int:
    return run_gate_main("check-host-duty-opcodes", scan, description=__doc__)


if __name__ == "__main__":
    raise SystemExit(main())
