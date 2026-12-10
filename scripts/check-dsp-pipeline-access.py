#!/usr/bin/env python3
"""Live ``dspPipeline`` pointer access only through the owner API.

Documented fix #810: pipeline published under ``dspStateLock`` so stop cannot
free under spectrum utility read. Regression: raw ``dspPipeline`` reads off-lock.

Fails when production Swift (excluding tests) mentions ``dspPipeline`` outside:

1. ``Quantap/Audio/Capture/AudioCaptureEngineExtra2.swift`` — storage declaration only.
2. ``Quantap/Audio/Capture/AudioCaptureEngineDSPLivePipelineOwner.swift`` — owner module.

Normative API: ``AudioCaptureEngineDSPLivePipelineOwner.swift`` /
``spectrumDSPSnapshot()`` / ``withDSPLivePipelineLocked``. C++ door:
``quantap_dsp_live_pipeline_access_requires_snapshot``.

Usage:
  scripts/check-dsp-pipeline-access.py
  scripts/check-dsp-pipeline-access.py --self-test
"""

from __future__ import annotations

import re
import sys

from gate_lib import run_gate_main
from pathlib import Path

from gate_lib import ROOT, prod_swift_paths, rel_posix

TOKEN_RE = re.compile(r"\bdspPipeline\b")
DECL_RE = re.compile(r"^\s*var\s+dspPipeline\s*:\s*DSPLivePipeline\?\s*$")

OWNER = "Quantap/Audio/Capture/AudioCaptureEngineDSPLivePipelineOwner.swift"
STORAGE = "Quantap/Audio/Capture/AudioCaptureEngineExtra2.swift"

def scan() -> list[str]:
    errors: list[str] = []
    for path in prod_swift_paths():
        rel = rel_posix(path)
        if rel == OWNER:
            continue
        for i, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
            stripped = line.strip()
            if stripped.startswith("//"):
                continue
            if not TOKEN_RE.search(line):
                continue
            if rel == STORAGE and DECL_RE.match(line):
                continue
            errors.append(
                f"{rel}:{i}: raw dspPipeline — use AudioCaptureEngineDSPLivePipelineOwner / spectrumDSPSnapshot"
            )
    return errors

def self_test() -> None:
    assert TOKEN_RE.search("dspPipeline?.multiplier")
    assert DECL_RE.match("    var dspPipeline: DSPLivePipeline?")

def main() -> int:
    return run_gate_main("check-dsp-pipeline-access", scan, self_test_fn=self_test, description=__doc__)

if __name__ == "__main__":
    sys.exit(main())
