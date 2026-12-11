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
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from gate_lib import ROOT, strip_c_blank_literals

IDENT_RE = re.compile(r"\b(quantap_[a-z0-9_]+|quantap[A-Z][A-Za-z0-9]*|src_[a-z0-9_]+)\b")
SWIFT_EXTS = {".swift"}
HEADER_EXTS = {".h", ".hpp"}
IMPL_EXTS = {".c", ".cpp", ".cc", ".cxx", ".m", ".mm"}


def _load_bridge_extractor():
    bridge_script = Path(__file__).resolve().parent / "gen-swift-c-bridge.py"
    spec = importlib.util.spec_from_file_location("gen_swift_c_bridge", bridge_script)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    sys.modules["gen_swift_c_bridge"] = mod
    spec.loader.exec_module(mod)
    return mod.extract_c_declarations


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


def scan_c_exports(root: Path = ROOT) -> tuple[int, list[tuple[str, str]], list[tuple[str, str]]]:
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
    hdr_hits = _count_ident_hits(_iter_files([native_dir], HEADER_EXTS, {"NativeTests"}), sym_set)
    impl_hits = _count_ident_hits(_iter_files([native_dir], IMPL_EXTS, {"NativeTests"}), sym_set)

    test_roots = [root / "QuantapTests", native_dir / "NativeTests"]
    test_hits = _count_ident_hits(_iter_files(test_roots, SWIFT_EXTS | HEADER_EXTS | IMPL_EXTS), sym_set)

    totally_unused: list[tuple[str, str]] = []
    test_only: list[tuple[str, str]] = []
    for sym in sorted(decls):
        if swift_hits.get(sym, 0) > 0:
            continue
        if hdr_hits.get(sym, 0) <= 1 and impl_hits.get(sym, 0) <= 1:
            if test_hits.get(sym, 0) > 0:
                test_only.append((decls[sym], sym))
            else:
                totally_unused.append((decls[sym], sym))

    return len(decls), totally_unused, test_only


def scan_archive_cxx_symbols(root: Path = ROOT) -> list[str]:
    nm = shutil.which("nm")
    archives_dir = root / "build" / "native-modules"
    if not nm or not archives_dir.is_dir():
        return []
    archives = sorted(archives_dir.glob("libquantap_*.a"))
    if not archives:
        return []

    defined: set[str] = set()
    undefined: set[str] = set()
    for ar in archives:
        def_out = subprocess.run([nm, "-gU", "--defined-only", str(ar)], capture_output=True, text=True, check=False).stdout
        for line in def_out.splitlines():
            parts = line.split()
            if len(parts) >= 3 and parts[-2] in {"T", "S"}:
                sym = parts[-1]
                if sym.startswith("__Z"):
                    defined.add(sym)
        undef_out = subprocess.run([nm, "-u", str(ar)], capture_output=True, text=True, check=False).stdout
        for line in undef_out.splitlines():
            tok = line.strip().split()[-1] if line.strip() else ""
            if tok.startswith("__Z"):
                undefined.add(tok)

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
    cppfilt = shutil.which("c++filt")
    if cppfilt and unreferenced:
        dem = subprocess.run([cppfilt, "-_"], input="\n".join(unreferenced), capture_output=True, text=True, check=False)
        if dem.returncode == 0:
            return [line for line in dem.stdout.splitlines() if line.strip()]
    return unreferenced


def self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        native = root / "Quantap" / "Audio" / "Native" / "Sample"
        native.mkdir(parents=True)
        (root / "Quantap" / "App").mkdir(parents=True)
        (root / "QuantapTests").mkdir(parents=True)

        (root / "Quantap" / "Quantap-Bridging-Header.h").write_text(
            '#import "Audio/Native/Sample/SampleBridge.h"\n', encoding="utf-8"
        )
        (native / "SampleBridge.h").write_text('#include "SampleDoor.h"\n', encoding="utf-8")
        (native / "SampleDoor.h").write_text(
            "int quantap_live(int x);\n"
            "int quantap_test_only(int x);\n"
            "int quantap_dead(int x);\n",
            encoding="utf-8",
        )
        (native / "SampleDoor.cpp").write_text(
            '#include "SampleDoor.h"\n'
            "// quantap_dead mentioned in comment must not count as a call\n"
            "int quantap_live(int x) { return x; }\n"
            "int quantap_test_only(int x) { return x; }\n"
            "int quantap_dead(int x) { return x; }\n",
            encoding="utf-8",
        )
        (root / "Quantap" / "App" / "Use.swift").write_text(
            "let _ = quantap_live(1)\n", encoding="utf-8"
        )
        (root / "QuantapTests" / "UseTests.swift").write_text(
            "let _ = quantap_test_only(1)\n", encoding="utf-8"
        )

        total, totally_unused, test_only = scan_c_exports(root)
        assert total == 3, total
        assert totally_unused == [("Sample", "quantap_dead")], totally_unused
        assert test_only == [("Sample", "quantap_test_only")], test_only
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

    total, totally_unused, test_only = scan_c_exports(ROOT)
    unreferenced_cxx = scan_archive_cxx_symbols(ROOT)

    lines = [
        (
            f"cxx-dead-code: {total} C decls; {len(totally_unused)} totally unused; "
            f"{len(test_only)} test-only; {len(unreferenced_cxx)} unreferenced archive C++ symbol(s)"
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
    if unreferenced_cxx:
        lines.append("")
        lines.append(f"Unreferenced C++ symbols in libquantap_*.a ({len(unreferenced_cxx)}):")
        lines.extend(f"  {sym}" for sym in unreferenced_cxx[:120])
        if len(unreferenced_cxx) > 120:
            lines.append(f"  ... ({len(unreferenced_cxx) - 120} more)")

    report_text = "\n".join(lines) + "\n"
    report_path = args.report or (Path(os.environ["CXX_DEAD_CODE_REPORT"]) if os.environ.get("CXX_DEAD_CODE_REPORT") else None)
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
