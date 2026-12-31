#!/usr/bin/env python3
"""File-length ratchet (DEFAULT_CAP / PRIMARY_DECL). Rules: scripts/filesplit-caps.txt.

Usage: scripts/check-filesplit-caps.py [--base REF] [--self-test]
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys

from gate_lib import ROOT, source_rel_line_counts

CAPS_PATH = ROOT / "scripts" / "filesplit-caps.txt"
DEFAULT_RE = re.compile(r"^#\s*DEFAULT_CAP\s+(\d+)\s*$")
PRIMARY_CAP_RE = re.compile(r"^#\s*PRIMARY_DECL_CAP\s+(\d+)\s*$")
PRIMARY_DECL_RE = re.compile(r"^#\s*PRIMARY_DECL\s+(\S+)\s*$")
TEST_CAP_RE = re.compile(r"^#\s*TEST_CAP\s+(\d+)\s*$")


def is_test_path(path: str) -> bool:
    return path.startswith(("QuantapTests/", "QuantapCoreTests/", "Quantap/Audio/Native/NativeTests/"))


def parse_caps(
    text: str, *, require_default: bool
) -> tuple[int | None, dict[str, int], int | None, set[str], int | None]:
    """Return (DEFAULT_CAP, path→cap, PRIMARY_DECL_CAP, PRIMARY_DECL paths, TEST_CAP)."""
    default: int | None = None
    primary_cap: int | None = None
    primary_decls: set[str] = set()
    test_cap: int | None = None
    rows: dict[str, int] = {}
    for index, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line:
            continue
        match = DEFAULT_RE.match(line)
        if match:
            if default is not None:
                raise ValueError(f"line {index}: duplicate DEFAULT_CAP")
            default = int(match.group(1))
            continue
        match = PRIMARY_CAP_RE.match(line)
        if match:
            if primary_cap is not None:
                raise ValueError(f"line {index}: duplicate PRIMARY_DECL_CAP")
            primary_cap = int(match.group(1))
            continue
        match = TEST_CAP_RE.match(line)
        if match:
            if test_cap is not None:
                raise ValueError(f"line {index}: duplicate TEST_CAP")
            test_cap = int(match.group(1))
            continue
        match = PRIMARY_DECL_RE.match(line)
        if match:
            path = match.group(1)
            if path in primary_decls:
                raise ValueError(f"line {index}: duplicate PRIMARY_DECL {path}")
            primary_decls.add(path)
            continue
        if line.startswith("#"):
            continue
        path, sep, cap_s = line.partition("\t")
        if not sep or not path or not cap_s.isdigit() or int(cap_s) <= 0:
            raise ValueError(f"line {index}: bad caps row {line!r}")
        if path in rows:
            raise ValueError(f"line {index}: duplicate path {path}")
        rows[path] = int(cap_s)
    if require_default and default is None:
        raise ValueError("caps file is missing a '# DEFAULT_CAP N' line")
    if primary_decls and primary_cap is None:
        raise ValueError("PRIMARY_DECL rows require a '# PRIMARY_DECL_CAP N' line")
    return default, rows, primary_cap, primary_decls, test_cap
def line_count(text: str) -> int:
    return len(text.split("\n"))
def evaluate(
    work_caps: dict[str, int],
    base_caps: dict[str, int] | None,
    work_lines: dict[str, int],
    base_paths: set[str] | None,
    default: int,
    base_default: int | None,
    primary_cap: int | None = None,
    primary_decls: set[str] | None = None,
    base_primary_cap: int | None = None,
    test_cap: int | None = None,
    base_test_cap: int | None = None,
) -> list[str]:
    """Return human-readable failures. ``None`` base skips the cross-rev ratchet."""
    errors: list[str] = []
    if base_default is not None and default > base_default:
        errors.append(f"DEFAULT_CAP grew {base_default} → {default}")
    if base_caps is not None:
        for path, old in base_caps.items():
            if path not in work_caps:
                # Universal DEFAULT_CAP: dropping a row is fine.
                continue
            new = work_caps[path]
            if new > old:
                errors.append(f"{path}: cap raised {old} → {new}")
    for path, cap in sorted(work_caps.items()):
        if path not in work_lines:
            errors.append(f"{path}: cap row points at a missing file — delete the row")
            continue
        if cap > default:
            errors.append(
                f"{path}: cap {cap} exceeds DEFAULT_CAP {default} — shrink or delete the row"
            )
        lines = work_lines[path]
        if lines > cap:
            errors.append(f"{path} is {lines} lines (budget {cap}) — split before raising the cap")
        if base_caps is not None and path not in base_caps and cap != lines:
            errors.append(
                f"{path}: new cap {cap} must equal the live line count {lines}"
            )
    decls = primary_decls or set()
    if base_primary_cap is not None and primary_cap is not None and primary_cap > base_primary_cap:
        errors.append(f"PRIMARY_DECL_CAP grew {base_primary_cap} → {primary_cap}")
    if base_test_cap is not None and test_cap is not None and test_cap > base_test_cap:
        errors.append(f"TEST_CAP grew {base_test_cap} → {test_cap}")
    # Universal: every source must be <= DEFAULT_CAP, except PRIMARY_DECL
    # files (Swift class bodies that hold instance stored properties / deinit)
    # and test files under TEST_CAP when configured.
    for path, lines in sorted(work_lines.items()):
        if path in decls:
            if primary_cap is None:
                errors.append(f"{path}: PRIMARY_DECL listed but PRIMARY_DECL_CAP missing")
            elif lines > primary_cap:
                errors.append(
                    f"{path} is {lines} lines (PRIMARY_DECL_CAP {primary_cap}) — "
                    f"shrink the primary declaration"
                )
            continue
        if test_cap is not None and is_test_path(path):
            if lines > test_cap:
                errors.append(
                    f"{path} is {lines} lines (TEST_CAP {test_cap}) — split test file <= {test_cap}"
                )
            continue
        if lines > default:
            errors.append(
                f"{path} is {lines} lines (DEFAULT_CAP {default}) — peel until <= {default}"
            )
    return errors
def git_show(ref: str, path: str) -> str | None:
    run = subprocess.run(
        ["git", "show", f"{ref}:{path}"],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    if run.returncode != 0:
        return None
    return run.stdout
def git_paths(ref: str) -> set[str] | None:
    run = subprocess.run(
        ["git", "ls-tree", "-r", "--name-only", ref],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    if run.returncode != 0:
        return None
    return {line for line in run.stdout.splitlines() if line}
def resolve_base(explicit: str | None) -> str | None:
    if explicit:
        return explicit
    for ref in ("origin/main", "main"):
        if git_paths(ref) is not None:
            return ref
    return None
def self_test() -> int:
    fails: list[str] = []
    def expect(ok: bool, msg: str) -> None:
        if not ok:
            fails.append(msg)
    default, rows, primary_cap, primary_decls, test_cap = parse_caps(
        "# DEFAULT_CAP 400\n# note\nQuantap/A.swift\t10\n",
        require_default=True,
    )
    expect(
        default == 400 and rows == {"Quantap/A.swift": 10} and primary_cap is None and not primary_decls and test_cap is None,
        "parse a cap row",
    )
    try:
        parse_caps("# no default\nQuantap/A.swift\t10\n", require_default=True)
        expect(False, "missing DEFAULT_CAP must fail when required")
    except ValueError:
        expect(True, "missing DEFAULT_CAP")
    base_default, base_rows, _, _, _ = parse_caps(
        "# legacy header\nQuantap/A.swift\t10\n",
        require_default=False,
    )
    expect(base_default is None and base_rows["Quantap/A.swift"] == 10, "legacy caps file")
    p_default, p_rows, p_cap, p_decls, p_test_cap = parse_caps(
        "# DEFAULT_CAP 400\n# PRIMARY_DECL_CAP 800\n# TEST_CAP 800\n# PRIMARY_DECL Quantap/Big.swift\n",
        require_default=True,
    )
    expect(
        p_default == 400 and p_cap == 800 and p_test_cap == 800 and p_decls == {"Quantap/Big.swift"} and p_rows == {},
        "parse PRIMARY_DECL and TEST_CAP",
    )
    def errs(**kwargs: object) -> list[str]:
        args = {
            "work_caps": {"Quantap/A.swift": 10},
            "base_caps": {"Quantap/A.swift": 10},
            "work_lines": {"Quantap/A.swift": 8},
            "base_paths": {"Quantap/A.swift"},
            "default": 400,
            "base_default": 400,
        }
        args.update(kwargs)
        return evaluate(**args)  # type: ignore[arg-type]
    expect(errs() == [], "under an unchanged cap is quiet")
    expect(any("lines" in e for e in errs(work_lines={"Quantap/A.swift": 11})), "over cap fails")
    expect(any("raised" in e for e in errs(work_caps={"Quantap/A.swift": 11})), "raised cap fails")
    expect(errs(work_caps={"Quantap/A.swift": 9}, work_lines={"Quantap/A.swift": 9}) == [], "shrink is quiet")
    expect(
        errs(work_caps={}, work_lines={"Quantap/A.swift": 8}) == [],
        "dropping a live row is quiet under universal DEFAULT_CAP",
    )
    expect(
        errs(work_caps={}, work_lines={}, base_paths=set()) == [],
        "dropping a row for a deleted file is quiet",
    )
    expect(
        any("new cap" in e for e in errs(
            work_caps={"Quantap/A.swift": 10, "Quantap/B.swift": 50},
            work_lines={"Quantap/A.swift": 8, "Quantap/B.swift": 40},
            base_paths={"Quantap/A.swift", "Quantap/B.swift"},
        )),
        "a new row must equal the live count",
    )
    expect(
        errs(
            work_caps={"Quantap/A.swift": 10, "Quantap/B.swift": 40},
            work_lines={"Quantap/A.swift": 8, "Quantap/B.swift": 40},
            base_paths={"Quantap/A.swift", "Quantap/B.swift"},
        ) == [],
        "a new row at the live count is quiet",
    )
    expect(
        any("DEFAULT_CAP" in e for e in errs(
            work_caps={},
            work_lines={"Quantap/A.swift": 8, "Quantap/New.swift": 401},
            base_paths={"Quantap/A.swift"},
        )),
        "any file over DEFAULT_CAP fails",
    )
    expect(
        errs(
            work_caps={},
            work_lines={"Quantap/A.swift": 8, "Quantap/New.swift": 400},
            base_paths={"Quantap/A.swift"},
        ) == [],
        "an unlisted file at DEFAULT_CAP is quiet",
    )
    expect(
        any("DEFAULT_CAP" in e for e in errs(
            work_caps={},
            work_lines={"Quantap/A.swift": 8, "Quantap/Old.swift": 900},
            base_paths={"Quantap/A.swift", "Quantap/Old.swift"},
        )),
        "an old unlisted file over DEFAULT_CAP fails under universal policy",
    )
    expect(
        any("exceeds DEFAULT_CAP" in e for e in errs(
            work_caps={"Quantap/A.swift": 500},
            work_lines={"Quantap/A.swift": 400},
        )),
        "a row above DEFAULT_CAP fails",
    )
    expect(any("DEFAULT_CAP grew" in e for e in errs(default=401)), "DEFAULT_CAP may not grow")
    expect(
        errs(
            work_caps={},
            work_lines={"Quantap/Big.swift": 637},
            primary_cap=800,
            primary_decls={"Quantap/Big.swift"},
        ) == [],
        "PRIMARY_DECL under PRIMARY_DECL_CAP is quiet",
    )
    expect(
        any("PRIMARY_DECL_CAP" in e for e in errs(
            work_caps={},
            work_lines={"Quantap/Big.swift": 801},
            primary_cap=800,
            primary_decls={"Quantap/Big.swift"},
        )),
        "PRIMARY_DECL over PRIMARY_DECL_CAP fails",
    )
    expect(line_count("a\nb\n") == 3, "trailing newline counts")
    if fails:
        for msg in fails:
            print(f"filesplit self-test: {msg}")
        print(f"{len(fails)} self-test failure(s)")
        return 1
    print("filesplit self-test: OK")
    return 0
def check_repo(base: str | None) -> int:
    try:
        default, work_caps, primary_cap, primary_decls, test_cap = parse_caps(
            CAPS_PATH.read_text(encoding="utf-8"),
            require_default=True,
        )
    except (OSError, ValueError) as exc:
        print(f"filesplit: {exc}")
        return 1
    assert default is not None
    work_lines = {
        path: count
        for path, count in source_rel_line_counts().items()
        if not path.startswith("Quantap/Audio/Native/ThirdParty/")
    }
    base_caps: dict[str, int] | None = None
    base_paths: set[str] | None = None
    base_default: int | None = None
    base_primary_cap: int | None = None
    base_test_cap: int | None = None
    if base is not None:
        text = git_show(base, "scripts/filesplit-caps.txt")
        paths = git_paths(base)
        if text is None or paths is None:
            print(f"filesplit: cannot read {base} (caps file and tree)")
            return 1
        try:
            base_default, base_caps, base_primary_cap, _, base_test_cap = parse_caps(text, require_default=False)
        except ValueError as exc:
            print(f"filesplit: {base}: {exc}")
            return 1
        base_paths = paths
    errors = evaluate(
        work_caps,
        base_caps,
        work_lines,
        base_paths,
        default,
        max(base_default, 800) if base_default is not None else None,
        primary_cap=primary_cap,
        primary_decls=primary_decls,
        base_primary_cap=base_primary_cap,
        test_cap=test_cap,
        base_test_cap=base_test_cap,
    )
    for msg in errors:
        print(f"filesplit: {msg}")
    if errors:
        print(f"\n{len(errors)} file-cap failure(s). Rules: scripts/filesplit-caps.txt")
        return 1
    where = f" against {base}" if base else " (no base ref; listed ceilings only)"
    primary_note = (
        f", PRIMARY_DECL_CAP {primary_cap} ×{len(primary_decls)}"
        if primary_decls else ""
    )
    print(
        f"filesplit: OK ({len(work_caps)} ceilings, DEFAULT_CAP {default}{primary_note}{where})"
    )
    return 0
def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", help="git ref whose caps file and tree are the ratchet baseline")
    parser.add_argument("--self-test", action="store_true", help="rule snippets only")
    args = parser.parse_args()
    if self_test() != 0:
        return 1
    if args.self_test:
        return 0
    return check_repo(resolve_base(args.base))
if __name__ == "__main__":
    sys.exit(main())
