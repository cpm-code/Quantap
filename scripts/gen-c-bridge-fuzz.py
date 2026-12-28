#!/usr/bin/env python3
"""Generate deterministic C-bridge boundary fuzz tests from bridging headers.

Usage:
  scripts/gen-c-bridge-fuzz.py --write
  scripts/gen-c-bridge-fuzz.py --check
  scripts/gen-c-bridge-fuzz.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

from gate_lib import ROOT, load_bridge_module
from lib.c_bridge_fuzz_policy import (
    EXCLUDE_SUBSTRINGS,
    EXCLUDE_SYMBOLS,
    EXCLUDE_TOKENS,
    INCLUDE_TOKENS,
    SCALAR_TYPES,
)

NATIVE_TESTS_DIR = ROOT / "Quantap" / "Audio" / "Native" / "NativeTests"
OUTPUT_PREFIX = "GeneratedCBridgeBoundaryFuzzTests"
MAX_LINES_PER_FILE = 650

SIG_RE = re.compile(
    r"^\s*(?:extern\s+\"C\"\s+)?(?:static\s+inline\s+)?"
    r"([A-Za-z_][A-Za-z0-9_\s\*]*?)\s+"
    r"(quantap_[a-z0-9_]+)\s*"
    r"\(([^)]*)\)\s*(?:QUANTAP_RT\s*)?;",
    re.MULTILINE,
)


@dataclass(frozen=True)
class RawParam:
    name: str
    kind: str  # scalar type, "cstr", or "outbuf"
    nonnull: bool


@dataclass(frozen=True)
class FuzzBridge:
    header: str
    name: str
    ret: str
    params: tuple[RawParam, ...]


def _load_bridge_module():
    return load_bridge_module()


def _parse_raw_param(raw: str, idx: int) -> RawParam | None:
    part = " ".join(raw.split())
    if not part:
        return None
    nonnull = "_Nonnull" in part
    stripped = part.replace("_Nullable", "").replace("_Nonnull", "")
    tokens = stripped.rsplit(" ", 1)
    if len(tokens) == 2 and re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", tokens[1]):
        c_type, pname = " ".join(tokens[0].split()), tokens[1]
    else:
        c_type, pname = " ".join(stripped.split()), f"arg{idx}"

    # Normalize pointer spacing while remembering const.
    no_const = " ".join(c_type.replace("const", "").split())
    if no_const in SCALAR_TYPES:
        return RawParam(name=pname, kind=no_const, nonnull=False)
    if no_const in {"char *", "char*"}:
        if "const" in re.split(r"[\s*]+", c_type):
            return RawParam(name=pname, kind="cstr", nonnull=nonnull)
        return RawParam(name=pname, kind="outbuf", nonnull=nonnull)
    return None


def _is_safe_bridge(header_name: str, sym: str, ret_raw: str, raw_params: str) -> tuple[RawParam, ...] | None:
    if header_name.endswith("Test.h") or sym in EXCLUDE_SYMBOLS:
        return None
    if any(sub in sym for sub in EXCLUDE_SUBSTRINGS):
        return None
    ret = " ".join(ret_raw.replace("_Nullable", "").replace("_Nonnull", "").split())
    if ret.endswith("*") and ret not in {"const char*", "const char *", "char*", "char *"}:
        return None
    sym_tokens = sym.split("_")
    if any(tok in EXCLUDE_TOKENS for tok in sym_tokens):
        return None
    if not any(tok in INCLUDE_TOKENS for tok in sym_tokens):
        return None
    text = " ".join(raw_params.split())
    if not text or text == "void":
        return None
    parts = [p.strip() for p in text.split(",")]
    parsed: list[RawParam] = []
    for idx, raw in enumerate(parts):
        p = _parse_raw_param(raw, idx)
        if p is None:
            return None
        parsed.append(p)
    if ret == "void" and not any(p.kind == "outbuf" for p in parsed):
        return None
    # Every mutable char* output buffer must be paired with an immediately following length/cap integer.
    for idx, p in enumerate(parsed):
        if p.kind == "outbuf":
            if idx + 1 >= len(parsed):
                return None
            if parsed[idx + 1].kind not in {"int", "int32_t", "size_t"}:
                return None
    return tuple(parsed)


def discover_bridges(bridging_header: Path | None = None) -> list[FuzzBridge]:
    bridge = _load_bridge_module()
    header = bridging_header if bridging_header is not None else bridge.BRIDGING_HEADER
    headers = bridge.resolve_includes(header)
    seen: set[str] = set()
    bridges: list[FuzzBridge] = []
    for hdr in headers:
        text = bridge.strip_native_only_blocks(hdr.read_text(encoding="utf-8", errors="ignore"))
        for m in SIG_RE.finditer(text):
            ret_raw, sym, params_raw = m.group(1), m.group(2), m.group(3)
            if sym in seen:
                continue
            seen.add(sym)
            parsed = _is_safe_bridge(hdr.name, sym, ret_raw, params_raw)
            if parsed is None:
                continue
            bridges.append(
                FuzzBridge(
                    header=hdr.name,
                    name=sym,
                    ret=" ".join(ret_raw.split()),
                    params=parsed,
                )
            )
    bridges.sort(key=lambda d: (d.header, d.name))
    return bridges


def _default_arg(
    p: RawParam,
    idx: int,
    mode: str,
    cap_var: str,
    buf_var: str,
    next_is_cap: bool,
    prev_is_buf: bool,
    prev_is_cstr: bool,
    in_float_loop: bool,
) -> str:
    if p.kind == "outbuf" and next_is_cap:
        if mode == "null" and not p.nonnull:
            return "nullptr"
        return buf_var
    if prev_is_buf:
        if p.kind == "size_t":
            return f"static_cast<size_t>({cap_var} > 0 ? {cap_var} : 0)"
        return cap_var
    if prev_is_cstr and p.kind in {"int", "int32_t", "size_t"}:
        if mode == "badcstr":
            return "std::strlen(badCStr)" if p.kind == "size_t" else "static_cast<int>(std::strlen(badCStr))"
        if mode == "null":
            if p.kind == "size_t":
                return "size_t{0}"
            return "-1"
        if p.kind == "size_t":
            return {"zero": "size_t{0}", "one": "size_t{1}", "max": "size_t{7}"}.get(mode, "size_t{0}")
        return {"zero": "0", "one": "1", "neg": "-1", "min": "INT32_MIN", "max": "7"}.get(mode, "0")
    if p.kind == "cstr":
        if mode == "badcstr":
            return "badCStr"
        if mode == "null" and not p.nonnull:
            return "nullptr"
        if mode == "empty":
            return '""'
        return '"quantap"'
    if p.kind in {"int", "int32_t"}:
        return {
            "zero": "0",
            "one": "1",
            "neg": "-1",
            "min": "INT32_MIN",
            "max": "INT32_MAX",
        }.get(mode, "0")
    if p.kind == "uint32_t":
        return {"zero": "0u", "one": "1u", "max": "UINT32_MAX"}.get(mode, "0u")
    if p.kind == "int64_t":
        return {
            "zero": "0LL",
            "one": "1LL",
            "neg": "-1LL",
            "min": "INT64_MIN",
            "max": "INT64_MAX",
        }.get(mode, "0LL")
    if p.kind == "uint64_t":
        return {"zero": "0ULL", "one": "1ULL", "max": "UINT64_MAX"}.get(mode, "0ULL")
    if p.kind == "size_t":
        return {"zero": "size_t{0}", "one": "size_t{1}", "max": "size_t{64}"}.get(mode, "size_t{0}")
    if p.kind == "float":
        if in_float_loop:
            return "static_cast<float>(badFloat)"
        return {"zero": "0.0f", "one": "1.0f", "neg": "-1.0f", "min": "-1.0e9f", "max": "1.0e9f"}.get(mode, "0.0f")
    if p.kind == "double":
        if in_float_loop:
            return "badFloat"
        return {"zero": "0.0", "one": "1.0", "neg": "-1.0", "min": "-1.0e9", "max": "1.0e9"}.get(mode, "0.0")
    if p.kind == "bool":
        return "true" if (mode in {"one", "max"} or idx % 2 == 1) else "false"
    return "0"


def _emit_bridge_lines(bridge: FuzzBridge) -> list[str]:
    has_buf = any(p.kind == "outbuf" for p in bridge.params)
    has_float = any(p.kind in {"float", "double"} for p in bridge.params)
    has_nullable_ptr = any(p.kind in {"cstr", "outbuf"} and not p.nonnull for p in bridge.params)
    lines: list[str] = []

    def call_expr(mode: str, cap_var: str = "cap", buf_var: str = "outBuf", in_float_loop: bool = False) -> str:
        args: list[str] = []
        n = len(bridge.params)
        for i, p in enumerate(bridge.params):
            next_is_cap = p.kind == "outbuf" and i + 1 < n and bridge.params[i + 1].kind in {"int", "int32_t", "size_t"}
            prev_is_buf = i > 0 and bridge.params[i - 1].kind == "outbuf"
            prev_is_cstr = i > 0 and bridge.params[i - 1].kind == "cstr"
            args.append(_default_arg(p, i, mode, cap_var, buf_var, next_is_cap, prev_is_buf, prev_is_cstr, in_float_loop))
        joined = ", ".join(args)
        stmt = f"{bridge.name}({joined})"
        if bridge.ret == "void":
            return f"{stmt};"
        return f"(void){stmt};"

    has_cstr = any(p.kind == "cstr" for p in bridge.params)
    if has_buf:
        lines.append("    for (int cap : kBadCaps) {")
        lines.append(f"        {call_expr('zero', 'cap', 'outBuf', False)}")
        if has_nullable_ptr:
            lines.append(f"        {call_expr('null', 'cap', 'outBuf', False)}")
        lines.append("    }")
        extra_modes = ["one", "neg", "min", "max"]
        if has_cstr:
            extra_modes.append("empty")
        for mode in extra_modes:
            lines.append(f"    {call_expr(mode, '64', 'outBuf', False)}")
    else:
        modes = ["zero", "one", "neg", "min", "max"]
        if has_cstr:
            modes.append("empty")
        if has_nullable_ptr:
            modes.append("null")
        for mode in modes:
            cap_arg = "64"
            lines.append(f"    {call_expr(mode, cap_arg, 'outBuf', False)}")
    if has_float:
        lines.append("    for (double badFloat : kBadFloats) {")
        lines.append(f"        {call_expr('zero', '64', 'outBuf', True)}")
        lines.append("    }")
    if has_cstr:
        lines.append("    for (const char* badCStr : kBadCStrs) {")
        lines.append(f"        {call_expr('badcstr', '64', 'outBuf', False)}")
        lines.append("    }")
    return lines


def _render_file(index: int, headers: list[str], bridge_blocks: list[list[str]]) -> str:
    includes = sorted(set(headers) | {"NativeTestAssert.hpp"})
    lines = [
        "// Generated by scripts/gen-c-bridge-fuzz.py — do not edit manually.",
        "",
    ]
    for inc in includes:
        lines.append(f'#include "{inc}"')
    lines.extend(
        [
            "",
            "#include <climits>",
            "#include <cstddef>",
            "#include <cstdint>",
            "#include <cstring>",
            "#include <limits>",
            "",
            "namespace {",
            "",
            "constexpr int kBadCaps[] = {0, -1, INT_MIN, 1, 64};",
            "constexpr double kBadFloats[] = {",
            "    std::numeric_limits<double>::quiet_NaN(),",
            "    std::numeric_limits<double>::infinity(),",
            "    -std::numeric_limits<double>::infinity(),",
            "    0.0,",
            "    -0.0,",
            "    1.0,",
            "    -1.0,",
            "};",
            'constexpr char kBadUTF8[] = "\\xFF\\xFE\\x80\\xC0\\xAF\\xED\\xA0\\x80";',
            "",
            f"void fuzzGeneratedBridgesBatch{index}() {{",
            "    char outBuf[64] = {};",
            "    char longStr[4097];",
            "    std::memset(longStr, 'A', 4096);",
            "    longStr[4096] = '\\0';",
            '    const char* const kBadCStrs[] = {"", longStr, "%s%n", kBadUTF8};',
            "    (void)outBuf;",
            "    (void)kBadCaps;",
            "    (void)kBadFloats;",
            "    (void)kBadCStrs;",
        ]
    )
    for block in bridge_blocks:
        lines.extend(block)
    lines.extend(
        [
            "}",
            "",
            "} // namespace",
            "",
            f"QUANTAP_NATIVE_TEST_VOID({OUTPUT_PREFIX}{index}) {{ fuzzGeneratedBridgesBatch{index}(); }}",
            "",
        ]
    )
    return "\n".join(lines)


def render_all(bridges: list[FuzzBridge]) -> dict[str, str]:
    files: dict[str, str] = {}
    batch_idx = 1
    cur_headers: list[str] = []
    cur_blocks: list[list[str]] = []
    # Reserve space for includes + boilerplate + closing.
    overhead = 55

    def cur_line_count() -> int:
        inc_count = len(set(cur_headers) | {"NativeTestAssert.hpp"})
        body_count = sum(len(b) for b in cur_blocks)
        return overhead + inc_count + body_count

    for bridge in bridges:
        block = _emit_bridge_lines(bridge)
        projected = cur_line_count() + len(block) + (0 if bridge.header in cur_headers else 1)
        if cur_blocks and projected > MAX_LINES_PER_FILE:
            fname = f"{OUTPUT_PREFIX}{batch_idx}.cpp"
            files[fname] = _render_file(batch_idx, cur_headers, cur_blocks)
            batch_idx += 1
            cur_headers = []
            cur_blocks = []
        cur_headers.append(bridge.header)
        cur_blocks.append(block)

    if cur_blocks:
        fname = f"{OUTPUT_PREFIX}{batch_idx}.cpp"
        files[fname] = _render_file(batch_idx, cur_headers, cur_blocks)

    return files


def _existing_generated_files() -> list[Path]:
    return sorted(NATIVE_TESTS_DIR.glob(f"{OUTPUT_PREFIX}*.cpp"))


def write_generated(files: dict[str, str]) -> None:
    NATIVE_TESTS_DIR.mkdir(parents=True, exist_ok=True)
    existing = {p.name: p for p in _existing_generated_files()}
    for name, content in files.items():
        (NATIVE_TESTS_DIR / name).write_text(content, encoding="utf-8")
    for stale_name, stale_path in existing.items():
        if stale_name not in files:
            stale_path.unlink()


def check_generated(files: dict[str, str]) -> int:
    existing = {p.name: p for p in _existing_generated_files()}
    if set(existing.keys()) != set(files.keys()):
        print(
            "gen-c-bridge-fuzz: generated file set mismatch; run python3 scripts/gen-c-bridge-fuzz.py --write",
            file=sys.stderr,
        )
        return 1
    for name, expected in files.items():
        actual = (NATIVE_TESTS_DIR / name).read_text(encoding="utf-8")
        if actual != expected:
            print(
                f"gen-c-bridge-fuzz: {name} is out of date; run python3 scripts/gen-c-bridge-fuzz.py --write",
                file=sys.stderr,
            )
            return 1
    return 0


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sub = tmp_path / "Audio" / "Native" / "Sample"
        sub.mkdir(parents=True)
        bridge = sub / "SamplePolicyBridge.h"
        bridge.write_text(
            "int quantap_sample_clamp_rate(double hz, int minHz);\n"
            "int quantap_sample_format_label(const char* _Nullable name, char* _Nullable out, int cap);\n"
            "int quantap_sample_is_valid_rate(double hz) QUANTAP_RT;\n"
            "void quantap_sample_set_global(int v);\n"
            "void* quantap_sample_create_handle(int v);\n"
            "int quantap_sample_label_no_cap(char* out);\n",
            encoding="utf-8",
        )
        umbrella = sub / "SampleBridge.h"
        umbrella.write_text('#include "SamplePolicyBridge.h"\n', encoding="utf-8")
        root_hdr = tmp_path / "Quantap-Bridging-Header.h"
        root_hdr.write_text('#import "Audio/Native/Sample/SampleBridge.h"\n', encoding="utf-8")
        bridges = discover_bridges(root_hdr)
        names = [d.name for d in bridges]
        assert names == [
            "quantap_sample_clamp_rate",
            "quantap_sample_format_label",
            "quantap_sample_is_valid_rate",
        ], names
        rendered = render_all(bridges)
        assert len(rendered) == 1
        cpp = next(iter(rendered.values()))
        assert "QUANTAP_NATIVE_TEST_VOID(GeneratedCBridgeBoundaryFuzzTests1)" in cpp
        assert "quantap_sample_clamp_rate(badFloat, 0)" in cpp
        assert "quantap_sample_is_valid_rate(badFloat)" in cpp
        assert 'quantap_sample_format_label("", outBuf, 64)' in cpp
        assert 'quantap_sample_format_label("quantap", outBuf, 64)' in cpp
        assert "kBadCStrs" in cpp
        assert "longStr" in cpp
        assert "%s%n" in cpp
        assert "kBadUTF8" in cpp
        assert "kBadCaps" in cpp
        assert "nullptr" in cpp
        assert len(cpp.splitlines()) <= MAX_LINES_PER_FILE
    print("gen-c-bridge-fuzz self-test: OK")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    bridges = discover_bridges()
    files = render_all(bridges)

    if args.write:
        write_generated(files)
        print(f"gen-c-bridge-fuzz: wrote {len(files)} file(s) covering {len(bridges)} bridge(s)")
        return 0

    if args.check:
        rc = run_self_test()
        if rc != 0:
            return rc
        rc = check_generated(files)
        if rc == 0:
            print(f"gen-c-bridge-fuzz: OK ({len(files)} file(s), {len(bridges)} bridge(s))")
        return rc

    print(f"gen-c-bridge-fuzz: discovered {len(bridges)} bridge(s) across {len(files)} file(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
