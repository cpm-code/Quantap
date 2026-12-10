#!/usr/bin/env python3
"""Fail production use of the leftover float PCM client entry.

After CATap pack, the play path stays in the integer domain. Official already
prefers `quantap_dsp_block_process_words`. This check only locks the named
ban: production source under Quantap/ must not call or mention
`processInterleavedFloat32`. Tests may still use it for goldens.

Allowed float / float64 exceptions (do not invent more without extending
this list and the bit-perfect / DSP tests):

1. CATap source hop — float32 before first pack/snap.
2. DSP — int32 words, lift float64, process, pack Int.
3. Analyser / spectrum FFT — meter only; not back into the pipe.
4. Local DAC fillFloat — only when integer AUHAL declined; from packed Int.
5. Non-Music Kaiser SRC — float64 interior then src_pack (Music never uses it).
6. Software volume — double multiply, store Int.
7. Grid / LSB probe — CATap float for Source Out grid vote only.
8. Test-only — processInterleavedFloat32 / quantap_dsp_widen / grid 0 goldens.

Usage:
  scripts/check-integer-after-tap.py
  scripts/check-integer-after-tap.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from gate_lib import ROOT, SOURCE_EXTS, iter_tree_files, rel_posix, run_gate_main

BANNED = re.compile(r"\bprocessInterleavedFloat32\b")
SKIP_DIRS = {"NativeTests"}


def production_files() -> list[Path]:
    files: list[Path] = []
    for path in iter_tree_files(("Quantap",), suffixes=SOURCE_EXTS, skip_dot_components=True):
        if any(part in SKIP_DIRS for part in path.relative_to(ROOT).parts):
            continue
        files.append(path)
    return files


def scan(files: list[Path] | None = None) -> list[str]:
    errors: list[str] = []
    for path in files if files is not None else production_files():
        rel = rel_posix(path)
        for i, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if BANNED.search(line):
                errors.append(f"{rel}:{i}: production must not use processInterleavedFloat32")
    return errors


def self_test() -> int:
    assert BANNED.search("pipe.processInterleavedFloat32(p)")
    assert not BANNED.search("processWords")
    print("check-integer-after-tap: self-test ok")
    return 0


def main() -> int:
    return run_gate_main("check-integer-after-tap", scan, self_test_fn=self_test, description=__doc__)


if __name__ == "__main__":
    sys.exit(main())
