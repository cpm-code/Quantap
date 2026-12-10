#!/usr/bin/env python3
"""Fail Team-sign / notarize / Developer ID product paths.

Quantap stays ad-hoc / anonymous. Release scripts already require
TeamIdentifier=not set. This check refuses the workflows and tokens that
would assume a Team ID or notary profile.

Scans scripts/, .github/, and project signing files. Docs may still explain
the ban. Public identity (names, paths, trailers) stays in
scripts/check-privacy-preflight.py.

Usage:
  scripts/check-adhoc-signing.py
  scripts/check-adhoc-signing.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from gate_lib import ROOT, SKIP_REPO_DIR_NAMES, rel_posix, run_gate_main

SELF = Path(__file__).resolve().relative_to(ROOT).as_posix()

BANNED_NAMES = frozenset(
    {
        "notarize-release.sh",
        "check-team-sign-ready.sh",
        "TeamSignReady",
    }
)
TOKEN_RE = re.compile(
    r"notarytool|notarize-release|check-team-sign-ready|TeamSignReady|"
    r"Developer ID Application"
)
SCAN_SUFFIXES = {
    ".sh",
    ".py",
    ".yml",
    ".yaml",
    ".pbxproj",
    ".xcconfig",
    ".plist",
    ".entitlements",
}
SCAN_ROOTS = ("scripts", ".github", "Quantap", "Quantap.xcodeproj")


def iter_scan_files() -> list[Path]:
    files: list[Path] = []
    for root_name in SCAN_ROOTS:
        root = ROOT / root_name
        if not root.exists():
            continue
        for path in root.rglob("*"):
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
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        if any(part in SKIP_REPO_DIR_NAMES for part in path.relative_to(ROOT).parts):
            continue
        if path.name in BANNED_NAMES:
            errors.append(f"{rel_posix(path)}: banned signing / notarize filename")
    for path in iter_scan_files():
        rel = rel_posix(path)
        for i, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            m = TOKEN_RE.search(line)
            if m:
                errors.append(f"{rel}:{i}: banned signing token {m.group(0)}")
    return errors


def self_test() -> int:
    assert TOKEN_RE.search("xcrun notarytool submit")
    assert TOKEN_RE.search("Developer ID Application")
    assert "notarize-release.sh" in BANNED_NAMES
    assert not TOKEN_RE.search("TeamIdentifier=not set")
    print("check-adhoc-signing: self-test ok")
    return 0


def main() -> int:
    return run_gate_main("check-adhoc-signing", scan, self_test_fn=self_test, description=__doc__)


if __name__ == "__main__":
    sys.exit(main())
