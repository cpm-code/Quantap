#!/bin/bash
# Shared macOS SDK resolution helper for native build/test/style scripts.

resolve_macos_sdk() {
  local sdk=""
  if ! command -v xcrun >/dev/null 2>&1; then
    echo "error: xcrun required to locate macOS SDK" >&2
    return 1
  fi
  if ! sdk="$(xcrun --sdk macosx --show-sdk-path 2>/dev/null)" || [[ -z "$sdk" || ! -d "$sdk" ]]; then
    echo "error: xcrun --sdk macosx --show-sdk-path failed" >&2
    return 1
  fi
  printf '%s\n' "$sdk"
}
