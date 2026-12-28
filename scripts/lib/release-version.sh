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

# Prints "<major> <minor> <revision> <maturity> <mark>" on stdout.
# Validates each numeric component appears once with no leading zeros and <= 999999999.
read_version_xcconfig() {
  local path="$1"
  python3 - "$path" <<'PY'
import re, sys

MAX = 999_999_999
path = sys.argv[1]
try:
    text = open(path, encoding="utf-8").read()
except OSError as exc:
    print(f"cannot read {path}: {exc}", file=sys.stderr)
    sys.exit(2)

def component(name):
    found = re.findall(rf"^{name} = (\d+)$", text, flags=re.M)
    if len(found) != 1:
        print(f"{name} must appear once as an integer assignment", file=sys.stderr)
        sys.exit(2)
    raw = found[0]
    if len(raw) > 1 and raw.startswith("0"):
        print(f"{name} has a leading zero", file=sys.stderr)
        sys.exit(2)
    value = int(raw)
    if value < 0 or value > MAX:
        print(f"{name} out of range", file=sys.stderr)
        sys.exit(2)
    return value

major = component("QUANTAP_MAJOR")
minor = component("QUANTAP_MINOR")
revision = component("QUANTAP_REVISION")

found = re.findall(r"^QUANTAP_MATURITY = (alpha|beta|gold)$", text, flags=re.M)
if len(found) != 1:
    print("QUANTAP_MATURITY must appear once as alpha, beta, or gold", file=sys.stderr)
    sys.exit(2)
maturity = found[0]
marks = {"alpha": "α", "beta": "β", "gold": "gold"}
print(f"{major} {minor} {revision} {maturity} {marks[maturity]}")
PY
}
