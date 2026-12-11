#!/usr/bin/env python3
"""Lock the official Swift warnings-as-errors gate.

Fails unless every XCBuildConfiguration sets SWIFT_TREAT_WARNINGS_AS_ERRORS=YES,
and every Swift target OTHER_SWIFT_FLAGS passes `-Werror ActorIsolatedCall`.

`-warnings-as-errors` / SWIFT_TREAT_WARNINGS_AS_ERRORS does not escalate every
diagnostic group. ActorIsolatedCall stays a warning under approachable
concurrency unless it is listed with `-Werror`.

Usage:
  scripts/check-swift-warnings-as-errors.py

Runs on Python 3.9+ stdlib. Wired from scripts/test.sh.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PBX = ROOT / "Quantap.xcodeproj" / "project.pbxproj"
WERROR_GROUP = "-Werror ActorIsolatedCall"


def main() -> int:
    text = PBX.read_text(encoding="utf-8")
    blocks = re.findall(
        r"isa = XCBuildConfiguration;\s*(?:baseConfigurationReference = [^;]+;\s*)?"
        r"buildSettings = \{.*?\};\s*name = [^;]+;",
        text,
        flags=re.DOTALL,
    )
    errors: list[str] = []
    if len(blocks) < 6:
        errors.append(
            f"{PBX.relative_to(ROOT).as_posix()}: expected at least 6 XCBuildConfiguration blocks, found {len(blocks)}"
        )
    if not blocks:
        errors.append(f"{PBX.relative_to(ROOT).as_posix()}: no XCBuildConfiguration blocks found")
    for i, block in enumerate(blocks, start=1):
        name_m = re.search(r"name = ([^;]+);", block)
        name = name_m.group(1).strip() if name_m else f"#{i}"
        if "SWIFT_TREAT_WARNINGS_AS_ERRORS = YES;" not in block:
            errors.append(
                f"XCBuildConfiguration {name} (#{i}) is missing SWIFT_TREAT_WARNINGS_AS_ERRORS = YES"
            )
        if "OTHER_SWIFT_FLAGS" in block and WERROR_GROUP not in block:
            errors.append(
                f"XCBuildConfiguration {name} (#{i}) OTHER_SWIFT_FLAGS is missing {WERROR_GROUP!r}"
            )
    swift_flag_blocks = sum(1 for block in blocks if "OTHER_SWIFT_FLAGS" in block)
    if swift_flag_blocks < 4:
        errors.append(
            f"expected at least 4 OTHER_SWIFT_FLAGS entries with {WERROR_GROUP!r}, "
            f"found {swift_flag_blocks}"
        )
    if errors:
        print("check-swift-warnings-as-errors: failed", file=sys.stderr)
        for err in errors:
            print(f"  {err}", file=sys.stderr)
        return 1
    print(
        f"check-swift-warnings-as-errors: ok "
        f"({len(blocks)} configs, {swift_flag_blocks} with {WERROR_GROUP})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
