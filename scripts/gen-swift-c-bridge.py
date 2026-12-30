#!/usr/bin/env python3
"""Swift <-> C bridge auditor and callable wrapper generator.

Parses Quantap/Quantap-Bridging-Header.h and its domain <Domain>Bridge.h
umbrellas, audits against scripts/swift-c-forwarders.txt, and can emit
domain-grouped callable Swift forwarder namespaces.
"""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BRIDGING_HEADER = ROOT / "Quantap" / "Quantap-Bridging-Header.h"
FORWARDERS_PATH = ROOT / "scripts" / "swift-c-forwarders.txt"
EXPORT_CAP_PATH = ROOT / "scripts" / "c-bridge-export-cap.txt"

IMPORT_RE = re.compile(r'^\s*#(?:import|include)\s+"([^"]+)"')
SIG_RE = re.compile(
    r"^\s*(?:extern\s+\"C\"\s+)?(?:static\s+inline\s+)?"
    r"([A-Za-z_][A-Za-z0-9_\s\*]*?)\s+"
    r"(quantap_[a-z0-9_]+|quantap[A-Z][A-Za-z0-9]*|src_[a-z0-9_]+)\s*"
    r"\(([^)]*)\)\s*(?:;|QUANTAP_RT)?",
    re.MULTILINE,
)

C_TO_SWIFT_TYPE = {
    "void": "Void",
    "bool": "Bool",
    "Bool": "Bool",
    "Boolean": "UInt8",
    "char": "CChar",
    "unsigned char": "UInt8",
    "signed char": "Int8",
    "short": "Int16",
    "unsigned short": "UInt16",
    "int": "Int32",
    "unsigned int": "UInt32",
    "long": "Int",
    "unsigned long": "UInt",
    "int8_t": "Int8",
    "uint8_t": "UInt8",
    "int16_t": "Int16",
    "uint16_t": "UInt16",
    "int32_t": "Int32",
    "uint32_t": "UInt32",
    "int64_t": "Int64",
    "uint64_t": "UInt64",
    "intptr_t": "Int",
    "uintptr_t": "UInt",
    "ptrdiff_t": "Int",
    "ssize_t": "Int",
    "size_t": "Int",
    "double": "Double",
    "float": "Float",
    "UInt32": "UInt32",
    "OSStatus": "Int32",
    "AudioObjectID": "UInt32",
}


@dataclass
class CDecl:
    domain: str
    name: str
    ret: str
    params: list[tuple[str, str]]


def map_c_type(raw: str) -> str:
    cleaned = " ".join(raw.replace("_Nullable", "").replace("_Nonnull", "").split())
    if cleaned in C_TO_SWIFT_TYPE:
        return C_TO_SWIFT_TYPE[cleaned]
    if cleaned.endswith("*"):
        if "const char" in cleaned:
            return "UnsafePointer<CChar>?"
        return "OpaquePointer?"
    return "Any"


def parse_params(raw_params: str) -> list[tuple[str, str]]:
    text = " ".join(raw_params.split())
    if not text or text == "void":
        return []
    out: list[tuple[str, str]] = []
    for idx, part in enumerate(text.split(",")):
        part = part.strip()
        if not part:
            continue
        tokens = part.rsplit(" ", 1)
        if len(tokens) == 2 and re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", tokens[1]):
            c_type, pname = tokens[0], tokens[1]
        else:
            c_type, pname = part, f"arg{idx}"
        out.append((pname, map_c_type(c_type)))
    return out


_NATIVE_SEARCH_BASES: tuple[Path, ...] | None = None


def _native_search_bases() -> tuple[Path, ...]:
    global _NATIVE_SEARCH_BASES
    if _NATIVE_SEARCH_BASES is None:
        native_root = ROOT / "Quantap" / "Audio" / "Native"
        subdirs = sorted(
            p for p in native_root.iterdir() if p.is_dir() and p.name not in {"NativeTests", "ThirdParty"}
        )
        _NATIVE_SEARCH_BASES = (ROOT / "Quantap", native_root, *subdirs)
    return _NATIVE_SEARCH_BASES


def resolve_includes(header: Path, visited: set[Path] | None = None) -> list[Path]:
    if visited is None:
        visited = set()
    if header in visited or not header.is_file():
        return []
    visited.add(header)
    found: list[Path] = [header]
    text = header.read_text(encoding="utf-8", errors="ignore")
    for line in text.splitlines():
        m = IMPORT_RE.match(line)
        if not m:
            continue
        rel = m.group(1)
        for base in (header.parent, *_native_search_bases()):
            cand = (base / rel).resolve()
            if cand.is_file():
                found.extend(resolve_includes(cand, visited))
                break
    return found


NATIVE_ONLY_IF_RE = re.compile(
    r"^\s*#\s*(?:"
    r"ifdef\s+__cplusplus"
    r"|if\s+(?:"
    r"defined\s*\(\s*__cplusplus\s*\)(?:\s*\|\|\s*!\s*defined\s*\(\s*__OBJC__\s*\))?"
    r"|!\s*defined\s*\(\s*__OBJC__\s*\)\s*\|\|\s*defined\s*\(\s*__cplusplus\s*\)"
    r")"
    r")\s*(?://.*|/\*.*?\*/)?\s*$"
)
PP_IF_RE = re.compile(r"^\s*#\s*if(?:def|ndef)?\b")
PP_ELSE_RE = re.compile(r"^\s*#\s*else\b")
PP_ENDIF_RE = re.compile(r"^\s*#\s*endif\b")


def strip_native_only_blocks(text: str) -> str:
    """Drop C++-only / non-ObjC blocks that are not imported by Swift."""
    out: list[str] = []
    skip_depth = 0
    keep_else_depths: list[int] = []
    for line in text.splitlines(keepends=True):
        if skip_depth == 0:
            if NATIVE_ONLY_IF_RE.match(line):
                skip_depth = 1
                continue
            if keep_else_depths:
                if PP_IF_RE.match(line):
                    keep_else_depths[-1] += 1
                elif PP_ENDIF_RE.match(line):
                    keep_else_depths[-1] -= 1
                    if keep_else_depths[-1] == 0:
                        keep_else_depths.pop()
                        continue
            out.append(line)
        else:
            if PP_IF_RE.match(line):
                skip_depth += 1
            elif PP_ELSE_RE.match(line) and skip_depth == 1:
                skip_depth = 0
                keep_else_depths.append(1)
            elif PP_ENDIF_RE.match(line):
                skip_depth -= 1
    return "".join(out)


def extract_c_declarations(bridging_header: Path = BRIDGING_HEADER) -> dict[str, list[CDecl]]:
    by_domain: dict[str, list[CDecl]] = defaultdict(list)
    seen: set[str] = set()
    for hdr in resolve_includes(bridging_header):
        parts = hdr.parts
        domain = "Root"
        if "Native" in parts:
            idx = parts.index("Native")
            if idx + 1 < len(parts):
                domain = parts[idx + 1]
        text = strip_native_only_blocks(hdr.read_text(encoding="utf-8", errors="ignore"))
        for m in SIG_RE.finditer(text):
            ret_raw, sym, params_raw = m.group(1), m.group(2), m.group(3)
            if sym in seen:
                continue
            seen.add(sym)
            by_domain[domain].append(
                CDecl(
                    domain=domain,
                    name=sym,
                    ret=map_c_type(ret_raw),
                    params=parse_params(params_raw),
                )
            )
    return dict(by_domain)


def load_export_cap(path: Path = EXPORT_CAP_PATH) -> int | None:
    if not path.is_file():
        return None
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        try:
            return int(line)
        except ValueError as exc:
            raise ValueError(f"invalid integer in {path}: {raw!r}") from exc
    return None


def check_export_cap(count: int, path: Path = EXPORT_CAP_PATH) -> tuple[bool, int | None]:
    cap = load_export_cap(path)
    if cap is None:
        return True, None
    return count <= cap, cap


def load_forwarders(path: Path = FORWARDERS_PATH) -> dict[str, tuple[str, str]]:
    rows: dict[str, tuple[str, str]] = {}
    if not path.is_file():
        return rows
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        cols = line.split("\t")
        if len(cols) >= 3:
            rows[cols[0]] = (cols[1], cols[2])
    return rows


def emit_swift_wrappers(by_domain: dict[str, list[CDecl]], out_dir: Path) -> list[Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    for domain, decls in sorted(by_domain.items()):
        if not decls:
            continue
        lines = [
            "// Generated by scripts/gen-swift-c-bridge.py — do not edit manually.",
            "import Foundation",
            "",
            f"enum {domain}CBridge {{",
        ]
        for decl in sorted(decls, key=lambda d: d.name):
            if all(t != "Any" for _, t in decl.params) and decl.ret != "Any":
                sig = ", ".join(f"_ {p}: {t}" for p, t in decl.params)
                args = ", ".join(p for p, _ in decl.params)
                ret = "" if decl.ret == "Void" else f" -> {decl.ret}"
                lines.append(f"    static func {decl.name}({sig}){ret} {{")
                lines.append(f"        Quantap.{decl.name}({args})")
                lines.append("    }")
            else:
                lines.append(f"    static let {decl.name}Symbol = \"{decl.name}\"")
        lines.append("}")
        lines.append("")
        target = out_dir / f"{domain}CBridge.generated.swift"
        target.write_text("\n".join(lines), encoding="utf-8")
        written.append(target)
    return written


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        sub = tmp_path / "Audio" / "Native" / "Sample"
        sub.mkdir(parents=True)
        umbrella = sub / "SampleBridge.h"
        bridge = sub / "SampleFeatureBridge.h"
        bridge.write_text(
            "int quantap_sample_ping(int x);\n"
            "#if defined(__cplusplus) || !defined(__OBJC__)\n"
            "void quantap_sample_internal(void);\n"
            "#endif\n"
            "#if !defined(__OBJC__) || defined(__cplusplus) // reversed order\n"
            "void quantap_sample_internal_rev(void);\n"
            "#endif\n"
            "#ifdef __cplusplus\n"
            "void quantap_sample_cpp_ifdef(void);\n"
            "#endif\n"
            "#if defined(__cplusplus)\n"
            "void quantap_sample_cpp_defined(void);\n"
            "#endif\n"
            "bool quantap_sample_flag(intptr_t a, uint16_t b, long c);\n"
            "void quantap_sample_pong(void);\n",
            encoding="utf-8",
        )
        umbrella.write_text('#include "SampleFeatureBridge.h"\n', encoding="utf-8")
        root_hdr = tmp_path / "Quantap-Bridging-Header.h"
        root_hdr.write_text('#import "Audio/Native/Sample/SampleBridge.h"\n', encoding="utf-8")
        decls = extract_c_declarations(root_hdr)
        assert [d.name for d in decls["Sample"]] == [
            "quantap_sample_ping",
            "quantap_sample_flag",
            "quantap_sample_pong",
        ], decls
        out_dir = tmp_path / "generated"
        files = emit_swift_wrappers(decls, out_dir)
        assert len(files) == 1 and files[0].is_file()
        content = files[0].read_text(encoding="utf-8")
        assert "enum SampleCBridge" in content
        assert "static func quantap_sample_ping(_ x: Int32) -> Int32" in content
        assert "static func quantap_sample_flag(_ a: Int, _ b: UInt16, _ c: Int) -> Bool" in content
        assert "static func quantap_sample_pong()" in content
        cap_file = tmp_path / "cap.txt"
        cap_file.write_text("# comment\n2\n", encoding="utf-8")
        assert check_export_cap(2, cap_file) == (True, 2)
        assert check_export_cap(3, cap_file) == (False, 2)
        assert check_export_cap(1, cap_file) == (True, 2)
    print("gen-swift-c-bridge self-test: OK")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--audit", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--emit", type=Path, default=None)
    parser.add_argument("--emit-check", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    if args.check:
        rc = run_self_test()
        if rc != 0:
            return rc

    by_domain = extract_c_declarations()
    all_syms = {d.name for decls in by_domain.values() for d in decls}
    forwarders = load_forwarders()
    missing = sorted(s for s in forwarders if s not in all_syms)

    if args.audit or args.check or args.emit is None:
        covered = len(forwarders) - len(missing)
        print(
            f"bridge-audit: {len(all_syms)} C decls across {len(by_domain)} domain(s); "
            f"{len(forwarders)} locked forwarders ({covered} matched in header tree)"
        )
        if args.audit:
            for domain, decls in sorted(by_domain.items()):
                print(f"  {domain:16s} {len(decls):4d} decls")

    if args.check and missing:
        print(f"error: {len(missing)} locked forwarder(s) missing from bridging header tree:", missing[:10], file=sys.stderr)
        return 1

    if args.check:
        cap_ok, cap_val = check_export_cap(len(all_syms))
        if cap_val is not None:
            print(f"bridge-export-cap: {len(all_syms)} / {cap_val}")
        if not cap_ok:
            print(
                f"error: C bridge export count {len(all_syms)} exceeds cap {cap_val} "
                f"({EXPORT_CAP_PATH.relative_to(ROOT)})",
                file=sys.stderr,
            )
            return 1

    if args.emit is not None:
        written = emit_swift_wrappers(by_domain, args.emit)
        print(f"bridge-emit: wrote {len(written)} file(s) to {args.emit}")

    if args.emit_check or args.check:
        with tempfile.TemporaryDirectory() as tmp:
            written = emit_swift_wrappers(by_domain, Path(tmp))
            if len(written) != len([d for d, v in by_domain.items() if v]):
                print("error: bridge emit-check count mismatch", file=sys.stderr)
                return 1
            for path in written:
                if "enum " not in path.read_text(encoding="utf-8"):
                    print(f"error: malformed generated file {path}", file=sys.stderr)
                    return 1
        print(f"bridge-emit-check: OK ({len(by_domain)} domain files)")

    return 0


if __name__ == "__main__":
    sys.exit(main())
