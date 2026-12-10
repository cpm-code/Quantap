#!/bin/bash
# Make this checkout ready for./scripts/build-release.sh.
# One path only. Run on the main Quantap checkout — not a worktree,
# not a feature branch, not a dirty tree.
#
# Does not bump Version.xcconfig, build, tag, or push. That is build-release.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

if [[ $# -ne 0 ]]; then
  echo "usage: release-git-ready.sh" >&2
  exit 1
fi

# Worktrees store.git as a file pointing at the main repo. Release cuts
# push HEAD:main from the main checkout only.
if [[ -f .git ]]; then
  echo "Release cuts use the main checkout, not a git worktree." >&2
  exit 1
fi

# shellcheck source=quantap-running-bundle.sh
source "$(dirname "$0")/quantap-running-bundle.sh"
quantap_gate_release_not_live_debug || exit 1

if [[ -n "$(git status --porcelain)" ]]; then
  echo "Working tree is not clean. Fix or discard local changes before a release cut." >&2
  git status --porcelain >&2
  exit 1
fi

branch="$(git rev-parse --abbrev-ref HEAD)"
if [[ "$branch" != "main" ]]; then
  echo "Checking out main (was ${branch})."
  git checkout main
fi

git fetch origin main
git pull --ff-only origin main

if [[ "$(git rev-parse HEAD)" != "$(git rev-parse origin/main)" ]]; then
  echo "HEAD is not origin/main after ff-only pull." >&2
  exit 1
fi

# Local identity only — build-release.sh also forces author/committer env and
# disables commit-msg hooks so Cursor cannot inject Co-authored-by.
git config user.name cpm
git config user.email '162544069+cpm-code@users.noreply.github.com'

# GitHub Verified requires an SSH (or GPG) signature. hooksPath=/dev/null in
# build-release.sh only skips commit-msg trailers — it does not sign. Refuse
# the cut until this checkout has a signing key registered on GitHub for cpm-code.
signing_key="$(git config --get user.signingkey || true)"
gpg_format="$(git config --get gpg.format || true)"
if [[ -z "$signing_key" ]]; then
  echo "Release cuts need Git commit signing for GitHub Verified." >&2
  echo "On the main Quantap checkout, one-time SSH signing setup:" >&2
  echo "  ssh-keygen -t ed25519 -f \"\$HOME/.ssh/quantap_commit_signing\" -C \"cpm-code Quantap commit signing\" -N \"\"" >&2
  echo "  cat \"\$HOME/.ssh/quantap_commit_signing.pub\"" >&2
  echo "  # GitHub → Settings → SSH and GPG keys → New SSH key → Key type: Signing Key" >&2
  echo "  git config gpg.format ssh" >&2
  echo "  git config user.signingkey \"\$HOME/.ssh/quantap_commit_signing.pub\"" >&2
  echo "  git config commit.gpgsign true" >&2
  echo "  git config tag.gpgsign true" >&2
  exit 1
fi
if [[ "$gpg_format" != "ssh" ]]; then
  echo "gpg.format must be ssh (got '${gpg_format:-unset}'). Prefer SSH commit signing." >&2
  echo "  git config gpg.format ssh" >&2
  exit 1
fi
git config commit.gpgsign true
git config tag.gpgsign true

echo "Ready for ./scripts/build-release.sh"
echo "HEAD $(git rev-parse --short HEAD) on main = origin/main"
echo "Commit signing: ssh key configured (GitHub Verified)"
./scripts/release.sh
