#!/usr/bin/env python3
"""Split over-cap NativeTests *PolicyTests.cpp into a named sibling TU."""
from __future__ import annotations
import argparse
import re
import sys
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
def peel_name(stem: str) -> str:
    if stem.endswith("PolicyTests"):
        return stem[: -len("PolicyTests")] + "PolicyBeltPolicyTests"
    return stem + "Belt"
def split_file(path: Path, peer_stem: str | None) -> tuple[Path, str, str] | None:
    text = path.read_text(encoding="utf-8")
    lines = text.splitlines()
    runner_m = re.search(r"^int (run\w+)\(\)", text, re.M)
    if not runner_m:
        return None
    runner = runner_m.group(1)
    runner_line = next(i for i, ln in enumerate(lines) if ln.startswith(f"int {runner}("))
    calls: list[str] = []
    for ln in lines[runner_line + 1 :]:
        if ln.strip() == "return 0;" or "failureCount()" in ln:
            if "return" in ln and ";" in ln:
                break
        m = re.match(r"\s+(\w+)\(\);", ln)
        if m:
            calls.append(m.group(1))
    uses_fail_counter = "failureCount()" in text[runner_line : runner_line + 80]
    if len(calls) < 2:
        return None
    mid = len(calls) // 2
    first_calls, second_calls = calls[:mid], calls[mid:]
    ns_start = None
    ns_end = None
    for i, ln in enumerate(lines):
        if ln.strip() == "namespace {" and ns_start is None:
            ns_start = i
        elif ns_start is not None and ln.strip() == "} // namespace":
            ns_end = i
            break
    if ns_start is not None and ns_end is not None:
        header = "\n".join(lines[:ns_start])
        test_body = "\n".join(lines[ns_start + 1 : ns_end])
        tail = "\n".join(lines[ns_end + 1 : runner_line])
    else:
        header = "\n".join(lines[: runner_line])
        while header and not header.splitlines()[-1].strip():
            header = "\n".join(header.splitlines()[:-1])
        test_body = ""
        for m in re.finditer(r"^void (test\w+)\(\)", text, re.M):
            if m.start() < runner_line * 80:
                pass
        test_body = text.split("int " + runner)[0]
        if "namespace {" in test_body:
            return None
        header_lines = []
        body_lines = []
        in_test = False
        for ln in lines[:runner_line]:
            if re.match(r"^void test\w+\(\)", ln):
                in_test = True
            if in_test:
                body_lines.append(ln)
            else:
                header_lines.append(ln)
        header = "\n".join(header_lines).rstrip()
        test_body = "\n".join(body_lines)
    if not test_body.strip():
        test_body = "\n".join(
            ln for ln in lines[:runner_line] if re.match(r"^void test", ln) or ln.startswith("}")
        )
    test_names = re.findall(r"^void (test\w+)\(\)", test_body, re.M)
    if not test_names:
        test_names = re.findall(r"^void (test\w+)\(\)", text[:runner_line], re.M)
    first_set = set(first_calls)
    second_set = set(second_calls)
    def extract_tests(names: set[str], corpus: str) -> str:
        chunks: list[str] = []
        for m in re.finditer(r"^void (test\w+)\(\) \{\n", corpus, re.M):
            name = m.group(1)
            if name not in names:
                continue
            start = m.start()
            end = corpus.find("\nvoid test", start + 1)
            if end < 0:
                end = len(corpus)
            else:
                end = corpus.rfind("\n", start, end)
            chunk = corpus[start:end].strip()
            if chunk:
                chunks.append(chunk)
        if not chunks:
            for m in re.finditer(r"^void (test\w+)\(\)", corpus, re.M):
                name = m.group(1)
                if name not in names:
                    continue
                start_line = corpus[: m.start()].count("\n")
                sub = corpus.splitlines()
                end_line = len(sub)
                for j in range(start_line + 1, len(sub)):
                    if j > start_line and re.match(r"^void test\w+\(\)", sub[j]):
                        end_line = j
                        break
                chunks.append("\n".join(sub[start_line:end_line]).strip())
        return "\n\n".join(chunks).strip() + ("\n" if chunks else "")
    full_test_corpus = test_body if test_body else "\n".join(lines[:runner_line])
    part_a = extract_tests(first_set, full_test_corpus)
    part_b = extract_tests(second_set, full_test_corpus)
    if not part_a or not part_b:
        part_a = extract_tests(first_set, text[:runner_line])
        part_b = extract_tests(second_set, text[:runner_line])
    if not part_a or not part_b:
        return None
    peer_stem = peer_stem or peel_name(path.stem)
    peel_runner = runner.replace("PolicyTests", "PolicyBeltPolicyTests")
    if peel_runner == runner:
        peel_runner = runner + "Belt"
    ret_line = (
        "    return quantap::native_test::failureCount() - start;\n"
        if uses_fail_counter
        else "    return 0;\n"
    )
    prelude = (
        "    const int start = quantap::native_test::failureCount();\n"
        if uses_fail_counter
        else ""
    )
    runner_a = (
        f"int {runner}() {{\n"
        f"{prelude}"
        + "\n".join(f"    {c}();" for c in first_calls)
        + f"\n    return quantap::native_test::failureCount() - start;\n"
        if uses_fail_counter
        else f"int {runner}() {{\n" + "\n".join(f"    {c}();" for c in first_calls) + "\n    return 0;\n"
    )
    if not uses_fail_counter:
        runner_a = f"int {runner}() {{\n" + "\n".join(f"    {c}();" for c in first_calls) + "\n    return 0;\n}\n"
    else:
        runner_a = (
            f"int {runner}() {{\n    const int start = quantap::native_test::failureCount();\n"
            + "\n".join(f"    {c}();" for c in first_calls)
            + "\n    return quantap::native_test::failureCount() - start;\n}\n"
        )
    runner_b = (
        f"int {peel_runner}() {{\n    const int start = quantap::native_test::failureCount();\n"
        + "\n".join(f"    {c}();" for c in second_calls)
        + "\n    return quantap::native_test::failureCount() - start;\n}\n"
        if uses_fail_counter
        else f"int {peel_runner}() {{\n"
        + "\n".join(f"    {c}();" for c in second_calls)
        + "\n    return 0;\n}\n"
    )
    main_runner = (
        f"int {peel_runner}();\n\n"
        f"int {runner}() {{\n"
        f"    const int before = quantap::native_test::failureCount();\n"
        f"    {runner.split('run')[1][0].lower() + runner[4:].replace('PolicyTests', '')}();\n"
    )
    # simpler delegating runner
    main_runner = (
        f"int {peel_runner}();\n\n"
        f"int {runner}() {{\n"
        f"    const int before = quantap::native_test::failureCount();\n"
        f"    {peel_runner}();\n"
        f"    return quantap::native_test::failureCount() - before;\n"
        if not uses_fail_counter
        else f"int {peel_runner}();\n\nint {runner}() {{\n    const int a = {peel_runner}();\n    const int b = "
    )
    if uses_fail_counter:
        main_a = (
            f"int {peel_runner}();\n\n"
            f"int {runner}() {{\n"
            f"    const int before = quantap::native_test::failureCount();\n"
            + "\n".join(f"    {c}();" for c in first_calls)
            + f"\n    const int belt = {peel_runner}();\n"
            f"    const int after = quantap::native_test::failureCount();\n"
            f"    return (after - before) + belt;\n"
            f"}}\n"
        )
    else:
        main_a = (
            f"int {peel_runner}();\n\n"
            f"int {runner}() {{\n"
            + "\n".join(f"    {c}();" for c in first_calls)
            + f"\n    return {peel_runner}();\n"
            f"}}\n"
        )
    peer = path.with_name(f"{peer_stem}.cpp")
    part_a_file = header + "\n\nnamespace {\n\n" + part_a + "\n} // namespace\n\n" + (
        f"int {runner}() {{\n    const int start = quantap::native_test::failureCount();\n"
        + "\n".join(f"    {c}();" for c in first_calls)
        + "\n    return quantap::native_test::failureCount() - start;\n}\n"
        if uses_fail_counter and ns_start is not None
        else runner_a
    )
    # rewrite main file: keep header + part_a tests + delegating runner
    if ns_start is not None:
        path.write_text(header + "\n\nnamespace {\n\n" + part_a + "\n} // namespace\n\n" + main_a, encoding="utf-8")
    else:
        path.write_text(header.rstrip() + "\n\n" + part_a + "\n" + main_a, encoding="utf-8")
  # peer: header + part_b only (tests at file scope if no namespace)
    if ns_start is not None:
        peer_body = header + "\n\nnamespace {\n\n" + part_b + "\n} // namespace\n\n" + runner_b
    else:
        peer_body = header.rstrip() + "\n\n" + part_b + "\n" + runner_b
    peer.write_text(peer_body, encoding="utf-8")
    return peer, runner, peel_runner
def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("cpp")
    ap.add_argument("--peer-stem", default="")
    args = ap.parse_args()
    path = ROOT / args.cpp if not Path(args.cpp).is_absolute() else Path(args.cpp)
    peer = args.peer_stem.strip() or None
    out = split_file(path, peer)
    if out is None:
        print(f"could not split {path}", file=sys.stderr)
        return 1
    peer_path, runner, peel_runner = out
    print(peer_path.name, peel_runner)
    return 0
if __name__ == "__main__":
    sys.exit(main())
