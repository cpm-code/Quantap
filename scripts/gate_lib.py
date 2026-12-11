"""Repo walks, baselines, and comment/string stripping for scripts/check-*.py."""
from __future__ import annotations

import argparse
import re
import sys
from collections.abc import Callable, Iterator, Sequence
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE_TOPS = ("Quantap", "QuantapTests")
SOURCE_EXTS = frozenset({".swift", ".c", ".cpp", ".h", ".hpp", ".m", ".mm"})
SKIP_REPO_DIR_NAMES = frozenset({".git", "DerivedData", "build", ".build", "xcuserdata"})
PROD_SWIFT_SKIP_MARKERS = ("/QuantapTests/", "/NativeTests/")
def rel_posix(path: Path, *, base: Path = ROOT) -> str:
    return path.relative_to(base).as_posix()
def has_dot_path_component(path: Path, *, base: Path = ROOT) -> bool:
    return any(part.startswith(".") for part in path.relative_to(base).parts)
def iter_tree_files(
    tops: Sequence[str],
    *,
    suffixes: frozenset[str] | None = None,
    skip_dot_components: bool = False,
    skip_dir_names: frozenset[str] | None = None,
) -> Iterator[Path]:
    for top in tops:
        base = ROOT / top
        if not base.is_dir():
            continue
        for path in base.rglob("*"):
            if not path.is_file():
                continue
            if skip_dir_names and any(part in skip_dir_names for part in path.parts):
                continue
            if suffixes is not None and path.suffix not in suffixes:
                continue
            if skip_dot_components and has_dot_path_component(path):
                continue
            yield path
def source_rel_line_counts(
    tops: Sequence[str] = SOURCE_TOPS,
    suffixes: frozenset[str] = SOURCE_EXTS,
) -> dict[str, int]:
    return {
        rel_posix(path): len(path.read_text(encoding="utf-8").split("\n"))
        for path in iter_tree_files(tops, suffixes=suffixes, skip_dot_components=True)
    }
def is_production_swift_rel(rel: str) -> bool:
    return not any(marker in f"/{rel}/" for marker in PROD_SWIFT_SKIP_MARKERS)
def prod_swift_paths(*, under: Path | None = None) -> list[Path]:
    root = under or (ROOT / "Quantap")
    if not root.is_dir():
        return []
    return [p for p in sorted(root.rglob("*.swift")) if is_production_swift_rel(rel_posix(p))]
def baseline_rows_skip_hash_comments(path: Path) -> set[str]:
    if not path.is_file():
        return set()
    return {raw.split("#", 1)[0].strip() for raw in path.read_text(encoding="utf-8").splitlines() if raw.split("#", 1)[0].strip()}
def baseline_rows_skip_line_comments(path: Path) -> list[str]:
    if not path.is_file():
        return []
    return [s for line in path.read_text(encoding="utf-8").splitlines() if (s := line.strip()) and not s.startswith("#")]
def line_of(text: str, index: int) -> int:
    return text.count("\n", 0, index) + 1
def _strip_c_spans(text: str, *, keep_quote_markers: bool) -> str:
    out: list[str] = []
    i, n = 0, len(text)
    while i < n:
        c, nxt = text[i], text[i + 1] if i + 1 < n else ""
        if c == "/" and nxt == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and nxt == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            span = j - i
            out.append(
                (c + " " * max(span - 2, 0) + (c if span >= 2 else ""))
                if keep_quote_markers
                else " " * span
            )
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)
strip_c = lambda text: _strip_c_spans(text, keep_quote_markers=True)
strip_c_blank_literals = lambda text: _strip_c_spans(text, keep_quote_markers=False)
def strip_swift(text: str) -> str:
    out: list[str] = []
    i, n = 0, len(text)
    while i < n:
        c, nxt = text[i], text[i + 1] if i + 1 < n else ""
        if c == "/" and nxt == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c == "/" and nxt == "*":
            depth, j = 1, i + 2
            while j < n and depth:
                if text.startswith("/*", j):
                    depth, j = depth + 1, j + 2
                elif text.startswith("*/", j):
                    depth, j = depth - 1, j + 2
                else:
                    j += 1
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif c == "#" and re.match(r'#+"', text[i:]):
            hashes = re.match(r"#+", text[i:]).group(0)
            body = i + len(hashes)
            delim = '"""' if text.startswith('"""', body) else '"'
            end = text.find(delim + hashes, body + len(delim))
            end = n if end < 0 else end + len(delim) + len(hashes)
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = end
        elif text.startswith('"""', i):
            end = text.find('"""', i + 3)
            end = n if end < 0 else end + 3
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = end
        elif c == '"':
            j = i + 1
            while j < n and text[j] != '"' and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strip_cpp_preserve_offsets(text: str) -> str:
    out = list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j):
                out[k] = " "
            i = j
        elif c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                if out[k] != "\n":
                    out[k] = " "
            i = j
        elif c in "\"'":
            if c == "'" and i > 0 and text[i - 1].isalnum():
                i += 1
                continue
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            for k in range(i + 1, min(j, n)):
                if out[k] != "\n":
                    out[k] = " "
            i = j + 1
        else:
            i += 1
    return "".join(out)


def drop_cplusplus_blocks(text: str) -> str:
    lines = text.split("\n")
    out: list[str] = []
    depth_stack: list[bool] = []
    for line in lines:
        s = line.strip()
        if re.match(r"#\s*if(def)?\s+(defined\s*\(\s*)?__cplusplus", s):
            depth_stack.append(True)
            out.append("")
            continue
        if re.match(r"#\s*if", s):
            depth_stack.append(False)
        elif re.match(r"#\s*(else|elif)", s) and depth_stack and depth_stack[-1]:
            depth_stack[-1] = False
            out.append("")
            continue
        elif re.match(r"#\s*endif", s):
            was_cpp = depth_stack.pop() if depth_stack else False
            if was_cpp:
                out.append("")
                continue
        out.append("" if any(depth_stack) else line)
    return "\n".join(out)


def swift_skip_string(text: str, i: int) -> int:
    n = len(text)
    if text.startswith('"""', i) or text.startswith("'''", i):
        quote = text[i : i + 3]
        end = text.find(quote, i + 3)
        return n if end < 0 else end + 3
    i += 1
    while i < n:
        if text[i] == "\\":
            i += 2
            continue
        if text[i] == '"':
            return i + 1
        if text[i] == "\n":
            return i
        i += 1
    return n


def swift_skip_comment(text: str, i: int) -> int:
    n = len(text)
    if text.startswith("//", i):
        end = text.find("\n", i)
        return n if end < 0 else end + 1
    end = text.find("*/", i + 2)
    return n if end < 0 else end + 2


def swift_strip_comments_preserve_strings(text: str) -> str:
    n, out, i = len(text), [], 0
    while i < n:
        if text.startswith("//", i) or text.startswith("/*", i):
            nxt = swift_skip_comment(text, i)
            out.append(" " * (nxt - i))
            i = nxt
            continue
        if text[i] == '"':
            nxt = swift_skip_string(text, i)
            out.append(text[i:nxt])
            i = nxt
            continue
        out.append(text[i])
        i += 1
    return "".join(out)


def run_gate_main(
    gate_name: str,
    scan_fn: Callable[[], Sequence[str]],
    *,
    self_test_fn: Callable[[], int | None] | None = None,
    description: str | None = None,
) -> int:
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if self_test_fn is not None:
        rc = self_test_fn()
        if rc is not None and rc != 0:
            return rc
    if args.self_test:
        print(f"{gate_name}: self-test ok")
        return 0
    rows = list(scan_fn())
    if rows:
        print(f"{gate_name}: {len(rows)} violation(s)", file=sys.stderr)
        for row in rows:
            print(row, file=sys.stderr)
        return 1
    print(f"{gate_name}: ok")
    return 0
