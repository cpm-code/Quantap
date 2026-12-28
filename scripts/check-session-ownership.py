#!/usr/bin/env python3
"""Verify single-owner ``private(set)`` declarations on core session store properties.

Prevents accidental regression of domain encapsulation across the session controllers.

Usage:
  scripts/check-session-ownership.py
  scripts/check-session-ownership.py --list
  scripts/check-session-ownership.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import ROOT, run_gate_main, strip_swift

OWNED_PROPERTIES: dict[tuple[str, str], tuple[str, ...]] = {
    ("Quantap/App/Session/SessionLANController.swift", "SessionLANController"): (
        "dlnaStatus",
        "dlnaFormat",
        "selectedRenderer",
        "outputMode",
        "lanMonitorEnabled",
    ),
    ("Quantap/App/Session/SessionDeviceController.swift", "SessionDeviceController"): (
        "selectedMonitorID",
        "selectedLoopbackID",
        "dopEnabledByDACUID",
    ),
    ("Quantap/App/Session/StreamSession.swift", "StreamSession"): (
        "inputSource",
        "sourceEpoch",
        "rendererEpoch",
        "deviceEpoch",
        "isStreaming",
    ),
    ("Quantap/App/Session/SessionDSPABModel.swift", "SessionDSPABModel"): (
        "abCompareToneGen",
        "lastStagedCompareIntent",
    ),
    ("Quantap/App/Session/SessionDSPModel.swift", "SessionDSPModel"): (
        "isUpsamplingEnabled",
        "upsampleMultiplier",
        "outputProfiles",
        "activeOutputProfileByEndpoint",
        "replayGainMode",
        "replayGainPreventClipping",
        "activeReplayGainDb",
        "dsdPCMLowPass",
        "dsdPCMGain",
    ),
    ("Quantap/App/Session/SessionDiagnosticsModel.swift", "SessionDiagnosticsModel"): (
        "bitExactDiagnosticActive",
    ),
    ("Quantap/App/Session/SessionOutputController.swift", "SessionOutputController"): (
        "monitorLive",
        "isStartingStreaming",
        "remoteHTTPSawGet",
    ),
    ("Quantap/App/Session/SessionAnalyserModel.swift", "SessionAnalyserModel"): (
        "spectrumMode",
        "spectrumEnable",
        "spectrumTall",
    ),
    ("Quantap/App/Session/SessionMusicController.swift", "SessionMusicController"): (
        "isMusicAppRunning",
        "musicAppIcon",
        "musicPlaying",
    ),
    ("Quantap/App/Library/LocalLibraryController.swift", "LocalLibraryController"): (
        "playbackState",
        "recoveryState",
        "isLoadingCoverArt",
        "activeConfig",
        "startGeneration",
        "stopGeneration",
        "reconfigureGeneration",
        "liveReconfigureCount",
        "lastObservedTransitionGen",
    ),
}


def _extract_type_top_level(code: str, type_name: str) -> str | None:
    decl_re = re.compile(rf"\b(?:final\s+)?(?:class|struct|actor)\s+{re.escape(type_name)}\b[^{{]*\{{")
    match = decl_re.search(code)
    if not match:
        return None
    depth = 1
    out: list[str] = []
    i = match.end()
    n = len(code)
    while i < n and depth > 0:
        ch = code[i]
        if ch == "{":
            if depth == 1:
                out.append(" ")
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 1:
                out.append(" ")
        elif depth == 1:
            out.append(ch)
        i += 1
    if depth != 0:
        return None
    return "".join(out)


def scan_text(text: str, rel: str, type_name: str, props: tuple[str, ...]) -> list[str]:
    code = strip_swift(text)
    scope = _extract_type_top_level(code, type_name)
    if scope is None:
        return [f"  [missing-type] {rel}: type {type_name} not found"]
    hits: list[str] = []
    for prop in props:
        private_decl = re.search(rf"\bprivate\(set\)\s+var\s+{re.escape(prop)}\b", scope)
        if private_decl:
            continue
        any_decl = re.search(rf"\bvar\s+{re.escape(prop)}\b", scope)
        if any_decl:
            hits.append(
                f"  [missing-private-set] {rel}: {type_name}.var {prop} must be declared private(set)"
            )
        else:
            hits.append(f"  [missing-property] {rel}: {type_name}.var {prop} not found")
    return hits


def scan_file(path: Path, rel: str, type_name: str, props: tuple[str, ...]) -> list[str]:
    if not path.is_file():
        return [f"  [missing-file] {rel}"]
    return scan_text(path.read_text(encoding="utf-8"), rel, type_name, props)


def run_scan() -> list[str]:
    hits: list[str] = []
    for (rel, type_name), props in OWNED_PROPERTIES.items():
        hits.extend(scan_file(ROOT / rel, rel, type_name, props))
    return hits


def self_test() -> int:
    good = "final class Foo {\n    private(set) var outputMode: OutputMode = .localDAC\n}\n"
    assert not scan_text(good, "Foo.swift", "Foo", ("outputMode",))

    good_obs_didset = (
        "final class Foo {\n"
        "    @ObservationIgnored private(set) var isStreaming = false {\n"
        "        didSet { var x = 1; _ = x }\n"
        "    }\n"
        "}\n"
    )
    assert not scan_text(good_obs_didset, "Foo.swift", "Foo", ("isStreaming",))

    bad_open = "final class Foo {\n    var outputMode: OutputMode = .localDAC\n}\n"
    hits = scan_text(bad_open, "Foo.swift", "Foo", ("outputMode",))
    assert len(hits) == 1 and "missing-private-set" in hits[0]

    bad_commented = (
        "final class Foo {\n"
        "    // private(set) var outputMode: OutputMode = .localDAC\n"
        "    var outputMode: OutputMode = .localDAC\n"
        "}\n"
    )
    assert len(scan_text(bad_commented, "Foo.swift", "Foo", ("outputMode",))) == 1

    bad_missing = "final class Foo {}\n"
    hits_missing = scan_text(bad_missing, "Foo.swift", "Foo", ("outputMode",))
    assert len(hits_missing) == 1 and "missing-property" in hits_missing[0]

    bad_missing_type = "final class Bar {\n    private(set) var outputMode = 0\n}\n"
    hits_type = scan_text(bad_missing_type, "Foo.swift", "Foo", ("outputMode",))
    assert len(hits_type) == 1 and "missing-type" in hits_type[0]

    decoy_other_type = (
        "final class Other {\n    private(set) var outputMode = 0\n}\n"
        "final class Foo {\n    var outputMode = 0\n}\n"
    )
    hits_decoy = scan_text(decoy_other_type, "Foo.swift", "Foo", ("outputMode",))
    assert len(hits_decoy) == 1 and "missing-private-set" in hits_decoy[0]

    decoy_nested = (
        "final class Foo {\n"
        "    struct Inner { private(set) var outputMode = 0 }\n"
        "    func helper() { var outputMode = 0; _ = outputMode }\n"
        "}\n"
    )
    hits_nested = scan_text(decoy_nested, "Foo.swift", "Foo", ("outputMode",))
    assert len(hits_nested) == 1 and "missing-property" in hits_nested[0]

    return 0


def main() -> int:
    return run_gate_main(
        "check-session-ownership",
        run_scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
    )


if __name__ == "__main__":
    sys.exit(main())
