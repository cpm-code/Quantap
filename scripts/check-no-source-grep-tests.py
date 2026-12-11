#!/usr/bin/env python3
"""Fail if a Quantap test reads a .swift file to assert text presence.

Tests must call the code. A source(...) helper, or any read of a .swift
path followed by a text check, does not exercise behaviour.

Two play-path locks stay, because those callbacks cannot run under XCTest:

  QuantapTests/Audio/Support/AudioDeadlineTests.swift
    testCallbackSourceDoesNotEnterSwiftOrTakeALock
  QuantapTests/Audio/Support/AudioDeadlineDSPTests.swift
    testDSPIngressSourcePacksInt32

Rule: docs/testing.md (Adding tests).

Usage:
  scripts/check-no-source-grep-tests.py            # self-test + scan
  scripts/check-no-source-grep-tests.py --self-test
"""

from __future__ import annotations

import re
import sys

from gate_lib import (
    ROOT,
    rel_posix,
    run_gate_main,
    swift_skip_comment,
    swift_skip_string,
    swift_strip_comments_preserve_strings,
)

TEST_ROOT = ROOT / "QuantapTests"

# path, function name. Do not add a row.
ALLOWED = {
    (
        "QuantapTests/Audio/Support/AudioDeadlineTests.swift",
        "testCallbackSourceDoesNotEnterSwiftOrTakeALock",
    ),
    (
        "QuantapTests/Audio/Support/AudioDeadlineDSPTests.swift",
        "testDSPIngressSourcePacksInt32",
    ),
}

SWIFT_LITERAL = re.compile(r'"[^"\n]*\.swift"')
READS_FILE = re.compile(r"contentsOf")
SOURCE_CALL = re.compile(r"(?<![\w])source\s*\(\s*\"[^\"]*\.swift\"", re.DOTALL)
FUNC_DECL = re.compile(r"\bfunc\s+(test\w+)\b")

def find_funcs(text: str) -> list[tuple[str, str, int]]:
    """Return (name, body, line) for every function. Body includes nested funcs."""
    n = len(text)
    i = 0
    depth = 0
    found: list[tuple[str, str, int]] = []
    while i < n:
        if text.startswith("//", i) or text.startswith("/*", i):
            i = swift_skip_comment(text, i)
            continue
        if text[i] == '"':
            i = swift_skip_string(text, i)
            continue
        if text[i] == "{":
            depth += 1
            i += 1
            continue
        if text[i] == "}":
            depth = max(0, depth - 1)
            i += 1
            continue
        if text.startswith("func ", i) and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            match = re.match(r"func\s+([A-Za-z_][A-Za-z0-9_]*)", text[i:])
            if match is None:
                i += 5
                continue
            name = match.group(1)
            brace_at = depth
            j = i + match.end()
            while j < n:
                if text.startswith("//", j) or text.startswith("/*", j):
                    j = swift_skip_comment(text, j)
                    continue
                if text[j] == '"':
                    j = swift_skip_string(text, j)
                    continue
                if text[j] == "{":
                    k = j + 1
                    nested = 1
                    while k < n and nested:
                        if text.startswith("//", k) or text.startswith("/*", k):
                            k = swift_skip_comment(text, k)
                            continue
                        if text[k] == '"':
                            k = swift_skip_string(text, k)
                            continue
                        if text[k] == "{":
                            nested += 1
                        elif text[k] == "}":
                            nested -= 1
                        k += 1
                    found.append((name, text[i:k], text.count("\n", 0, i) + 1))
                    i = k
                    depth = brace_at
                    break
                j += 1
            else:
                i += 5
            continue
        i += 1
    return found
def violation(name: str, body: str) -> str | None:
    """Why this function is a source-grep, or None."""
    if name == "source":
        return "helper source(...) reads a source file"
    stripped = swift_strip_comments_preserve_strings(body)
    if SOURCE_CALL.search(stripped):
        return 'calls source("….swift")'
    if READS_FILE.search(stripped) and SWIFT_LITERAL.search(stripped):
        return "reads a .swift file (contentsOf) and can assert on its text"
    return None
def scan_text(path: str, text: str) -> list[str]:
    """Violations in one test file. path is repo-relative, using slashes."""
    declared = len(FUNC_DECL.findall(text))
    funcs = find_funcs(text)
    found_tests = sum(1 for name, _, _ in funcs if name.startswith("test"))
    if found_tests < declared:
        return [
            (
                f"source-grep: {path}: lexer found {found_tests} test funcs, "
                f"source declares {declared}. Fail closed."
            )
        ]
    messages: list[str] = []
    for name, body, line in funcs:
        if (path, name) in ALLOWED:
            continue
        why = violation(name, body)
        if why is None:
            continue
        messages.append(
            f"source-grep: {path}:{line}: {name} {why}. "
            "Call the code. Do not read a .swift file and grep, contains, or regex it."
        )
    return messages
def scan_tree() -> list[str]:
    messages: list[str] = []
    for path in sorted(TEST_ROOT.rglob("*.swift")):
        rel = rel_posix(path)
        messages.extend(scan_text(rel, path.read_text(encoding="utf-8")))
    return messages
def self_test() -> int:
    bad_read = '''
    func testReadsSwift() {
        let text = try String(contentsOf: root.appendingPathComponent("Foo.swift"), encoding: .utf8)
        XCTAssertTrue(text.contains("let"))
    }
    '''
    bad_helper_call = '''
    func testViaHelper() {
        let text = try source("AudioCaptureEngineTapIdentityIO.swift")
        XCTAssertTrue(text.contains("publish"))
    }
    '''
    bad_helper_def = '''
    func source(_ name: String) throws -> String {
        try String(contentsOf: url.appendingPathComponent(name), encoding: .utf8)
    }
    '''
    ok_json = '''
    func testReadsJSON() {
        let text = try String(contentsOf: url.appendingPathComponent("cases.json"), encoding: .utf8)
        XCTAssertTrue(text.contains("rate"))
    }
    '''
    ok_name_only = '''
    func testNamesAFile() {
        XCTAssertTrue(files.contains("AnalyserPanel.swift"))
    }
    '''
    ok_comment = '''
    func testCommentMentionsSource() {
        // String(contentsOf: "Foo.swift") is not a read
        let text = try String(contentsOf: url, encoding: .utf8)
        XCTAssertFalse(text.isEmpty)
    }
    '''
    allowed_body = '''
    func testCallbackSourceDoesNotEnterSwiftOrTakeALock() throws {
        let text = try String(contentsOf: root.appendingPathComponent("AudioCaptureEngine.swift"), encoding: .utf8)
        XCTAssertFalse(text.contains("malloc"))
    }
    '''
    cases = [
        ("bad read", "QuantapTests/ExampleTests.swift", bad_read, True),
        ("bad helper call", "QuantapTests/ExampleTests.swift", bad_helper_call, True),
        ("bad helper def", "QuantapTests/ExampleTests.swift", bad_helper_def, True),
        ("json read", "QuantapTests/ExampleTests.swift", ok_json, False),
        ("filename assert", "QuantapTests/ExampleTests.swift", ok_name_only, False),
        ("comment mention", "QuantapTests/ExampleTests.swift", ok_comment, False),
        (
            "allowed lock",
            "QuantapTests/Audio/Support/AudioDeadlineTests.swift",
            allowed_body,
            False,
        ),
        (
            "same read outside the lock",
            "QuantapTests/Audio/Support/AudioDeadlineTests.swift",
            allowed_body.replace(
                "testCallbackSourceDoesNotEnterSwiftOrTakeALock",
                "testNewSourceGrep",
            ),
            True,
        ),
    ]
    fails: list[str] = []
    for label, path, text, expect in cases:
        got = bool(scan_text(path, text))
        if got != expect:
            fails.append(f"{label}: expected {'fail' if expect else 'pass'}, got {'fail' if got else 'pass'}")
    if fails:
        print("source-grep self-test failed:")
        for item in fails:
            print(f"  {item}")
        return 1
    print("source-grep self-test: OK")
    return 0
def main() -> int:
    return run_gate_main("source-grep", scan_tree, self_test_fn=self_test, description=__doc__)
if __name__ == "__main__":
    sys.exit(main())
