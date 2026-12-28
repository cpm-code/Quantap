"""C, C++, and header naming checks shared by scripts/check-naming.py."""

from __future__ import annotations

import re
from dataclasses import dataclass
from pathlib import Path

from gate_lib import (
    ROOT,
    drop_cplusplus_blocks,
    line_of,
    rel_posix,
    strip_c,
)

NATIVE = "Quantap/Audio/Native"
BRIDGING_HEADER = "Quantap/Quantap-Bridging-Header.h"

C_EXTS = {".c", ".cpp", ".h", ".hpp"}

IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
PASCAL = re.compile(r"^[A-Z][A-Za-z0-9]*$")
LOWER_CAMEL = re.compile(r"^[a-z][A-Za-z0-9]*$")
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

PRAGMA_ONCE = re.compile(r"^#\s*pragma\s+once\b")
COND_OPEN = re.compile(r"^#\s*(?:if|ifdef|ifndef)\b")
COND_CLOSE = re.compile(r"^#\s*endif\b")
IFNDEF_NAME = re.compile(r"^#\s*(?:ifndef\s+|if\s+!\s*defined\s*\(?\s*)(\w+)\s*\)?\s*$")
DEFINE_NAME = re.compile(r"^#\s*define\s+(\w+)")

CPP_DEF = re.compile(
    r"(?m)^(?:template\s*<[^>]*>\s*)?(?:(?:static|inline|constexpr|extern\s+\"C\"|extern)\s+)*"
    r"(?:const\s+)?[A-Za-z_][\w:<>,]*(?:\s*[\*&]+\s*|\s+)(?:[\*&]\s*)*([A-Za-z_][\w:]*)\s*\("
)
CPP_CONST_DECL = re.compile(
    r"(?m)^(?:\s*static\s+|(?=\S))(?:inline\s+)?constexpr\s+[^=(;{]*?\b([A-Za-z_]\w*)\s*(?:\[[^\]]*\]\s*)*="
)
CPP_TYPE_DECL = re.compile(r"\b(?:class|struct|union)\s+([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{]*)?\{")
CPP_ENUM_DECL = re.compile(r"(?m)^\s*enum\s+(?:class\s+)?([A-Za-z_]\w*)?\s*(?::\s*[\w:]+\s*)?\{([^}]*)\}")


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
