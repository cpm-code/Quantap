"""C ABI discovery and Swift call-site scanning shared by scripts/check-swift-c-calls.py."""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import Path

from gate_lib import (
    ROOT,
    Tok,
    brace_delta,
    lex_swift,
    prod_swift_paths,
    rel_posix,
    strip_c_blank_literals,
)

BRIDGE = ROOT / "Quantap" / "Quantap-Bridging-Header.h"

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
class OwnerCalls:
    path: str
    owner: str
    symbols: set[str] = field(default_factory=set)
    line: int = 0

    def add(self, symbol: str, line: int) -> None:
        if not self.symbols:
            self.line = line
        self.symbols.add(symbol)


def _solid(tokens: list[Tok], index: int) -> int:
    while index < len(tokens) and tokens[index].kind == "nl":
        index += 1
    return index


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
                elif state == "after-params" and paren == 0 and bracket == 0 or state == "member-after" and paren == 0 and bracket == 0:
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


def abi_from_header(text: str) -> set[str]:
    """Function declarators at brace depth 0 whose names are our C ABI."""
    raw = strip_c_blank_literals(text)
    lines = ["" if ln.lstrip().startswith("#") else ln for ln in raw.splitlines()]
    text = "\n".join(lines)
    types = set(re.findall(r"\b(?:struct|enum|union|class)\s+([A-Za-z_][A-Za-z0-9_]*)", text))
    types.update(re.findall(r"\}\s*([A-Za-z_][A-Za-z0-9_]*)\s*;", text))
    names: set[str] = set()
    # `extern "C" {` and `enum {` are not function bodies; a body is `{` after `)`.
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
            if k < n and text[k] == "(" and name not in C_KEYWORDS and name not in types and ABI_NAME.match(name):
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
        "MixPlaybackBridge.h",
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
        "GridHuntApplyWakeBridge.h",
        "HardLeaveCommitExecution.h",
        "SessionExecutionRunnerRun.h",
        "SessionExecutionRunHandle.h",
        "SessionExecutionRunContext.h",
        "KeepLeaveBridge.h",
        "MusicPostLockBridge.h",
        "PipeModeBridge.h",
        "GridHuntListen.h",
        "GridSessionBridge.h",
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
    if stem == "MixPlaybackBridge.h":
        for inc in _includes(text):
            child = _resolve_bridged_header(inc, path)
            if child is not None and child.name.startswith("MixPlaybackBridge"):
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
    for inc in re.findall(r'#(?:import|include)\s+"([^"]+)"', BRIDGE.read_text(encoding="utf-8")):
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
