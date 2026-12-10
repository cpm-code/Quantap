#!/usr/bin/env python3
"""Swift → C call-site lock.

Production Swift (`Quantap/**/*.swift`, not tests) calls each bridged C
function from one owner: a forwarder on the type that owns the call. The
forwarder's C calls are that one entry. Other production code calls the
forwarder. Pointer casts and buffer marshalling stay inside it.

This script locks the shrink / stay lists:

* ``scripts/swift-c-call-duplicates.txt`` — C functions that still have more
  than one production owner. The file only shrinks. A new second owner fails.
  Deleting the last extra owner means deleting every row for that function
  (one owner is not a duplicate). Do not add a row. Do not raise ``DUP_CAP``.
* ``scripts/swift-c-call-multi.txt`` — owners that already call two or more
  bridged C functions. A new owner of that shape fails. Do not raise
  ``MULTI_CAP``.
* ``scripts/swift-c-forwarders.txt`` — peeled entries. Each row names the only
  production owner, and that owner calls no other bridged C function.

Tests may call the C export. That is not a second production owner.

Inventory: ``docs/swift-c-callsite-convention.md``.

Usage:
  scripts/check-swift-c-calls.py            # self-test + check
  scripts/check-swift-c-calls.py --list     # duplicate owners
  scripts/check-swift-c-calls.py --list-multi
  scripts/check-swift-c-calls.py --prune    # drop stale duplicate rows
  scripts/check-swift-c-calls.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

from gate_lib import (
    ROOT,
    baseline_rows_skip_line_comments,
    prod_swift_paths,
    rel_posix,
    strip_c_blank_literals,
)
DUP_BASELINE = ROOT / "scripts" / "swift-c-call-duplicates.txt"
MULTI_BASELINE = ROOT / "scripts" / "swift-c-call-multi.txt"
FORWARDERS = ROOT / "scripts" / "swift-c-forwarders.txt"
BRIDGE = ROOT / "Quantap" / "Quantap-Bridging-Header.h"
# Exact row count of the duplicate list. Lower it when --prune shrinks the
# file. Never raise it.
DUP_CAP = 0
# Owners that already call two or more bridged C functions. Same shrink rule.
MULTI_CAP = 0

ABI_NAME = re.compile(
    r"^(?:"
    r"quantap_[a-z0-9_]+|"
    r"quantap[A-Z][A-Za-z0-9]*|"
    r"src_[a-z0-9_]+|"
    r"Spectrum[A-Z][A-Za-z0-9]*|"
    r"DSP[A-Z][A-Za-z0-9]*|"
    r"Quantap(?:RTLog|Atomic|LogAmount)[A-Za-z0-9]*|"
    r"Tap[A-Z][A-Za-z0-9]*"
    r")$"
)
C_KEYWORDS = {
    "if", "for", "while", "switch", "return", "sizeof", "do", "else", "case",
    "defined", "offsetof", "alignof",
}
TYPE_KW = {"struct", "enum", "extension", "actor", "protocol"}
CLASS_FOLLOW = {"func", "var", "let", "subscript"}
MEMBER_KW = {"let", "var"}
FUNC_KW = {"func", "init", "subscript", "deinit"}

@dataclass
class Tok:
    kind: str  # id, op, nl
    text: str
    line: int

@dataclass
class OwnerCalls:
    path: str
    owner: str
    symbols: set[str] = field(default_factory=set)
    line: int = 0

    def add(self, symbol: str, line: int) -> None:
        if not self.symbols:
            self.line = line
        self.symbols.add(symbol)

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

def _solid(tokens: list[Tok], index: int) -> int:
    while index < len(tokens) and tokens[index].kind == "nl":
        index += 1
    return index

def uses_in(text: str, abi: set[str], path: str) -> dict[tuple[str, str], OwnerCalls]:
    """Map (path, owner) → bridged calls in that owner. Innermost function wins."""
    tokens = lex_swift(text)
    owners: dict[tuple[str, str], OwnerCalls] = {}
    type_stack: list[tuple[str, int]] = []
    func_stack: list[tuple[str, int]] = []
    depth = 0
    paren = 0
    bracket = 0
    state = "idle"
    pending = ""
    labels: list[str] = []
    param_depth = 0
    at_param = False
    init_member: str | None = None
    n = len(tokens)
    def owner_name() -> str:
        parts = [name for name, _depth in type_stack]
        parts.extend(sig for sig, _depth in func_stack)
        if init_member and not func_stack:
            parts.append(init_member)
        return ".".join(parts) if parts else "<file>"
    def note(symbol: str, line: int) -> None:
        if symbol not in abi:
            return
        key = (path, owner_name())
        slot = owners.get(key)
        if slot is None:
            slot = OwnerCalls(path, owner_name())
            owners[key] = slot
        slot.add(symbol, line)
    i = 0
    while i < n:
        tok = tokens[i]
        if tok.kind == "nl":
            i += 1
            continue
        if tok.kind == "op":
            if tok.text == "{":
                depth += 1
                if state == "type-wait" and paren == 0 and bracket == 0:
                    type_stack.append((pending, depth))
                    state = "idle"
                elif state == "after-params" and paren == 0 and bracket == 0:
                    func_stack.append((pending, depth))
                    state = "idle"
                elif state == "member-after" and paren == 0 and bracket == 0:
                    func_stack.append((pending, depth))
                    state = "idle"
            elif tok.text == "}":
                depth -= 1
                while func_stack and func_stack[-1][1] > depth:
                    func_stack.pop()
                while type_stack and type_stack[-1][1] > depth:
                    type_stack.pop()
            elif tok.text == "(":
                paren += 1
                if state == "after-name" and paren == 1:
                    state = "params"
                    param_depth = 1
                    at_param = True
                    labels = []
                elif state == "params":
                    param_depth += 1
            elif tok.text == ")":
                paren = max(0, paren - 1)
                if state == "params":
                    param_depth -= 1
                    if param_depth == 0:
                        pending = pending + "(" + ":".join(labels) + (":" if labels else "") + ")"
                        state = "after-params"
            elif tok.text == "[":
                bracket += 1
            elif tok.text == "]":
                bracket = max(0, bracket - 1)
            elif tok.text == "," and state == "params" and param_depth == 1:
                at_param = True
            elif tok.text == "=" and state == "member-after" and paren == 0 and bracket == 0:
                init_member = pending
                state = "idle"
            elif tok.text == ":" and state == "params" and at_param:
                at_param = False
            i += 1
            continue
        word = tok.text
        nxt = _solid(tokens, i + 1)
        prev = _solid_back(tokens, i - 1)
        if word in abi and nxt < n and tokens[nxt].kind == "op" and tokens[nxt].text == "(":
            prev_word = tokens[prev].text if prev >= 0 and tokens[prev].kind == "id" else ""
            if prev_word not in ("func", "init", "subscript"):
                note(word, tok.line)
        if word == "class" and paren == 0:
            j = _solid(tokens, i + 1)
            if not (j < n and tokens[j].kind == "id" and tokens[j].text in CLASS_FOLLOW):
                init_member = None
                state = "type-name"
                i += 1
                continue
        elif word in TYPE_KW and paren == 0:
            init_member = None
            state = "type-name"
            i += 1
            continue
        if state == "type-name" and paren == 0:
            pending = word
            state = "type-wait"
            i += 1
            continue
        if word in FUNC_KW and paren == 0:
            init_member = None
            if word == "func":
                state = "func-name"
            elif word == "deinit":
                pending = "deinit"
                state = "after-params"
            else:
                pending = word
                state = "after-name"
                labels = []
            i += 1
            continue
        if state == "func-name":
            pending = word
            state = "after-name"
            labels = []
            i += 1
            continue
        if (
            word in MEMBER_KW
            and not func_stack
            and type_stack
            and depth == type_stack[-1][1]
            and paren == 0
            and bracket == 0
        ):
            init_member = None
            state = "member-name"
            i += 1
            continue
        if state == "member-name":
            pending = word
            state = "member-after"
            i += 1
            continue
        if state == "params" and at_param and param_depth == 1:
            label = _param_label(tokens, i)
            if label is not None:
                labels.append(label)
                at_param = False
        i += 1
    return owners
def _solid_back(tokens: list[Tok], index: int) -> int:
    while index >= 0 and tokens[index].kind == "nl":
        index -= 1
    return index
def _param_label(tokens: list[Tok], index: int) -> str | None:
    """External label if this token starts a parameter, else None."""
    tok = tokens[index]
    if tok.kind != "id":
        return None
    nxt = _solid(tokens, index + 1)
    if nxt >= len(tokens):
        return None
    if tokens[nxt].kind == "op" and tokens[nxt].text == ":":
        return tok.text
    nxt2 = _solid(tokens, nxt + 1)
    if (
        tokens[nxt].kind == "id"
        and nxt2 < len(tokens)
        and tokens[nxt2].kind == "op"
        and tokens[nxt2].text == ":"
    ):
        return tok.text
    return None
def abi_from_header(text: str) -> set[str]:
    """Function declarators at brace depth 0 whose names are our C ABI."""
    raw = strip_c_blank_literals(text)
    lines = ["" if ln.lstrip().startswith("#") else ln for ln in raw.splitlines()]
    text = "\n".join(lines)
    types = set(re.findall(r"\b(?:struct|enum|union|class)\s+([A-Za-z_][A-Za-z0-9_]*)", text))
    types.update(re.findall(r"\}\s*([A-Za-z_][A-Za-z0-9_]*)\s*;", text))
    names: set[str] = set()
    # `extern "C" {` and `enum {` are not function bodies. A body is `{` whose
    # previous non-space character is `)`.
    body_stack: list[bool] = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "{":
            k = i - 1
            while k >= 0 and text[k] in " \t\r\n":
                k -= 1
            body_stack.append(k >= 0 and text[k] == ")")
            i += 1
            continue
        if c == "}":
            if body_stack:
                body_stack.pop()
            i += 1
            continue
        if not any(body_stack) and (c.isalpha() or c == "_"):
            j = i + 1
            while j < n and (text[j].isalnum() or text[j] == "_"):
                j += 1
            name = text[i:j]
            k = j
            while k < n and text[k] in " \t\r\n":
                k += 1
            if k < n and text[k] == "(" and name not in C_KEYWORDS and name not in types:
                if ABI_NAME.match(name):
                    names.add(name)
            i = j
            continue
        i += 1
    return names
_NATIVE_HEADERS_BY_NAME: dict[str, Path] | None = None
def _resolve_bridged_header(inc: str, from_path: Path) -> Path | None:
    global _NATIVE_HEADERS_BY_NAME
    for cand in (
        ROOT / "Quantap" / inc,
        from_path.parent / Path(inc).name,
        ROOT / "Quantap" / "Audio" / "Native" / Path(inc).name,
    ):
        if cand.is_file():
            return cand
    if _NATIVE_HEADERS_BY_NAME is None:
        native_root = ROOT / "Quantap" / "Audio" / "Native"
        _NATIVE_HEADERS_BY_NAME = {
            p.name: p
            for p in native_root.rglob("*.h")
            if "NativeTests" not in p.parts
        }
    return _NATIVE_HEADERS_BY_NAME.get(Path(inc).name)
_BRIDGE_RECURSE_ROOTS = frozenset(
    {
        "SessionExecutionABI.h",
        "MixPlaybackDoor.h",
        "ControlBridge.h",
        "DSPBridge.h",
        "GridBridge.h",
        "HALBridge.h",
        "HostBridge.h",
        "NetworkBridge.h",
        "SourceToSinkBridge.h",
        "SpectrumBridge.h",
        "SupportBridge.h",
        "TapBridge.h",
    }
)
_EXECUTION_CHILD_HEADERS = frozenset(
    {
        "SessionExecutionPlayPath.h",
        "GridHuntApplyOrchestrator.h",
        "GridHuntApplyWakeDoor.h",
        "HardLeaveCommitExecution.h",
        "SessionExecutionRunnerRun.h",
        "SessionExecutionRunHandle.h",
        "SessionExecutionRunContext.h",
        "KeepLeaveDoor.h",
        "MusicPostLockDoor.h",
        "PipeModeDoor.h",
        "GridHuntListen.h",
        "GridSessionDoor.h",
        "GridHuntKeep.h",
    }
)
def _includes(text: str) -> list[str]:
    return re.findall(r'#(?:import|include)\s+"([^"]+)"', text)
def _abi_from_path(path: Path, seen: set[Path], recurse: bool) -> set[str]:
    path = path.resolve()
    if path in seen or not path.is_file():
        return set()
    seen.add(path)
    text = path.read_text(encoding="utf-8")
    names = abi_from_header(text)
    if not recurse:
        return names
    stem = path.name
    if stem.endswith("Bridge.h"):
        for inc in _includes(text):
            child = _resolve_bridged_header(inc, path)
            if child is not None:
                names |= _abi_from_path(child, seen, child.name in _BRIDGE_RECURSE_ROOTS)
        return names
    if stem == "MixPlaybackDoor.h":
        for inc in _includes(text):
            child = _resolve_bridged_header(inc, path)
            if child is not None and child.name.startswith("MixPlaybackDoor"):
                names |= _abi_from_path(child, seen, False)
        return names
    for inc in _includes(text):
        child = _resolve_bridged_header(inc, path)
        if child is None:
            continue
        cn = child.name
        if cn == "SessionExecutionABI.h" or "Execution" in cn or cn in _EXECUTION_CHILD_HEADERS:
            names |= _abi_from_path(child, seen, True)
    return names
def load_abi() -> set[str]:
    names: set[str] = set()
    seen: set[Path] = set()
    for inc in re.findall(r'#import\s+"([^"]+)"', BRIDGE.read_text(encoding="utf-8")):
        path = ROOT / "Quantap" / inc
        names |= _abi_from_path(path, seen, path.name in _BRIDGE_RECURSE_ROOTS)
    swift_types = _swift_type_names()
    return {name for name in names if name not in swift_types}
def _swift_type_names() -> set[str]:
    found: set[str] = set()
    pat = re.compile(r"\b(?:struct|class|enum|actor|protocol|typealias)\s+([A-Za-z_][A-Za-z0-9_]*)")
    for path in (ROOT / "Quantap").rglob("*.swift"):
        found.update(pat.findall(path.read_text(encoding="utf-8")))
    return found
def collect(abi: set[str] | None = None) -> dict[tuple[str, str], OwnerCalls]:
    if abi is None:
        abi = load_abi()
    merged: dict[tuple[str, str], OwnerCalls] = {}
    unbalanced: list[str] = []
    for path in prod_swift_paths():
        text = path.read_text(encoding="utf-8")
        rel = rel_posix(path)
        tokens = lex_swift(text)
        if brace_delta(tokens) != 0:
            unbalanced.append(rel)
        for key, slot in uses_in(text, abi, rel).items():
            merged[key] = slot
    if unbalanced:
        raise SystemExit(
            "swift-c calls: lexer brace mismatch in " + ", ".join(unbalanced)
        )
    return merged
def bare_owner(owner: str) -> str:
    """Drop parameter lists so a label rename does not move a baseline row.

    Overloads that share the bare name keep the full signature.
    """
    return ".".join(part.split("(", 1)[0] for part in owner.split("."))

def overload_keys(owners: dict[tuple[str, str], OwnerCalls]) -> set[tuple[str, str]]:
    seen: dict[tuple[str, str], set[str]] = {}
    for slot in owners.values():
        seen.setdefault((slot.path, bare_owner(slot.owner)), set()).add(slot.owner)
    return {key for key, full in seen.items() if len(full) > 1}

def display_owner(slot: OwnerCalls, overloads: set[tuple[str, str]]) -> str:
    bare = bare_owner(slot.owner)
    if (slot.path, bare) in overloads:
        return slot.owner
    return bare

def duplicate_keys(owners: dict[tuple[str, str], OwnerCalls]) -> dict[str, tuple[str, int]]:
    """symbol<TAB>path<TAB>owner → (key, line) for symbols with 2+ owners."""
    overloads = overload_keys(owners)
    by_symbol: dict[str, list[tuple[str, str, int]]] = {}
    for slot in owners.values():
        shown = display_owner(slot, overloads)
        for symbol in slot.symbols:
            by_symbol.setdefault(symbol, []).append((slot.path, shown, slot.line))
    keys: dict[str, tuple[str, int]] = {}
    for symbol, sites in by_symbol.items():
        uniq = {(path, owner) for path, owner, _line in sites}
        if len(uniq) < 2:
            continue
        for path, owner, line in sites:
            key = f"{symbol}\t{path}\t{owner}"
            keys[key] = (key, line)
    return keys
def multi_keys(owners: dict[tuple[str, str], OwnerCalls]) -> dict[str, int]:
    """path<TAB>owner → line for an owner that calls two or more C functions."""
    overloads = overload_keys(owners)
    keys: dict[str, int] = {}
    for slot in owners.values():
        if len(slot.symbols) < 2:
            continue
        key = f"{slot.path}\t{display_owner(slot, overloads)}"
        keys.setdefault(key, slot.line)
    return keys
def multi_rows(owners: dict[tuple[str, str], OwnerCalls]) -> list[OwnerCalls]:
    return [slot for slot in owners.values() if len(slot.symbols) > 1]
_DUP_HEADER = [
    "# Duplicate production Swift owners of one bridged C function.",
    "# symbol<TAB>path<TAB>owner",
    "# Owner is Type.method. Overloads keep the parameter labels.",
    "# Shrink only. A new row is a second call site — call the existing forwarder.",
    "# When one owner remains, delete every row for that symbol.",
    "# Do not add a row. After --prune, lower DUP_CAP in scripts/check-swift-c-calls.py.",
]
_MULTI_HEADER = [
    "# Production Swift owners that call two or more bridged C functions.",
    "# path<TAB>owner",
    "# Shrink only. A new row calls more than one C function — split a forwarder.",
    "# Do not add a row. After --prune, lower MULTI_CAP in scripts/check-swift-c-calls.py.",
]
def _write_baseline(path: Path, header: list[str], keys: list[str]) -> None:
    path.write_text("\n".join(header + sorted(set(keys))) + "\n", encoding="utf-8")
def _rows(path: Path) -> list[str]:
    return baseline_rows_skip_line_comments(path)
@dataclass(frozen=True)
class Forwarder:
    symbol: str
    path: str
    owner: str
    @property
    def key(self) -> str:
        return f"{self.symbol}\t{self.path}\t{self.owner}"
def read_forwarders() -> list[Forwarder]:
    rows = []
    for line in _rows(FORWARDERS):
        parts = line.split("\t")
        if len(parts) != 3 or not parts[0] or not parts[1] or not parts[2]:
            raise SystemExit(f"swift-c calls: bad forwarder row: {line}")
        rows.append(Forwarder(parts[0], parts[1], parts[2]))
    gen_path = ROOT / "Quantap" / "Audio" / "Bridge" / "GeneratedBridge.swift"
    if gen_path.is_file():
        for m in re.finditer(
            r"static func ([a-zA-Z0-9_]+)\([^)]*\)[^{]*\{\s*Quantap\.(quantap_[a-z0-9_]+)\(",
            gen_path.read_text(encoding="utf-8"),
        ):
            fn_name, sym = m.group(1), m.group(2)
            rows.append(Forwarder(sym, "Quantap/Audio/Bridge/GeneratedBridge.swift", f"GeneratedCBridge.{fn_name}"))
    return rows
def self_test() -> int:
    fails: list[str] = []
    def expect(ok: bool, msg: str) -> None:
        if not ok:
            fails.append(msg)
    header = """
    static inline int quantap_lsb_is_ulp(int lsb) {
        return memset(p, 0, lsb);
    }
    int quantap_tone_interp_db(const double *f, int n, double hz);
    typedef struct QuantapTapGridBins { int hit; } QuantapTapGridBins;
    void quantap_tap_grid_bins_count(void);
    void QuantapTapGridBins(void);
    """
    abi = abi_from_header(header)
    wrapped_abi = abi_from_header(
        """
    extern "C" {
    int quantap_tone_from_db(double db);
    static inline int quantap_lsb_is_ulp(int lsb) { return lsb; }
    }
    """
    )
    for ok, msg in (
        ("quantap_lsb_is_ulp" in abi, "inline declarator is in the ABI"),
        ("quantap_tone_interp_db" in abi, "prototype is in the ABI"),
        ("memset" not in abi, "a call inside a body is not a declarator"),
        ("quantap_tap_grid_bins_count" in abi, "Tap* function stays"),
        ("QuantapTapGridBins" not in abi, "a type name is not a function"),
        (wrapped_abi == {"quantap_tone_from_db", "quantap_lsb_is_ulp"}, f"extern C {wrapped_abi}"),
    ):
        expect(ok, msg)

    sample = r'''
    struct Box {
        class func ignored() {}
        func db(at hz: Double) -> Double {
            let hidden = "quantap_tone_interp_db(9)"
            // quantap_tone_interp_db(8)
            return quantap_tone_interp_db(f, n, hz)
        }
        func other(_ x: Int, y: Int = (1, 2)) {
            _ = #"quantap_tone_interp_db("#
            quantap_other(x)
        }
        static let dac = quantap_clock(1)
        var width: Int { quantap_width() }
    }
    func freeStanding() {
        quantap_tone_interp_db(f, n, 0)
    }
    enum Plot {
        func interpolateDb(_ hz: Double, trace: Int) -> Double {
            let s = """
            quantap_tone_interp_db(
            \(quantap_inside(hz))
            """
            return Box().db(at: hz)
        }
    }
    '''
    names = {
        "quantap_tone_interp_db",
        "quantap_other",
        "quantap_clock",
        "quantap_width",
        "quantap_inside",
    }
    found = uses_in(sample, names, "Fixture.swift")
    sites = {(slot.owner, symbol) for slot in found.values() for symbol in slot.symbols}
    for pair, msg in (
        (("Box.db(at:)", "quantap_tone_interp_db"), "db(at:) owner, got {sites}"),
        (("Box.other(_:y:)", "quantap_other"), "labels, got {sites}"),
        (("Box.dac", "quantap_clock"), "stored let, got {sites}"),
        (("Box.width", "quantap_width"), "computed var, got {sites}"),
        (("freeStanding()", "quantap_tone_interp_db"), "file func, got {sites}"),
        (("Plot.interpolateDb(_:trace:)", "quantap_inside"), "interp, got {sites}"),
    ):
        expect(pair in sites, msg.format(sites=sites))
    expect(
        not any(sym == "quantap_tone_interp_db" and own.startswith("Plot") for own, sym in sites),
        "string and comment are not calls",
    )
    dups = duplicate_keys(found)
    dup_owners = {key.split("\t")[2] for key in dups if key.startswith("quantap_tone_interp_db\t")}
    expect(dup_owners == {"Box.db", "freeStanding"}, f"dup owners {dup_owners}")
    expect(multi_rows(found) == [], f"fixture has no multi-entry owner, got {multi_rows(found)}")

    both = uses_in(
        "struct S {\nfunc a() { quantap_a(1); quantap_b(2) }\nfunc c() { quantap_a(3) }\n}\n",
        {"quantap_a", "quantap_b"},
        "M.swift",
    )
    multi = multi_rows(both)
    expect(len(multi) == 1 and multi[0].owner == "S.a()" and multi[0].symbols == {"quantap_a", "quantap_b"},
           f"multi-entry {multi}")
    expect(set(multi_keys(both)) == {"M.swift\tS.a"}, f"multi key {multi_keys(both)}")
    expect(brace_delta(lex_swift(sample)) == 0, "fixture braces balance")
    locked = (
        "quantap_tone_interp_db\tQuantap/Audio/DSP/DSPToneCurve.swift\t"
        "DSPToneGraphicNode.interpolateDb"
    )
    bridge = BRIDGE.read_text(encoding="utf-8")
    net = _abi_from_path(ROOT / "Quantap" / "Audio" / "Native" / "Network" / "NetworkBridge.h", set(), True)
    for ok, msg in (
        (locked in FORWARDERS.read_text(encoding="utf-8"), "peeled interpolant forwarder stays locked"),
        (len(_rows(DUP_BASELINE)) == DUP_CAP, f"DUP_CAP {DUP_CAP} != {len(_rows(DUP_BASELINE))}"),
        (len(_rows(MULTI_BASELINE)) == MULTI_CAP, f"MULTI_CAP {MULTI_CAP} != {len(_rows(MULTI_BASELINE))}"),
        ("NetworkBridge.h" in bridge, "network umbrella is imported by the audio bridge"),
        ("HTTPWireDoor.h" not in bridge, "HTTP doors stay off the audio bridge list"),
        ("UPnPDoor.h" not in bridge, "UPnP stays off the audio bridge list"),
        ("quantap_http_read_limits" in net, "network umbrella still exports HTTP read limits"),
        ("quantap_ssdp_max_datagram_bytes" in net, "network umbrella still exports SSDP limits"),
    ):
        expect(ok, msg)

    if fails:
        for msg in fails:
            print(f"swift-c self-test: {msg}")
        print(f"{len(fails)} self-test failure(s)")
        return 1
    print("swift-c self-test: OK")
    return 0

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="print duplicate owners")
    ap.add_argument("--list-multi", action="store_true", help="print owners that call 2+ C functions")
    ap.add_argument("--prune", action="store_true", help="drop stale duplicate rows")
    ap.add_argument("--self-test", action="store_true", help="verify the lexer and rules, then exit")
    args = ap.parse_args()

    if args.self_test:
        return self_test()
    if not args.list and not args.list_multi and not args.prune:
        if self_test() != 0:
            return 1

    owners = collect()
    dups = duplicate_keys(owners)
    if args.list:
        for key in sorted(dups):
            print(key)
        print(f"{len(dups)} duplicate owner row(s)", file=sys.stderr)
        return 0
    if args.list_multi:
        rows = multi_keys(owners)
        for key in sorted(rows):
            print(key)
        print(f"{len(rows)} multi-entry owner(s)", file=sys.stderr)
        return 0

    baseline = _rows(DUP_BASELINE)
    base_set = set(baseline)
    current = set(dups)
    new = sorted(current - base_set)
    stale = sorted(base_set - current)
    multi_base = set(_rows(MULTI_BASELINE))
    multi_now = set(multi_keys(owners))
    multi_new = sorted(multi_now - multi_base)
    multi_stale = sorted(multi_base - multi_now)

    if args.prune:
        if new or multi_new:
            for key in new:
                print(f"swift-c calls: not pruning; new duplicate (call the forwarder): {key}")
            for key in multi_new:
                print(f"swift-c calls: not pruning; new multi-entry owner: {key}")
            return 1
        _write_baseline(DUP_BASELINE, _DUP_HEADER, sorted(current))
        _write_baseline(MULTI_BASELINE, _MULTI_HEADER, sorted(multi_now))
        print(f"pruned {len(stale)} stale duplicate row(s), {len(multi_stale)} stale multi row(s)")
        cap_mismatch = len(current) != DUP_CAP or len(multi_now) != MULTI_CAP
        if len(current) != DUP_CAP:
            print(f"swift-c calls: lower DUP_CAP from {DUP_CAP} to {len(current)}")
        if len(multi_now) != MULTI_CAP:
            print(f"swift-c calls: lower MULTI_CAP from {MULTI_CAP} to {len(multi_now)}")
        if cap_mismatch:
            return 1
        baseline = _rows(DUP_BASELINE)
        base_set = set(baseline)
        stale = []
        multi_base = set(_rows(MULTI_BASELINE))
        multi_stale = []

    overloads = overload_keys(owners)
    forward_fail = 0
    for row in read_forwarders():
        sites = [slot for slot in owners.values() if row.symbol in slot.symbols]
        keys = {(slot.path, display_owner(slot, overloads)) for slot in sites}
        if keys != {(row.path, row.owner)}:
            print(
                f"swift-c calls: {row.symbol} owners {sorted(keys)} "
                f"— the only owner is {row.path} {row.owner}"
            )
            forward_fail += 1
            continue
        slot = next(
            slot for slot in sites
            if slot.path == row.path and display_owner(slot, overloads) == row.owner
        )
        extra = slot.symbols - {row.symbol}
        if extra:
            print(
                f"swift-c calls: {row.path} {row.owner} also calls {sorted(extra)} "
                f"— a forwarder calls one C function"
            )
            forward_fail += 1

    cap_fail = len(base_set) != DUP_CAP or len(multi_base) != MULTI_CAP
    for count, cap, label in (
        (len(base_set), DUP_CAP, "duplicate"),
        (len(multi_base), MULTI_CAP, "multi"),
    ):
        if count != cap:
            cap_name = "DUP_CAP" if label == "duplicate" else "MULTI_CAP"
            print(
                f"swift-c calls: {label} list has {count} rows, {cap_name} is {cap}. "
                f"Lower {cap_name} after a peel. Do not raise it."
            )
    for key in new:
        print(f"swift-c calls: new duplicate owner — {key}")
    for key in stale:
        print(f"swift-c calls: stale duplicate row (delete it or --prune): {key}")
    for key in multi_new:
        print(f"swift-c calls: new multi-entry owner — {key}")
    for key in multi_stale:
        print(f"swift-c calls: stale multi row (delete it or --prune): {key}")
    if new or stale or multi_new or multi_stale or cap_fail or forward_fail:
        print(
            f"\n{len(new)} new duplicate(s), {len(stale)} stale duplicate(s), "
            f"{len(multi_new)} new multi, {len(multi_stale)} stale multi, "
            f"{forward_fail} forwarder miss(es)."
        )
        return 1
    print(
        f"swift-c calls: OK ({len(base_set)} duplicate owner row(s), cap {DUP_CAP}; "
        f"{len(multi_base)} multi-entry owner(s), cap {MULTI_CAP}; "
        f"{len(read_forwarders())} locked forwarder(s))"
    )
    return 0

if __name__ == "__main__":
    sys.exit(main())
