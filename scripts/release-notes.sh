#!/bin/bash
# Write a draft GitHub Release page. Does not publish.
#
#   ./scripts/release-notes.sh
#
# Writes build/Quantap/<version>/notes.md from commit subjects since the
# previous vMAJOR.MINOR.REVISION tag. Edit that file, then run the
# publish line this script prints.
set -euo pipefail

# shellcheck source=lib/release-version.sh
source "$(cd "$(dirname "$0")" && pwd)/lib/release-version.sh"

root="$(cd "$(dirname "$0")/.." && pwd)"
if [[ "${1:-}" == "--root" ]]; then
  if [[ $# -ne 2 || ! -d "${2:-}" ]]; then
    echo "usage: release-notes.sh [--root DIR]" >&2
    exit 1
  fi
  root="$(cd "$2" && pwd)"
elif [[ $# -ne 0 ]]; then
  echo "usage: release-notes.sh [--root DIR]" >&2
  exit 1
fi
cd "$root"

xcconfig="Quantap/Version.xcconfig"
if [[ ! -f "$xcconfig" ]]; then
  echo "missing $xcconfig" >&2
  exit 1
fi

version=""
maturity=""
# shellcheck disable=SC2154
eval "$(python3 - "$xcconfig" <<'PY'
import re, sys
text = open(sys.argv[1], encoding="utf-8").read()
vals = {}
for name in ("QUANTAP_MAJOR", "QUANTAP_MINOR", "QUANTAP_REVISION"):
    found = re.findall(rf"^{name} = (\d+)$", text, flags=re.M)
    if len(found) != 1:
        print(f"echo missing {name} >&2; exit 1")
        sys.exit(0)
    vals[name] = found[0]
major, minor, revision = vals["QUANTAP_MAJOR"], vals["QUANTAP_MINOR"], vals["QUANTAP_REVISION"]
print(f"version={major}.{minor}.{revision}")
found = re.findall(r"^QUANTAP_MATURITY = (alpha|beta|gold)$", text, flags=re.M)
if len(found) != 1:
    print("echo missing QUANTAP_MATURITY >&2; exit 1")
    sys.exit(0)
print(f"maturity={found[0]}")
PY
)"
case "$maturity" in
  alpha)
    mark="α"
    expectation="α Alpha. Early. Expect breakage and change."
    prerelease=" --prerelease"
    ;;
  beta)
    mark="β"
    expectation="β Beta. Usable. Fixes still land on this release."
    prerelease=" --prerelease"
    ;;
  gold)
    mark="gold"
    expectation="Gold. This is the release to keep."
    prerelease=""
    ;;
  *) echo "version maturity is not alpha, beta, or gold" >&2; exit 1 ;;
esac

if ! valid_version "$version"; then
  echo "version $version is not MAJOR.MINOR.REVISION" >&2
  exit 1
fi

if ! git rev-parse --verify --quiet HEAD >/dev/null; then
  echo "No commits to describe." >&2
  exit 1
fi

previous=""
while IFS= read -r tag; do
  [[ -n "$tag" ]] || continue
  tagged="${tag#v}"
  valid_version "$tagged" || continue
  if version_less "$tagged" "$version"; then
    previous="$tag"
  fi
done < <(git tag -l 'v*' --sort=version:refname)

if git rev-parse --verify --quiet "refs/tags/v${version}" >/dev/null; then
  endpoint="v${version}"
else
  endpoint="HEAD"
fi
if [[ -n "$previous" ]]; then
  since="Since ${previous}."
  range="${previous}..${endpoint}"
else
  since="First tagged build."
  range="$endpoint"
fi

bullets=""
subjects="$(git log --reverse --first-parent --pretty=tformat:%s $range)"
while IFS= read -r subject; do
  subject="${subject#"${subject%%[![:space:]]*}"}"
  subject="${subject%"${subject##*[![:space:]]}"}"
  [[ -n "$subject" ]] || continue
  [[ "$subject" == "Quantap ${version}" ]] && continue
  case "$subject" in
    *[.\!?]) ;;
    *) subject="${subject}." ;;
  esac
  bullets+="- ${subject}"$'\n'
done <<<"$subjects"

notes="build/Quantap/${version}/notes.md"
image="build/Quantap/${version}/Quantap-${version}.dmg"
mkdir -p "$(dirname "$notes")"
{
  echo "# Quantap ${version} ${mark}"
  echo
  echo "$expectation"
  echo
  echo "$since"
  echo
  if [[ -n "$bullets" ]]; then
    printf '%s' "$bullets"
  else
    echo "- No commit subjects in this range."
  fi
  echo
  echo "Disk image: Quantap-${version}.dmg"
} >"$notes"

# GitHub Releases default to cpm-code/Quantap.
# Override with QUANTAP_GH_REPO=owner/name if cutting elsewhere.
QUANTAP_GH_REPO="${QUANTAP_GH_REPO:-cpm-code/Quantap}"

cat <<EOF
Notes: ${notes}
Edit that file, then publish when you want this build listed. Re-running this script replaces the draft.
No GitHub Release was created.
If gh auth status fails, run the printed upload command with an absolute DMG path.
Repo: ${QUANTAP_GH_REPO} (override with QUANTAP_GH_REPO).
If the GitHub Release already exists, upload — do not create:
  gh release upload v${version} "${image}" --repo ${QUANTAP_GH_REPO} --clobber
New Release (no GitHub Release yet):
  gh release create v${version} "${image}" --title "Quantap ${version} ${mark}"${prerelease} --notes-file "${notes}" --repo ${QUANTAP_GH_REPO}
EOF
