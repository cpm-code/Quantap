#!/usr/bin/env python3
"""Single source of truth for Native C/C++ build settings across scripts."""

import json
import sys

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
        "HALPropertyListenerDoor.cpp",
        "HTTPFetchDoorWait.cpp",
        "MusicAutomationDoorRun.cpp",
        "TapInstallDescription.cpp",
    ],
    "standalone_test_excludes": [
        "DisplayVsyncWaitDoor.cpp",
        # These install the production hunt-pack host table from a load-time
        # constructor; belts register their own test tables instead.
        "HuntPackHostEngineControl.cpp",
        "HuntPackHostParkControl.cpp",
        "MusicAutomationDoorRun.cpp",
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

if __name__ == "__main__":
    if len(sys.argv) == 2:
        val = NATIVE_BUILD_MANIFEST[sys.argv[1]]
        if isinstance(val, list):
            print("\n".join(val))
        else:
            print(val)
    else:
        print(json.dumps(NATIVE_BUILD_MANIFEST))
