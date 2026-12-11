#!/bin/bash
# Rebuild the Quantap scheme inside the running Xcode app so Issue Navigator
# matches files on disk. CLI xcodebuild does not update that UI.
#
# Pass Swift files to touch so incremental build actually recompiles them
# (Xcode often keeps a stale Issue Navigator after an external editor write).
set -euo pipefail
cd "$(dirname "$0")/.."

if ! grep -q true < <(osascript -e 'tell application "System Events" to (name of processes) contains "Xcode"'); then
  echo "Xcode is not running. Open Quantap.xcodeproj, then retry." >&2
  exit 1
fi

# An Xcode build overwrites Build/Products/Debug/Quantap.app under the running
# app. tccd re-validates the ad-hoc cdhash against that path at every stream-0
# re-attach, so the next Music rate change mints a System Audio Recording sheet
# and the tap stays silent until it is answered. Refuse only when that Debug
# bundle is live; field/release copies may keep running.
# shellcheck source=quantap-running-bundle.sh
source "$(dirname "$0")/quantap-running-bundle.sh"
if ! quantap_gate_xcode_refresh_not_live_debug; then
  echo "Or set QUANTAP_ALLOW_LIVE_REBUILD=1 to rebuild anyway and accept a sheet at the next rate change." >&2
  exit 2
fi

if [[ $# -eq 0 ]]; then
  git diff --name-only -- '*.swift' '*.m' '*.h' '*.c' '*.cpp' '*.mm' 'project.pbxproj' \
    | while IFS= read -r f; do
        [[ -f "$f" ]] && touch "$f"
      done
else
  for f in "$@"; do
    [[ -f "$f" ]] && touch "$f"
  done
fi

osascript <<'EOF'
tell application "Xcode"
  if (count of workspace documents) is 0 then error "Open Quantap.xcodeproj in Xcode first."
  set ws to missing value
  repeat with d in workspace documents
    if (name of d as text) contains "Quantap" then
      set ws to d
      exit repeat
    end if
  end repeat
  if ws is missing value then set ws to workspace document 1
  set actionResult to build ws
  repeat 180 times
    if completed of actionResult then exit repeat
    delay 1
  end repeat
  if not (completed of actionResult) then error "Xcode build still running after 180s"
  set errorCount to count of build errors of actionResult
  set warningCount to count of build warnings of actionResult
  set buildStatus to (status of actionResult) as string
  set report to "Xcode build " & buildStatus & " errors=" & errorCount & " warnings=" & warningCount
  if errorCount > 0 then
    repeat with issue in build errors of actionResult
      set report to report & return & "error: " & message of issue
    end repeat
  end if
  set shown to 0
  if warningCount > 0 then
    repeat with issue in build warnings of actionResult
      if shown is greater than or equal to 20 then exit repeat
      set fp to file path of issue
      set ln to starting line number of issue
      set report to report & return & "warning: " & fp & ":" & ln & " " & message of issue
      set shown to shown + 1
    end repeat
  end if
  return report
end tell
EOF
