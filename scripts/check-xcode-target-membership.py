#!/usr/bin/env python3
"""Xcode target Sources membership belt.

Fails when:
  * QuantapTests/**/*.swift on disk is absent from QuantapTests target Sources
  * Quantap app target Sources compiles a basename that lives under QuantapTests/
  * Quantap app target Sources lists a PBX path that does not exist on disk
  * The same PBXBuildFile id appears more than once in a target Sources phase
  * The same fileRef is compiled more than once in a target Sources phase

Uses line-anchored PBX object ids — never substring id scans inside a longer token.

Usage:
  scripts/check-xcode-target-membership.py
  scripts/check-xcode-target-membership.py --self-test

Wired from scripts/test.sh and scripts/local-ci.sh.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PBX = ROOT / "Quantap.xcodeproj" / "project.pbxproj"
# Xcode ids in this project are usually 24 chars; a few legacy rows are 23/25.
PBX_ID = r"[0-9A-Z]{22,26}"
PHASE_ENTRY_RE = re.compile(
    rf"^\t+\t({PBX_ID}) /\* (.+?) in Sources \*/",
)
BUILD_FILE_RE = re.compile(
    rf"^\t\t({PBX_ID}) /\* .+ in Sources \*/ = "
    rf"{{isa = PBXBuildFile; fileRef = ({PBX_ID})",
)
FILE_REF_RE = re.compile(
    rf"^\t\t({PBX_ID}) /\* .+ \*/ = "
    rf"{{isa = PBXFileReference;.*path = ([^;]+);",
)
OBJECT_HEAD_RE = re.compile(rf"^\t\t({PBX_ID}) /\* (.+?) \*/ = \{{")
APP_SOURCES_PHASE = "AA0000010000000000000202"
TEST_SOURCES_PHASE = "AA0000010000000000000204"


def resolve_target_sources_phase(text: str, target_name: str, fallback: str) -> str:
    lines = text.splitlines()
    in_target = False
    phases: list[str] = []
    in_phases = False
    for line in lines:
        s = line.strip()
        if f"/* {target_name} */ = {{" in line and "PBXNativeTarget" not in line:
            in_target = True
            phases = []
            in_phases = False
            continue
        if in_target:
            if s == "isa = PBXNativeTarget;":
                continue
            if s == "buildPhases = (":
                in_phases = True
                continue
            if in_phases:
                if s == ");":
                    in_phases = False
                    continue
                if "/* Sources */" in line:
                    phases.append(s.split()[0])
            if s == f"name = {target_name};" and phases:
                return phases[0]
            if s == "};":
                in_target = False
    return fallback

def parse_pbx(text: str) -> tuple[dict[str, str], dict[str, str]]:
    build_to_ref: dict[str, str] = {}
    file_refs: dict[str, str] = {}
    for line in text.splitlines():
        bm = BUILD_FILE_RE.match(line)
        if bm:
            build_to_ref[bm.group(1)] = bm.group(2)
            continue
        fm = FILE_REF_RE.match(line)
        if fm:
            file_refs[fm.group(1)] = fm.group(2).strip('"')
    return build_to_ref, file_refs


def parse_groups_and_parents(text: str) -> tuple[dict[str, str | None], dict[str, list[str]]]:
    """group_id -> path segment (None = no path key); child_id -> parent group_id."""
    group_paths: dict[str, str | None] = {}
    group_children: dict[str, list[str]] = {}
    child_parent: dict[str, str] = {}
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        head = OBJECT_HEAD_RE.match(lines[i])
        if not head or i + 1 >= len(lines) or lines[i + 1].strip() != "isa = PBXGroup;":
            i += 1
            continue
        gid = head.group(1)
        path_seg: str | None = None
        children: list[str] = []
        i += 2
        while i < len(lines) and lines[i].strip() != "};":
            line = lines[i]
            if line.strip().startswith("path = "):
                path_seg = line.split("=", 1)[1].strip().strip('";')
            elif " /* " in line and line.strip().endswith(","):
                cid = line.strip().split()[0]
                children.append(cid)
            i += 1
        group_paths[gid] = path_seg
        group_children[gid] = children
        for cid in children:
            child_parent[cid] = gid
        i += 1
    return group_paths, child_parent
def resolve_pbx_path(
    ref_id: str,
    file_refs: dict[str, str],
    group_paths: dict[str, str | None],
    child_parent: dict[str, str],
) -> str | None:
    if ref_id not in file_refs:
        return None
    parts: list[str] = [file_refs[ref_id]]
    gid = child_parent.get(ref_id)
    while gid:
        seg = group_paths.get(gid)
        if seg:
            parts.append(seg)
        gid = child_parent.get(gid)
    parts.reverse()
    return "/".join(parts)
def check_app_source_paths_on_disk(
    text: str,
    build_to_ref: dict[str, str],
    file_refs: dict[str, str],
    app_entries: list[tuple[str, str]],
) -> list[str]:
    group_paths, child_parent = parse_groups_and_parents(text)
    errors: list[str] = []
    for bid, _ in app_entries:
        ref = build_to_ref.get(bid)
        if not ref:
            continue
        rel = resolve_pbx_path(ref, file_refs, group_paths, child_parent)
        if not rel:
            continue
        disk = ROOT / rel
        if not disk.is_file():
            errors.append(
                f"Quantap Sources PBX path missing on disk: {rel} (fileRef {ref})"
            )
    return errors
def phase_build_files(text: str, phase_id: str) -> list[tuple[str, str]]:
    lines = text.splitlines()
    out: list[tuple[str, str]] = []
    in_phase = False
    marker = f"{phase_id} /* Sources */ = {{"
    for line in lines:
        if marker in line:
            in_phase = True
            continue
        if in_phase:
            if line.strip().startswith("runOnlyForDeploymentPostprocessing"):
                break
            m = PHASE_ENTRY_RE.match(line)
            if m:
                out.append((m.group(1), m.group(2)))
    return out
def test_swift_basenames_on_disk() -> dict[str, Path]:
    base = ROOT / "QuantapTests"
    mapping: dict[str, Path] = {}
    for path in base.rglob("*.swift"):
        if any(part.startswith(".") for part in path.relative_to(ROOT).parts):
            continue
        key = path.name
        if key in mapping and mapping[key] != path:
            raise RuntimeError(
                f"duplicate QuantapTests basename on disk: {key}\n"
                f"  {mapping[key].relative_to(ROOT)}\n"
                f"  {path.relative_to(ROOT)}"
            )
        mapping[key] = path
    return mapping
def prod_quantap_swift_basenames_on_disk() -> dict[str, Path]:
    base = ROOT / "Quantap"
    mapping: dict[str, Path] = {}
    for path in base.rglob("*.swift"):
        if any(part.startswith(".") for part in path.relative_to(ROOT).parts):
            continue
        key = path.name
        if key in mapping and mapping[key] != path:
            raise RuntimeError(
                f"duplicate Quantap basename on disk: {key}\n"
                f"  {mapping[key].relative_to(ROOT)}\n"
                f"  {path.relative_to(ROOT)}"
            )
        mapping[key] = path
    return mapping
def check_project_yml_o3_parity(pbx_text: str) -> list[str]:
    yml_path = ROOT / "project.yml"
    if not yml_path.is_file():
        return []
    yml_text = yml_path.read_text(encoding="utf-8")
    o3_yml = re.findall(r'path:\s+(Quantap/[^\s]+)\n\s+compilerFlags:\s+"-O3"', yml_text)
    errors: list[str] = []
    missing = sorted(p for p in o3_yml if not (ROOT / p).exists())
    if missing:
        errors.append(
            "project.yml -O3 paths missing on disk:\n"
            + "\n".join(f"  {m}" for m in missing)
        )
    o3_pbx = set(
        re.findall(r'/\*\s+([^/*\s]+)\s+in Sources\s+\*/.*?COMPILER_FLAGS\s*=\s*"-O3"', pbx_text)
    )
    o3_yml_names = {Path(p).name for p in o3_yml}
    if o3_pbx != o3_yml_names:
        only_pbx = sorted(o3_pbx - o3_yml_names)
        only_yml = sorted(o3_yml_names - o3_pbx)
        lines = ["project.yml <-> project.pbxproj -O3 file list mismatch:"]
        if only_pbx:
            lines.append("  only in project.pbxproj: " + ", ".join(only_pbx))
        if only_yml:
            lines.append("  only in project.yml: " + ", ".join(only_yml))
        errors.append("\n".join(lines))
    return errors


def check_membership(text: str) -> list[str]:
    errors: list[str] = []
    build_to_ref, file_refs = parse_pbx(text)
    app_phase = resolve_target_sources_phase(text, "Quantap", APP_SOURCES_PHASE)
    test_phase = resolve_target_sources_phase(text, "QuantapTests", TEST_SOURCES_PHASE)
    app_entries = phase_build_files(text, app_phase)
    test_entries = phase_build_files(text, test_phase)
    disk_tests = test_swift_basenames_on_disk()
    test_basenames = {name for _, name in test_entries}
    missing = sorted(
        path.relative_to(ROOT).as_posix()
        for path in disk_tests.values()
        if path.name not in test_basenames
    )
    if missing:
        errors.append(
            "QuantapTests Swift on disk missing from QuantapTests target Sources:\n"
            + "\n".join(f"  {m}" for m in missing)
        )
    for label, entries in (("Quantap", app_entries), ("QuantapTests", test_entries)):
        build_ids = [bid for bid, _ in entries]
        if any(c > 1 for c in Counter(build_ids).values()):
            errors.append(f"{label} target: duplicate PBXBuildFile id in Sources phase")
        refs = [build_to_ref[bid] for bid in build_ids if bid in build_to_ref]
        if len(refs) != len(build_ids):
            errors.append(
                f"{label} target: Sources phase lists build files missing from PBXBuildFile section"
            )
        for ref, count in Counter(refs).items():
            if count > 1:
                path = file_refs.get(ref, ref)
                errors.append(
                    f"{label} target: {path} compiled {count}× in Sources (duplicate fileRef)"
                )
    seen: set[str] = set()
    for bid, bname in app_entries:
        ref = build_to_ref.get(bid)
        if not ref:
            continue
        bn = file_refs.get(ref, bname)
        if bn not in disk_tests:
            continue
        rel = disk_tests[bn].relative_to(ROOT).as_posix()
        if rel in seen:
            continue
        seen.add(rel)
        errors.append(
            "Quantap app target must not compile QuantapTests sources: " + rel
        )
    group_paths, child_parent = parse_groups_and_parents(text)
    compiled_prod_rels: set[str] = set()
    for bid, _ in app_entries:
        ref = build_to_ref.get(bid)
        if not ref:
            continue
        rel = resolve_pbx_path(ref, file_refs, group_paths, child_parent)
        if rel:
            posix = rel if rel.startswith("Quantap/") else f"Quantap/{rel}"
            compiled_prod_rels.add(posix)
    disk_prod_paths = sorted(
        path.relative_to(ROOT).as_posix()
        for path in (ROOT / "Quantap").rglob("*.swift")
        if not any(part.startswith(".") for part in path.relative_to(ROOT).parts)
    )
    missing_prod = sorted(p for p in disk_prod_paths if p not in compiled_prod_rels)
    if missing_prod:
        errors.append(
            "Quantap Swift on disk missing from app target Sources:\n"
            + "\n".join(f"  {m}" for m in missing_prod)
        )
    manifest = json.loads(
        subprocess.check_output(
            [sys.executable, str(ROOT / "scripts" / "native-build-manifest.py")],
            text=True,
        )
    )
    native_root = ROOT / manifest["native_root"]
    disk_native_paths = sorted(
        path.relative_to(ROOT).as_posix()
        for sub in manifest["subdirs"]
        for ext in ("*.c", "*.cpp")
        for path in (native_root / sub).glob(ext)
    )
    missing_native = sorted(p for p in disk_native_paths if p not in compiled_prod_rels)
    if missing_native:
        errors.append(
            "Quantap Native C/C++ on disk missing from app target Sources:\n"
            + "\n".join(f"  {m}" for m in missing_native)
        )
    app_build_ids = {bid for bid, _ in app_entries}
    disk_prod = prod_quantap_swift_basenames_on_disk()
    orphan_builds: list[str] = []
    for bid, ref in build_to_ref.items():
        if bid in app_build_ids:
            continue
        path = file_refs.get(ref)
        if not path or not path.endswith(".swift"):
            continue
        if path not in disk_prod:
            continue
        rel = disk_prod[path].relative_to(ROOT).as_posix()
        orphan_builds.append(f"  {rel} (PBXBuildFile {bid} not in Quantap Sources)")
    if orphan_builds:
        errors.append(
            "Quantap Swift on disk has PBXBuildFile but is missing from app Sources:\n"
            + "\n".join(sorted(orphan_builds))
        )
    errors.extend(
        check_app_source_paths_on_disk(text, build_to_ref, file_refs, app_entries)
    )
    errors.extend(check_project_yml_o3_parity(text))
    return errors
def self_test() -> None:
    group_sample = (
        "\t\tAA0000010000000000000G01 /* Audio */ = {\n"
        "\t\t\tisa = PBXGroup;\n"
        "\t\t\tchildren = (\n"
        "\t\t\t\tAA0000010000000000000G02 /* Spectrum */,\n"
        "\t\t\t);\n"
        "\t\t\tpath = Audio;\n"
        "\t\t\tsourceTree = \"<group>\";\n"
        "\t\t};\n"
        "\t\tAA0000010000000000000G02 /* Spectrum */ = {\n"
        "\t\t\tisa = PBXGroup;\n"
        "\t\t\tchildren = (\n"
        "\t\t\t\tAA0000010000000000000R01 /* Foo.swift */,\n"
        "\t\t\t);\n"
        "\t\t\tpath = Spectrum;\n"
        "\t\t\tsourceTree = \"<group>\";\n"
        "\t\t};\n"
    )
    gp, cp = parse_groups_and_parents(group_sample)
    assert (
        resolve_pbx_path(
            "AA0000010000000000000R01",
            {"AA0000010000000000000R01": "Foo.swift"},
            gp,
            cp,
        )
        == "Audio/Spectrum/Foo.swift"
    )
    # Regression: id AA…077 must not match as a substring of AA…07741.
    sample = (
        "/* Begin PBXSourcesBuildPhase section */\n"
        "\t\tAA0000010000000000000202 /* Sources */ = {\n"
        "\t\t\tisa = PBXSourcesBuildPhase;\n"
        "\t\t\tfiles = (\n"
        "\t\t\t\tAA0000010000000000000077 /* PackedPipeTests.swift in Sources */,\n"
        "\t\t\t\tAA0000010000000000000741 /* SpectrumFFTMeter.cpp in Sources */,\n"
        "\t\t\t);\n"
        "\t\t\trunOnlyForDeploymentPostprocessing = 0;\n"
        "\t\t};\n"
    )
    entries = phase_build_files(sample, APP_SOURCES_PHASE)
    assert [n for _, n in entries] == [
        "PackedPipeTests.swift",
        "SpectrumFFTMeter.cpp",
    ]
def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        print("check-xcode-target-membership: self-test OK")
        return 0
    if not PBX.is_file():
        print(f"missing {PBX.relative_to(ROOT)}", file=sys.stderr)
        return 2
    text = PBX.read_text(encoding="utf-8")
    errors = check_membership(text)
    if errors:
        print("check-xcode-target-membership FAILED:", file=sys.stderr)
        for block in errors:
            print(block, file=sys.stderr)
            print(file=sys.stderr)
        return 1
    print(
        "check-xcode-target-membership OK "
        "(QuantapTests Swift on disk in test target; Quantap app Swift on disk in app Sources; "
        "no QuantapTests paths in app Sources)"
    )
    return 0
if __name__ == "__main__":
    sys.exit(main())
