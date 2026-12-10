#!/bin/bash
# Shared release version validation and comparison helpers.

valid_version() {
  local version="$1" part
  [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || return 1
  local parts=()
  IFS=. read -r -a parts <<<"$version"
  for part in "${parts[@]}"; do
    [[ "$part" =~ ^0[0-9] ]] && return 1
    [[ ${#part} -le 9 ]] || return 1
  done
}

version_less() {
  local a1 a2 a3 b1 b2 b3
  IFS=. read -r a1 a2 a3 <<<"$1"
  IFS=. read -r b1 b2 b3 <<<"$2"
  if ((10#$a1 < 10#$b1)); then return 0; fi
  if ((10#$a1 > 10#$b1)); then return 1; fi
  if ((10#$a2 < 10#$b2)); then return 0; fi
  if ((10#$a2 > 10#$b2)); then return 1; fi
  ((10#$a3 < 10#$b3))
}
