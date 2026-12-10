#!/bin/bash
# Usual macOS disk image: Quantap.app, a link to /Applications, and a
# volume icon that keeps the system Removable disk with a smaller Quantap
# badge on top (not a full-face AppIcon replace).
# Ad-hoc stays on the app. The image is not certificate-signed.
# Stage under /tmp. A home-directory temp folder must not be the source folder.
set -euo pipefail

app="${1:-}"
dest="${2:-}"
if [[ $# -ne 2 || ! -d "$app" ]]; then
  echo "usage: make-release-dmg.sh Quantap.app dest.dmg" >&2
  exit 1
fi
if [[ -e "$dest" ]]; then
  echo "$dest already exists" >&2
  exit 1
fi

root="$(cd "$(dirname "$0")" && pwd)"
"$root/check-release-app.sh" "$app"

stage="$(mktemp -d /tmp/QuantapDisk.XXXXXX)"
mount="$(mktemp -d /tmp/QuantapIconMount.XXXXXX)"
rw_base="$(mktemp /tmp/QuantapRW.XXXXXX)"
rm -f "$rw_base"
rw="${rw_base}.dmg"
cleanup() {
  /usr/bin/hdiutil detach "$mount" >/dev/null 2>&1 || true
  rm -rf "$stage"
  rmdir "$mount" 2>/dev/null || true
  rm -f "$rw" "$rw_base"
}
trap cleanup EXIT

ditto "$app" "$stage/Quantap.app"
ln -s /Applications "$stage/Applications"

# Badge source: compiled app icns (Dock bytes), else the asset catalog.
badge="$app/Contents/Resources/AppIcon.icns"
if [[ ! -f "$badge" ]]; then
  icons="$root/../Quantap/Assets.xcassets/AppIcon.appiconset"
  if [[ ! -d "$icons" ]]; then
    echo "missing AppIcon.icns and AppIcon.appiconset" >&2
    exit 1
  fi
  badge="$icons/icon_512x512@2x.png"
  if [[ ! -f "$badge" ]]; then
    echo "missing AppIcon badge source" >&2
    exit 1
  fi
fi
compose_src="$root/compose-release-volume-icon.swift"
compose_hash="$(shasum -a 256 "$compose_src" | awk '{print $1}')"
compose_bin="/tmp/quantap-compose-volume-icon-${compose_hash}"
if [[ ! -x "$compose_bin" ]]; then
  compose_tmp="${compose_bin}.tmp.$$"
  /usr/bin/swiftc -O "$compose_src" -o "$compose_tmp"
  chmod +x "$compose_tmp"
  mv -f "$compose_tmp" "$compose_bin"
fi
"$compose_bin" "$badge" "$stage/.VolumeIcon.icns"
/usr/bin/SetFile -c icnC "$stage/.VolumeIcon.icns"

mkdir -p "$(dirname "$dest")"
# UDRW so SetFile can stamp the volume custom-icon flag. UDZO from srcfolder
# keeps.VolumeIcon.icns but Finder still shows a generic disk.
zlib_level="${QUANTAP_DMG_ZLIB_LEVEL:-9}"
case "$zlib_level" in
  [1-9]) ;;
  *)
    echo "QUANTAP_DMG_ZLIB_LEVEL must be 1-9" >&2
    exit 1
    ;;
esac

# hdiutil create and detach fail now and then with "Resource busy" while
# another image is being made or mounted; retry a few times before failing.
create_ok=0
# Backoff between hdiutil retries (transient busy/mount races); no event to wait on.
for _ in 1 2 3 4 5; do
  if /usr/bin/hdiutil create -volname Quantap -srcfolder "$stage" -ov -format UDRW "$rw" >/dev/null; then
    create_ok=1
    break
  fi
  sleep 0.5
done
if [[ "$create_ok" -ne 1 ]]; then
  echo "release disk image could not be created" >&2
  exit 1
fi
attach_ok=0
for _ in 1 2 3 4 5; do
  # -noverify skips the UDIF checksum walk, which dominates attach time
  # on these images. Retries stay for transient mount races.
  if /usr/bin/hdiutil attach -nobrowse -noverify -noautoopen -mountpoint "$mount" "$rw" >/dev/null; then
    attach_ok=1
    break
  fi
  sleep 0.2
done
if [[ "$attach_ok" -ne 1 ]]; then
  echo "release disk image could not be attached" >&2
  exit 1
fi
/usr/bin/SetFile -c icnC "$mount/.VolumeIcon.icns"
/usr/bin/SetFile -a C "$mount"
detach_ok=0
for _ in 1 2 3 4 5; do
  if /usr/bin/hdiutil detach "$mount" >/dev/null; then
    detach_ok=1
    break
  fi
  sleep 0.5
done
if [[ "$detach_ok" -ne 1 ]]; then
  /usr/bin/hdiutil detach -force "$mount" >/dev/null
fi
/usr/bin/hdiutil convert "$rw" -format UDZO -imagekey zlib-level="$zlib_level" -o "$dest" >/dev/null
if ! "$root/check-release-dmg.sh" "$dest"; then
  rm -f "$dest"
  exit 1
fi
