#!/bin/bash
# Shared DMG helpers: prefer `diskutil image` (macOS 26+/27), fallback to `hdiutil`.

dmg_supports_diskutil_image() {
  /usr/sbin/diskutil help image >/dev/null 2>&1
}

dmg_create_rw() {
  local volume="$1"
  local src="$2"
  local dest="$3"
  for _ in 1 2 3 4 5; do
    rm -f "$dest"
    if dmg_supports_diskutil_image; then
      if /usr/sbin/diskutil image create from --format RAW --volumeName "$volume" "$src" "$dest" >/dev/null; then
        return 0
      fi
    else
      if /usr/bin/hdiutil create -volname "$volume" -srcfolder "$src" -ov -format UDRW "$dest" >/dev/null; then
        return 0
      fi
    fi
    sleep 0.5
  done
  return 1
}

dmg_attach() {
  local dmg="$1"
  local mount="$2"
  local readonly="${3:-0}"
  for _ in 1 2 3 4 5; do
    if dmg_supports_diskutil_image; then
      local args=(image attach --nobrowse --mountPoint "$mount")
      if [[ "$readonly" -eq 1 ]]; then
        args+=(--readOnly)
      fi
      if /usr/sbin/diskutil "${args[@]}" "$dmg" >/dev/null; then
        return 0
      fi
    else
      local args=(attach -nobrowse -noverify -noautoopen -mountpoint "$mount")
      if [[ "$readonly" -eq 1 ]]; then
        args+=(-readonly)
      fi
      if /usr/bin/hdiutil "${args[@]}" "$dmg" >/dev/null; then
        return 0
      fi
    fi
    sleep 0.2
  done
  return 1
}

dmg_detach() {
  local mount="$1"
  for _ in 1 2 3 4 5; do
    if dmg_supports_diskutil_image; then
      if /usr/sbin/diskutil eject "$mount" >/dev/null 2>&1; then
        return 0
      fi
    else
      if /usr/bin/hdiutil detach "$mount" >/dev/null 2>&1; then
        return 0
      fi
    fi
    sleep 0.5
  done
  if dmg_supports_diskutil_image; then
    /usr/sbin/diskutil eject force "$mount" >/dev/null 2>&1 || true
  else
    /usr/bin/hdiutil detach -force "$mount" >/dev/null 2>&1 || true
  fi
}

dmg_convert_udzo() {
  local src="$1"
  local dest="$2"
  local zlib_level="${3:-9}"
  rm -f "$dest"
  if dmg_supports_diskutil_image; then
    /usr/sbin/diskutil image create from --format UDZO "$src" "$dest" >/dev/null
  else
    /usr/bin/hdiutil convert "$src" -format UDZO -imagekey zlib-level="$zlib_level" -o "$dest" >/dev/null
  fi
}
