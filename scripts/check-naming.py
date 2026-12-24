#!/usr/bin/env python3
"""Naming-convention lock for Quantap (C ABI, C++, Swift, file names).

Rules and rationale: docs/naming-conventions.md.

Every rule is checked against the whole tree. A violation fails the run.
Rename the symbol. There is no grandfather list.

File-length ceilings are scripts/check-filesplit-caps.py (not this script).

Usage:
  scripts/check-naming.py            # self-test + check (exit 1 on failure)
  scripts/check-naming.py --list     # print every current violation
  scripts/check-naming.py --self-test

Runs on Python 3.9+ with the standard library only, so it works on a Mac test
host and on Linux. CI runs it from scripts/test.sh. The baseline only shrinks.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from gate_lib import (
    ROOT,
    SKIP_REPO_DIR_NAMES,
    drop_cplusplus_blocks,
    iter_tree_files,
    line_of,
    rel_posix,
    strip_c,
    strip_swift,
)

NATIVE = "Quantap/Audio/Native"
BRIDGING_HEADER = "Quantap/Quantap-Bridging-Header.h"

C_EXTS = {".c", ".cpp", ".h", ".hpp"}

# Acronyms are ALL CAPS inside an identifier and all lowercase when they lead a
# lowerCamel name (`dspEnabled`, `isDSPEnabled`, `DSPBlock`, never `Dsp`).
# Tap, Hz, Db (decibel), Ms, Ns and Neon are words, not acronyms.
ACRONYMS = (
    "ABL", "AE", "ASBD", "AUHAL", "CPU", "CSV", "DAC", "DIDL", "DMR", "DSP",
    "EQ", "FFT", "FIR", "GPU", "HAL", "HID", "HPSS", "HTTP", "ID", "IO", "IR",
    "JSON", "LAN", "LSB", "LUFS", "MPSC", "PCM", "PEQ", "PNG", "RMS", "RT",
    "SOAP", "SOS", "SSDP", "TCC", "TPDF", "UI", "UID", "URI", "URL", "USB",
    "UUID", "VU", "WAV", "XML",
)
TITLE_ACRONYM = re.compile(
    r"(?:^|(?<=[A-Za-z0-9_]))(" + "|".join(a[0] + a[1:].lower() for a in ACRONYMS) + r")(?=[A-Z0-9_]|$)"
)
UPPER_TAP = re.compile(r"(?:^|(?<=[a-z0-9_]))TAP(?=[A-Z][a-z]|[0-9_]|$)")

IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
PASCAL = re.compile(r"^[A-Z][A-Za-z0-9]*$")
LOWER_CAMEL = re.compile(r"^[a-z][A-Za-z0-9]*$")
KEBAB = re.compile(r"^[a-z0-9]+(?:-[a-z0-9]+)*$")
C_ABI_FUNC = re.compile(r"^quantap_[a-z0-9]+(?:_[a-z0-9]+)*$")
C_ABI_CALLBACK = re.compile(r"^quantap[A-Z][A-Za-z0-9]*(?:IOProc|AURender|RenderCallback|IOCallback|Consume)$")
C_ABI_TYPE = re.compile(r"^Quantap[A-Z][A-Za-z0-9]*$")
C_ABI_ENUM = re.compile(r"^quantap[A-Z][A-Za-z0-9]*$")
C_MACRO = re.compile(r"^(?:QUANTAP_[A-Z][A-Z0-9]*(?:_[A-Z0-9]+)*|DR_FLAC_(?:IMPLEMENTATION|NO_OGG))$")
CPP_CONST = re.compile(r"^k[A-Z0-9][A-Za-z0-9]*$")
CPP_MEMBER = re.compile(r"^m[A-Z][A-Za-z0-9]*$")

C_KEYWORDS = {
    "if", "for", "while", "switch", "return", "sizeof", "do", "else", "case",
    "void", "int", "char", "short", "long", "float", "double", "signed",
    "unsigned", "const", "static", "inline", "extern", "struct", "enum",
    "union", "typedef", "volatile", "register", "restrict", "_Nullable",
    "_Nonnull", "bool", "_Bool", "defined", "alignof", "decltype", "noexcept",
    "static_assert", "operator", "new", "delete", "catch", "throw", "template",
}
SWIFT_DECL_MODIFIERS = {
    "func", "var", "let", "override", "final", "private", "fileprivate",
    "internal", "public", "open", "static", "mutating", "nonisolated",
    "required", "convenience", "subscript", "init",
}

@dataclass(frozen=True)
class Violation:
    rule: str
    path: str
    name: str
    line: int
    hint: str

    @property
    def key(self) -> str:
        return f"{self.rule}\t{self.path}\t{self.name}"

def tracked_files() -> list[Path]:
    return sorted(
        p
        for p in iter_tree_files(
            ("Quantap", "QuantapTests", "QuantapCoreTests", "scripts", "docs"),
            suffixes=None,
            skip_dir_names=SKIP_REPO_DIR_NAMES,
        )
        if not rel_posix(p).startswith("Quantap/Audio/Native/ThirdParty/")
    )

def check_file_names(files: list[Path]) -> list[Violation]:
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        stem, ext = p.stem, p.suffix
        if ext == ".swift" and r.startswith(("Quantap/", "QuantapTests/")) and not PASCAL.match(stem):
            out.append(Violation("file-swift", r, p.name, 0, "Swift files are PascalCase TypeRole.swift"))
        if ext in C_EXTS | {".m", ".mm"} and r.startswith("Quantap/") and r != BRIDGING_HEADER:
            if not r.startswith(NATIVE + "/"):
                out.append(Violation("file-native-home", r, p.name, 0, f"C/C++ sources live under {NATIVE}/"))
            if ext not in C_EXTS or not PASCAL.match(stem):
                out.append(Violation("file-native", r, p.name, 0, "C/C++ files are PascalCase .c/.cpp/.h/.hpp"))
        if r.startswith("docs/") and ext == ".md" and not KEBAB.match(stem):
            out.append(Violation("file-doc", r, p.name, 0, "docs/*.md are kebab-case"))
        if r.startswith("scripts/") and "/" not in r[len("scripts/"):]:
            if r == "scripts/gate_lib.py":
                continue
            if not KEBAB.match(stem) or ext not in {".sh", ".py", ".swift", ".txt"}:
                out.append(Violation("file-script", r, p.name, 0, "scripts are kebab-case .sh/.py/.swift"))
        if r.startswith(("Quantap/", "QuantapTests/")) and p.suffix in C_EXTS | {".swift"}:
            for m in TITLE_ACRONYM.finditer(stem):
                out.append(Violation("acronym-case", r, p.name, 0, f"write {m.group(1).upper()}, not {m.group(1)}"))
        if r.startswith(TEST_ROOTS) and ext == ".swift" and not stem.endswith(("Tests", "TestSupport", "Harness")):
            out.append(Violation("file-test", r, p.name, 0,
                                 "test-target files end in Tests, TestSupport or Harness"))
    return out

TEST_ROOTS = ("QuantapTests/", "QuantapCoreTests/")
_SWIFT_ATTR = r"@\w+(?:\((?:[^()]|\([^()]*\))*\))?"
_SWIFT_MODS = r"(?:(?:public|private|fileprivate|internal|package|final|indirect)\s+)*"
TEST_TYPE_DECL = re.compile(
    r"(?:(?P<attrs>(?:" + _SWIFT_ATTR + r"\s+)+))?" + _SWIFT_MODS
    + r"\b(?P<kind>struct|class|actor|enum|extension)\s+(?P<name>[A-Za-z_]\w*)(?P<inherit>[^{]*)\{"
)
XCTESTCASE_INHERIT = re.compile(r"[:,]\s*(?:[\w.]+\s*,\s*)*XCTestCase\b")
XCTEST_IMPORT = re.compile(r"^\s*(?:@\w+\s+)?import\s+(?:\w+\s+)?XCTest\b", re.MULTILINE)


def _body_is_empty(text: str, brace: int) -> bool:
    depth = 0
    for j in range(brace, len(text)):
        depth += (text[j] == "{") - (text[j] == "}")
        if depth == 0:
            return not text[brace + 1:j].strip()
    return not text[brace + 1:].strip()


def test_type_violations(r: str, stem: str, text: str) -> list[Violation]:
    """Swift Testing `@Suite` types (and XCTestCase subclasses) in one stripped test-target file."""
    out: list[Violation] = []
    decls: list[tuple[str, int]] = []
    for m in TEST_TYPE_DECL.finditer(text):
        xctest = m.group("kind") == "class" and bool(XCTESTCASE_INHERIT.search(m.group("inherit")))
        if "@Suite" not in (m.group("attrs") or "") and not xctest:
            continue
        name, line = m.group("name"), line_of(text, m.start("name"))
        decls.append((name, line))
        if xctest:
            out.append(Violation("test-xctest-class", r, name, line, "use a Swift Testing @Suite type, not XCTestCase"))
        if stem.endswith(("TestSupport", "Harness")):
            out.append(Violation("test-support-class", r, name, line, "test types belong in *Tests.swift, not TestSupport/Harness"))
        elif not name.endswith("Tests"):
            out.append(Violation("test-class", r, name, line, "test types end in Tests"))
        elif name != stem:
            out.append(Violation("test-file-class", r, name, line, f"{stem}.swift may only declare the test type {stem}"))
        if _body_is_empty(text, m.end() - 1):
            out.append(Violation("test-empty-class", r, name, line, "test types must not be empty shells"))
    if len(decls) > 1:
        out.append(Violation("test-multiple-classes", r, ", ".join(d[0] for d in decls), decls[1][1],
                             f"{stem}.swift declares {len(decls)} test types; at most one per file"))
    imp = XCTEST_IMPORT.search(text)
    if imp:
        out.append(Violation("test-xctest-import", r, "XCTest", line_of(text, imp.start()),
                             "Swift tests use Swift Testing; do not import XCTest"))
    return out


def check_test_classes(files: list[Path]) -> list[Violation]:
    """One Swift Testing `@Suite` type per *Tests.swift file, named after the file; helpers declare none.

    Covers QuantapTests and QuantapCoreTests. XCTestCase subclasses and `import XCTest` are
    reported so a regression back to XCTest is caught. Splits that only extend a suite are allowed.
    """
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        if not (r.startswith(TEST_ROOTS) and p.suffix == ".swift"):
            continue
        out.extend(test_type_violations(r, p.stem, strip_swift(p.read_text(encoding="utf-8"))))
    return out

PRAGMA_ONCE = re.compile(r"^#\s*pragma\s+once\b")
COND_OPEN = re.compile(r"^#\s*(?:if|ifdef|ifndef)\b")
COND_CLOSE = re.compile(r"^#\s*endif\b")
IFNDEF_NAME = re.compile(r"^#\s*(?:ifndef\s+|if\s+!\s*defined\s*\(?\s*)(\w+)\s*\)?\s*$")
DEFINE_NAME = re.compile(r"^#\s*define\s+(\w+)")

def include_guard_macros(directives: list[str]) -> list[str]:
    """Names of `#ifndef X` / `#define X` pairs (also `#if !defined(X)`) whose `#endif` is the last directive."""
    found: list[str] = []
    defines = {d.group(1) for d in map(DEFINE_NAME.match, directives) if d}
    for k, directive in enumerate(directives):
        m = IFNDEF_NAME.match(directive)
        if not m or m.group(1) not in defines:
            continue
        depth = 0
        for j in range(k, len(directives)):
            if COND_OPEN.match(directives[j]):
                depth += 1
            elif COND_CLOSE.match(directives[j]):
                depth -= 1
                if depth == 0:
                    if j == len(directives) - 1:
                        found.append(m.group(1))
                    break
    return found

def is_bridging_header(rel: str) -> bool:
    return Path(rel).name.endswith("-Bridging-Header.h")

def header_protection_problem(directives: list[str], *, bridging: bool = False) -> str:
    """Headers use #pragma once as the first directive. Include guards are not allowed.

    Swift bridging headers are exempt: Clang compiles them as a main file and rejects #pragma once there.
    """
    guards = include_guard_macros(directives)
    if guards:
        hint = "" if bridging else "; use #pragma once"
        return f"include guards are not allowed{hint} (found #ifndef/#define {', '.join(guards)})"
    if bridging:
        if any(PRAGMA_ONCE.match(d) for d in directives):
            return "Swift bridging headers must not use #pragma once; Clang compiles them as a main file"
        return ""
    if not directives or not PRAGMA_ONCE.match(directives[0]):
        return "first directive must be #pragma once"
    if sum(1 for d in directives if PRAGMA_ONCE.match(d)) > 1:
        return "use exactly one #pragma once"
    return ""

def check_headers(files: list[Path]) -> list[Violation]:
    out: list[Violation] = []
    cpp_marker = re.compile(
        r"\b(class|namespace|template|constexpr|nullptr|static_cast|reinterpret_cast|"
        r"const_cast|operator|noexcept)\b|std::|#\s*include\s*<(atomic|vector|cmath|cstdint|"
        r"cstddef|cstring|cstdlib|algorithm|type_traits|array|new|utility|limits|memory|mutex|thread)>"
    )
    for p in files:
        r = rel_posix(p)
        if not r.startswith("Quantap/") or p.suffix not in {".h", ".hpp"}:
            continue
        raw = p.read_text(encoding="utf-8")
        text = strip_c(raw)
        directives = [ln.strip() for ln in text.split("\n") if ln.strip().startswith("#")]
        problem = header_protection_problem(directives, bridging=is_bridging_header(r))
        if problem:
            out.append(Violation("header-guard", r, p.name, 0, problem))
        if not r.startswith(NATIVE + "/"):
            continue
        if re.search(r"(?m)^\s*namespace\s*\{", text):
            out.append(Violation("header-anon-namespace", r, "namespace {", 0,
                                 "anonymous namespaces belong in .cpp files"))
        if p.suffix == ".h":
            m = cpp_marker.search(drop_cplusplus_blocks(text))
            if m:
                out.append(Violation("header-c-includable", r, p.name, line_of(text, m.start()),
                                     "a .h must parse as C; name C++-only headers .hpp"))
    return out

def bridged_headers() -> list[Path]:
    native_root = ROOT / "Quantap" / "Audio" / "Native"
    by_name = {
        p.name: p.resolve()
        for p in native_root.rglob("*")
        if p.is_file() and "NativeTests" not in p.parts
    }
    seen: list[Path] = []
    queue = [ROOT / BRIDGING_HEADER]
    while queue:
        cur = queue.pop(0)
        if cur in seen or not cur.exists():
            continue
        seen.append(cur)
        for inc in re.findall(r'#\s*(?:import|include)\s+"([^"]+)"', cur.read_text(encoding="utf-8")):
            cand = (cur.parent / inc).resolve()
            if not cand.exists():
                cand = (ROOT / "Quantap" / inc).resolve()
            if not cand.exists():
                cand = by_name.get(Path(inc).name, cand)
            if cand.exists() and cand not in seen:
                queue.append(cand)
    return [p for p in seen if rel_posix(p) != BRIDGING_HEADER]


def c_statements(text: str):
    """Yield (statement, start_index) at brace depth 0; function bodies are skipped."""
    i, n, start, depth = 0, len(text), 0, 0
    while i < n:
        c = text[i]
        if c == "#" and (i == 0 or text[i - 1] == "\n" or text[:i].rsplit("\n", 1)[-1].strip() == ""):
            j = i
            while True:
                j = text.find("\n", j)
                if j < 0:
                    j = n
                    break
                if text[j - 1] != "\\":
                    break
                j += 1
            text = text[:i] + " " * (j - i) + text[j:]
            continue
        if c == "{":
            head = text[start:i]
            if depth == 0 and "(" in head and not re.search(r"\b(struct|enum|union)\b", head) and "=" not in head:
                yield head, start
                body_depth, j = 1, i + 1
                while j < n and body_depth:
                    body_depth += {"{": 1, "}": -1}.get(text[j], 0)
                    j += 1
                i = start = j
                continue
            depth += 1
        elif c == "}":
            depth -= 1
        elif c == ";" and depth == 0:
            yield text[start:i], start
            start = i + 1
        i += 1
def c_abi_function_names() -> set[str]:
    names: set[str] = set()
    for p in bridged_headers():
        text = drop_cplusplus_blocks(strip_c(p.read_text(encoding="utf-8")))
        for stmt, _ in c_statements(text):
            s = " ".join(stmt.split())
            if "(" in s and not s.startswith("typedef") and not re.match(r"(enum|struct|union)\b", s):
                idents = IDENT.findall(s[: s.index("(")])
                if idents:
                    names.add(idents[-1])
    return names
def check_c_abi() -> list[Violation]:
    out: list[Violation] = []
    handles: dict[str, str] = {}
    pending_handle_checks: list[tuple[str, str, str, int]] = []
    for p in bridged_headers():
        r = rel_posix(p)
        full = strip_c(p.read_text(encoding="utf-8"))
        text = drop_cplusplus_blocks(full)
        for stmt, idx in c_statements(text):
            s = " ".join(stmt.split())
            if not s:
                continue
            ln = line_of(text, idx + (len(stmt) - len(stmt.lstrip())))
            if s.startswith("typedef"):
                fn_ptr = re.search(r"\(\s*\*\s*([A-Za-z_]\w*)\s*\)", s)
                body = re.search(r"\{(.*)\}", s)
                if fn_ptr and not body:
                    names = [fn_ptr.group(1)]
                else:
                    tail = s[s.rfind("}") + 1:] if body else s
                    names = IDENT.findall(tail)[-1:]
                    tag = re.match(r"typedef\s+(?:struct|enum|union)\s+([A-Za-z_]\w*)", s)
                    if tag and names and tag.group(1) != names[0]:
                        out.append(Violation("c-abi-type", r, tag.group(1), ln, f"struct tag must equal {names[0]}"))
                    if re.match(r"typedef\s+struct\s+(\w+)\s+\1$", s):
                        handles[names[0]] = r
                for name in names:
                    if not C_ABI_TYPE.match(name):
                        out.append(Violation("c-abi-type", r, name, ln, "C types are QuantapPascalCase"))
                if body:
                    out.extend(c_body_names(s, body.group(1), r, ln))
                continue
            if re.match(r"(enum|struct|union)\b", s) and "{" in s:
                body = re.search(r"\{(.*)\}", s)
                tag = re.match(r"(?:enum|struct|union)\s+([A-Za-z_]\w*)", s)
                if tag and not C_ABI_TYPE.match(tag.group(1)):
                    out.append(Violation("c-abi-type", r, tag.group(1), ln, "C types are QuantapPascalCase"))
                if body:
                    out.extend(c_body_names(s, body.group(1), r, ln))
                continue
            if "(" in s:
                head = s[: s.index("(")]
                names = IDENT.findall(head)
                if not names or names[-1] in C_KEYWORDS:
                    continue
                name = names[-1]
                if not (C_ABI_FUNC.match(name) or C_ABI_CALLBACK.match(name)):
                    out.append(Violation("c-abi-func", r, name, ln,
                                         "C ABI functions are quantap_<module>_<words> (snake_case)"))
                first = re.match(r"\s*(?:const\s+)?([A-Za-z_]\w*)\s*\*", s[s.index("(") + 1:])
                if first:
                    pending_handle_checks.append((first.group(1), name, r, ln))
    for handle, name, r, ln in pending_handle_checks:
        if handle in handles and C_ABI_FUNC.match(name):
            prefix = "quantap_" + snake(handle[len("Quantap"):]) + "_"
            if not name.startswith(prefix):
                out.append(Violation("c-abi-handle-prefix", r, name, ln, f"functions on {handle} start with {prefix}"))
    return out
def snake(pascal: str) -> str:
    s = re.sub(r"([A-Z]+)([A-Z][a-z])", r"\1_\2", pascal)
    s = re.sub(r"([a-z0-9])([A-Z])", r"\1_\2", s)
    return s.lower()
def c_body_names(stmt: str, body: str, r: str, ln: int) -> list[Violation]:
    out: list[Violation] = []
    if re.match(r"(typedef\s+)?enum\b", stmt):
        for item in body.split(","):
            m = IDENT.match(item.strip())
            if m and not C_ABI_ENUM.match(m.group(0)):
                out.append(Violation("c-abi-enum", r, m.group(0), ln, "C enum constants are quantapPascalCase"))
        return out
    for field in body.split(";"):
        f = " ".join(field.split())
        if not f or "{" in f or "}" in f:
            continue
        fn_ptr = re.search(r"\(\s*\*\s*([A-Za-z_]\w*)\s*\)", f)
        f = re.sub(r"\[[^\]]*\]|:\s*\d+$", "", f)
        names = [fn_ptr.group(1)] if fn_ptr else IDENT.findall(f)[-1:]
        for name in names:
            if name in C_KEYWORDS:
                continue
            if not LOWER_CAMEL.match(name):
                out.append(Violation("c-abi-field", r, name, ln, "C struct fields are lowerCamelCase"))
    return out
CPP_DEF = re.compile(
    r"(?m)^(?:template\s*<[^>]*>\s*)?(?:(?:static|inline|constexpr|extern\s+\"C\"|extern)\s+)*"
    r"(?:const\s+)?[A-Za-z_][\w:<>,]*(?:\s*[\*&]+\s*|\s+)(?:[\*&]\s*)*([A-Za-z_][\w:]*)\s*\("
)
CPP_CONST_DECL = re.compile(
    r"(?m)^(?:\s*static\s+|(?=\S))(?:inline\s+)?constexpr\s+[^=(;{]*?\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*="
)
CPP_TYPE_DECL = re.compile(r"\b(?:class|struct|union)\s+([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{]*)?\{")
CPP_ENUM_DECL = re.compile(r"(?m)^\s*enum\s+(?:class\s+)?([A-Za-z_]\w*)?\s*(?::\s*[\w:]+\s*)?\{([^}]*)\}")
def check_cpp(files: list[Path], bridged: set[str]) -> list[Violation]:
    out: list[Violation] = []
    c_abi = c_abi_function_names()
    for p in files:
        r = rel_posix(p)
        if not r.startswith(NATIVE + "/") or p.suffix not in C_EXTS:
            continue
        text = strip_c(p.read_text(encoding="utf-8"))
        for m in CPP_DEF.finditer(text):
            name = m.group(1).split("::")[-1]
            rest = text[m.end():m.end() + 2000]
            close = rest.find(")")
            after = rest[close + 1:close + 200] if close >= 0 else ""
            if not re.match(r"\s*(const\s*)?(noexcept\s*)?(->\s*[\w:<>\*& ]+)?\{", after):
                continue
            if name in C_KEYWORDS or "_" not in name.strip("_"):
                continue
            if name.startswith("quantap_") or name in c_abi or re.match(r"^[A-Z][A-Z0-9_]+$", name):
                continue
            out.append(Violation("cpp-func-case", r, name, line_of(text, m.start(1)),
                                 "snake_case is reserved for quantap_* C ABI; C++ functions are lowerCamelCase"))
        if r not in bridged:
            for m in CPP_TYPE_DECL.finditer(text):
                if not PASCAL.match(m.group(1)):
                    out.append(Violation("cpp-type-case", r, m.group(1), line_of(text, m.start(1)),
                                         "C++ types are PascalCase"))
            for m in CPP_ENUM_DECL.finditer(text):
                for item in m.group(2).split(","):
                    e = IDENT.match(item.strip())
                    if e and not CPP_CONST.match(e.group(0)):
                        out.append(Violation("cpp-enum-case", r, e.group(0), line_of(text, m.start()),
                                             "C++ enumerators are kPascalCase"))
        for m in CPP_CONST_DECL.finditer(text):
            if not CPP_CONST.match(m.group(1)):
                out.append(Violation("cpp-const-case", r, m.group(1), line_of(text, m.start(1)),
                                     "file / class constexpr constants are kPascalCase"))
    return out
SWIFT_TYPE_DECL = re.compile(r"\b(class|struct|enum|actor|protocol|typealias|associatedtype)\s+([A-Za-z_`][\w`]*)")
SWIFT_FUNC_DECL = re.compile(r"\bfunc\s+([A-Za-z_`][\w`]*)")
SWIFT_BINDING = re.compile(r"\b(?:let|var)\s+([A-Za-z_][\w]*)\s*[:=]")
def check_swift(files: list[Path]) -> list[Violation]:
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        if p.suffix != ".swift" or not r.startswith(("Quantap/", "QuantapTests/")):
            continue
        text = strip_swift(p.read_text(encoding="utf-8"))
        for m in SWIFT_TYPE_DECL.finditer(text):
            kind, name = m.group(1), m.group(2).strip("`")
            if kind == "class" and name in SWIFT_DECL_MODIFIERS:
                continue
            if not PASCAL.match(name):
                out.append(Violation("swift-type-case", r, name, line_of(text, m.start(2)),
                                     "Swift types are PascalCase (no underscores)"))
        for m in SWIFT_FUNC_DECL.finditer(text):
            name = m.group(1).strip("`")
            if not LOWER_CAMEL.match(name):
                out.append(Violation("swift-func-case", r, name, line_of(text, m.start(1)),
                                     "Swift functions are lowerCamelCase (no underscores)"))
        for m in SWIFT_BINDING.finditer(text):
            name = m.group(1)
            if re.match(r"^_?[a-z][A-Za-z0-9]*$", name) and not re.match(r"^k[A-Z]", name):
                continue
            if re.match(r"^[A-Z][0-9]?$", name):
                continue
            out.append(Violation("swift-binding-case", r, name, line_of(text, m.start(1)),
                                 "Swift properties / locals are lowerCamelCase (`_x` only for private backing, no k prefix)"))
        out.extend(swift_enum_cases(text, r))
    return out
def swift_enum_cases(text: str, r: str) -> list[Violation]:
    out: list[Violation] = []
    for m in re.finditer(r"(?m)^[ \t]*(?:indirect\s+)?case\s+(.+)$", text):
        line = m.group(1)
        tail = text[m.end():]
        while line.rstrip().endswith(",") and tail:
            nxt, _, tail = tail.lstrip("\n").partition("\n")
            line += " " + nxt.strip()
        first = line.lstrip()
        if not first or not (first[0].isalpha() or first[0] in "_`") or re.match(r"(let|var|is)\b", first):
            continue
        depth, flat = 0, []
        for ch in line:
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            elif depth == 0:
                flat.append(ch)
        flat_s = "".join(flat)
        if ":" in flat_s or " where " in flat_s:
            continue
        for item in flat_s.split(","):
            ident = IDENT.match(item.strip().split("=")[0].strip().strip("`"))
            if ident and not LOWER_CAMEL.match(ident.group(0)):
                out.append(Violation("swift-case-case", r, ident.group(0), line_of(text, m.start(1)),
                                     "enum cases are lowerCamelCase"))
    return out
def check_acronyms(files: list[Path]) -> list[Violation]:
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        if not r.startswith(("Quantap/", "QuantapTests/")):
            continue
        if p.suffix == ".swift":
            text = strip_swift(p.read_text(encoding="utf-8"))
        elif p.suffix in C_EXTS:
            text = strip_c(p.read_text(encoding="utf-8"))
        else:
            continue
        seen: set[str] = set()
        for m in IDENT.finditer(text):
            name = m.group(0)
            if name in seen or name.islower() or name.isupper():
                continue
            seen.add(name)
            hit = TITLE_ACRONYM.search(name)
            if hit:
                out.append(Violation("acronym-case", r, name, line_of(text, m.start()),
                                     f"write {hit.group(1).upper()}, not {hit.group(1)}"))
            elif UPPER_TAP.search(name):
                out.append(Violation("acronym-case", r, name, line_of(text, m.start()),
                                     "Tap is a word: write Tap, not TAP"))
    return out
def check_macros(files: list[Path]) -> list[Violation]:
    """#define names are QUANTAP_UPPER_SNAKE."""
    out: list[Violation] = []
    define = re.compile(r"(?m)^\s*#\s*define\s+([A-Za-z_]\w*)")
    for p in files:
        r = rel_posix(p)
        if not r.startswith(NATIVE + "/") or p.suffix not in C_EXTS:
            continue
        text = strip_c(p.read_text(encoding="utf-8"))
        for m in define.finditer(text):
            name = m.group(1)
            if not C_MACRO.match(name):
                out.append(Violation("c-macro", r, name, line_of(text, m.start(1)),
                                     "C macros are QUANTAP_UPPER_SNAKE"))
    return out
def _class_bodies(text: str):
    """Yield (class_name, body, body_start) for `class Name { ... }`."""
    for m in re.finditer(r"\bclass\s+([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^{]*)?\{", text):
        start = m.end() - 1
        depth, i, n = 0, start, len(text)
        while i < n:
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    yield m.group(1), text[start + 1:i], start + 1
                    break
            i += 1
def _class_field_name(stmt: str) -> str | None:
    """Last identifier of a class-scope field; None if this is not a field."""
    s = stmt.split("//")[0].strip()
    s = re.sub(r"^(?:public|private|protected)\s*:\s*", "", s)
    if not s or s.endswith(":"):
        return None
    if s.startswith(("friend ", "using ", "typedef ", "template", "static_assert")):
        return None
    if re.search(r"\bconstexpr\b", s):
        return None
    s2 = re.sub(r"\balignas\s*\([^)]*\)", "", s)
    if "(" in s2:
        return None
    core = re.sub(r"\{.*\}\s*;?\s*$", "", s2)
    core = re.sub(r"=.*$", "", core)
    core = re.sub(r"\[[^\]]*\]", "", core).rstrip(" ;")
    idents = IDENT.findall(core)
    if not idents:
        return None
    name = idents[-1]
    if name in C_KEYWORDS:
        return None
    return name
def check_cpp_members(files: list[Path]) -> list[Violation]:
    """`class` data members are mPascalCase. `struct` fields stay lowerCamel."""
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        if not r.startswith(NATIVE + "/") or p.suffix not in C_EXTS:
            continue
        text = strip_c(p.read_text(encoding="utf-8"))
        for _cls, body, body_at in _class_bodies(text):
            depth, start = 0, 0
            for i, ch in enumerate(body + ";"):
                if ch == "{":
                    depth += 1
                elif ch == "}":
                    depth -= 1
                elif ch == ";" and depth == 0:
                    stmt = body[start:i]
                    start = i + 1
                    name = _class_field_name(stmt)
                    if name is None or CPP_CONST.match(name) or CPP_MEMBER.match(name):
                        continue
                    idx = body_at + body.find(name, max(0, start - len(stmt) - 1))
                    out.append(Violation("cpp-member-case", r, name, line_of(text, idx),
                                         "C++ class data members are mPascalCase"))
    return out
def collect() -> list[Violation]:
    files = tracked_files()
    bridged = {rel_posix(p) for p in bridged_headers()}
    found = (
        check_file_names(files)
        + check_test_classes(files)
        + check_headers(files)
        + check_c_abi()
        + check_cpp(files, bridged)
        + check_cpp_members(files)
        + check_macros(files)
        + check_swift(files)
        + check_acronyms(files)
    )
    unique: dict[str, Violation] = {}
    for v in found:
        unique.setdefault(v.key, v)
    return sorted(unique.values(), key=lambda v: (v.rule, v.path, v.name))
def self_test() -> int:
    """Lock the rules themselves: known-good / known-bad snippets must stay that way."""
    fails: list[str] = []
    def expect(ok: bool, msg: str) -> None:
        if not ok:
            fails.append(msg)
    for ok, msg in (
        (bool(TITLE_ACRONYM.search("isDspEnabled")), "Dsp in a name is Title-case FIR/DSP/…"),
        (not TITLE_ACRONYM.search("isDSPEnabled"), "DSP in a name is the allowed acronym form"),
        (bool(UPPER_TAP.search("onTAPWindow")), "TAP as a word-boundary token is banned"),
        (not UPPER_TAP.search("onTapWindow"), "Tap is the allowed spelling"),
        (bool(C_ABI_FUNC.match("quantap_tap_path_create")), "C ABI function form"),
        (not C_ABI_FUNC.match("DSPQuantizerCreate"), "pre-prefix C names are not the C convention"),
        (bool(C_ABI_CALLBACK.match("quantapTapIOProc")), "HAL callback form"),
        (bool(C_ABI_CALLBACK.match("quantapLocalDACAURender")), "AU render callback form"),
        (not C_ABI_CALLBACK.match("quantapTapPathCreate"), "plain camel is not a callback suffix"),
        (bool(C_ABI_TYPE.match("QuantapGridVerdict")), "C ABI type form"),
        (not C_ABI_TYPE.match("SRCGrid"), "unprefixed C types are not the C convention"),
        (bool(C_ABI_ENUM.match("quantapGridHuntWhyNone")), "C ABI enum form"),
        (not C_ABI_ENUM.match("kSRCResultFrames"), "k-prefix is C++, not C ABI"),
        (bool(C_MACRO.match("QUANTAP_SEQLOCK_WRITE")), "C macro form"),
        (not C_MACRO.match("MAX_STAGES"), "unprefixed macros are not the C convention"),
        (bool(CPP_CONST.match("kPathFrames")), "C++ constant form"),
        (bool(CPP_MEMBER.match("mFFTSetup")), "C++ class member form"),
        (not CPP_MEMBER.match("fftSetup"), "lowerCamel is a struct field, not a class member"),
        (bool(PASCAL.match("ToneStage")), "Pascal type form"),
        (bool(LOWER_CAMEL.match("packReadySlots")), "lowerCamel function form"),
        (not LOWER_CAMEL.match("pack_ready_slots"), "snake_case is reserved for quantap_*"),
        (bool(KEBAB.match("naming-conventions")), "docs / scripts kebab form"),
    ):
        expect(ok, msg)
    header = (
        "#ifndef GoodType_hpp\n#define GoodType_hpp\n"
        "class GoodType {\npublic:\n    int mCount = 0;\n    int badField = 1;\n};\n"
        "#define LOCAL_FLAG 1\n#endif\n"
    )
    members: list[str] = []
    text = strip_c(header)
    for _cls, body, _body_at in _class_bodies(text):
        depth, start = 0, 0
        for i, ch in enumerate(body + ";"):
            if ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
            elif ch == ";" and depth == 0:
                stmt = body[start:i]
                start = i + 1
                name = _class_field_name(stmt)
                if name:
                    members.append(name)
    expect(members == ["mCount", "badField"], f"class field parse: {members}")
    expect(_class_field_name("    int mCount = 0") == "mCount", "mCount field")
    expect(_class_field_name("    int badField = 1") == "badField", "badField field")
    expect(_class_field_name("    size_t write(const void* data, size_t size)") is None,
           "method is not a field")
    expect(not C_MACRO.match("LOCAL_FLAG"), "LOCAL_FLAG is not QUANTAP_*")
    def rules(rel: str, src: str) -> list[str]:
        return sorted({v.rule for v in test_type_violations(rel, Path(rel).stem, strip_swift(src))})
    for rel, src, want in (
        ("QuantapTests/A/LiveTests.swift", "@Suite\nstruct LiveTests {\n    @Test func testOne() {}\n}\n", []),
        ("QuantapTests/A/LiveTests.swift", "@MainActor\n@Suite\nfinal class LiveTests {\n    deinit {}\n}\n", []),
        ("QuantapTests/A/LiveTests.swift", "@Suite(.serialized)\n@MainActor\nactor LiveTests {\n    @Test func t() {}\n}\n", []),
        ("QuantapCoreTests/CoreTests.swift", "@Suite\nstruct CoreTests {\n    @Test func t() {}\n}\n", []),
        ("QuantapTests/A/LiveLockedBTests.swift", "extension LiveTests {\n    @Test func t() {}\n}\n", []),
        ("QuantapTests/A/LiveTests.swift",
         "// @Suite\n// struct OtherTests {}\n@Suite\nstruct LiveTests {\n    @Test func t() {}\n}\n", []),
        ("QuantapTests/A/LiveTests.swift", "@Suite\nstruct OtherTests {\n    @Test func t() {}\n}\n", ["test-file-class"]),
        ("QuantapTests/A/LiveTestSupport.swift", "@Suite\nstruct LiveTests {\n    @Test func t() {}\n}\n",
         ["test-support-class"]),
        ("QuantapTests/A/LiveHarness.swift", "@Suite\nstruct LiveTests {\n    @Test func t() {}\n}\n", ["test-support-class"]),
        ("QuantapTests/A/LiveTests.swift", "@Suite\nstruct LiveSuite {\n    @Test func t() {}\n}\n", ["test-class"]),
        ("QuantapTests/A/EmptyTests.swift", "@Suite\nstruct EmptyTests {\n}\n", ["test-empty-class"]),
        ("QuantapTests/A/TwoTests.swift",
         "@Suite\nstruct TwoTests {\n    @Test func t() {}\n}\n@Suite\nstruct TwoTests {\n    @Test func u() {}\n}\n",
         ["test-multiple-classes"]),
        ("QuantapTests/A/OldTests.swift", "import XCTest\n\nfinal class OldTests: XCTestCase {\n    func testOne() {}\n}\n",
         ["test-xctest-class", "test-xctest-import"]),
        ("QuantapTests/A/OldTests.swift", "@Suite\nstruct OldTests {\n    @Test func t() {}\n}\n\nfinal class OldTests: XCTestCase {\n}\n",
         ["test-empty-class", "test-multiple-classes", "test-xctest-class"]),
        ("QuantapTests/A/OldTests.swift", "final class OldTests: XCTestCase {}\n", ["test-empty-class", "test-xctest-class"]),
        ("QuantapTests/A/OldTests.swift", "class OldTests: NSObject, XCTestCase {\n    func testOne() {}\n}\n",
         ["test-xctest-class"]),
    ):
        got = rules(rel, src)
        expect(got == want, f"test-type rules {rel} {src!r}: {got} != {want}")
    for directives, want in (
        (["#pragma once", "#include <cstdint>"], ""),
        (["#pragma once", "#ifndef QUANTAP_RT", "#define QUANTAP_RT", "#endif", "int x;"], ""),
        (["#ifndef Probe_hpp", "#define Probe_hpp", "#endif"], "include guards are not allowed"),
        (["#if !defined(Probe_h)", "#define Probe_h", "#endif"], "include guards are not allowed"),
        (["#pragma once", "#ifndef Probe_hpp", "#define Probe_hpp", "#endif"], "include guards are not allowed"),
        (["#ifndef Probe_hpp", "#define Probe_hpp", "#pragma once", "#endif"], "include guards are not allowed"),
        (["#pragma once", "#pragma once"], "use exactly one #pragma once"),
        (["#include <cstdint>", "#pragma once"], "first directive must be #pragma once"),
        (["#include <cstdint>"], "first directive must be #pragma once"),
        ([], "first directive must be #pragma once"),
    ):
        got = header_protection_problem(directives)
        expect(got == want if not want else got.startswith(want), f"header protection {directives}: {got!r}")
    for directives, want in (
        (["#import \"SupportBridge.h\""], ""),
        ([], ""),
        (["#pragma once", "#import \"SupportBridge.h\""], "Swift bridging headers must not use #pragma once"),
        (["#ifndef Probe_h", "#define Probe_h", "#endif"], "include guards are not allowed"),
    ):
        got = header_protection_problem(directives, bridging=True)
        expect(got == want if not want else got.startswith(want), f"bridging header protection {directives}: {got!r}")
    expect(is_bridging_header("Quantap/Quantap-Bridging-Header.h"), "bridging header recognised")
    expect(not is_bridging_header("Quantap/Audio/Native/Support/SupportBridge.h"), "umbrella is not a bridging header")
    if fails:
        for f in fails:
            print(f"naming self-test: {f}")
        print(f"{len(fails)} self-test failure(s)")
        return 1
    print("naming self-test: OK")
    return 0
def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="print every current violation")
    ap.add_argument("--self-test", action="store_true", help="verify the rule snippets, then exit")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    if not args.list:
        st = self_test()
        if st != 0:
            return st
    violations = collect()
    if args.list:
        for v in violations:
            loc = f"{v.path}:{v.line}" if v.line else v.path
            print(f"{v.rule}\t{loc}\t{v.name}\t{v.hint}")
        print(f"{len(violations)} violation(s)", file=sys.stderr)
        return 0 if not violations else 1
    for v in violations:
        loc = f"{v.path}:{v.line}" if v.line else v.path
        print(f"naming: {loc}: [{v.rule}] {v.name} — {v.hint}")
    if violations:
        print(f"\n{len(violations)} violation(s). Rules: docs/naming-conventions.md")
        return 1
    print("naming: OK")
    return 0
if __name__ == "__main__":
    sys.exit(main())
