#!/usr/bin/env python3
"""Ban PartN / ExternPart* / ExternX peel filenames (Native + Swift).

File-length ceilings stay in scripts/check-filesplit-caps.py. Prefer real
encapsulation — ownership headers (Deadline style) and named type units —
over PartN shred peels.

Remaining peels live in scripts/partn-peel-baseline.txt (one path per line).
The workstream goal is BASELINE_CAP → 0: every peel renamed or folded into a
real unit. Green-first batches OK. The check fails when:

    * a peel path is not in the baseline (new PartN / ExternPart* / ExternX), or
    * a baseline entry no longer exists (fixed; delete the row), or
    * the baseline has more rows than BASELINE_CAP (grandfathering grew).

The baseline can only shrink — never add rows. `--prune` deletes stale
entries; after each rename batch, prune and lower BASELINE_CAP to the new count.

Usage:
  scripts/check-no-partn-peels.py            # self-test + check
  scripts/check-no-partn-peels.py --list     # print every current peel
  scripts/check-no-partn-peels.py --prune    # drop fixed baseline rows
  scripts/check-no-partn-peels.py --self-test

Runs on Python 3.9+ stdlib. Wired from scripts/test.sh and scripts/local-ci.sh.
"""

from __future__ import annotations

import argparse
import re
import sys

from gate_lib import (
    ROOT,
    SOURCE_EXTS,
    baseline_rows_skip_line_comments,
    iter_tree_files,
    rel_posix,
)

BASELINE = ROOT / "scripts" / "partn-peel-baseline.txt"
# Lower this when --prune shrinks the file. Never raise it.
BASELINE_CAP = 0

# Basename peel markers: PartN, ExternPart*, ExternX, or trailing Part/Parts/PartTests/Extra/ExtraTests before ext.
PEEL_RE = re.compile(
    r"(?:Part\d+|ExternPart\d*|ExternX|(?:Parts?|PartTests|Extra|ExtraTests)\.(?:swift|c|cpp|h|hpp|m|mm)$)"
)

def is_peel_basename(name: str) -> bool:
    return bool(PEEL_RE.search(name))

def current_peels() -> set[str]:
    return {
        rel_posix(path)
        for path in iter_tree_files(("Quantap", "QuantapTests"), suffixes=SOURCE_EXTS, skip_dot_components=True)
        if is_peel_basename(path.name)
    }

def load_baseline() -> list[str]:
    return baseline_rows_skip_line_comments(BASELINE)

def write_baseline(rows: list[str]) -> None:
    header = (
        "# Grandfathered PartN / ExternPart* / ExternX peel filenames.\n"
        "# Shrink-only: rename a peel to a real unit name, then delete its row.\n"
        "# Do not add rows. Prefer ownership headers / named types over Part slices.\n"
    )
    BASELINE.write_text(header + "\n".join(rows) + ("\n" if rows else ""), encoding="utf-8")

def evaluate(live: set[str], baseline: list[str]) -> list[str]:
    errors: list[str] = []
    base_set = set(baseline)
    if len(baseline) != len(base_set):
        errors.append("partn-peel-baseline.txt has duplicate rows — dedupe")
    if len(baseline) > BASELINE_CAP:
        errors.append(
            f"partn-peel-baseline.txt has {len(baseline)} rows "
            f"(BASELINE_CAP {BASELINE_CAP}) — prune and lower the cap; never grow"
        )
    for path in sorted(live - base_set):
        errors.append(
            f"{path}: new PartN/ExternPart*/ExternX peel — rename to a real unit "
            f"(ownership header / named type) or, only if grandfathering a pre-existing "
            f"peel during bootstrap, add to scripts/partn-peel-baseline.txt then lower nothing"
        )
    for path in sorted(base_set - live):
        errors.append(
            f"{path}: baseline row is stale (file gone or renamed) — "
            f"run scripts/check-no-partn-peels.py --prune and lower BASELINE_CAP"
        )
    return errors

def self_test() -> None:
    assert is_peel_basename("TapPathExternPart2.cpp")
    assert is_peel_basename("DSPToneEQNamespacePart3.cpp")
    assert is_peel_basename("AudioCaptureEnginePart.swift")
    assert is_peel_basename("PCMRateConverterExternX.cpp")
    assert is_peel_basename("CaptureTCCPart10Tests.swift")
    assert not is_peel_basename("DSPBlockHybrid.cpp")
    assert not is_peel_basename("LocalDACStopPolicy.swift")
    assert is_peel_basename("TapGridConvertPart.cpp")
    assert not is_peel_basename("TapGridConvertPack.cpp")
    assert not is_peel_basename("DACDeadlineAPI.cpp")
    assert not is_peel_basename("GridHuntListenState.h")
    assert not is_peel_basename("Partnership.swift")
    assert is_peel_basename("DSPSetupViewParts.swift")
    assert is_peel_basename("QuantapVersionPartTests.swift")
    assert is_peel_basename("SpectrumPlotExtraTests.swift")
    print("self-test ok")

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--prune", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        self_test()
        return 0
    self_test()
    live = current_peels()
    if args.list:
        for p in sorted(live):
            print(p)
        print(f"# {len(live)} peels", file=sys.stderr)
        return 0
    baseline = load_baseline()
    if args.prune:
        kept = [r for r in baseline if r in live]
        removed = len(baseline) - len(kept)
        write_baseline(kept)
        print(f"pruned {removed}; {len(kept)} remain — lower BASELINE_CAP to {len(kept)}")
        return 0
    errors = evaluate(live, baseline)
    if errors:
        print("PartN / ExternPart* peel ban failed:", file=sys.stderr)
        for e in errors:
            print(f"  {e}", file=sys.stderr)
        return 1
    print(f"ok: {len(live)} remaining peels (cap {BASELINE_CAP}); no new PartN/ExternPart*")
    return 0

if __name__ == "__main__":
    sys.exit(main())
