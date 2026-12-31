"""Repo walks, baselines, and comment/string stripping for scripts/check-*.py."""
from __future__ import annotations

import argparse
import importlib.util
import re
import sys
from collections.abc import Callable, Iterator, Sequence
from dataclasses import dataclass
from pathlib import Path
from types import ModuleType

ROOT = Path(__file__).resolve().parent.parent
SOURCE_TOPS = ("Quantap", "QuantapCore", "QuantapTests", "QuantapCoreTests")
SOURCE_EXTS = frozenset({".swift", ".c", ".cpp", ".h", ".hpp", ".m", ".mm"})
SKIP_REPO_DIR_NAMES = frozenset({".git", "DerivedData", "build", ".build", "xcuserdata"})
PROD_SWIFT_SKIP_MARKERS = ("/QuantapTests/", "/QuantapCoreTests/", "/NativeTests/")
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
    if under is not None:
        if not under.is_dir():
            return []
        return [p for p in sorted(under.rglob("*.swift")) if is_production_swift_rel(rel_posix(p))]
    found: list[Path] = []
    for root in (ROOT / "Quantap", ROOT / "QuantapCore"):
        if root.is_dir():
            found.extend(p for p in sorted(root.rglob("*.swift")) if is_production_swift_rel(rel_posix(p)))
    return found
def baseline_rows_skip_hash_comments(path: Path) -> set[str]:
    if not path.is_file():
        return set()
    return {raw.split("#", 1)[0].strip() for raw in path.read_text(encoding="utf-8").splitlines() if raw.split("#", 1)[0].strip()}
def baseline_rows_skip_line_comments(path: Path) -> list[str]:
    if not path.is_file():
        return []
    return [s for line in path.read_text(encoding="utf-8").splitlines() if (s := line.strip()) and not s.startswith("#")]


def read_numeric_baseline(path: Path) -> int:
    if not path.is_file():
        raise FileNotFoundError(f"missing baseline file: {path}")
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if line:
            return int(line)
    raise ValueError(f"no numeric baseline found in {path}")


def write_numeric_baseline(path: Path, count: int, header_lines: Sequence[str] = ()) -> None:
    prefix = "".join(f"{line}\n" for line in header_lines)
    path.write_text(f"{prefix}{count}\n", encoding="utf-8")


def write_line_baseline(path: Path, rows: Sequence[str], header_lines: Sequence[str] = ()) -> None:
    prefix = "".join(f"{line}\n" for line in header_lines)
    body = "\n".join(rows) + ("\n" if rows else "")
    path.write_text(prefix + body, encoding="utf-8")


def check_numeric_ratchet(
    actual: int,
    baseline: int,
    *,
    gate_name: str,
    label: str = "",
    unit: str = "",
    hits: Sequence[str] = (),
    exact: bool = True,
    above_hint: str = "",
    lower_hint: str = "",
) -> int:
    prefix = f"{gate_name} ({label})" if label else gate_name
    suffix = f" {unit}" if unit else ""
    if actual > baseline:
        extra = f"; {above_hint}" if above_hint else ""
        print(f"{prefix}: FAILED ({actual}{suffix} > baseline {baseline}{extra})", file=sys.stderr)
        for row in hits:
            print(row, file=sys.stderr)
        return 1
    if actual < baseline:
        if exact:
            extra = f"; {lower_hint}" if lower_hint else ""
            print(f"{prefix}: FAILED ({actual}{suffix} < baseline {baseline}{extra})", file=sys.stderr)
            return 1
        note = f"; {lower_hint}" if lower_hint else "; consider lowering baseline"
        print(f"{prefix}: ok ({actual}{suffix} < baseline {baseline}{note})")
        return 0
    print(f"{prefix}: ok ({actual} / {baseline}{suffix})")
    return 0


def load_bridge_module() -> ModuleType:
    bridge_script = Path(__file__).resolve().parent / "gen-swift-c-bridge.py"
    spec = importlib.util.spec_from_file_location("gen_swift_c_bridge", bridge_script)
    if spec is None or spec.loader is None:
        raise RuntimeError(f"cannot load {bridge_script}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["gen_swift_c_bridge"] = mod
    spec.loader.exec_module(mod)
    return mod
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
        elif _swift_string_open_hashes(text, i) is not None:
            end = swift_skip_string(text, i)
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = max(end, i + 1)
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


def _swift_string_open_hashes(text: str, i: int) -> int | None:
    """If text[i:] opens a Swift string literal, return leading '#' count."""
    n = len(text)
    if i >= n:
        return None
    if text[i] == '"':
        return 0
    if text[i] == "#":
        j = i
        while j < n and text[j] == "#":
            j += 1
        if j < n and text[j] == '"':
            return j - i
    return None


def swift_skip_string(text: str, i: int) -> int:
    n = len(text)
    hashes = _swift_string_open_hashes(text, i)
    if hashes is None:
        return i + 1 if i < n else n
    j = i + hashes
    if text.startswith('"""', j):
        end_delim = '"""' + ("#" * hashes)
        esc_prefix = "\\" + ("#" * hashes)
        j += 3
        while j < n:
            if text.startswith(esc_prefix, j):
                j += len(esc_prefix) + 1
                continue
            if text.startswith(end_delim, j):
                return j + len(end_delim)
            j += 1
        return n
    end_delim = '"' + ("#" * hashes)
    esc_prefix = "\\" + ("#" * hashes)
    j += 1
    while j < n:
        if text.startswith(esc_prefix, j):
            j += len(esc_prefix) + 1
            continue
        if text.startswith(end_delim, j):
            return j + len(end_delim)
        if text[j] == "\n":
            return j
        j += 1
    return n


def swift_skip_comment(text: str, i: int) -> int:
    n = len(text)
    if text.startswith("//", i):
        end = text.find("\n", i)
        return n if end < 0 else end + 1
    if text.startswith("/*", i):
        depth = 1
        j = i + 2
        while j < n and depth:
            if text.startswith("/*", j):
                depth += 1
                j += 2
            elif text.startswith("*/", j):
                depth -= 1
                j += 2
            else:
                j += 1
        return j
    return i + 1 if i < n else n


def swift_strip_comments_preserve_strings(text: str) -> str:
    n, out, i = len(text), [], 0
    while i < n:
        if text.startswith("//", i) or text.startswith("/*", i):
            nxt = swift_skip_comment(text, i)
            out.append(re.sub(r"[^\n]", " ", text[i:nxt]))
            i = max(nxt, i + 1)
            continue
        if _swift_string_open_hashes(text, i) is not None:
            nxt = swift_skip_string(text, i)
            out.append(text[i:nxt])
            i = max(nxt, i + 1)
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
    supports_list: bool = False,
    list_exit_fn: Callable[[Sequence[str]], int] | None = None,
    ok_message: str | None = None,
) -> int:
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--self-test", action="store_true")
    if supports_list:
        parser.add_argument("--list", action="store_true", help="print every violation")
    args = parser.parse_args()
    if args.self_test:
        if self_test_fn is not None:
            rc = self_test_fn()
            if rc is not None and rc != 0:
                return rc
        print(f"{gate_name}: self-test ok")
        return 0
    if self_test_fn is not None and not (supports_list and args.list):
        rc = self_test_fn()
        if rc is not None and rc != 0:
            return rc
    rows = list(scan_fn())
    if supports_list and args.list:
        for row in rows:
            print(row)
        if list_exit_fn is not None:
            return list_exit_fn(rows)
        return 1 if rows else 0
    if rows:
        print(f"{gate_name}: {len(rows)} violation(s)", file=sys.stderr)
        for row in rows:
            print(row, file=sys.stderr)
        return 1
    print(ok_message or f"{gate_name}: ok")
    return 0


@dataclass
class Tok:
    kind: str  # id, op, nl
    text: str
    line: int


class SwiftLexer:
    """Code tokens only. Comments and string text are skipped; `\\(` stays code."""
    def __init__(self, text: str) -> None:
        self.text = text
        self.n = len(text)
        self.i = 0
        self.line = 1
        self.tokens: list[Tok] = []
    def lex(self) -> list[Tok]:
        self.lex_code(interp=False)
        return self.tokens
    def emit(self, kind: str, text: str, line: int) -> None:
        self.tokens.append(Tok(kind, text, line))
    def lex_code(self, interp: bool) -> None:
        depth = 1 if interp else 0
        while self.i < self.n:
            c = self.text[self.i]
            if c == "\n":
                self.emit("nl", "\n", self.line)
                self.line += 1
                self.i += 1
                continue
            if c in " \t\r":
                self.i += 1
                continue
            if c == "/" and self.i + 1 < self.n and self.text[self.i + 1] == "/":
                self.i += 2
                while self.i < self.n and self.text[self.i] != "\n":
                    self.i += 1
                continue
            if c == "/" and self.i + 1 < self.n and self.text[self.i + 1] == "*":
                self._block_comment()
                continue
            opened = self._string_open()
            if opened is not None:
                kind, hashes, content = opened
                self._string(kind, hashes, content)
                continue
            if c == "`":
                j = self.text.find("`", self.i + 1)
                if j < 0:
                    self.i += 1
                    continue
                self.emit("id", self.text[self.i + 1 : j], self.line)
                self.i = j + 1
                continue
            if c.isalpha() or c == "_":
                j = self.i + 1
                while j < self.n and (self.text[j].isalnum() or self.text[j] == "_"):
                    j += 1
                self.emit("id", self.text[self.i : j], self.line)
                self.i = j
                continue
            if c == "(":
                if interp:
                    depth += 1
                self.emit("op", "(", self.line)
                self.i += 1
                continue
            if c == ")":
                if interp:
                    depth -= 1
                    self.i += 1
                    if depth == 0:
                        return
                    self.emit("op", ")", self.line)
                    continue
                self.emit("op", ")", self.line)
                self.i += 1
                continue
            if c in "{}[]:,=<>@":
                self.emit("op", c, self.line)
                self.i += 1
                continue
            self.i += 1
    def _block_comment(self) -> None:
        self.i += 2
        depth = 1
        while self.i < self.n and depth:
            if self.text[self.i] == "\n":
                self.line += 1
                self.i += 1
            elif self.text.startswith("/*", self.i):
                depth += 1
                self.i += 2
            elif self.text.startswith("*/", self.i):
                depth -= 1
                self.i += 2
            else:
                self.i += 1
    def _string_open(self) -> tuple[str, int, int] | None:
        h = 0
        j = self.i
        while j < self.n and self.text[j] == "#":
            h += 1
            j += 1
        if self.text.startswith('"""', j):
            return ("multi", h, j + 3)
        if j < self.n and self.text[j] == '"':
            return ("single", h, j + 1)
        return None

    def _escape(self, hashes: int) -> tuple[str, int]:
        """Classify a backslash at self.i. Returns (kind, index after it)."""
        j = self.i + 1
        if hashes:
            if self.text[j : j + hashes] != "#" * hashes:
                return ("literal", self.i + 1)
            j += hashes
        if j < self.n and self.text[j] == "(":
            return ("interp", j + 1)
        if j < self.n:
            return ("skip", j + 1)
        return ("skip", j)
    def _string(self, kind: str, hashes: int, content: int) -> None:
        self.i = content
        if kind == "multi":
            while self.i < self.n and self.text[self.i] in " \t":
                self.i += 1
            if self.i >= self.n or self.text[self.i] != "\n":
                return
            self.line += 1
            self.i += 1
        end_single = '"' + "#" * hashes
        end_multi = '"""' + "#" * hashes
        while self.i < self.n:
            if kind == "multi" and self.text[self.i] == "\n":
                j = self.i + 1
                while j < self.n and self.text[j] in " \t":
                    j += 1
                if self.text.startswith(end_multi, j):
                    self.line += 1
                    self.i = j + len(end_multi)
                    return
                self.line += 1
                self.i += 1
                continue
            if kind == "single" and self.text[self.i] == "\n":
                return
            if self.text[self.i] == "\\":
                kind_esc, nxt = self._escape(hashes)
                if kind_esc == "interp":
                    self.i = nxt
                    self.lex_code(interp=True)
                    continue
                if kind_esc == "skip":
                    while self.i < nxt:
                        if self.text[self.i] == "\n":
                            self.line += 1
                        self.i += 1
                    continue
                self.i += 1
                continue
            if kind == "single" and self.text.startswith(end_single, self.i):
                self.i += len(end_single)
                return
            self.i += 1

def lex_swift(text: str) -> list[Tok]:
    return SwiftLexer(text).lex()

def brace_delta(tokens: list[Tok]) -> int:
    depth = 0
    for tok in tokens:
        if tok.kind == "op" and tok.text == "{":
            depth += 1
        elif tok.kind == "op" and tok.text == "}":
            depth -= 1
            if depth < 0:
                return depth
    return depth


def _self_test() -> int:
    nested = "let a = 1 /* outer /* inner */ still outer */ let b = 2"
    end = swift_skip_comment(nested, nested.index("/*"))
    assert nested[end:].strip() == "let b = 2", nested[end:]

    multiline_comment = "a /* line1\nline2\nline3 */ b"
    stripped = swift_strip_comments_preserve_strings(multiline_comment)
    assert stripped.count("\n") == 2, repr(stripped)
    assert stripped.startswith("a ") and stripped.endswith(" b"), repr(stripped)

    raw = 'let s = #"hello "world" \\#" end"# + 1'
    start = raw.index("#")
    assert raw[swift_skip_string(raw, start):].strip() == "+ 1"
    stripped_raw = swift_strip_comments_preserve_strings(f'{raw} // tail')
    assert '#"hello "world" \\#" end"#' in stripped_raw and "tail" not in stripped_raw

    raw_multi = 'let s = #"""\n"quoted"\n"""# + 2'
    assert raw_multi[swift_skip_string(raw_multi, raw_multi.index("#")):].strip() == "+ 2"

    raw_escaped = 'let s = #"before \\#" secret"# + after'
    stripped_esc = strip_swift(raw_escaped)
    assert "secret" not in stripped_esc and "+ after" in stripped_esc, repr(stripped_esc)

    esc_multi = 'let s = """\nhello \\"\\"\\" secret\n""" + tail'
    stripped_multi = strip_swift(esc_multi)
    assert stripped_multi.count("\n") == 2, repr(stripped_multi)
    assert "secret" not in stripped_multi and "+ tail" in stripped_multi, repr(stripped_multi)

    saved_argv = sys.argv
    try:
        sys.argv = ["gate_lib", "--list"]
        assert run_gate_main("demo", lambda: ["hit1"], supports_list=True) == 1
        assert run_gate_main("demo", list, supports_list=True) == 0
    finally:
        sys.argv = saved_argv
    print("gate_lib self-test: OK")
    return 0


if __name__ == "__main__":
    sys.exit(_self_test())
