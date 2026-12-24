#!/bin/bash
# Fail unless Quantap.app is ad-hoc signed and carries no personal identity.
# Ad-hoc has no certificate name and no Team ID. A home-directory path in the
# bundle is a personal path (source path, DerivedData, or a provisioning profile).
set -euo pipefail

app="${1:-}"
if [[ -z "$app" || ! -d "$app" ]]; then
  echo "usage: check-release-app.sh /path/to/Quantap.app" >&2
  exit 1
fi

if [[ -e "$app/Contents/embedded.provisionprofile" || -e "$app/Contents/embedded.mobileprovision" ]]; then
  echo "release app contains a provisioning profile" >&2
  exit 1
fi
if grep -q . < <(find "$app" \( -name '*.mobileprovision' -o -name '*.provisionprofile' \) -print); then
  echo "release app contains a provisioning profile" >&2
  exit 1
fi

sig="$(codesign -dv --verbose=4 "$app" 2>&1 || true)"
grep -q 'Signature=adhoc' <<<"$sig" || {
  echo "release app is not ad-hoc signed" >&2
  exit 1
}
grep -q 'TeamIdentifier=not set' <<<"$sig" || {
  echo "release app has a Team ID" >&2
  exit 1
}
if grep -q 'Authority=' <<<"$sig"; then
  echo "release app is signed with a certificate" >&2
  exit 1
fi
codesign --verify --strict --verbose=2 "$app"

ents="$(codesign -d --entitlements :- "$app" 2>/dev/null || true)"
if grep -q 'com.apple.developer.team-identifier' <<<"$ents"; then
  echo "release app entitlements name a team" >&2
  exit 1
fi
if grep -q 'com.apple.security.get-task-allow' <<<"$ents"; then
  echo "release app allows a debugger to attach" >&2
  exit 1
fi
if [[ -d "$app/Contents/Frameworks" ]] && \
   grep -q . < <(find "$app/Contents/Frameworks" -maxdepth 1 \( -name '*.framework' -o -name '*.dylib' \) -print -quit) && \
   grep -q 'flags=.*runtime' <<<"$sig"; then
  if ! grep -q 'com.apple.security.cs.disable-library-validation' <<<"$ents"; then
    echo "release app uses hardened runtime with embedded ad-hoc frameworks without disable-library-validation" >&2
    exit 1
  fi
fi

forbidden=( '/Users/' '/private/var/folders/' '/Volumes/' )
if [[ -n "${HOME:-}" && "$HOME" != "/" ]]; then
  forbidden+=( "$HOME" )
fi
for pattern in "${forbidden[@]}"; do
  if grep -a -R -l -F -e "$pattern" "$app" >/dev/null 2>&1; then
    echo "release app contains a personal path" >&2
    exit 1
  fi
done
