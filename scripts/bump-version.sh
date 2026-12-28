#!/bin/bash
# Bump Quantap/Version.xcconfig.
# release MAJOR + 1, MINOR = 0. Does not touch REVISION.
# update MINOR + 1. Does not touch REVISION.
# build REVISION + 1. Release / build-release only (Xcode Stamp holds). Do not run it by hand.
# alpha mark this tree alpha (α). Does not touch MAJOR, MINOR, or REVISION.
# beta mark this tree beta (β).
# gold mark this tree gold.
# REVISION never resets. The build date is stamped with the same build.
set -euo pipefail
script_dir="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=lib/release-version.sh
source "$script_dir/lib/release-version.sh"
cd "$script_dir/.."

kind="${1:-}"
path="${2:-Quantap/Version.xcconfig}"

case "$kind" in
  release|update|build|alpha|beta|gold) ;;
  *)
    echo "usage: bump-version.sh release|update|build|alpha|beta|gold [Version.xcconfig]" >&2
    exit 1
    ;;
esac

version_fields="$(read_version_xcconfig "$path")"
IFS=' ' read -r major minor revision current _mark <<<"$version_fields"

python3 - "$kind" "$path" "$major" "$minor" "$revision" "$current" <<'PY'
import re, sys
kind, path = sys.argv[1], sys.argv[2]
major, minor, revision = int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
current = sys.argv[6]
MAX = 999_999_999
mark = {"alpha": "α", "beta": "β", "gold": "gold"}
text = open(path, encoding="utf-8").read()

if kind in ("alpha", "beta", "gold"):
    current = kind
elif kind == "release":
    if major >= MAX:
        print("release bump would pass 999999999", file=sys.stderr)
        sys.exit(3)
    major, minor = major + 1, 0
elif kind == "update":
    if minor >= MAX:
        print("update bump would pass 999999999", file=sys.stderr)
        sys.exit(3)
    minor = minor + 1
else:
    if revision >= MAX:
        print("build bump would pass 999999999", file=sys.stderr)
        sys.exit(3)
    revision = revision + 1

def replace(name, value, source):
    updated, count = re.subn(
        rf"^{name} = \d+$",
        f"{name} = {value}",
        source,
        count=1,
        flags=re.M,
    )
    if count != 1:
        print(f"failed to write {name}", file=sys.stderr)
        sys.exit(2)
    return updated

text = replace("QUANTAP_MAJOR", major, text)
text = replace("QUANTAP_MINOR", minor, text)
text = replace("QUANTAP_REVISION", revision, text)
updated, count = re.subn(
    r"^QUANTAP_MATURITY = (alpha|beta|gold)$",
    f"QUANTAP_MATURITY = {current}",
    text,
    count=1,
    flags=re.M,
)
if count != 1:
    print("failed to write QUANTAP_MATURITY", file=sys.stderr)
    sys.exit(2)
open(path, "w", encoding="utf-8").write(updated)
print(f"{major}.{minor}.{revision} {mark[current]}")
PY
