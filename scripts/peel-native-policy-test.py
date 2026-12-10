#!/usr/bin/env python3
"""Split an over-cap NativeTests *PolicyTests.cpp into two TUs at mid test list."""
from __future__ import annotations
import argparse
import re
import sys
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
def split_file(path: Path, suffix: str) -> tuple[Path, str, str] | None:
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines()
    runner_m = re.search(r"^int (run\w+)\(\)", text, re.M)
    if not runner_m:
        return None
    runner = runner_m.group(1)
    runner_line = next(i for i, ln in enumerate(lines) if ln.startswith(f"int {runner}("))
  # collect test calls in runner
    calls: list[str] = []
    for ln in lines[runner_line + 1 :]:
        if ln.strip() == "return 0;":
            break
        m = re.match(r"\s+(\w+)\(\);", ln)
        if m:
            calls.append(m.group(1))
    if len(calls) < 4:
        return None
    mid = len(calls) // 2
    first_calls, second_calls = calls[:mid], calls[mid:]
    # locate anonymous namespace test functions
    ns_start = next(i for i, ln in enumerate(lines) if ln.strip() == "namespace {")
    ns_end = next(i for i, ln in enumerate(lines) if i > ns_start and ln.strip() == "} // namespace")
    header = "\n".join(lines[:ns_start])
    test_lines = lines[ns_start + 1 : ns_end]
    body = "\n".join(test_lines)
    test_names = re.findall(r"^void (test\w+)\(\)", body, re.M)
    if not test_names:
        return None
    first_set = set(first_calls)
    second_set = set(second_calls)
    def extract_tests(names: set[str]) -> str:
        chunks: list[str] = []
        for m in re.finditer(r"^void (test\w+)\(\) \{\n", body, re.M):
            name = m.group(1)
            if name not in names:
                continue
            start = m.start()
            end = body.find("\nvoid test", start + 1)
            if end < 0:
                end = len(body)
            chunks.append(body[start:end].rstrip())
        return "\n\n".join(chunks).strip() + "\n"
    part_a = extract_tests(first_set)
    part_b = extract_tests(second_set)
    if not part_a or not part_b:
        return None
    peel_a = f"{runner}PeelA"
    peel_b = f"{runner}PeelB"
    runner_a = f"int {peel_a}() {{\n" + "\n".join(f"    {c}();" for c in first_calls) + "\n    return 0;\n}\n"
    runner_b = f"int {peel_b}() {{\n" + "\n".join(f"    {c}();" for c in second_calls) + "\n    return 0;\n}\n"
    main_runner = (
        f"int {peel_b}();\n\n"
        f"int {runner}() {{\n"
        f"    {peel_a}();\n"
        f"    {peel_b}();\n"
        f"    return 0;\n"
        f"}}\n"
    )
    stem = path.stem
    peer = path.with_name(f"{stem}{suffix}.cpp")
    part_a_file = (
        header
        + "\n\nnamespace {\n\n"
        + part_a
        + "\n\n} // namespace\n\n"
        + runner_a
    )
    part_b_file = header + "\n\nnamespace {\n\n" + part_b + "\n\n} // namespace\n\n" + runner_b
    path.write_text(
        header
        + "\n\nnamespace {\n\n"
        + part_a
        + "\n\n} // namespace\n\n"
        + runner_a
        + main_runner,
        encoding="utf-8",
    )
    peer.write_text(part_b_file, encoding="utf-8")
    return peer, runner, f"{runner}PeelB"
def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("cpp")
    ap.add_argument("--suffix", default="PeelB")
    args = ap.parse_args()
    path = Path(args.cpp)
    if not path.is_file():
        print(f"missing {path}", file=sys.stderr)
        return 1
    out = split_file(path, args.suffix)
    if out is None:
        print(f"could not split {path}", file=sys.stderr)
        return 1
    peer, runner, peel_b = out
    print(peer.name, runner, peel_b)
    return 0
if __name__ == "__main__":
    sys.exit(main())
