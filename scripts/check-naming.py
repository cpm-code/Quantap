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
from pathlib import Path

from gate_lib import (
    SKIP_REPO_DIR_NAMES,
    iter_tree_files,
    line_of,
    rel_posix,
    strip_c,
    strip_swift,
)
from lib.naming_c_checks import (
    BRIDGING_HEADER,
    C_ABI_CALLBACK,
    C_ABI_ENUM,
    C_ABI_FUNC,
    C_ABI_TYPE,
    C_EXTS,
    C_MACRO,
    CPP_CONST,
    CPP_MEMBER,
    IDENT,
    LOWER_CAMEL,
    NATIVE,
    PASCAL,
    Violation,
    _class_bodies,
    _class_field_name,
    bridged_headers,
    check_c_abi,
    check_cpp,
    check_cpp_members,
    check_headers,
    check_macros,
    header_protection_problem,
    is_bridging_header,
)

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

KEBAB = re.compile(r"^[a-z0-9]+(?:-[a-z0-9]+)*$")
SWIFT_DECL_MODIFIERS = {
    "func", "var", "let", "override", "final", "private", "fileprivate",
    "internal", "public", "open", "static", "mutating", "nonisolated",
    "required", "convenience", "subscript", "init",
}

def tracked_files() -> list[Path]:
    return sorted(
        p
        for p in iter_tree_files(
            ("Quantap", "QuantapCore", "QuantapTests", "QuantapCoreTests", "scripts", "docs"),
            suffixes=None,
            skip_dir_names=SKIP_REPO_DIR_NAMES,
        )
        if not rel_posix(p).startswith("Quantap/Audio/Native/ThirdParty/")
    )

SOURCE_ROOTS = ("Quantap/", "QuantapCore/", "QuantapTests/", "QuantapCoreTests/")


def check_file_names(files: list[Path]) -> list[Violation]:
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        stem, ext = p.stem, p.suffix
        if ext == ".swift" and r.startswith(SOURCE_ROOTS) and not PASCAL.match(stem):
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
        if r.startswith(SOURCE_ROOTS) and p.suffix in C_EXTS | {".swift"}:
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

SWIFT_TYPE_DECL = re.compile(r"\b(class|struct|enum|actor|protocol|typealias|associatedtype)\s+([A-Za-z_`][\w`]*)")
SWIFT_FUNC_DECL = re.compile(r"\bfunc\s+([A-Za-z_`][\w`]*)")
SWIFT_BINDING = re.compile(r"\b(?:let|var)\s+([A-Za-z_][\w]*)\s*[:=]")
def check_swift(files: list[Path]) -> list[Violation]:
    out: list[Violation] = []
    for p in files:
        r = rel_posix(p)
        if p.suffix != ".swift" or not r.startswith(SOURCE_ROOTS):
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
        if not r.startswith(SOURCE_ROOTS):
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
