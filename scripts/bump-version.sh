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
cd "$(dirname "$0")/.."

kind="${1:-}"
path="${2:-Quantap/Version.xcconfig}"

python3 - "$kind" "$path" <<'PY'
import re, sys
kind, path = sys.argv[1], sys.argv[2]
MAX = 999_999_999
if kind not in ("release", "update", "build", "alpha", "beta", "gold"):
    print("usage: bump-version.sh release|update|build|alpha|beta|gold [Version.xcconfig]", file=sys.stderr)
    sys.exit(1)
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

def maturity():
    found = re.findall(r"^QUANTAP_MATURITY = (alpha|beta|gold)$", text, flags=re.M)
    if len(found) != 1:
        print("QUANTAP_MATURITY must appear once as alpha, beta, or gold", file=sys.stderr)
        sys.exit(2)
    return found[0]

mark = {"alpha": "α", "beta": "β", "gold": "gold"}
current = maturity()

def room(value):
    return value < MAX

if kind in ("alpha", "beta", "gold"):
    current = kind
elif kind == "release":
    if not room(major):
        print("release bump would pass 999999999", file=sys.stderr)
        sys.exit(3)
    major, minor = major + 1, 0
elif kind == "update":
    if not room(minor):
        print("update bump would pass 999999999", file=sys.stderr)
        sys.exit(3)
    minor = minor + 1
else:
    if not room(revision):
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
