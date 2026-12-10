#!/usr/bin/env python3
"""Keep the docs/testing.md Coverage map in lockstep with QuantapTests.

Fails when the ``**QuantapTests/<folder>/``** stem lists do not match the
``.swift`` files on disk (count or names). Does not rewrite the native C++
belt summary line.

Usage:
  scripts/check-testing-inventory.py
  scripts/check-testing-inventory.py --write
  scripts/check-testing-inventory.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

from gate_lib import ROOT, rel_posix

TESTS = ROOT / "QuantapTests"
DOCS = ROOT / "docs" / "testing.md"

FOLDER_RE = re.compile(
    r"^\*\*`QuantapTests/([^`]+)`\*\* \((\d+)\): (.+)$"
)
STEM_RE = re.compile(r"`([^`]+)`")


def tree_inventory() -> dict[str, list[str]]:
    inventory: dict[str, list[str]] = {}
    for path in TESTS.rglob("*.swift"):
        rel = path.parent.relative_to(TESTS).as_posix()
        if rel == ".":
            rel = ""
        else:
            rel = rel + "/"
        inventory.setdefault(rel, []).append(path.stem)
    return {k: sorted(v, key=str.lower) for k, v in sorted(inventory.items())}


def format_line(folder: str, stems: list[str]) -> str:
    names = ", ".join(f"`{s}`" for s in stems)
    return f"**`QuantapTests/{folder}`** ({len(stems)}): {names}"


def parse_map(text: str) -> tuple[str, list[str], dict[str, list[str]], str]:
    lines = text.splitlines(keepends=True)
    start = None
    end = None
    for i, line in enumerate(lines):
        if line.startswith("## Coverage map"):
            start = i
            continue
        if start is not None and i > start and line.startswith("## "):
            end = i
            break
    if start is None:
        raise ValueError("docs/testing.md: missing ## Coverage map")
    if end is None:
        end = len(lines)
    prefix = "".join(lines[:start])
    section = "".join(lines[start:end])
    suffix = "".join(lines[end:])
    parsed: dict[str, list[str]] = {}
    for raw in section.splitlines():
        match = FOLDER_RE.match(raw)
        if not match:
            continue
        folder, _count, rest = match.group(1), int(match.group(2)), match.group(3)
        parsed[folder] = STEM_RE.findall(rest)
    return prefix, section.splitlines(keepends=True), parsed, suffix


def rewrite_section(section_lines: list[str], inventory: dict[str, list[str]]) -> str:
    out: list[str] = []
    seen: set[str] = set()
    for line in section_lines:
        match = FOLDER_RE.match(line.rstrip("\n"))
        if not match:
            out.append(line)
            continue
        folder = match.group(1)
        if folder not in inventory:
            continue
        seen.add(folder)
        formatted = format_line(folder, inventory[folder])
        out.append(formatted + "\n")
    # Append any new folders before the trailing blank / native line.
    missing = [f for f in inventory if f not in seen]
    if missing:
        insert_at = len(out)
        for i in range(len(out) - 1, -1, -1):
            if out[i].startswith("**`QuantapTests/"):
                insert_at = i + 1
                break
        for folder in missing:
            out.insert(insert_at, format_line(folder, inventory[folder]) + "\n")
            insert_at += 1
    return "".join(out)


def scan() -> list[str]:
    errors: list[str] = []
    inventory = tree_inventory()
    text = DOCS.read_text(encoding="utf-8")
    _, _, parsed, _ = parse_map(text)
    all_folders = list(dict.fromkeys([*parsed.keys(), *inventory.keys()]))
    for folder in all_folders:
        want = inventory.get(folder, [])
        got = parsed.get(folder, [])
        if folder not in inventory:
            errors.append(f"docs/testing.md: {folder!r} listed but no QuantapTests files")
            continue
        if folder not in parsed:
            errors.append(
                f"docs/testing.md: missing QuantapTests/{folder} ({len(want)} file(s) on disk)"
            )
            continue
        if got != want:
            missing = [s for s in want if s not in got]
            extra = [s for s in got if s not in want]
            bits = []
            if missing:
                bits.append("missing " + ", ".join(missing))
            if extra:
                bits.append("stale " + ", ".join(extra))
            if not bits:
                bits.append("order or count differs")
            errors.append(f"docs/testing.md: QuantapTests/{folder} — {'; '.join(bits)}")
    return errors


def write_docs() -> None:
    inventory = tree_inventory()
    text = DOCS.read_text(encoding="utf-8")
    prefix, section_lines, _, suffix = parse_map(text)
    DOCS.write_text(prefix + rewrite_section(section_lines, inventory) + suffix, encoding="utf-8")


def self_test() -> None:
    line = format_line("App/Setup/", ["SettingsManagerDoorTests", "SettingsManagerTests"])
    match = FOLDER_RE.match(line)
    assert match is not None
    assert match.group(1) == "App/Setup/"
    assert int(match.group(2)) == 2
    assert STEM_RE.findall(match.group(3)) == ["SettingsManagerDoorTests", "SettingsManagerTests"]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="rewrite the Coverage map lists")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    self_test()
    if args.self_test:
        print("check-testing-inventory self-test: OK")
        return 0
    if args.write:
        write_docs()
        errors = scan()
        if errors:
            print("check-testing-inventory --write left mismatches:")
            for msg in errors:
                print(f"  {msg}")
            return 1
        print("check-testing-inventory: wrote docs/testing.md Coverage map")
        return 0
    errors = scan()
    if errors:
        print("check-testing-inventory: Coverage map does not match QuantapTests/")
        for msg in errors:
            print(f"  {msg}")
        print("  rewrite with: python3 scripts/check-testing-inventory.py --write")
        return 1
    print("check-testing-inventory: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
