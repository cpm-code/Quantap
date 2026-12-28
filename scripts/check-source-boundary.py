#!/usr/bin/env python3
"""Enforce source-boundary isolation across Quantap/App.

Rules:
  1. Forbid `isMusicSource` and non-label `usesLoopback` across
     Quantap/App/{DSP,Pipe,Output,Library,Session,Dashboard}/, except the two
     test-only computed property declarations in StreamSessionPresentationFacts.swift
     and StreamSessionPresentationHandoff.swift and parameter uses in
     DashboardControlChrome.swift.
  2. Forbid `activeSourceKind` and `inputSource` in Quantap/App/{DSP,Pipe,Output}/
     and downstream Quantap/App/Session/ coordinators.
  3. Forbid `.music.` anywhere under Quantap/App/Library/.

Usage:
  scripts/check-source-boundary.py
  scripts/check-source-boundary.py --list
  scripts/check-source-boundary.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import ROOT, rel_posix, run_gate_main, strip_swift

RULE1_DIRS = (
    "Quantap/App/DSP",
    "Quantap/App/Pipe",
    "Quantap/App/Output",
    "Quantap/App/Library",
    "Quantap/App/Session",
    "Quantap/App/Dashboard",
)
RULE1_RE = re.compile(r"\bisMusicSource\b|\busesLoopback\b(?!\s*:)")
RULE1_ALLOW_DECLS: dict[str, re.Pattern[str]] = {
    "Quantap/App/Session/StreamSessionPresentationFacts.swift": re.compile(
        r"^\s*var\s+isMusicSource\s*:\s*Bool\s*\{"
    ),
    "Quantap/App/Session/StreamSessionPresentationHandoff.swift": re.compile(
        r"^\s*var\s+usesLoopback\s*:\s*Bool\s*\{"
    ),
}
RULE1_ALLOW_FILES = frozenset({"Quantap/App/Dashboard/DashboardControlChrome.swift"})

RULE2_DIRS = (
    "Quantap/App/DSP",
    "Quantap/App/Pipe",
    "Quantap/App/Output",
)
RULE2_SESSION_GLOBS = (
    "SessionOutput*.swift",
    "SessionDevice*.swift",
    "SessionDSP*.swift",
    "SessionAnalyser*.swift",
    "SessionStartup.swift",
    "StreamSessionDiagnostic.swift",
    "StreamSessionDSPRestore.swift",
    "StreamSessionPipeMode.swift",
    "StreamSessionChromeSync*.swift",
)
RULE2_RE = re.compile(r"\b(activeSourceKind|inputSource)\b")

RULE3_DIR = "Quantap/App/Library"
RULE3_RE = re.compile(r"\.music\.")


def _scan_rule1_text(text: str, rel: str) -> list[str]:
    if rel in RULE1_ALLOW_FILES:
        return []
    allow_re = RULE1_ALLOW_DECLS.get(rel)
    code = strip_swift(text)
    hits: list[str] = []
    for lineno, line in enumerate(code.splitlines(), 1):
        if not RULE1_RE.search(line):
            continue
        if allow_re and allow_re.match(line):
            continue
        hits.append(f"  [source-branch] {rel}:{lineno}: {line.strip()}")
    return hits


def _scan_rule2_text(text: str, rel: str) -> list[str]:
    code = strip_swift(text)
    hits: list[str] = []
    for lineno, line in enumerate(code.splitlines(), 1):
        if RULE2_RE.search(line):
            hits.append(f"  [downstream-source-kind] {rel}:{lineno}: {line.strip()}")
    return hits


def _scan_rule3_text(text: str, rel: str) -> list[str]:
    code = strip_swift(text)
    hits: list[str] = []
    for lineno, line in enumerate(code.splitlines(), 1):
        if RULE3_RE.search(line):
            hits.append(f"  [library-touches-music] {rel}:{lineno}: {line.strip()}")
    return hits


def _swift_files_in(rel_dir: str) -> list[Path]:
    base = ROOT / rel_dir
    if not base.is_dir():
        return []
    return sorted(base.rglob("*.swift"))


def _rule2_files() -> list[Path]:
    seen: set[Path] = set()
    files: list[Path] = []
    for rel_dir in RULE2_DIRS:
        for path in _swift_files_in(rel_dir):
            if path not in seen:
                seen.add(path)
                files.append(path)
    session_dir = ROOT / "Quantap/App/Session"
    if session_dir.is_dir():
        for pattern in RULE2_SESSION_GLOBS:
            for path in sorted(session_dir.glob(pattern)):
                if path not in seen:
                    seen.add(path)
                    files.append(path)
    return files


def run_scan() -> list[str]:
    hits: list[str] = []
    for rel_dir in RULE1_DIRS:
        for path in _swift_files_in(rel_dir):
            hits.extend(_scan_rule1_text(path.read_text(encoding="utf-8"), rel_posix(path)))
    for path in _rule2_files():
        hits.extend(_scan_rule2_text(path.read_text(encoding="utf-8"), rel_posix(path)))
    for path in _swift_files_in(RULE3_DIR):
        hits.extend(_scan_rule3_text(path.read_text(encoding="utf-8"), rel_posix(path)))
    return hits


def self_test() -> int:
    # Rule 1: forbids isMusicSource / usesLoopback except allowlisted decls & labels.
    assert len(_scan_rule1_text("if session.isMusicSource { }", "Quantap/App/DSP/Foo.swift")) == 1
    assert len(_scan_rule1_text("if session.usesLoopback { }", "Quantap/App/Output/Foo.swift")) == 1
    assert not _scan_rule1_text("foo(usesLoopback: flag)", "Quantap/App/Dashboard/DashboardView.swift")
    assert not _scan_rule1_text("/* isMusicSource */ // usesLoopback", "Quantap/App/DSP/Foo.swift")
    assert not _scan_rule1_text(
        "    var isMusicSource: Bool {\n        playbackEngine.activeSourceKind == .appleMusic\n    }\n",
        "Quantap/App/Session/StreamSessionPresentationFacts.swift",
    )
    assert len(
        _scan_rule1_text(
            "    func foo() -> Bool { isMusicSource }\n",
            "Quantap/App/Session/StreamSessionPresentationFacts.swift",
        )
    ) == 1
    assert not _scan_rule1_text(
        "    var usesLoopback: Bool {\n        playbackEngine.capturesFromLoopback\n    }\n",
        "Quantap/App/Session/StreamSessionPresentationHandoff.swift",
    )
    assert not _scan_rule1_text(
        "static func enabled(usesLoopback: Bool) -> Bool { usesLoopback }",
        "Quantap/App/Dashboard/DashboardControlChrome.swift",
    )

    # Rule 2: forbids activeSourceKind / inputSource in downstream coordinators.
    assert len(_scan_rule2_text("if activeSourceKind == .appleMusic {}", "Quantap/App/DSP/Foo.swift")) == 1
    assert len(_scan_rule2_text("let src = session.inputSource", "Quantap/App/Session/SessionOutputFoo.swift")) == 1
    assert not _scan_rule2_text('// activeSourceKind inputSource\nlet s = "inputSource"', "Quantap/App/Pipe/Foo.swift")

    # Rule 3: forbids .music. under Library/.
    assert len(_scan_rule3_text("session?.music.musicPlaying = true", "Quantap/App/Library/Foo.swift")) == 1
    assert not _scan_rule3_text("// session.music.musicPlaying", "Quantap/App/Library/Foo.swift")
    assert not _scan_rule3_text('let s = "a.music.b"', "Quantap/App/Library/Foo.swift")
    return 0


def main() -> int:
    return run_gate_main(
        "check-source-boundary",
        run_scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
    )


if __name__ == "__main__":
    sys.exit(main())
