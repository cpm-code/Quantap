# shellcheck shell=bash
# Optional ccache for command-line clang/clang++ (native-cpp-tests, not Xcode).
# Install: brew install ccache
# Disable for one run: QUANTAP_CCACHE=0./scripts/test.sh
# Cache dir: CCACHE_DIR, or <repo>/build/ccache so hits survive TMPDIR cleanup.

if [[ "${QUANTAP_CCACHE:-1}" == "0" ]]; then
  QUANTAP_CLANG=(clang)
  QUANTAP_CLANGXX=(clang++)
  return 0 2>/dev/null || exit 0
fi

if command -v ccache >/dev/null 2>&1; then
  export CCACHE_DIR="${CCACHE_DIR:-$PWD/build/ccache}"
  mkdir -p "$CCACHE_DIR"
  QUANTAP_CLANG=(ccache clang)
  QUANTAP_CLANGXX=(ccache clang++)
  echo "ccache: CCACHE_DIR=$CCACHE_DIR"
else
  # shellcheck disable=SC2034
  QUANTAP_CLANG=(clang)
  # shellcheck disable=SC2034
  QUANTAP_CLANGXX=(clang++)
fi
