#!/bin/bash
# Stamp the built Info.plist.
# With a Version.xcconfig, write MAJOR.MINOR.REVISION into the Apple version fields.
# Day-to-day Xcode builds HOLD revision (QUANTAP_HOLD_REVISION=YES in the Stamp
# phase) so Version.xcconfig stays clean on the worker. Release / build-release
# omits HOLD and bumps REVISION by one via bump-version.sh build.
# The datetime is informational. It is not part of either Apple field.
set -euo pipefail

plist="${1:-}"
xcconfig="${2:-}"
if [[ -z "$plist" || ! -f "$plist" ]]; then
  echo "usage: stamp-build-date.sh /path/to/Info.plist [Version.xcconfig]" >&2
  exit 1
fi

root="$(cd "$(dirname "$0")/.." && pwd)"

set_string() {
  local key="$1"
  local value="$2"
  if /usr/libexec/PlistBuddy -c "Print :$key" "$plist" >/dev/null 2>&1; then
    /usr/libexec/PlistBuddy -c "Set :$key $value" "$plist"
  else
    /usr/libexec/PlistBuddy -c "Add :$key string $value" "$plist"
  fi
}

if [[ -n "$xcconfig" ]]; then
  if [[ "${QUANTAP_HOLD_REVISION:-}" == "YES" ]]; then
    short="$(python3 - "$xcconfig" <<'PY'
import re, sys
text = open(sys.argv[1], encoding="utf-8").read()
vals = {}
for name in ("QUANTAP_MAJOR", "QUANTAP_MINOR", "QUANTAP_REVISION"):
    found = re.findall(rf"^{name} = (\d+)$", text, flags=re.M)
    if len(found) != 1:
        sys.exit(2)
    vals[name] = found[0]
print(f"{vals['QUANTAP_MAJOR']}.{vals['QUANTAP_MINOR']}.{vals['QUANTAP_REVISION']}")
PY
)"
  else
    short="$("$root/scripts/bump-version.sh" build "$xcconfig")"
  fi
  short="${short%% *}"
  revision="${short##*.}"
  set_string CFBundleShortVersionString "$short"
  set_string CFBundleVersion "$revision"
  maturity="$(python3 - "$xcconfig" <<'PY'
import re, sys
text = open(sys.argv[1], encoding="utf-8").read()
found = re.findall(r"^QUANTAP_MATURITY = (alpha|beta|gold)$", text, flags=re.M)
if len(found) != 1:
    sys.exit(2)
print(found[0])
PY
)"
  set_string QuantapMaturity "$maturity"
fi

stamp="$(date +%Y-%m-%dT%H:%M:%S%z)"
set_string QuantapBuildDate "$stamp"

commit="unknown"
if hash="$(git -C "$root" rev-parse --short HEAD 2>/dev/null)"; then
  commit="$hash"
fi
set_string QuantapGitCommit "$commit"

echo "$stamp"
