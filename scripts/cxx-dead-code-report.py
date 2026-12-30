#!/usr/bin/env python3
"""C++ & C-bridge dead-code auditor.

Cross-checks every C declaration in the Quantap-Bridging-Header.h tree against
stripped (comment/string-free) Swift, production Native C/C++, and test sources
to find totally-unused exports and test-only exports. When built archives exist
under build/native-modules/, also runs a report-only `nm` unreferenced C++
symbol scan.

Usage:
  scripts/cxx-dead-code-report.py                         # self-test + fail on totally unused
  scripts/cxx-dead-code-report.py --self-test             # self-test only
  scripts/cxx-dead-code-report.py --report-only           # print & write report, always exit 0
  scripts/cxx-dead-code-report.py --report PATH           # write full report to PATH
  scripts/cxx-dead-code-report.py --fail-on-totally-unused
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from gate_lib import ROOT, load_bridge_module, strip_c_blank_literals

IDENT_RE = re.compile(r"\b(quantap_[a-z0-9_]+|quantap[A-Z][A-Za-z0-9]*|src_[a-z0-9_]+)\b")
STATIC_INLINE_RE = re.compile(
    r"\bstatic\s+inline\b[^;{()]*?\b(quantap_[a-z0-9_]+|quantap[A-Z][A-Za-z0-9]*|src_[a-z0-9_]+)\s*\("
)
SWIFT_EXTS = {".swift"}
HEADER_EXTS = {".h", ".hpp"}
IMPL_EXTS = {".c", ".cpp", ".cc", ".cxx", ".m", ".mm"}
DEMANGLED_NOISE_PREFIXES = (
    "std::__1::",
    "std::",
    "vtable for ",
    "typeinfo ",
    "construction vtable for ",
    "guard variable for ",
    "VTT for ",
    "non-virtual thunk ",
    "virtual thunk ",
    "covariant return thunk ",
)


def _load_bridge_extractor():
    return load_bridge_module().extract_c_declarations


def _iter_files(roots: list[Path], exts: set[str], exclude_parts: set[str] | None = None) -> list[Path]:
    out: list[Path] = []
    for root in roots:
        if not root.is_dir():
            continue
        for p in root.rglob("*"):
            if not p.is_file() or p.suffix not in exts:
                continue
            if exclude_parts and any(part in p.parts for part in exclude_parts):
                continue
            out.append(p)
    return sorted(out)


def _count_ident_hits(paths: list[Path], valid_syms: set[str]) -> dict[str, int]:
    counts: dict[str, int] = {}
    for p in paths:
        raw = p.read_text(encoding="utf-8", errors="ignore")
        stripped = strip_c_blank_literals(raw)
        for m in IDENT_RE.finditer(stripped):
            sym = m.group(1)
            if sym in valid_syms:
                counts[sym] = counts.get(sym, 0) + 1
    return counts


def _find_static_inline_syms(paths: list[Path], valid_syms: set[str]) -> set[str]:
    found: set[str] = set()
    for p in paths:
        raw = p.read_text(encoding="utf-8", errors="ignore")
        stripped = strip_c_blank_literals(raw)
        for m in STATIC_INLINE_RE.finditer(stripped):
            sym = m.group(1)
            if sym in valid_syms:
                found.add(sym)
    return found


def scan_c_exports(root: Path = ROOT) -> tuple[int, list[tuple[str, str]], list[tuple[str, str]], list[tuple[str, str]]]:
    extract_c_declarations = _load_bridge_extractor()
    bridging = root / "Quantap" / "Quantap-Bridging-Header.h"
    by_domain = extract_c_declarations(bridging)
    decls = {d.name: d.domain for ds in by_domain.values() for d in ds}
    sym_set = set(decls)

    prod_swift_roots = [
        p for p in (root / "Quantap").iterdir()
        if p.is_dir() and p.name != "Audio"
    ] if (root / "Quantap").is_dir() else []
    audio_dir = root / "Quantap" / "Audio"
    if audio_dir.is_dir():
        prod_swift_roots.extend(
            p for p in audio_dir.iterdir()
            if p.is_dir() and p.name != "Native"
        )

    swift_hits = _count_ident_hits(_iter_files(prod_swift_roots, SWIFT_EXTS), sym_set)

    native_dir = audio_dir / "Native"
    hdr_paths = _iter_files([native_dir], HEADER_EXTS, {"NativeTests"})
    hdr_hits = _count_ident_hits(hdr_paths, sym_set)
    static_inline_syms = _find_static_inline_syms(hdr_paths, sym_set)
    impl_hits = _count_ident_hits(_iter_files([native_dir], IMPL_EXTS, {"NativeTests"}), sym_set)

    test_roots = [root / "QuantapTests", native_dir / "NativeTests"]
    test_hits = _count_ident_hits(_iter_files(test_roots, SWIFT_EXTS | HEADER_EXTS | IMPL_EXTS), sym_set)

    totally_unused: list[tuple[str, str]] = []
    test_only: list[tuple[str, str]] = []
    native_only: list[tuple[str, str]] = []
    for sym in sorted(decls):
        if swift_hits.get(sym, 0) > 0:
            continue
        has_native_caller = (
            (hdr_hits.get(sym, 0) > 1 or impl_hits.get(sym, 0) > 0)
            if sym in static_inline_syms
            else (hdr_hits.get(sym, 0) > 1 or impl_hits.get(sym, 0) > 1)
        )
        if not has_native_caller:
            if test_hits.get(sym, 0) > 0:
                test_only.append((decls[sym], sym))
            else:
                totally_unused.append((decls[sym], sym))
        else:
            native_only.append((decls[sym], sym))

    return len(decls), totally_unused, test_only, native_only


def parse_nm_m_defined_cxx_symbols(nm_output: str) -> set[str]:
    defined: set[str] = set()
    for line in nm_output.splitlines():
        tokens = line.split()
        if len(tokens) < 3:
            continue
        sym = tokens[-1]
        if not sym.startswith("__Z"):
            continue
        attrs = tokens[:-1]
        if "(__TEXT,__text)" not in attrs or "external" not in attrs or "weak" in attrs:
            continue
        defined.add(sym)
    return defined


def parse_otool_rv_cxx_refs(otool_output: str) -> set[str]:
    refs: set[str] = set()
    for line in otool_output.splitlines():
        tokens = line.split()
        if len(tokens) >= 7 and tokens[-1].startswith("__Z"):
            refs.add(tokens[-1])
    return refs


def filter_demangled_cxx_noise(symbols: list[str]) -> list[str]:
    return [
        s for s in symbols
        if s.strip() and not s.lstrip().startswith(DEMANGLED_NOISE_PREFIXES)
    ]


def _extract_short_cxx_name(demangled: str) -> str | None:
    head = demangled.split("(", 1)[0].strip()
    if not head or "operator" in head:
        return None
    parts = [p.strip() for p in head.split("::") if p.strip()]
    if not parts:
        return None
    leaf = parts[-1]
    if not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", leaf):
        return None
    if len(parts) >= 2 and parts[-2] == leaf:
        return None
    return leaf


def _count_short_name_hits(roots: list[Path], names: set[str]) -> dict[str, int]:
    if not names:
        return {}
    pat = re.compile(r"\b(" + "|".join(re.escape(n) for n in sorted(names)) + r")\b")
    counts: dict[str, int] = {}
    for p in _iter_files(roots, HEADER_EXTS | IMPL_EXTS):
        stripped = strip_c_blank_literals(p.read_text(encoding="utf-8", errors="ignore"))
        for m in pat.finditer(stripped):
            name = m.group(1)
            counts[name] = counts.get(name, 0) + 1
    return counts


def scan_archive_cxx_symbols(root: Path = ROOT) -> tuple[list[str], list[str]]:
    nm = shutil.which("nm")
    otool = shutil.which("otool")
    archives_dir = root / "build" / "native-modules"
    if not nm or not archives_dir.is_dir():
        return [], []
    archives = sorted(archives_dir.glob("libquantap_*.a"))
    if not archives:
        return [], []

    defined: set[str] = set()
    undefined: set[str] = set()
    otool_refs: set[str] = set()
    for ar in archives:
        def_out = subprocess.run([nm, "-m", "-gU", "--defined-only", str(ar)], capture_output=True, text=True, check=False).stdout
        defined.update(parse_nm_m_defined_cxx_symbols(def_out))
        undef_out = subprocess.run([nm, "-u", str(ar)], capture_output=True, text=True, check=False).stdout
        for line in undef_out.splitlines():
            tok = line.strip().split()[-1] if line.strip() else ""
            if tok.startswith("__Z"):
                undefined.add(tok)
        if otool:
            rv_out = subprocess.run([otool, "-rv", str(ar)], capture_output=True, text=True, check=False).stdout
            otool_refs.update(parse_otool_rv_cxx_refs(rv_out))

    derived = Path(os.environ.get("DERIVED_DATA", str(root / "build" / "DerivedData-ci")))
    if derived.is_dir():
        obj_files = list(derived.glob("Build/Intermediates.noindex/Quantap.build/Debug/Quantap.build/Objects-normal/arm64/*.o"))
        for i in range(0, len(obj_files), 64):
            batch = [str(p) for p in obj_files[i : i + 64]]
            out = subprocess.run([nm, "-u", *batch], capture_output=True, text=True, check=False).stdout
            for line in out.splitlines():
                tok = line.strip().split()[-1] if line.strip() else ""
                if tok.startswith("__Z"):
                    undefined.add(tok)

    unreferenced = sorted(defined - undefined)
    if not unreferenced:
        return [], []

    demangled_pairs: list[tuple[str, str]]
    cppfilt = shutil.which("c++filt")
    if cppfilt:
        dem = subprocess.run([cppfilt, "-_"], input="\n".join(unreferenced), capture_output=True, text=True, check=False)
        dem_lines = dem.stdout.splitlines() if dem.returncode == 0 else unreferenced
        if len(dem_lines) == len(unreferenced):
            demangled_pairs = list(zip(unreferenced, dem_lines))
        else:
            demangled_pairs = [(s, s) for s in unreferenced]
    else:
        demangled_pairs = [(s, s) for s in unreferenced]

    kept_pairs = [
        (m, d) for m, d in demangled_pairs
        if d.strip() and not d.lstrip().startswith(DEMANGLED_NOISE_PREFIXES)
    ]
    short_names = {n for _, d in kept_pairs if (n := _extract_short_cxx_name(d)) is not None}
    src_roots = [root / "Quantap" / "Audio" / "Native", root / "QuantapTests"]
    src_hits = _count_short_name_hits(src_roots, short_names)

    zero_caller: list[str] = []
    intra_tu_or_ext: list[str] = []
    for mangled, demangled in kept_pairs:
        if mangled in otool_refs:
            intra_tu_or_ext.append(demangled)
            continue
        short = _extract_short_cxx_name(demangled)
        if short is not None and src_hits.get(short, 0) > 2:
            intra_tu_or_ext.append(demangled)
        else:
            zero_caller.append(demangled)
    return zero_caller, intra_tu_or_ext


def self_test() -> int:
    nm_sample = (
        "0000000000000010 (__TEXT,__text) external __ZN7quantap3fooEv\n"
        "0000000000000020 (__TEXT,__text) external __ZN7quantap9weak_nameEv\n"
        "0000000000000030 (__TEXT,__text) weak external automatically hidden __ZN7quantap3barEv\n"
        "0000000000000040 (__TEXT,__text) weak private external __ZNSt3__13bazEv\n"
        "0000000000000050 (__DATA,__const) external __ZTVN7quantap3FooE\n"
        "0000000000000060 (__TEXT,__text) non-external __ZN7quantap6helperEv\n"
        "0000000000000070 (__TEXT,__text) external _quantap_c_func"
    )
    parsed_nm = parse_nm_m_defined_cxx_symbols(nm_sample)
    assert parsed_nm == {"__ZN7quantap3fooEv", "__ZN7quantap9weak_nameEv"}, parsed_nm

    otool_sample = (
        "Archive : libquantap_Sample.a\n"
        "00000010 True  long   True   BR26    False     __ZN7quantap3fooEv\n"
        "00000014 True  long   True   BR26    False     _quantap_c_func"
    )
    assert parse_otool_rv_cxx_refs(otool_sample) == {"__ZN7quantap3fooEv"}

    raw_demangled = [
        "std::__1::basic_string<char>::~basic_string()",
        "std::terminate()",
        "vtable for quantap::Foo",
        "typeinfo for quantap::Foo",
        "construction vtable for quantap::Base-in-quantap::Sub",
        "guard variable for quantap::inst()",
        "VTT for quantap::Sub",
        "non-virtual thunk to quantap::Sub::f()",
        "virtual thunk to quantap::Sub::g()",
        "covariant return thunk to quantap::Sub::clone()",
        "quantap::realDead(std::__1::basic_string<char> const&)",
    ]
    assert filter_demangled_cxx_noise(raw_demangled) == [
        "quantap::realDead(std::__1::basic_string<char> const&)"
    ]

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        native = root / "Quantap" / "Audio" / "Native" / "Sample"
        native.mkdir(parents=True)
        (root / "Quantap" / "App").mkdir(parents=True)
        (root / "QuantapTests").mkdir(parents=True)

        (root / "Quantap" / "Quantap-Bridging-Header.h").write_text(
            '#import "Audio/Native/Sample/SampleBridge.h"\n', encoding="utf-8"
        )
        (native / "SampleBridge.h").write_text('#include "SampleFeatureBridge.h"\n', encoding="utf-8")
        (native / "SampleFeatureBridge.h").write_text(
            "int quantap_live(int x);\n"
            "int quantap_native_only(int x);\n"
            "int quantap_test_only(int x);\n"
            "int quantap_dead(int x);\n"
            "static inline int quantap_inline_single_call(int x) { return x; }\n"
            "static inline int quantap_inline_test_only(int x) { return x; }\n",
            encoding="utf-8",
        )
        (native / "SampleFeatureBridge.cpp").write_text(
            '#include "SampleFeatureBridge.h"\n'
            "// quantap_dead mentioned in comment must not count as a call\n"
            "int quantap_live(int x) { return x; }\n"
            "int quantap_native_only(int x) { return quantap_inline_single_call(x); }\n"
            "int quantap_test_only(int x) { return quantap_native_only(x); }\n"
            "int quantap_dead(int x) { return x; }\n",
            encoding="utf-8",
        )
        (root / "Quantap" / "App" / "Use.swift").write_text(
            "let _ = quantap_live(1)\n", encoding="utf-8"
        )
        (root / "QuantapTests" / "UseTests.swift").write_text(
            "let _ = quantap_test_only(1)\n"
            "let _ = quantap_inline_single_call(1)\n"
            "let _ = quantap_inline_test_only(1)\n",
            encoding="utf-8",
        )

        total, totally_unused, test_only, native_only = scan_c_exports(root)
        assert total == 6, total
        assert totally_unused == [("Sample", "quantap_dead")], totally_unused
        assert test_only == [
            ("Sample", "quantap_inline_test_only"),
            ("Sample", "quantap_test_only"),
        ], test_only
        assert native_only == [
            ("Sample", "quantap_inline_single_call"),
            ("Sample", "quantap_native_only"),
        ], native_only
    print("cxx-dead-code-report self-test: OK")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--report-only", action="store_true")
    parser.add_argument("--fail-on-totally-unused", action="store_true")
    parser.add_argument("--report", type=Path, default=None)
    args = parser.parse_args()

    rc = self_test()
    if rc != 0 or args.self_test:
        return rc

    report_path = args.report or (
        Path(os.environ["CXX_DEAD_CODE_REPORT"]) if os.environ.get("CXX_DEAD_CODE_REPORT") else None
    )
    total, totally_unused, test_only, native_only = scan_c_exports(ROOT)
    if args.fail_on_totally_unused and report_path is None:
        zero_caller_cxx, intra_tu_cxx = [], []
        archive_summary = "archive C++ scan skipped"
    else:
        zero_caller_cxx, intra_tu_cxx = scan_archive_cxx_symbols(ROOT)
        archive_summary = (
            f"{len(zero_caller_cxx)} zero-caller C++ candidate(s), "
            f"{len(intra_tu_cxx)} intra-tu / external-linkage"
        )
    swift_unused_count = len(test_only) + len(native_only)

    lines = [
        (
            f"cxx-dead-code: {total} C decls; {len(totally_unused)} totally unused; "
            f"{swift_unused_count} Swift-unused ({len(test_only)} test-only, {len(native_only)} native-only); "
            f"{archive_summary}"
        ),
    ]
    if totally_unused:
        lines.append("")
        lines.append(f"Totally unused C exports ({len(totally_unused)}):")
        lines.extend(f"  [{dom}] {sym}" for dom, sym in totally_unused)
    if test_only:
        lines.append("")
        lines.append(f"Test-only C exports ({len(test_only)}):")
        lines.extend(f"  [{dom}] {sym}" for dom, sym in test_only)
    if native_only:
        lines.append("")
        lines.append(f"Native-only (Swift-unused) C exports ({len(native_only)}):")
        lines.extend(f"  [{dom}] {sym}" for dom, sym in native_only)
    if zero_caller_cxx:
        lines.append("")
        lines.append(f"Zero-caller C++ candidates in libquantap_*.a ({len(zero_caller_cxx)}):")
        lines.extend(f"  {sym}" for sym in zero_caller_cxx[:120])
        if len(zero_caller_cxx) > 120:
            lines.append(f"  ... ({len(zero_caller_cxx) - 120} more)")
    if intra_tu_cxx:
        lines.append("")
        lines.append(f"Intra-TU / external-linkage C++ symbols ({len(intra_tu_cxx)}):")
        lines.extend(f"  {sym}" for sym in intra_tu_cxx[:120])
        if len(intra_tu_cxx) > 120:
            lines.append(f"  ... ({len(intra_tu_cxx) - 120} more)")

    report_text = "\n".join(lines) + "\n"
    if report_path is not None:
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(report_text, encoding="utf-8")

    print(lines[0])
    if totally_unused:
        for dom, sym in totally_unused:
            print(f"  totally-unused: [{dom}] {sym}", file=sys.stderr)

    if args.report_only:
        return 0
    if totally_unused:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
