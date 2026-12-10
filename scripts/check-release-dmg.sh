#!/bin/bash
# Fail unless a Quantap disk image is the usual layout (app, Applications
# link, Removable-disk + Quantap-badge volume icon) and carries no personal
# identity. The image is unsigned. The app inside stays ad-hoc.
set -euo pipefail

dmg="${1:-}"
if [[ $# -ne 1 || -z "$dmg" || ! -f "$dmg" ]]; then
  echo "usage: check-release-dmg.sh /path/to/Quantap.dmg" >&2
  exit 1
fi

sig="$(codesign -dv "$dmg" 2>&1 || true)"
if printf '%s\n' "$sig" | grep -q 'Authority='; then
  echo "release disk image is signed with a certificate" >&2
  exit 1
fi
if printf '%s\n' "$sig" | grep -q '^TeamIdentifier=' \
  && ! printf '%s\n' "$sig" | grep -q '^TeamIdentifier=not set$'; then
  echo "release disk image has a Team ID" >&2
  exit 1
fi

forbidden=( '/Users/' '/private/var/folders/' )
if [[ -n "${HOME:-}" && "$HOME" != "/" ]]; then
  forbidden+=( "$HOME" )
fi
for pattern in "${forbidden[@]}"; do
  if grep -a -F -q -e "$pattern" "$dmg"; then
    echo "release disk image contains a personal path" >&2
    exit 1
  fi
done

mount="$(mktemp -d /tmp/QuantapMount.XXXXXX)"
cleanup() {
  /usr/bin/hdiutil detach "$mount" >/dev/null 2>&1 || true
  rmdir "$mount" 2>/dev/null || true
}
trap cleanup EXIT

attach_ok=0
# Backoff between retries of a transient hdiutil mount race; there is no event to wait on.
for _ in 1 2 3 4 5; do
  if /usr/bin/hdiutil attach -nobrowse -readonly -noverify -noautoopen -mountpoint "$mount" "$dmg" >/dev/null; then
    attach_ok=1
    break
  fi
  sleep 0.2
done
if [[ "$attach_ok" -ne 1 ]]; then
  echo "release disk image could not be attached" >&2
  exit 1
fi

info="$(/usr/sbin/diskutil info "$mount")"
volume="$(printf '%s\n' "$info" | awk -F': +' '/Volume Name/ { print $2; exit }')"
if [[ "$volume" != "Quantap" ]]; then
  echo "release disk image volume is not Quantap" >&2
  exit 1
fi
if [[ ! -d "$mount/Quantap.app" ]]; then
  echo "release disk image is missing Quantap.app" >&2
  exit 1
fi
if [[ "$(readlink "$mount/Applications" 2>/dev/null || true)" != "/Applications" ]]; then
  echo "release disk image is missing the Applications link" >&2
  exit 1
fi
extras="$(find "$mount" -mindepth 1 -maxdepth 1 ! -name 'Quantap.app' ! -name 'Applications' ! -name '.*' -print)"
if [[ -n "$extras" ]]; then
  echo "release disk image has extra files" >&2
  exit 1
fi

"$(dirname "$0")/check-release-app.sh" "$mount/Quantap.app"

if [[ ! -f "$mount/.VolumeIcon.icns" ]]; then
  echo "release disk image is missing the volume icon" >&2
  exit 1
fi
if ! /usr/bin/file -b "$mount/.VolumeIcon.icns" | grep -qi 'icon'; then
  echo "release disk image volume icon is not an icns" >&2
  exit 1
fi
if [[ "$(/usr/bin/GetFileInfo -aC "$mount")" != "1" ]]; then
  echo "release disk image volume is missing the custom icon flag" >&2
  exit 1
fi
