#!/usr/bin/env python3
"""Split *PolicyTests.cpp at mid runner into <Stem>BeltPolicyTests.cpp."""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
def split_file(path: Path) -> tuple[str, str, str] | None:
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines()
    runner_m = re.search(r"^int (run\w+)\(\) \{", text, re.MULTILINE)
    if not runner_m:
        return None
    runner = runner_m.group(1)
    runner_line = next(i for i, ln in enumerate(lines) if ln.startswith(f"int {runner}("))
    calls: list[str] = []
    for ln in lines[runner_line + 1 :]:
        if re.search(r"^\s*return\b", ln):
            break
        m = re.match(r"\s+(\w+)\(\);", ln)
        if m:
            calls.append(m.group(1))
    if len(calls) < 2:
        return None
    mid = len(calls) // 2
    first_calls, second_calls = calls[:mid], calls[mid:]
    uses_counter = "failureCount()" in "\n".join(lines[runner_line : runner_line + 6])
    ns_start = next((i for i, ln in enumerate(lines) if ln.strip() == "namespace {"), None)
    ns_end = next((i for i, ln in enumerate(lines) if i > (ns_start or 0) and ln.strip() == "} // namespace"), None)
    if ns_start is not None and ns_end is not None:
        header = "\n".join(lines[:ns_start]).rstrip()
        body = "\n".join(lines[ns_start + 1 : ns_end])
        use_ns = True
    else:
        header = "\n".join(lines[:runner_line])
        # global tests: header is includes until first void test
        first_test = next(i for i, ln in enumerate(lines) if re.match(r"^void test", ln))
        header = "\n".join(lines[:first_test]).rstrip()
        body = "\n".join(lines[first_test:runner_line])
        use_ns = False
    def extract(names: set[str]) -> str:
        chunks: list[str] = []
        for m in re.finditer(r"^void (test\w+)\(\) \{", body, re.MULTILINE):
            name = m.group(1)
            if name not in names:
                continue
            start = m.start()
            nxt = body.find("\nvoid test", start + 1)
            chunk = body[start : nxt if nxt >= 0 else len(body)].rstrip()
            chunks.append(chunk)
        return "\n\n".join(chunks)
    part_a = extract(set(first_calls))
    part_b = extract(set(second_calls))
    if not part_a or not part_b:
        return None
    stem = path.stem
    belt_runner = runner.replace("PolicyTests", "BeltPolicyTests")
    if belt_runner == runner:
        belt_runner = runner + "Belt"
    peer_stem = stem.replace("PolicyTests", "BeltPolicyTests") if stem.endswith("PolicyTests") else stem + "Belt"
    peer = path.with_name(peer_stem + ".cpp")
    def wrap_tests(tests: str) -> str:
        if use_ns:
            return header + "\n\nnamespace {\n\n" + tests + "\n\n} // namespace\n\n"
        return header + "\n\n" + tests + "\n\n"
    if uses_counter:
        runner_a = (
            wrap_tests(part_a)
            + f"int {runner}() {{\n"
            f"    const int before = quantap::native_test::failureCount();\n"
            + "\n".join(f"    {c}();" for c in first_calls)
            + f"\n    const int belt = {belt_runner}();\n"
            f"    const int after = quantap::native_test::failureCount();\n"
            f"    return (after - before) + belt;\n"
            f"}}\n"
        )
        runner_b = (
            wrap_tests(part_b)
            + f"int {belt_runner}() {{\n"
            f"    const int start = quantap::native_test::failureCount();\n"
            + "\n".join(f"    {c}();" for c in second_calls)
            + "\n    return quantap::native_test::failureCount() - start;\n}\n"
        )
    else:
        runner_a = (
            wrap_tests(part_a)
            + f"int {belt_runner}();\n\n"
            f"int {runner}() {{\n"
            + "\n".join(f"    {c}();" for c in first_calls)
            + f"\n    return {belt_runner}();\n}}\n"
        )
        runner_b = (
            wrap_tests(part_b) + f"int {belt_runner}() {{\n" + "\n".join(f"    {c}();" for c in second_calls) + "\n    return 0;\n}\n"
        )
    path.write_text(runner_a, encoding="utf-8")
    peer.write_text(runner_b, encoding="utf-8")
    return peer_stem + ".cpp", runner, belt_runner
def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("files", nargs="+")
    args = ap.parse_args()
    ok = 0
    for rel in args.files:
        path = ROOT / rel
        out = split_file(path)
        if out is None:
            print(f"FAIL {rel}", file=sys.stderr)
            continue
        print("OK", out[0], out[2])
        ok += 1
    return 0 if ok else 1
if __name__ == "__main__":
    sys.exit(main())
