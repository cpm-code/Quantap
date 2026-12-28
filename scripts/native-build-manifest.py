#!/usr/bin/env python3
"""Single source of truth for Native C/C++ build settings across scripts."""

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

NATIVE_BUILD_MANIFEST = {
    "cxx_std": "gnu++23",
    "native_root": "Quantap/Audio/Native",
    "subdirs": [
        "Control",
        "DSP",
        "File",
        "Grid",
        "HAL",
        "Host",
        "Network",
        "SourceToSink",
        "Spectrum",
        "Support",
        "Tap",
    ],
    "objcxx_files": [
        "HALPropertyListenerBridge.cpp",
        "HTTPFetchBridgeWait.cpp",
        "MusicAutomationBridgeRun.cpp",
        "TapInstallDescription.cpp",
    ],
    "standalone_test_excludes": [
        "DisplayVsyncWaitBridge.cpp",
        # These install the production hunt-pack host table from a load-time
        # constructor; belts register their own test tables instead.
        "HuntPackHostEngineControl.cpp",
        "HuntPackHostParkControl.cpp",
        "MusicAutomationBridgeRun.cpp",
    ],
    "frameworks": [
        "Accelerate",
        "AppKit",
        "AudioToolbox",
        "CoreAudio",
        "CoreFoundation",
        "CoreServices",
        "Foundation",
        "IOKit",
        "SystemConfiguration",
    ],
}


def build_derived(manifest: dict) -> dict:
    native_root = manifest["native_root"]
    subdirs = manifest["subdirs"]
    include_dirs = [native_root] + [f"{native_root}/{s}" for s in subdirs]
    include_flags = [f"-I{d}" for d in include_dirs]
    vpath_dirs = [f"$(NATIVE)/{s}" for s in subdirs]
    native_abs = ROOT / native_root
    objcxx_paths: list[str] = []
    for name in manifest["objcxx_files"]:
        matches = [
            f"{native_root}/{s}/{name}"
            for s in subdirs
            if (native_abs / s / name).is_file()
        ]
        if len(matches) != 1:
            raise RuntimeError(f"objcxx file {name!r} matched {matches}")
        objcxx_paths.append(matches[0])
    out = dict(manifest)
    out["include_dirs"] = include_dirs
    out["include_flags"] = include_flags
    out["vpath_dirs"] = vpath_dirs
    out["objcxx_paths"] = objcxx_paths
    return out


if __name__ == "__main__":
    derived = build_derived(NATIVE_BUILD_MANIFEST)
    if len(sys.argv) == 2:
        val = derived[sys.argv[1]]
        if isinstance(val, list):
            print("\n".join(val))
        else:
            print(val)
    else:
        print(json.dumps(derived))
