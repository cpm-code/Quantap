#!/usr/bin/env python3
"""Forbid uncancelled ``await Task.detached`` and unstored ``Task.detached``.

Use ``runDetachedCancellable`` / ``runDetachedCancellableThrowing`` in
``Quantap/Audio/Support/CancellableDetachedTask.swift`` so structured task
cancellation propagates to the detached worker, or store the returned ``Task``
handle so the owner can cancel it on teardown.

Usage:
  scripts/check-detached-task-hygiene.py
  scripts/check-detached-task-hygiene.py --list
  scripts/check-detached-task-hygiene.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import line_of, prod_swift_paths, rel_posix, run_gate_main, strip_swift

ALLOWED = frozenset({"Quantap/Audio/Support/CancellableDetachedTask.swift"})
AWAIT_DETACHED_RE = re.compile(
    r"\b(?:try[?!]?\s+await\s+|await\s+(?:try[?!]?\s+)?)Task\.detached\b"
)
DETACHED_RE = re.compile(r"\bTask\.detached\b")


def _is_stored_or_returned(code: str, start: int) -> bool:
    j = start - 1
    while j >= 0 and code[j].isspace():
        j -= 1
    if j < 0:
        return False
    ch = code[j]
    if ch == "=":
        # Reject explicit discard (`_ = Task.detached`) and comparison operators.
        if j > 0 and code[j - 1] in "=!<>":
            return False
        k = j - 1
        while k >= 0 and code[k].isspace():
            k -= 1
        return not (k >= 0 and code[k] == "_" and (k == 0 or not (code[k - 1].isalnum() or code[k - 1] == "_")))
    if ch in "(,[:":
        return True
    word_end = j + 1
    word_start = word_end
    while word_start > 0 and (code[word_start - 1].isalnum() or code[word_start - 1] == "_"):
        word_start -= 1
    return code[word_start:word_end] == "return"


def scan_text(text: str, rel: str) -> list[str]:
    if rel in ALLOWED:
        return []
    raw_lines = text.splitlines()
    code = strip_swift(text)
    hits: list[str] = []
    await_spans: list[tuple[int, int]] = []
    for m in AWAIT_DETACHED_RE.finditer(code):
        await_spans.append(m.span())
        lineno = line_of(text, m.start())
        snippet = raw_lines[lineno - 1].strip() if 0 < lineno <= len(raw_lines) else ""
        hits.append(f"  [await-detached] {rel}:{lineno}  {snippet}")
    for m in DETACHED_RE.finditer(code):
        if any(s <= m.start() and m.end() <= e for s, e in await_spans):
            continue
        if not _is_stored_or_returned(code, m.start()):
            lineno = line_of(text, m.start())
            snippet = raw_lines[lineno - 1].strip() if 0 < lineno <= len(raw_lines) else ""
            hits.append(f"  [unstored-detached] {rel}:{lineno}  {snippet}")
    return hits


def scan_file(path: Path) -> list[str]:
    rel = rel_posix(path)
    if rel in ALLOWED:
        return []
    return scan_text(path.read_text(encoding="utf-8"), rel)


def run_scan() -> list[str]:
    hits: list[str] = []
    for path in prod_swift_paths():
        hits.extend(scan_file(path))
    return hits


def self_test() -> int:
    assert scan_text("let x = await Task.detached { 1 }.value", "Quantap/App/Foo.swift")
    assert scan_text("let x = try await Task.detached(priority: .utility) { 1 }.value", "Quantap/Audio/Bar.swift")
    assert scan_text("let x = await try Task.detached { 1 }.value", "Quantap/App/Baz.swift")
    assert scan_text("let x = await Task.detached { 1 }.value", "Quantap/Music/Foo.swift")
    assert scan_text("let x = await Task.detached { 1 }.value", "Quantap/Network/Bar.swift")
    multi = scan_text("let x = await\n    Task.detached { 1 }.value", "Quantap/App/Multi.swift")
    assert len(multi) == 1 and ":1 " in multi[0], multi
    multi_try = scan_text("let x = try\n    await\n    Task.detached { 1 }.value", "Quantap/App/MultiTry.swift")
    assert len(multi_try) == 1 and ":1 " in multi_try[0], multi_try
    assert not scan_text("let x = await Task.detached { 1 }.value", "Quantap/Audio/Support/CancellableDetachedTask.swift")
    assert not scan_text("let task = Task.detached { 1 }", "Quantap/App/Foo.swift")
    assert not scan_text("self.task = Task.detached(priority: .utility) { 1 }", "Quantap/App/Foo.swift")
    assert not scan_text("return Task.detached { 1 }", "Quantap/App/Foo.swift")
    assert not scan_text("tasks.append(Task.detached { 1 })", "Quantap/App/Foo.swift")
    unstored = scan_text("func f() {\n    Task.detached(priority: .utility) { }\n}", "Quantap/App/Unstored.swift")
    assert len(unstored) == 1 and "[unstored-detached]" in unstored[0] and ":2 " in unstored[0], unstored
    discarded = scan_text("func f() {\n    _ = Task.detached { }\n}", "Quantap/App/Discard.swift")
    assert len(discarded) == 1 and "[unstored-detached]" in discarded[0], discarded
    assert not scan_text("// await Task.detached { 1 }.value", "Quantap/App/Foo.swift")
    assert not scan_text("// Task.detached { }", "Quantap/App/Foo.swift")
    assert not scan_text('let s = "await Task.detached { 1 }"', "Quantap/App/Foo.swift")
    return 0


def main() -> int:
    return run_gate_main(
        "check-detached-task-hygiene",
        run_scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
    )


if __name__ == "__main__":
    sys.exit(main())
