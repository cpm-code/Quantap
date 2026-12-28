#!/usr/bin/env python3
"""Swift → C call-site lock.

Production Swift (`Quantap/**/*.swift`, not tests) calls each bridged C
function from one owner: a forwarder on the type that owns the call. The
forwarder's C calls are that one entry. Other production code calls the
forwarder. Pointer casts and buffer marshalling stay inside it.

This script locks the shrink / stay lists:

* ``scripts/swift-c-call-duplicates.txt`` — C functions that still have more
  than one production owner. The file only shrinks. A new second owner fails.
  Deleting the last extra owner means deleting every row for that function
  (one owner is not a duplicate). Do not add a row. Do not raise ``DUP_CAP``.
* ``scripts/swift-c-call-multi.txt`` — owners that already call two or more
  bridged C functions. A new owner of that shape fails. Do not raise
  ``MULTI_CAP``.
* ``scripts/swift-c-forwarders.txt`` — peeled entries. Each row names the only
  production owner, and that owner calls no other bridged C function.

Tests may call the C export. That is not a second production owner.

Inventory: ``docs/swift-c-callsite-convention.md``.

Usage:
  scripts/check-swift-c-calls.py            # self-test + check
  scripts/check-swift-c-calls.py --list     # duplicate owners
  scripts/check-swift-c-calls.py --list-multi
  scripts/check-swift-c-calls.py --prune    # drop stale duplicate rows
  scripts/check-swift-c-calls.py --self-test
"""

from __future__ import annotations

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path

from gate_lib import (
    ROOT,
    baseline_rows_skip_line_comments,
    brace_delta,
    lex_swift,
)
from lib.swift_c_calls_scan import (
    BRIDGE,
    _abi_from_path,
    abi_from_header,
    collect,
    display_owner,
    duplicate_keys,
    multi_keys,
    multi_rows,
    overload_keys,
    uses_in,
)

DUP_BASELINE = ROOT / "scripts" / "swift-c-call-duplicates.txt"
MULTI_BASELINE = ROOT / "scripts" / "swift-c-call-multi.txt"
FORWARDERS = ROOT / "scripts" / "swift-c-forwarders.txt"
# Exact row count of the duplicate list. Lower it when --prune shrinks the
# file. Never raise it.
DUP_CAP = 0
# Owners that already call two or more bridged C functions. Same shrink rule.
MULTI_CAP = 0

_DUP_HEADER = [
    "# Duplicate production Swift owners of one bridged C function.",
    "# symbol<TAB>path<TAB>owner",
    "# Owner is Type.method. Overloads keep the parameter labels.",
    "# Shrink only. A new row is a second call site — call the existing forwarder.",
    "# When one owner remains, delete every row for that symbol.",
    "# Do not add a row. After --prune, lower DUP_CAP in scripts/check-swift-c-calls.py.",
]
_MULTI_HEADER = [
    "# Production Swift owners that call two or more bridged C functions.",
    "# path<TAB>owner",
    "# Shrink only. A new row calls more than one C function — split a forwarder.",
    "# Do not add a row. After --prune, lower MULTI_CAP in scripts/check-swift-c-calls.py.",
]
def _write_baseline(path: Path, header: list[str], keys: list[str]) -> None:
    path.write_text("\n".join(header + sorted(set(keys))) + "\n", encoding="utf-8")
def _rows(path: Path) -> list[str]:
    return baseline_rows_skip_line_comments(path)
@dataclass(frozen=True)
class Forwarder:
    symbol: str
    path: str
    owner: str
    @property
    def key(self) -> str:
        return f"{self.symbol}\t{self.path}\t{self.owner}"
def read_forwarders() -> list[Forwarder]:
    rows = []
    for line in _rows(FORWARDERS):
        parts = line.split("\t")
        if len(parts) != 3 or not parts[0] or not parts[1] or not parts[2]:
            raise SystemExit(f"swift-c calls: bad forwarder row: {line}")
        rows.append(Forwarder(parts[0], parts[1], parts[2]))
    return rows
def self_test() -> int:
    fails: list[str] = []
    def expect(ok: bool, msg: str) -> None:
        if not ok:
            fails.append(msg)
    header = """
    static inline int quantap_lsb_is_ulp(int lsb) {
        return memset(p, 0, lsb);
    }
    int quantap_tone_interp_db(const double *f, int n, double hz);
    typedef struct QuantapTapGridBins { int hit; } QuantapTapGridBins;
    void quantap_tap_grid_bins_count(void);
    void QuantapTapGridBins(void);
    """
    abi = abi_from_header(header)
    wrapped_abi = abi_from_header(
        """
    extern "C" {
    int quantap_tone_from_db(double db);
    static inline int quantap_lsb_is_ulp(int lsb) { return lsb; }
    }
    """
    )
    for ok, msg in (
        ("quantap_lsb_is_ulp" in abi, "inline declarator is in the ABI"),
        ("quantap_tone_interp_db" in abi, "prototype is in the ABI"),
        ("memset" not in abi, "a call inside a body is not a declarator"),
        ("quantap_tap_grid_bins_count" in abi, "Tap* function stays"),
        ("QuantapTapGridBins" not in abi, "a type name is not a function"),
        (wrapped_abi == {"quantap_tone_from_db", "quantap_lsb_is_ulp"}, f"extern C {wrapped_abi}"),
    ):
        expect(ok, msg)

    sample = r'''
    struct Box {
        class func ignored() {}
        func db(at hz: Double) -> Double {
            let hidden = "quantap_tone_interp_db(9)"
            // quantap_tone_interp_db(8)
            return quantap_tone_interp_db(f, n, hz)
        }
        func other(_ x: Int, y: Int = (1, 2)) {
            _ = #"quantap_tone_interp_db("#
            quantap_other(x)
        }
        static let dac = quantap_clock(1)
        var width: Int { quantap_width() }
    }
    func freeStanding() {
        quantap_tone_interp_db(f, n, 0)
    }
    enum Plot {
        func interpolateDb(_ hz: Double, trace: Int) -> Double {
            let s = """
            quantap_tone_interp_db(
            \(quantap_inside(hz))
            """
            return Box().db(at: hz)
        }
    }
    '''
    names = {
        "quantap_tone_interp_db",
        "quantap_other",
        "quantap_clock",
        "quantap_width",
        "quantap_inside",
    }
    found = uses_in(sample, names, "Fixture.swift")
    sites = {(slot.owner, symbol) for slot in found.values() for symbol in slot.symbols}
    for pair, msg in (
        (("Box.db(at:)", "quantap_tone_interp_db"), "db(at:) owner, got {sites}"),
        (("Box.other(_:y:)", "quantap_other"), "labels, got {sites}"),
        (("Box.dac", "quantap_clock"), "stored let, got {sites}"),
        (("Box.width", "quantap_width"), "computed var, got {sites}"),
        (("freeStanding()", "quantap_tone_interp_db"), "file func, got {sites}"),
        (("Plot.interpolateDb(_:trace:)", "quantap_inside"), "interp, got {sites}"),
    ):
        expect(pair in sites, msg.format(sites=sites))
    expect(
        not any(sym == "quantap_tone_interp_db" and own.startswith("Plot") for own, sym in sites),
        "string and comment are not calls",
    )
    dups = duplicate_keys(found)
    dup_owners = {key.split("\t")[2] for key in dups if key.startswith("quantap_tone_interp_db\t")}
    expect(dup_owners == {"Box.db", "freeStanding"}, f"dup owners {dup_owners}")
    expect(multi_rows(found) == [], f"fixture has no multi-entry owner, got {multi_rows(found)}")

    both = uses_in(
        "struct S {\nfunc a() { quantap_a(1); quantap_b(2) }\nfunc c() { quantap_a(3) }\n}\n",
        {"quantap_a", "quantap_b"},
        "M.swift",
    )
    multi = multi_rows(both)
    expect(len(multi) == 1 and multi[0].owner == "S.a()" and multi[0].symbols == {"quantap_a", "quantap_b"},
           f"multi-entry {multi}")
    expect(set(multi_keys(both)) == {"M.swift\tS.a"}, f"multi key {multi_keys(both)}")
    expect(brace_delta(lex_swift(sample)) == 0, "fixture braces balance")
    locked = (
        "quantap_tone_interp_db\tQuantap/Audio/DSP/DSPToneCurve.swift\t"
        "DSPToneGraphicNode.interpolateDb"
    )
    bridge = BRIDGE.read_text(encoding="utf-8")
    net = _abi_from_path(ROOT / "Quantap" / "Audio" / "Native" / "Network" / "NetworkBridge.h", set(), True)
    for ok, msg in (
        (locked in FORWARDERS.read_text(encoding="utf-8"), "peeled interpolant forwarder stays locked"),
        (len(_rows(DUP_BASELINE)) == DUP_CAP, f"DUP_CAP {DUP_CAP} != {len(_rows(DUP_BASELINE))}"),
        (len(_rows(MULTI_BASELINE)) == MULTI_CAP, f"MULTI_CAP {MULTI_CAP} != {len(_rows(MULTI_BASELINE))}"),
        ("NetworkBridge.h" in bridge, "network umbrella is imported by the audio bridge"),
        ("HTTPWireBridge.h" not in bridge, "HTTP bridges stay off the audio bridge list"),
        ("UPnPBridge.h" not in bridge, "UPnP stays off the audio bridge list"),
        ("quantap_http_read_limits" in net, "network umbrella still exports HTTP read limits"),
        ("quantap_ssdp_max_description_bytes" in net, "network umbrella still exports SSDP limits"),
    ):
        expect(ok, msg)

    if fails:
        for msg in fails:
            print(f"swift-c self-test: {msg}")
        print(f"{len(fails)} self-test failure(s)")
        return 1
    print("swift-c self-test: OK")
    return 0

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="print duplicate owners")
    ap.add_argument("--list-multi", action="store_true", help="print owners that call 2+ C functions")
    ap.add_argument("--prune", action="store_true", help="drop stale duplicate rows")
    ap.add_argument("--self-test", action="store_true", help="verify the lexer and rules, then exit")
    args = ap.parse_args()

    if args.self_test:
        return self_test()
    if not args.list and not args.list_multi and not args.prune and self_test() != 0:
        return 1

    owners = collect()
    dups = duplicate_keys(owners)
    if args.list:
        for key in sorted(dups):
            print(key)
        print(f"{len(dups)} duplicate owner row(s)", file=sys.stderr)
        return 0
    if args.list_multi:
        rows = multi_keys(owners)
        for key in sorted(rows):
            print(key)
        print(f"{len(rows)} multi-entry owner(s)", file=sys.stderr)
        return 0

    baseline = _rows(DUP_BASELINE)
    base_set = set(baseline)
    current = set(dups)
    new = sorted(current - base_set)
    stale = sorted(base_set - current)
    multi_base = set(_rows(MULTI_BASELINE))
    multi_now = set(multi_keys(owners))
    multi_new = sorted(multi_now - multi_base)
    multi_stale = sorted(multi_base - multi_now)

    if args.prune:
        if new or multi_new:
            for key in new:
                print(f"swift-c calls: not pruning; new duplicate (call the forwarder): {key}")
            for key in multi_new:
                print(f"swift-c calls: not pruning; new multi-entry owner: {key}")
            return 1
        _write_baseline(DUP_BASELINE, _DUP_HEADER, sorted(current))
        _write_baseline(MULTI_BASELINE, _MULTI_HEADER, sorted(multi_now))
        print(f"pruned {len(stale)} stale duplicate row(s), {len(multi_stale)} stale multi row(s)")
        cap_mismatch = len(current) != DUP_CAP or len(multi_now) != MULTI_CAP
        if len(current) != DUP_CAP:
            print(f"swift-c calls: lower DUP_CAP from {DUP_CAP} to {len(current)}")
        if len(multi_now) != MULTI_CAP:
            print(f"swift-c calls: lower MULTI_CAP from {MULTI_CAP} to {len(multi_now)}")
        if cap_mismatch:
            return 1
        baseline = _rows(DUP_BASELINE)
        base_set = set(baseline)
        stale = []
        multi_base = set(_rows(MULTI_BASELINE))
        multi_stale = []

    overloads = overload_keys(owners)
    forward_fail = 0
    for row in read_forwarders():
        sites = [slot for slot in owners.values() if row.symbol in slot.symbols]
        keys = {(slot.path, display_owner(slot, overloads)) for slot in sites}
        if keys != {(row.path, row.owner)}:
            print(
                f"swift-c calls: {row.symbol} owners {sorted(keys)} "
                f"— the only owner is {row.path} {row.owner}"
            )
            forward_fail += 1
            continue
        slot = next(
            slot for slot in sites
            if slot.path == row.path and display_owner(slot, overloads) == row.owner
        )
        extra = slot.symbols - {row.symbol}
        if extra:
            print(
                f"swift-c calls: {row.path} {row.owner} also calls {sorted(extra)} "
                f"— a forwarder calls one C function"
            )
            forward_fail += 1

    cap_fail = len(base_set) != DUP_CAP or len(multi_base) != MULTI_CAP
    for count, cap, label in (
        (len(base_set), DUP_CAP, "duplicate"),
        (len(multi_base), MULTI_CAP, "multi"),
    ):
        if count != cap:
            cap_name = "DUP_CAP" if label == "duplicate" else "MULTI_CAP"
            print(
                f"swift-c calls: {label} list has {count} rows, {cap_name} is {cap}. "
                f"Lower {cap_name} after a peel. Do not raise it."
            )
    for key in new:
        print(f"swift-c calls: new duplicate owner — {key}")
    for key in stale:
        print(f"swift-c calls: stale duplicate row (delete it or --prune): {key}")
    for key in multi_new:
        print(f"swift-c calls: new multi-entry owner — {key}")
    for key in multi_stale:
        print(f"swift-c calls: stale multi row (delete it or --prune): {key}")
    if new or stale or multi_new or multi_stale or cap_fail or forward_fail:
        print(
            f"\n{len(new)} new duplicate(s), {len(stale)} stale duplicate(s), "
            f"{len(multi_new)} new multi, {len(multi_stale)} stale multi, "
            f"{forward_fail} forwarder miss(es)."
        )
        return 1
    print(
        f"swift-c calls: OK ({len(base_set)} duplicate owner row(s), cap {DUP_CAP}; "
        f"{len(multi_base)} multi-entry owner(s), cap {MULTI_CAP}; "
        f"{len(read_forwarders())} locked forwarder(s))"
    )
    return 0

if __name__ == "__main__":
    sys.exit(main())
