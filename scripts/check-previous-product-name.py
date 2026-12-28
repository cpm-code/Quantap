#!/usr/bin/env python3
"""The previous product name may appear only in the leftover virtual-device check.

New UI, docs, skills, comments, paths, and tests must use Quantap.
The old Application Support folder and bundle id are gone; do not write
new files there. The only remaining token is the virtual-device name
match in quantap_paths_is_own_virtual_device, so a leftover device is
still recognized.

Usage:
  scripts/check-previous-product-name.py
  scripts/check-previous-product-name.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import ROOT, SKIP_REPO_DIR_NAMES, rel_posix, run_gate_main

# Previous product name, lowercased. Keep this token out of other repo text.
PREVIOUS = "airaudio"
PREVIOUS_RE = re.compile(re.escape(PREVIOUS), re.IGNORECASE)

# Leftover virtual-device recognition only.
ALLOWED = {
    "Quantap/Audio/Native/Host/HostDiagPresentationBridge.cpp": re.compile(
        r'n\.find\(\s*"' + re.escape(PREVIOUS) + r'"\s*\)'
    ),
}

SCAN_SUFFIXES = {
    ".swift",
    ".h",
    ".hpp",
    ".cpp",
    ".c",
    ".mm",
    ".m",
    ".md",
    ".mdc",
    ".txt",
    ".py",
    ".sh",
    ".plist",
    ".pbxproj",
    ".xcconfig",
    ".entitlements",
}

SELF = Path(__file__).resolve().relative_to(ROOT).as_posix()


def iter_scan_files() -> list[Path]:
    files: list[Path] = []
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        if any(part in SKIP_REPO_DIR_NAMES for part in path.relative_to(ROOT).parts):
            continue
        if path.suffix not in SCAN_SUFFIXES:
            continue
        rel = rel_posix(path)
        if rel == SELF:
            continue
        files.append(path)
    return files


def scan() -> list[str]:
    errors: list[str] = []
    for path in iter_scan_files():
        rel = rel_posix(path)
        allow = ALLOWED.get(rel)
        try:
            lines = path.read_text(encoding="utf-8").splitlines()
        except UnicodeDecodeError:
            continue
        for i, line in enumerate(lines, start=1):
            if not PREVIOUS_RE.search(line):
                continue
            if allow is not None and allow.search(line):
                continue
            errors.append(f"{rel}:{i}: previous product name — use Quantap")
    return errors


def self_test() -> None:
    assert PREVIOUS_RE.search("AirAudio leftover")
    assert PREVIOUS_RE.search(PREVIOUS)
    assert not PREVIOUS_RE.search("Quantap")
    allowed = ALLOWED["Quantap/Audio/Native/Host/HostDiagPresentationBridge.cpp"]
    assert allowed.search('n.find("airaudio") != std::string::npos')
    assert not allowed.search('return "airaudio";')


def main() -> int:
    return run_gate_main("check-previous-product-name", scan, self_test_fn=self_test, description=__doc__)


if __name__ == "__main__":
    sys.exit(main())
