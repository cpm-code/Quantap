#!/bin/bash
# Build an ad-hoc Quantap.app from origin/main, tag it, and push the tag.
# Does not create a GitHub Release.
#
# Output:
#   build/Quantap/<MAJOR.MINOR.REVISION>/Quantap.app
#   build/Quantap/<MAJOR.MINOR.REVISION>/Quantap-<version>.dmg
# The disk image is the file to attach when you choose a GitHub Release.
# The app stays in that version folder. Ad-hoc has no certificate and no
# Team ID. The image adds the usual drag-to-Applications window and a
# Removable-disk volume icon with a smaller Quantap badge; it does not
# change Gatekeeper.
set -euo pipefail
# Absolute directory of this script. A later cd to the repo root must not
# turn `./build-release.sh` into a search for helpers in the repo root.
script_dir="$(cd "$(dirname "$0")" && pwd)"
cd "$script_dir/.."
# shellcheck source=lib/release-version.sh
source "$script_dir/lib/release-version.sh"

if [[ "${1:-}" == "--print-helper" ]]; then
  if [[ $# -ne 1 ]]; then
    echo "usage: build-release.sh --print-helper" >&2
    exit 1
  fi
  echo "$script_dir/make-release-dmg.sh"
  exit 0
fi

if [[ "${1:-}" == "--print-dest" ]]; then
  version="${2:-}"
  if [[ $# -ne 2 ]] || ! valid_version "$version"; then
    echo "usage: build-release.sh --print-dest MAJOR.MINOR.REVISION" >&2
    exit 1
  fi
  echo "build/Quantap/${version}/Quantap.app"
  echo "build/Quantap/${version}/Quantap-${version}.dmg"
  exit 0
fi

if [[ $# -ne 0 ]]; then
  echo "usage: build-release.sh" >&2
  exit 1
fi

if [[ "${QUANTAP_HOLD_REVISION:-}" == "YES" ]]; then
  echo "A release build must bump the build counter." >&2
  exit 1
fi

# Prefer./scripts/release-git-ready.sh first (checkout main, ff-only pull,
# cpm identity, Quantap quit). These gates stay here so a direct run still
# refuses the wrong tree.
if [[ -f .git ]]; then
  echo "Release cuts use the main checkout, not a git worktree." >&2
  exit 1
fi
# shellcheck source=quantap-running-bundle.sh
source "$script_dir/quantap-running-bundle.sh"
quantap_gate_release_not_live_debug || exit 1

branch="$(git rev-parse --abbrev-ref HEAD)"
if [[ "$branch" != "main" ]]; then
  echo "Cut release builds from main, not $branch." >&2
  exit 1
fi
if [[ -n "$(git status --porcelain)" ]]; then
  echo "Working tree is not clean." >&2
  exit 1
fi

git fetch origin main
if [[ "$(git rev-parse HEAD)" != "$(git rev-parse origin/main)" ]]; then
  echo "HEAD is not origin/main." >&2
  exit 1
fi

next_version="$(python3 - "Quantap/Version.xcconfig" <<'PY'
import re, sys
text = open(sys.argv[1], encoding="utf-8").read()
vals = {}
for name in ("QUANTAP_MAJOR", "QUANTAP_MINOR", "QUANTAP_REVISION"):
    found = re.findall(rf"^{name} = (\d+)$", text, flags=re.M)
    if len(found) != 1:
        sys.exit(f"{name} must appear once as an integer assignment")
    vals[name] = int(found[0])
print(f"{vals['QUANTAP_MAJOR']}.{vals['QUANTAP_MINOR']}.{vals['QUANTAP_REVISION'] + 1}")
PY
)"
if [[ -e "build/Quantap/${next_version}" ]]; then
  echo "build/Quantap/${next_version}/Quantap.app already exists" >&2
  exit 1
fi

version_backup="$(mktemp "${TMPDIR:-/tmp}/QuantapVersion.XXXXXX")"
cp Quantap/Version.xcconfig "$version_backup"
version_bumped=0
release_committed=0
derived=""
cleanup() {
  if [[ "$version_bumped" -eq 1 && "$release_committed" -eq 0 && -f "$version_backup" ]]; then
    git reset -q HEAD -- Quantap/Version.xcconfig >/dev/null 2>&1 || true
    cp "$version_backup" Quantap/Version.xcconfig
  fi
  rm -f "$version_backup"
  if [[ -n "$derived" ]]; then
    rm -rf "$derived"
  fi
}
trap cleanup EXIT

# Stamp phase sets QUANTAP_HOLD_REVISION=YES (Debug-style). Release must bump
# REVISION here so the Archive matches the signed commit on main.
"$script_dir/bump-version.sh" build
version_bumped=1

derived="$(mktemp -d "${TMPDIR:-/tmp}/QuantapRelease.XXXXXX")"

# Private DerivedData so this does not replace a live Xcode Debug Quantap.app.
# Ad-hoc identity "-" has no certificate name and no Team ID.
# Speed is Swift -O, whole module, C -O3, thin LTO. Coverage mapping stays
# off: this Xcode still defaults it on when ENABLE_CODE_COVERAGE is NO, and
# that links -fprofile-instr-generate. The debug dylib stays off so the link
# does not pass -debug_variant. Symbols are stripped so a source path cannot
# ride along.
xcodebuild build \
  -project Quantap.xcodeproj \
  -scheme Quantap \
  -configuration Release \
  -destination 'platform=macOS,arch=arm64' \
  -derivedDataPath "$derived" \
  CODE_SIGN_STYLE=Manual \
  CODE_SIGN_IDENTITY=- \
  CODE_SIGNING_REQUIRED=YES \
  CODE_SIGNING_ALLOWED=YES \
  DEVELOPMENT_TEAM= \
  CODE_SIGN_INJECT_BASE_ENTITLEMENTS=NO \
  PROVISIONING_PROFILE_SPECIFIER= \
  SWIFT_OPTIMIZATION_LEVEL=-O \
  SWIFT_COMPILATION_MODE=wholemodule \
  GCC_OPTIMIZATION_LEVEL=3 \
  LLVM_LTO=YES_THIN \
  ENABLE_CODE_COVERAGE=NO \
  CLANG_COVERAGE_MAPPING=NO \
  ENABLE_DEBUG_DYLIB=NO \
  ENABLE_TESTABILITY=NO \
  ENABLE_NS_ASSERTIONS=NO \
  GCC_PREPROCESSOR_DEFINITIONS='$(inherited) NDEBUG=1' \
  ENABLE_PREVIEWS=NO \
  MTL_ENABLE_DEBUG_INFO=NO \
  DEPLOYMENT_POSTPROCESSING=YES \
  COPY_PHASE_STRIP=YES \
  DEAD_CODE_STRIPPING=YES \
  DEBUG_INFORMATION_FORMAT=dwarf \
  GCC_GENERATE_DEBUGGING_SYMBOLS=NO \
  SWIFT_SERIALIZE_DEBUGGING_OPTIONS=NO \
  ONLY_ACTIVE_ARCH=YES \
  ARCHS=arm64

built="$derived/Build/Products/Release/Quantap.app"
if [[ ! -d "$built" ]]; then
  echo "missing $built" >&2
  exit 1
fi

version="$(plutil -extract CFBundleShortVersionString raw -o - "$built/Contents/Info.plist")"
build="$(plutil -extract CFBundleVersion raw -o - "$built/Contents/Info.plist")"
if ! valid_version "$version" || [[ "$build" != "${version##*.}" ]]; then
  echo "built version $version ($build) is not MAJOR.MINOR.REVISION" >&2
  exit 1
fi

dest="build/Quantap/${version}/Quantap.app"
if [[ -e "build/Quantap/${version}" ]]; then
  echo "$dest already exists" >&2
  exit 1
fi
mkdir -p "build/Quantap/${version}"
ditto "$built" "$dest"

# Strip symbols and re-sign inside-out (strip invalidates build signatures).
# Dynamic libraries need -x so indirect/exported symbols stay intact.
while IFS= read -r -d '' bin; do
  macho_info="$(file -b "$bin")"
  if [[ "$macho_info" == *"Mach-O"* ]]; then
    if [[ "$macho_info" == *"dynamically linked shared library"* ]]; then
      strip -x -D "$bin"
    else
      strip -D "$bin"
    fi
  fi
done < <(find "$dest" -type f -print0)
if [[ -d "$dest/Contents/Frameworks" ]]; then
  while IFS= read -r -d '' fw; do
    codesign --force --sign - --options runtime "$fw"
  done < <(find "$dest/Contents/Frameworks" -maxdepth 1 \( -name '*.framework' -o -name '*.dylib' \) -print0)
fi
codesign --force --sign - \
  --entitlements Quantap/Quantap.entitlements \
  --options runtime \
  "$dest"
image="build/Quantap/${version}/Quantap-${version}.dmg"
"$script_dir/make-release-dmg.sh" "$dest" "$image"
checksums="build/Quantap/${version}/SHA256SUMS.txt"
(cd "build/Quantap/${version}" && shasum -a 256 "Quantap-${version}.dmg" > SHA256SUMS.txt)

if [[ -n "$(git status --porcelain | grep -v '^ M Quantap/Version.xcconfig$' || true)" ]]; then
  echo "Release build changed more than Quantap/Version.xcconfig." >&2
  git status --porcelain >&2
  exit 1
fi
git add Quantap/Version.xcconfig
# Force cpm author/committer and skip commit-msg hooks (no trailers).
# Apple codesign stays ad-hoc (no Team ID). Git commit must be SSH-signed so
# GitHub shows Verified — hooksPath=/dev/null does not disable -S / gpgsign.
signing_key="$(git config --get user.signingkey || true)"
gpg_format="$(git config --get gpg.format || true)"
if [[ -z "$signing_key" || "$gpg_format" != "ssh" ]]; then
  echo "Release commit signing is not configured (need gpg.format=ssh + user.signingkey)." >&2
  echo "Run ./scripts/release-git-ready.sh first (it prints the one-time SSH setup)." >&2
  exit 1
fi
export GIT_AUTHOR_NAME=cpm
export GIT_AUTHOR_EMAIL='162544069+cpm-code@users.noreply.github.com'
export GIT_COMMITTER_NAME=cpm
export GIT_COMMITTER_EMAIL='162544069+cpm-code@users.noreply.github.com'
# Explicit -S: do not rely on ambient commit.gpgsign alone after hooksPath override.
git -c core.hooksPath=/dev/null -c commit.gpgsign=true -c gpg.format=ssh \
  commit -S -m "Quantap ${version}"
release_committed=1
identity="$(git log -1 --format='%an <%ae>|%cn <%ce>')"
if [[ "$identity" != 'cpm <162544069+cpm-code@users.noreply.github.com>|cpm <162544069+cpm-code@users.noreply.github.com>' ]]; then
  echo "Release commit author/committer must be cpm / cpm-code noreply." >&2
  echo "$identity" >&2
  exit 1
fi
if git log -1 --format='%B' | grep -Ei '^(Co-authored-by:|Signed-off-by:|Made-with:)'; then
  echo "Release commit must not carry Co-authored-by / Signed-off-by / Made-with." >&2
  git log -1 --format='%B' >&2
  exit 1
fi
# Signature object must be present. Without gpg.ssh.allowedSignersFile, local
# signature-status letters often read N even for a valid SSH signature
# gate on the gpgsig header, not the status letter.
if ! grep -q '^gpgsig ' < <(git cat-file commit HEAD); then
  echo "Release commit is unsigned (missing gpgsig; GitHub would show Unverified)." >&2
  echo "Fix SSH signing (gpg.format=ssh + user.signingkey) and retry." >&2
  exit 1
fi
raw_maturity="$(plutil -extract QuantapMaturity raw -o - "$dest/Contents/Info.plist")"
case "$raw_maturity" in
  alpha) mark="α" ;;
  beta) mark="β" ;;
  gold) mark="gold" ;;
  *)
    echo "built maturity is not alpha, beta, or gold" >&2
    exit 1
    ;;
esac
# The tag name stays vMAJOR.MINOR.REVISION. The message carries the mark
# so the tag page shows α, β, or gold before a GitHub Release exists.
# -s signs the annotated tag (hooksPath does not strip signing).
git -c core.hooksPath=/dev/null -c tag.gpgsign=true -c gpg.format=ssh \
  tag -s "v${version}" -m "Quantap ${version} ${mark}"
git push origin HEAD:main
git push origin "v${version}"

echo "Tagged v${version} and pushed it to origin."
echo "App: ${dest}"
echo "Disk image: ${image}"
echo "Checksums: ${checksums}"
"$script_dir/release-notes.sh"
