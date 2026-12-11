#!/usr/bin/env python3
"""RT contract lint — functions marked `QUANTAP_RT` must not allocate, lock,
block, sleep or format.

For every function definition in Quantap/Audio/Native whose signature carries
`QUANTAP_RT`, the body (comments and strings stripped) and the bodies of the
free functions it calls that are defined in the same tree (transitively) are
checked for banned tokens. A `for (;;)` / `while (true)` needs a
`// RT-BOUND:` comment on the line before it saying why it terminates.

A call can be cut from the walk with `// RT-OFF: <why>` on the call's line,
for a branch that never runs on RT (for example control-only setup).

Known findings that a later change removes are listed in
scripts/rt-contract-baseline.txt (`path | rule | code` plus a reason). The
lint fails on any finding not listed there, and on a listed entry that no
longer matches, so the list only shrinks.

Usage:
  scripts/check-rt-contract.py
  scripts/check-rt-contract.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

from gate_lib import ROOT, baseline_rows_skip_hash_comments
from gate_lib import strip_cpp_preserve_offsets as strip

NATIVE = ROOT / "Quantap" / "Audio" / "Native"
BASELINE = ROOT / "scripts" / "rt-contract-baseline.txt"
# Play-path entries that must be QUANTAP_RT roots. DSP process_words is not
# in this list: overlap waits and a control lock still sit on that path.
REQUIRED_RT_ROOTS = (
    "quantapTapIOProc",
    "quantapLoopbackAURender",
    "quantapLocalDACAURender",
    "quantap_tap_path_on_buffer",
    "packReadySlots",
    "packFloat",
    "packFloatCore",
    "quantap_tap_pack_float",
)


def missing_required_roots(idx: dict[str, list[Func]]) -> list[str]:
    errors: list[str] = []
    for name in REQUIRED_RT_ROOTS:
        if not any(f.rt for f in idx.get(name, [])):
            errors.append(f"{name}: play-path entry must be defined with QUANTAP_RT")
    return errors

SUFFIXES = {".cpp", ".hpp", ".h", ".mm"}
SKIP_DIRS = {"NativeTests"}

BANNED = [
    (re.compile(r"\bnew\s+[A-Za-z_(]"), "new"),
    (re.compile(r"\bdelete\b(?!\s*;)"), "delete"),
    (re.compile(r"\b(malloc|calloc|realloc|free|posix_memalign)\s*\("), "heap call"),
    (re.compile(r"[.>](resize|assign|reserve|push_back|emplace_back|shrink_to_fit)\s*\("), "container growth"),
    (re.compile(r"\bstd::(string|function|vector|map|unordered_map|deque|list)\b"), "allocating std type"),
    (re.compile(r"\b(v?s?n?printf|fprintf|puts|std::cout|std::cerr)\b"), "printf-family"),
    (re.compile(r"\bos_log\w*\b"), "os_log"),
    (re.compile(r"\b(usleep|nanosleep|sleep|sched_yield)\s*\("), "sleep / yield"),
    (re.compile(r"\b(semaphore_wait|semaphore_timedwait|dispatch_\w+)\s*\("), "blocking wait / dispatch"),
    (re.compile(r"[.>](wait|waitFor)\s*\("), "blocking wait"),
    (re.compile(r"\b(pthread_mutex_\w+|pthread_cond_\w+|os_unfair_lock_lock)\s*\("), "lock"),
    (re.compile(r"\bstd::(mutex|lock_guard|unique_lock|scoped_lock)\b"), "lock"),
    (re.compile(r"\bUnfairLock(?:Guard)?\b"), "lock"),
    (re.compile(r"[.>]lock\s*\("), "lock"),
    (re.compile(r"while\s*\([^)]*test_and_set"), "spin gate"),
    (re.compile(r"\b(fopen|fwrite|fread|write|read|open|close)\s*\(\s*[^)]"), "file I/O"),
    (re.compile(r"\bthrow\b"), "throw"),
]
UNBOUNDED = re.compile(r"\bfor\s*\(\s*;\s*;\s*\)|\bwhile\s*\(\s*(true|1)\s*\)")
CALL = re.compile(r"(?<![.\w>:])((?:[A-Za-z_]\w*::)*[A-Za-z_]\w*)\s*\(")
KEYWORDS = {
    "if", "for", "while", "switch", "return", "sizeof", "alignof", "decltype",
    "static_cast", "reinterpret_cast", "const_cast", "dynamic_cast", "noexcept",
    "defined", "__has_cpp_attribute", "catch",
}

@dataclass
class Func:
    name: str
    path: Path
    line: int
    body: str  # stripped
    raw: str  # original text of the body
    rt: bool
    calls: list[tuple[str, int, str]] = field(default_factory=list)

SIG_END = re.compile(r"\)\s*(const\s*)?(QUANTAP_RT\s*)?(noexcept\s*)?(override\s*)?(->\s*[\w:<>*& ]+)?\{")
NAME_BEFORE = re.compile(r"((?:[A-Za-z_]\w*::)*~?[A-Za-z_]\w*)\s*$")

def match_paren_back(s: str, close: int) -> int:
    depth = 0
    for i in range(close, -1, -1):
        if s[i] == ")":
            depth += 1
        elif s[i] == "(":
            depth -= 1
            if depth == 0:
                return i
    return -1

def match_brace(s: str, open_: int) -> int:
    depth = 0
    for i in range(open_, len(s)):
        if s[i] == "{":
            depth += 1
        elif s[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(s) - 1

def parse(path: Path) -> list[Func]:
    raw = path.read_text(encoding="utf-8", errors="replace")
    s = strip(raw)
    funcs: list[Func] = []
    for m in SIG_END.finditer(s):
        close = m.start()
        open_p = match_paren_back(s, close)
        if open_p < 0:
            continue
        nm = NAME_BEFORE.search(s[:open_p])
        if nm is None:
            continue
        name = nm.group(1)
        base = name.split("::")[-1]
        if base in KEYWORDS or base in {"operator"}:
            continue
        # Skip lambdas / control statements / calls: require a type-ish token before the name.
        before = s[max(0, nm.start() - 80):nm.start()].rstrip()
        if not before or before[-1] in "=,(!&|?:+-" and not before.endswith("::"):
            continue
        if re.search(r"\b(return|else|do)\s*$", before):
            continue
        brace = m.end() - 1
        end = match_brace(s, brace)
        body = s[brace:end + 1]
        sig = s[open_p:brace]
        line = s.count("\n", 0, nm.start()) + 1
        funcs.append(Func(base, path, line, body, raw[brace:end + 1], "QUANTAP_RT" in sig))
    return funcs

def index() -> dict[str, list[Func]]:
    out: dict[str, list[Func]] = {}
    for p in sorted(NATIVE.rglob("*")):
        if p.suffix not in SUFFIXES or any(d in p.parts for d in SKIP_DIRS):
            continue
        for f in parse(p):
            out.setdefault(f.name, []).append(f)
    return out

def finding(f: Func, i: int, what: str, line: str) -> tuple[str, str]:
    """(baseline key, display text). The key has no line number."""
    rel = f.path.relative_to(ROOT)
    code = " ".join(line.split())[:100]
    return f"{rel} | {what} | {code}", f"{rel}:{f.line + i}: {what}: {code}"
def load_baseline() -> set[str]:
    return baseline_rows_skip_hash_comments(BASELINE)
def body_findings(f: Func) -> list[tuple[str, str]]:
    out: list[tuple[str, str]] = []
    raw_lines = f.raw.split("\n")
    lines = f.body.split("\n")
    for i, line in enumerate(lines):
        for rx, what in BANNED:
            m = rx.search(line)
            if not m:
                continue
            if what == "file I/O":
                start = m.start()
                if start > 0 and line[start - 1] in ".>":
                    continue
            out.append(finding(f, i, what, line))
        if UNBOUNDED.search(line):
            prev = raw_lines[i - 1] if i > 0 else ""
            here = raw_lines[i]
            if "RT-BOUND:" not in prev and "RT-BOUND:" not in here:
                out.append(finding(f, i, "unbounded loop without // RT-BOUND:", line))
    return out
LOCAL_BINDING = re.compile(r"\bauto\s*&?\s*([A-Za-z_]\w*)\s*=")
def callees(f: Func, idx: dict[str, list[Func]]) -> list[Func]:
    """Functions a body may call. Names are resolved by spelling, so: a local
    lambda / variable shadows every definition, and a definition in the
    caller's own file wins over same-named ones elsewhere."""
    out: list[Func] = []
    raw_lines = f.raw.split("\n")
    local = set(LOCAL_BINDING.findall(f.body))
    for i, line in enumerate(f.body.split("\n")):
        if "RT-OFF:" in raw_lines[i]:
            continue
        for m in CALL.finditer(line):
            name = m.group(1).split("::")[-1]
            if name in KEYWORDS or name == f.name or name in local:
                continue
            found = idx.get(name, [])
            same_file = [g for g in found if g.path == f.path]
            out.extend(same_file or found)
    return out
def check(idx: dict[str, list[Func]]) -> list[tuple[str, str]]:
    problems: list[tuple[str, str]] = []
    seen_report: set[str] = set()
    roots = [f for fs in idx.values() for f in fs if f.rt]
    for root in roots:
        stack = [(root, [root.name])]
        visited: set[tuple[str, int]] = set()
        while stack:
            f, trail = stack.pop()
            key = (str(f.path), f.line)
            if key in visited:
                continue
            visited.add(key)
            for key, text in body_findings(f):
                msg = text if f is root else f"{text}  (reached from {' -> '.join(trail)})"
                if key not in seen_report:
                    seen_report.add(key)
                    problems.append((key, msg))
            for c in callees(f, idx):
                if len(trail) < 12:
                    stack.append((c, trail + [c.name]))
    return problems
def self_test() -> int:
    sample = (
        "static int helper(int n) { void* p = malloc(4); return n; }\n"
        "int good(int n) QUANTAP_RT {\n"
        "    // RT-BOUND: n frames\n"
        "    for (;;) { if (--n == 0) break; }\n"
        "    return helper(n);\n"
        "}\n"
    )
    tmp = Path("/tmp/check-rt-contract-self-test.cpp")
    tmp.write_text(sample, encoding="utf-8")
    funcs = parse(tmp)
    idx: dict[str, list[Func]] = {}
    for f in funcs:
        f.path = ROOT / "self-test.cpp"
        idx.setdefault(f.name, []).append(f)
    got = check(idx)
    if len(got) != 1 or "heap call" not in got[0][1] or "good -> helper" not in got[0][1]:
        print("self-test: expected one transitive heap finding, got:", got, file=sys.stderr)
        return 1
    print("check-rt-contract: self-test ok")
    return 0
def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    idx = index()
    missing = missing_required_roots(idx)
    if missing:
        print("check-rt-contract: required play-path QUANTAP_RT roots missing:")
        for e in missing:
            print("  " + e)
        return 1
    roots = sum(1 for fs in idx.values() for f in fs if f.rt)
    problems = check(idx)
    baseline = load_baseline()
    found = {key for key, _ in problems}
    new = [text for key, text in problems if key not in baseline]
    stale = sorted(baseline - found)
    if new or stale:
        if new:
            print(f"check-rt-contract: {len(new)} new finding(s) under {roots} QUANTAP_RT function(s)")
            for text in new:
                print("  " + text)
        if stale:
            print(f"check-rt-contract: {len(stale)} baseline entr(y/ies) no longer found; delete them:")
            for key in stale:
                print("  " + key)
        return 1
    print(f"check-rt-contract: ok ({roots} QUANTAP_RT functions, {len(baseline)} baselined)")
    return 0
if __name__ == "__main__":
    sys.exit(main())
