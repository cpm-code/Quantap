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
# shellcheck source=lib/dmg-tool.sh
source "$root/lib/dmg-tool.sh"
"$root/check-release-app.sh" "$app"

stage="$(mktemp -d /tmp/QuantapDisk.XXXXXX)"
mount="$(mktemp -d /tmp/QuantapIconMount.XXXXXX)"
rw_base="$(mktemp /tmp/QuantapRW.XXXXXX)"
rm -f "$rw_base"
rw="${rw_base}.dmg"
cleanup() {
  dmg_detach "$mount"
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
compose_cache_dir="${XDG_CACHE_HOME:-$HOME/Library/Caches}/quantap-dmg-tools"
mkdir -p "$compose_cache_dir"
chmod 700 "$compose_cache_dir"
compose_bin="${compose_cache_dir}/quantap-compose-volume-icon-${compose_hash}"
if [[ ! -x "$compose_bin" ]]; then
  compose_tmp="$(mktemp "${compose_cache_dir}/compose.XXXXXX")"
  /usr/bin/swiftc -O "$compose_src" -o "$compose_tmp"
  chmod 700 "$compose_tmp"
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

if ! dmg_create_rw Quantap "$stage" "$rw"; then
  echo "release disk image could not be created" >&2
  exit 1
fi
if ! dmg_attach "$rw" "$mount" 0; then
  echo "release disk image could not be attached" >&2
  exit 1
fi
/usr/bin/SetFile -c icnC "$mount/.VolumeIcon.icns"
/usr/bin/SetFile -a C "$mount"
dmg_detach "$mount"
dmg_convert_udzo "$rw" "$dest" "$zlib_level"
if ! "$root/check-release-dmg.sh" "$dest"; then
  rm -f "$dest"
  exit 1
fi
