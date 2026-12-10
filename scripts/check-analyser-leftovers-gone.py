#!/usr/bin/env python3
"""Lock leftover-cleanup deletions so they cannot quietly return.

Fails when production or test code brings back removed Analyser helpers,
unpublished live-meter / frame fields, or write-only gather leftovers.

Does not forbid still-used names: ``lufsMomentaryMs`` / ``lufsShortMs``,
DAC ``headroomDb``, ``quantap_spectrum_peak_hz``, ``quantap_spectrum_image_energy_db``,
``quantap_spectrum_image_split_delta_db``, DSP ``deltaPeak``, or the live
plot-NSView cursor.

Usage:
  scripts/check-analyser-leftovers-gone.py
  scripts/check-analyser-leftovers-gone.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from gate_lib import ROOT, rel_posix, run_gate_main

SCAN_ROOTS = (ROOT / "Quantap", ROOT / "QuantapTests")
SUFFIXES = {".swift", ".h", ".hpp", ".cpp", ".mm", ".m"}
NSVIEW_CURSOR = frozenset(
    {
        "Quantap/App/Dashboard/SpectrumPlotNSView.swift",
        "Quantap/App/Dashboard/SpectrumPlotNSViewMouseExited.swift",
    }
)

GONE_RES: tuple[tuple[re.Pattern[str], str], ...] = (
    (
        re.compile(r"\bquantap_spectrum_pair_correlation_mix\b"),
        "pair-correlation mix helper — stay deleted",
    ),
    (
        re.compile(r"\bquantap_spectrum_pearson_interleaved\b"),
        "Pearson interleaved helper — stay deleted",
    ),
    (
        re.compile(r"\bSpectrumPairCorrelation\b"),
        "SpectrumPairCorrelation — stay deleted",
    ),
    (
        re.compile(r"\blastHoldTapFrames\b"),
        "write-only lastHoldTapFrames — stay deleted",
    ),
    (
        re.compile(r"\bSpectrumComparePair\b"),
        "SpectrumComparePair — stay deleted",
    ),
    (
        re.compile(r"\bSpectrumCopy\s*\.\s*panelHelp\b"),
        "SpectrumCopy.panelHelp — stay deleted",
    ),
    (
        re.compile(r"\bSpectrumCopy\s*\.\s*combHelp\b"),
        "SpectrumCopy.combHelp — stay deleted",
    ),
    (
        re.compile(r"\bdeltaPeakDb\b"),
        "unpublished deltaPeakDb — stay deleted",
    ),
    (
        re.compile(r"\bimageDb\b"),
        "duplicate imageDb scalar — stay deleted",
    ),
    (
        re.compile(r"\b(?:imageHoldDb|imageDSPDb|imageDeltaDb)\b"),
        "published imageHoldDb / imageDSPDb / imageDeltaDb — stay deleted from the live path",
    ),
)

CURSOR_RE = re.compile(r"\b(?:cursorHz|cursorDb)\b")
FFT_SIZE_HELP_RE = re.compile(r"\b(?:var|let|func)\s+help\b")
SWIFT_STORED_RE = re.compile(r"^\s*(?:var|let)\s+(\w+)\s*:")
C_FIELD_RE = re.compile(r"^\s*.+?\s+(\w+)\s*(?:\[[^\]]*\])?\s*;\s*$")

METER_STRUCTS = (
    ("Quantap/Audio/Spectrum/SpectrumFrame.swift", "struct SpectrumMeters", "swift"),
    (
        "Quantap/Audio/Native/Spectrum/SpectrumSharedBufferDoor.h",
        "typedef struct QuantapSpectrumMeters",
        "c",
    ),
)
FRAME_STRUCTS = (
    ("Quantap/Audio/Spectrum/SpectrumFrame.swift", "struct SpectrumFrame", "swift"),
    (
        "Quantap/Audio/Native/Spectrum/SpectrumSharedBufferDoor.h",
        "typedef struct QuantapSpectrumFrameScalars",
        "c",
    ),
    ("Quantap/Audio/Spectrum/SpectrumFrame.swift", "struct SpectrumChrome", "swift"),
    (
        "Quantap/Audio/Native/Spectrum/SpectrumSharedBufferDoor.h",
        "typedef struct QuantapSpectrumChrome",
        "c",
    ),
)
TICK_OUT = (
    "Quantap/Audio/Native/Spectrum/AnalyserUtilityGatherDoor.h",
    "typedef struct QuantapSpectrumPumpUtilityTickOut",
)
FFT_SIZE_FILE = "Quantap/Audio/Spectrum/SpectrumFeed.swift"
FORBIDDEN_METER_FIELDS = frozenset(
    {
        "peakDb",
        "peakHz",
        "headroomDb",
        "lufsMomentary",
        "lufsShort",
        "deltaPeakDb",
        "cursorHz",
        "cursorDb",
    }
)
FORBIDDEN_FRAME_FIELDS = frozenset(
    {
        "cursorHz",
        "cursorDb",
        "deltaPeakDb",
        "imageDb",
        "imageHoldDb",
        "imageDSPDb",
        "imageDeltaDb",
        "peakDb",
        "peakHz",
        "headroomDb",
        "lufsMomentary",
        "lufsShort",
    }
)


def iter_source_paths() -> list[Path]:
    paths: list[Path] = []
    for root in SCAN_ROOTS:
        for path in root.rglob("*"):
            if path.suffix in SUFFIXES and path.is_file():
                paths.append(path)
    return sorted(paths)


def extract_block(text: str, start_token: str) -> str | None:
    idx = text.find(start_token)
    if idx < 0:
        return None
    brace = text.find("{", idx)
    if brace < 0:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace + 1 : i]
    return None


def stored_fields(block: str, kind: str) -> list[str]:
    names: list[str] = []
    for raw in block.splitlines():
        stripped = raw.strip()
        if not stripped or stripped.startswith("//") or stripped.startswith("/*"):
            continue
        if kind == "swift":
            if stripped.startswith("static ") or "{" in raw:
                continue
            match = SWIFT_STORED_RE.match(raw)
            if match:
                names.append(match.group(1))
            continue
        match = C_FIELD_RE.match(raw)
        if match:
            names.append(match.group(1))
    return names


def scan_struct(
    errors: list[str], rel: str, text: str, start_token: str, kind: str, forbidden: frozenset[str]
) -> None:
    block = extract_block(text, start_token)
    if block is None:
        errors.append(f"{rel}: missing {start_token}")
        return
    for name in stored_fields(block, kind):
        if name in forbidden:
            errors.append(f"{rel}: {start_token} field {name} — stay deleted from the live path")


def scan() -> list[str]:
    errors: list[str] = []
    cache: dict[str, str] = {}

    def read(rel: str) -> str:
        if rel not in cache:
            cache[rel] = (ROOT / rel).read_text(encoding="utf-8")
        return cache[rel]

    for rel, start, kind in METER_STRUCTS:
        scan_struct(errors, rel, read(rel), start, kind, FORBIDDEN_METER_FIELDS)
    for rel, start, kind in FRAME_STRUCTS:
        scan_struct(errors, rel, read(rel), start, kind, FORBIDDEN_FRAME_FIELDS)
    tick_rel, tick_start = TICK_OUT
    scan_struct(
        errors, tick_rel, read(tick_rel), tick_start, "c", frozenset({"lastHoldTapFrames"})
    )

    fft_text = read(FFT_SIZE_FILE)
    fft_block = extract_block(fft_text, "enum SpectrumFFTSize")
    if fft_block is None:
        errors.append(f"{FFT_SIZE_FILE}: missing enum SpectrumFFTSize")
    elif FFT_SIZE_HELP_RE.search(fft_block):
        errors.append(f"{FFT_SIZE_FILE}: SpectrumFFTSize.help — stay deleted")

    for path in iter_source_paths():
        rel = rel_posix(path)
        text = path.read_text(encoding="utf-8")
        cache[rel] = text
        for i, line in enumerate(text.splitlines(), start=1):
            stripped = line.strip()
            if stripped.startswith("//"):
                continue
            for regex, message in GONE_RES:
                if regex.search(line):
                    errors.append(f"{rel}:{i}: {message}")
            if CURSOR_RE.search(line) and rel not in NSVIEW_CURSOR:
                errors.append(
                    f"{rel}:{i}: published cursorHz/cursorDb — live cursor is NSView-local"
                )
    return errors


def self_test() -> None:
    assert GONE_RES[0][0].search("quantap_spectrum_pair_correlation_mix(l, r)")
    assert GONE_RES[7][0].search("double deltaPeakDb;")
    assert not GONE_RES[7][0].search("chrome.deltaPeak = 0")
    assert not re.compile(r"\bimageDb\b").search("imageHoldDb")
    image_split = next(
        rx for rx, _ in GONE_RES if "imageHoldDb" in rx.pattern
    )
    assert image_split.search("double imageHoldDb;")
    assert image_split.search("chrome.imageDSPDb = 0")
    assert image_split.search("frame.imageDeltaDb")
    assert not image_split.search("imageDb")
    assert CURSOR_RE.search("var cursorHz: Double")
    assert not CURSOR_RE.search("SpectrumCopy.cursorHelp")
    meters = "struct SpectrumMeters {\n    var rmsDb: Double\n    var peakDb: Double\n}\n"
    assert "peakDb" in stored_fields(extract_block(meters, "struct SpectrumMeters") or "", "swift")
    allowed = "struct SpectrumMeters {\n    var rmsDb: Double\n    var lufsIntegrated: Double\n    static let silent = SpectrumMeters()\n    var policy: QuantapSpectrumMeters { quantapPolicy }\n}\n"
    assert stored_fields(extract_block(allowed, "struct SpectrumMeters") or "", "swift") == [
        "rmsDb",
        "lufsIntegrated",
    ]
    c_block = "typedef struct QuantapSpectrumMeters {\n    double rmsDb;\n    double lufsMomentary;\n} QuantapSpectrumMeters;\n"
    assert stored_fields(
        extract_block(c_block, "typedef struct QuantapSpectrumMeters") or "", "c"
    ) == ["rmsDb", "lufsMomentary"]
    assert not FFT_SIZE_HELP_RE.search("    var pickerLabel: String {")
    assert FFT_SIZE_HELP_RE.search("    var help: String {")


def main() -> int:
    return run_gate_main("check-analyser-leftovers-gone", scan, self_test_fn=self_test, description=__doc__)


if __name__ == "__main__":
    sys.exit(main())
