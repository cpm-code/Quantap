#!/usr/bin/env python3
"""Enforce Native pointer-identity and void*-map hygiene rules.

Usage:
  scripts/check-native-pointer-identity.py
  scripts/check-native-pointer-identity.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import (
    iter_tree_files,
    line_of,
    rel_posix,
    run_gate_main,
    strip_cpp_preserve_offsets,
)

NATIVE_SUFFIXES = frozenset({".c", ".cpp", ".h", ".hpp", ".m", ".mm"})

UINTPTR_CAST_ALLOWLIST = frozenset({
    "Quantap/Audio/Native/DSP/QuantapOverlapFeeder.hpp",
    "Quantap/Audio/Native/Support/QuantapPCMGather.hpp",
    "Quantap/Audio/Native/HAL/USBChainBridgeClassify.cpp",
    # IOKit IORegisterForSystemPower passes integer message args through void*.
    "Quantap/Audio/Native/SourceToSink/SourceToSinkPowerNotify.cpp",
    # 8-byte pointer alignment check before SIMD loads.
    "Quantap/Audio/Native/HAL/DACDeadlineInternal.cpp",
})

UINTPTR_CAST_RE = re.compile(
    r"\breinterpret_cast\s*<\s*(?:std::)?u?intptr_t\s*>"
    r"|\bstd::bit_cast\s*<\s*(?:std::)?u?intptr_t\s*>"
    r"|\(\s*(?:std::)?u?intptr_t\s*\)"
    r"|(?<!\w)(?:std::)?u?intptr_t\s*\("
)
VOID_PTR_CONTAINER_PREFIX_RE = re.compile(
    r"\bstd::(?:unordered_)?(map|set)\s*<\s*(?:const\s+)?void\s*\*"
)
IDENT_AFTER_ANGLE_RE = re.compile(r"\s*([A-Za-z_][A-Za-z0-9_]*)\b(?!\s*\()")
CLEANUP_RE = re.compile(r"(?:\.|->)(?:erase|clear)\s*\(|\bstd::erase_if\s*\(")


def _find_closing_angle(text: str, start_idx: int) -> int:
    depth = 0
    for i in range(start_idx, len(text)):
        ch = text[i]
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
            if depth == 0:
                return i
        elif ch == ";" and depth > 0:
            return -1
    return -1


def _var_has_cleanup(stripped: str, var_name: str) -> bool:
    v = re.escape(var_name)
    member_re = re.compile(rf"(?<![.\w>]){v}\s*(?:\.|->)\s*(?:erase|clear)\s*\(")
    erase_if_re = re.compile(rf"\bstd::erase_if\s*\(\s*{v}\b")
    return member_re.search(stripped) is not None or erase_if_re.search(stripped) is not None


def scan_text(rel: str, text: str) -> list[str]:
    errors: list[str] = []
    stripped = strip_cpp_preserve_offsets(text)
    if rel not in UINTPTR_CAST_ALLOWLIST:
        for m in UINTPTR_CAST_RE.finditer(stripped):
            errors.append(
                f"{rel}:{line_of(text, m.start())}: pointer-to-integer cast '{m.group(0).strip()}' outside allowlist"
            )
    any_cleanup = CLEANUP_RE.search(stripped) is not None
    for m in VOID_PTR_CONTAINER_PREFIX_RE.finditer(stripped):
        kind = m.group(1)
        lt_idx = stripped.find("<", m.start())
        gt_idx = _find_closing_angle(stripped, lt_idx) if lt_idx >= 0 else -1
        var_name: str | None = None
        if gt_idx >= 0:
            im = IDENT_AFTER_ANGLE_RE.match(stripped, gt_idx + 1)
            if im is not None:
                var_name = im.group(1)
        if var_name:
            if not _var_has_cleanup(stripped, var_name):
                errors.append(
                    f"{rel}:{line_of(text, m.start())}: std::(unordered_){kind}<void*> '{var_name}' without .erase(), .clear(), or std::erase_if()"
                )
        elif gt_idx >= 0 and re.match(r"\s*[A-Za-z_][A-Za-z0-9_]*\s*\(", stripped[gt_idx + 1 :]):
            # Function declaration returning map/set<void*, ...>, not a variable declaration.
            continue
        elif not any_cleanup:
            errors.append(
                f"{rel}:{line_of(text, m.start())}: std::(unordered_){kind}<void*> without .erase() or .clear()"
            )
    return errors


def scan(files: list[Path] | None = None) -> list[str]:
    errors: list[str] = []
    if files is None:
        paths = [
            p
            for p in sorted(iter_tree_files(("Quantap/Audio/Native",), suffixes=NATIVE_SUFFIXES, skip_dot_components=True))
            if "/NativeTests/" not in f"/{rel_posix(p)}/" and "/ThirdParty/" not in f"/{rel_posix(p)}/"
        ]
    else:
        paths = files
    for path in paths:
        rel = rel_posix(path)
        text = path.read_text(encoding="utf-8", errors="replace")
        errors.extend(scan_text(rel, text))
    return errors


def self_test() -> int:
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = reinterpret_cast<uintptr_t>(p);")) == 1
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = reinterpret_cast<std::uintptr_t>(p);")) == 1
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = (uintptr_t)p;")) == 1
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = (intptr_t)p;")) == 1
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = uintptr_t(p);")) == 1
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = std::intptr_t(p);")) == 1
    assert len(scan_text("Quantap/Audio/Native/Foo.cpp", "auto x = std::bit_cast<std::uintptr_t>(p);")) == 1
    assert not scan_text(
        "Quantap/Audio/Native/DSP/QuantapOverlapFeeder.hpp",
        "auto x = reinterpret_cast<uintptr_t>(p);",
    )
    assert not scan_text("Quantap/Audio/Native/Foo.cpp", "// reinterpret_cast<uintptr_t>(p);")
    assert len(scan_text("Quantap/Audio/Native/Bar.cpp", "std::unordered_map<void*, int> m;")) == 1
    assert len(scan_text("Quantap/Audio/Native/Bar.cpp", "std::map<const void*, int> m;")) == 1
    assert len(scan_text("Quantap/Audio/Native/Bar.cpp", "std::set<void*> s;")) == 1
    assert len(scan_text("Quantap/Audio/Native/Bar.cpp", "std::unordered_set<const void*> s;")) == 1
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::unordered_set<void*> s; void f() { s.erase(nullptr); }",
    )
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::set<void*> s; void f() { s.clear(); }",
    )
    assert len(
        scan_text(
            "Quantap/Audio/Native/Bar.cpp",
            "std::unordered_map<void*, std::pair<int, std::vector<int>>> nested; void f() {}",
        )
    ) == 1
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::unordered_map<void*, std::pair<int, std::vector<int>>> nested; void f() { nested.clear(); }",
    )
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::unordered_map<void*, int> makeMap();",
    )
    assert len(
        scan_text(
            "Quantap/Audio/Native/Bar.cpp",
            "std::unordered_map<void*, int> ptrMap; std::vector<int> other; void f() { other.clear(); }",
        )
    ) == 1
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::unordered_map<void*, int> m; void f() { std::erase_if(m, [](auto&) { return true; }); }",
    )
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::unordered_map<void*, int> m; void f() { m.erase(nullptr); }",
    )
    assert not scan_text(
        "Quantap/Audio/Native/Bar.cpp",
        "std::map<void*, int> m; void f() { m.clear(); }",
    )
    return 0


def main() -> int:
    return run_gate_main(
        "check-native-pointer-identity",
        scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
    )


if __name__ == "__main__":
    sys.exit(main())
