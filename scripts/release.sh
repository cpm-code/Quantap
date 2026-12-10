#!/bin/bash
# PRINT ONLY — not the Release cut.
# Prints the Quantap tag / version banner. Does not build, bump, DMG, tag, or push.
# Cut path:./scripts/release-git-ready.sh →./scripts/build-release.sh →
#   edit notes → gh release create, or upload --clobber if the Release exists.
# If gh auth status fails, stop and print the exact upload command with an
# absolute DMG path.
set -euo pipefail
cd "$(dirname "$0")/.."

xcconfig="Quantap/Version.xcconfig"
if [[ ! -f "$xcconfig" ]]; then
  echo "missing $xcconfig" >&2
  exit 1
fi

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
print(f"MAJOR={major}")
print(f"MINOR={minor}")
print(f"REVISION={revision}")
print(f"SHORT={major}.{minor}.{revision}")
print(f"TAG=v{major}.{minor}.{revision}")
found = re.findall(r"^QUANTAP_MATURITY = (alpha|beta|gold)$", text, flags=re.M)
marks = {"alpha": "α", "beta": "β", "gold": "gold"}
if len(found) != 1:
    print("echo missing QUANTAP_MATURITY >&2; exit 1")
    sys.exit(0)
print(f"MARK={marks[found[0]]}")
PY
)"

branch="$(git rev-parse --abbrev-ref HEAD)"
echo "branch:  $branch"
echo "commit:  $(git rev-parse --short HEAD)"
echo "version: $SHORT  (CFBundleShortVersionString — MAJOR.MINOR.REVISION)"
echo "build:   $REVISION  (CFBundleVersion — same revision, never resets)"
echo "tag:     $TAG"
echo "mark:    $MARK  (α alpha, β beta, or gold — not part of the tag)"
echo "datetime is not part of the tag. The built app stamps QuantapBuildDate."
echo

if [[ "$branch" != "main" ]]; then
  echo "Cut releases from main, not $branch." >&2
fi
if [[ -n "$(git status --porcelain)" ]]; then
  echo "Working tree is not clean." >&2
fi

cat <<EOF
PRINT ONLY — this script is not the Release cut.
A release is a tag on main, not a notarized Team build.
One-shot path (main checkout only):

0. ./scripts/release-git-ready.sh — quit Quantap, clean tree, main =
   origin/main (ff-only), local git author cpm / cpm-code, SSH commit
   signing configured (gpg.format=ssh + user.signingkey; enables
   commit.gpgsign / tag.gpgsign). Refuses if signing is missing.
1. Commit is on origin/main (after step 0).
2. Tag $TAG (matches CFBundleShortVersionString). Do not put the build
   datetime in the tag. Put it in the GitHub Release notes.
3. ./scripts/build-release.sh on that clean origin/main. It writes
   build/Quantap/<version>/Quantap.app, Quantap-<version>.dmg, and
   notes.md, commits Version.xcconfig as cpm (hooks off, explicit
   git commit -S / tag -s for GitHub Verified), tags v<version>, and
   pushes HEAD:main + the tag. It does not create a GitHub Release.
   No Team ID. Ad-hoc Apple codesign only.
4. Edit build/Quantap/<version>/notes.md. Re-run ./scripts/release-notes.sh
   to replace the draft. Then run the printed gh line (--repo defaults to
   cpm-code/Quantap; QUANTAP_GH_REPO overrides).
   If the GitHub Release already exists, upload --clobber — do not create.
   If gh auth status fails, run the printed upload command with an absolute DMG path.
   The title is Quantap <version> plus α, β, or gold. Alpha and beta are
   pre-releases. Gold is a full release. The tag name stays $TAG and does not include the mark.
5. Allow-once sheets are per Mac / per ad-hoc identity. Building locally
   is not the same TCC client as someone else's copy of the .app.
6. ./scripts/bump-version.sh release or update, then build.
   release bumps MAJOR and resets MINOR. update bumps MINOR.
   The build bumps REVISION and stamps the date. Do not hand-run
   bump-version.sh build for a Release cut — build-release.sh does that.
   REVISION never resets.
EOF
