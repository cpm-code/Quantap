#!/bin/bash
# Resolve running Quantap.app bundle paths. Release builds use private DerivedData
# and write under build/Quantap/<version>/ — only a live Xcode Debug session must quit.
set -euo pipefail

quantap_running_pids() {
  {
    pgrep -x Quantap 2>/dev/null || true
    pgrep -f '/Quantap\.app/Contents/MacOS/Quantap' 2>/dev/null || true
  } | sort -u -n
}

# Prints absolute path to Quantap.app for pid, or nothing.
quantap_bundle_path_for_pid() {
  local pid="$1"
  local exe
  exe="$(lsof -Fn -a -p "$pid" -d txt 2>/dev/null | awk '/^n/ && !found {print substr($0, 2); found=1}')"
  [[ -z "$exe" ]] && return 0
  case "$exe" in
    */Quantap.app/Contents/MacOS/Quantap) ;;
    *) return 0 ;;
  esac
  local app="${exe%/Contents/MacOS/Quantap}"
  [[ "$(basename "$app")" == "Quantap.app" ]] || return 0
  echo "$app"
}

quantap_bundle_is_live_xcode_debug() {
  local app="$1"
  case "$app" in
    */Build/Products/Debug/Quantap.app) return 0 ;;
  esac
  return 1
}

# Exit 1 when a live Debug Quantap is running (cdhash risk for that bundle only).
# When Quantap runs from a field/release copy, print a note and continue.
quantap_gate_release_not_live_debug() {
  local pid app any_debug=0 any_other=0 other_path=""
  for pid in $(quantap_running_pids); do
    app="$(quantap_bundle_path_for_pid "$pid")"
    [[ -z "$app" ]] && continue
    if quantap_bundle_is_live_xcode_debug "$app"; then
      any_debug=1
    else
      any_other=1
      other_path="$app"
    fi
  done
  if [[ "$any_debug" -eq 1 ]]; then
    echo "Quit the Xcode Debug Quantap session before a release cut (Allow-once / ad-hoc cdhash)." >&2
    echo "Release builds go to build/Quantap/<version>/ and do not replace a field .app." >&2
    return 1
  fi
  if [[ "$any_other" -eq 1 ]]; then
    echo "Quantap is running from a field/release bundle ($other_path); release cut may continue."
  fi
  return 0
}

quantap_gate_xcode_refresh_not_live_debug() {
  if [[ -n "${QUANTAP_ALLOW_LIVE_REBUILD:-}" ]]; then
    return 0
  fi
  local pid app any_debug=0
  for pid in $(quantap_running_pids); do
    app="$(quantap_bundle_path_for_pid "$pid")"
    [[ -z "$app" ]] && continue
    if quantap_bundle_is_live_xcode_debug "$app"; then
      any_debug=1
      break
    fi
  done
  if [[ "$any_debug" -eq 1 ]]; then
    echo "Quantap is running from Xcode Debug (Build/Products/Debug/Quantap.app). Stop that session first," >&2
    return 1
  fi
  return 0
}
