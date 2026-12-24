#!/usr/bin/env python3
"""Fail when a parameter is silenced with `(void)name;` instead of removed.

Discarding a return value, `(void)someCall()`, is fine. So is `(void)member`
when `member` is not a parameter of the enclosing function.

Usage:
  scripts/check-unused-parameters.py
  scripts/check-unused-parameters.py --self-test

Runs on Python 3.9+ with the standard library only.
"""

from __future__ import annotations

import re
import sys

from gate_lib import iter_tree_files, rel_posix, run_gate_main
from gate_lib import strip_cpp_preserve_offsets as strip_offsets

VOID_PARAM = re.compile(r"^[ \t]*\(void\)([A-Za-z_][A-Za-z0-9_]*)[ \t]*;[ \t]*$", re.MULTILINE)
IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
TYPE_WORDS = {
    "const", "volatile", "unsigned", "signed", "int", "long", "short", "char",
    "float", "double", "void", "bool", "auto", "struct", "class", "enum",
    "static", "inline", "extern", "virtual", "constexpr", "noexcept",
    "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t",
    "uint32_t", "uint64_t", "size_t", "ssize_t",
}
SKIP_NAMES = {"if", "for", "while", "switch", "catch", "else"}


def param_names(param_text: str) -> set[str]:
    parts: list[str] = []
    depth = 0
    angle = 0
    start = 0
    for i, c in enumerate(param_text):
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif c == "<" and depth == 0:
            angle += 1
        elif c == ">" and depth == 0 and angle:
            angle -= 1
        elif c == "," and depth == 0 and angle == 0:
            parts.append(param_text[start:i])
            start = i + 1
    tail = param_text[start:]
    if tail.strip() or parts:
        parts.append(tail)
    names: set[str] = set()
    for part in parts:
        if part.strip() in {"", "void", "..."}:
            continue
        pointer = re.search(r"\(\s*\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)", part)
        if pointer:
            names.add(pointer.group(1))
            continue
        idents = [t for t in IDENT.findall(part.split("=")[0]) if t not in TYPE_WORDS]
        if idents:
            names.add(idents[-1])
    return names


def enclosing_param_names(stripped: str, pos: int) -> set[str]:
    depth = 0
    i = pos
    brace = -1
    while i >= 0:
        c = stripped[i]
        if c == "}":
            depth += 1
        elif c == "{":
            if depth == 0:
                brace = i
                break
            depth -= 1
        i -= 1
    if brace < 0:
        return set()
    close = stripped.rfind(")", 0, brace)
    if close < 0:
        return set()
    depth = 0
    i = close
    open_paren = -1
    while i >= 0:
        c = stripped[i]
        if c == ")":
            depth += 1
        elif c == "(":
            depth -= 1
            if depth == 0:
                open_paren = i
                break
        i -= 1
    if open_paren < 0:
        return set()
    j = open_paren - 1
    while j >= 0 and stripped[j].isspace():
        j -= 1
    end = j + 1
    while j >= 0 and (stripped[j].isalnum() or stripped[j] == "_"):
        j -= 1
    fname = stripped[j + 1 : end]
    if not fname or fname in SKIP_NAMES:
        return set()
    return param_names(stripped[open_paren + 1 : close])


def function_span(stripped: str, pos: int) -> tuple[int, int]:
    depth = 0
    i = pos
    brace = -1
    while i >= 0:
        c = stripped[i]
        if c == "}":
            depth += 1
        elif c == "{":
            if depth == 0:
                brace = i
                break
            depth -= 1
        i -= 1
    if brace < 0:
        return -1, -1
    depth = 0
    for k in range(brace, len(stripped)):
        if stripped[k] == "{":
            depth += 1
        elif stripped[k] == "}":
            depth -= 1
            if depth == 0:
                return brace, k
    return brace, len(stripped)


def violations(text: str) -> list[tuple[int, str]]:
    stripped = strip_offsets(text)
    found: list[tuple[int, str]] = []
    for match in VOID_PARAM.finditer(text):
        name = match.group(1)
        if name not in enclosing_param_names(stripped, match.start()):
            continue
        start, end = function_span(stripped, match.start())
        if start >= 0 and re.search(
            r"\b" + re.escape(name) + r"\b",
            stripped[start:match.start()] + stripped[match.end():end],
        ):
            # Used in another branch (a preprocessor arm, for example).
            continue
        line = text.count("\n", 0, match.start()) + 1
        found.append((line, name))
    return found


def scan() -> list[str]:
    rows: list[str] = []
    for path in iter_tree_files(
        ("Quantap", "QuantapTests"),
        suffixes=frozenset({".c", ".cpp", ".h", ".hpp", ".m", ".mm"}),
        skip_dot_components=True,
    ):
        rel = rel_posix(path)
        if rel.startswith("Quantap/Audio/Native/ThirdParty/"):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for line, name in violations(text):
            rows.append(f"{rel}:{line}: unused parameter '{name}' silenced with (void); remove it")
    return rows


def self_test() -> int:
    bad = "int foo(int silent, int bits) {\n    (void)silent;\n    return bits;\n}\n"
    good = "int foo(int bits) {\n    return bits;\n}\n"
    discard = "void bar(int bits) {\n    (void)foo(bits);\n}\n"
    member = "void run() {\n#ifndef __APPLE__\n    (void)mThreadPolicy;\n#endif\n}\n"
    branched = "int foo(int obj) {\n#if 0\n    return obj;\n#else\n    (void)obj;\n    return 0;\n#endif\n}\n"
    if violations(bad) != [(2, "silent")]:
        print("self-test: missed a silenced parameter", file=sys.stderr)
        return 1
    if violations(good) or violations(discard) or violations(member) or violations(branched):
        print("self-test: flagged a legal (void)", file=sys.stderr)
        return 1
    return 0


def main() -> int:
    return run_gate_main("check-unused-parameters", scan, self_test_fn=self_test)


if __name__ == "__main__":
    sys.exit(main())
