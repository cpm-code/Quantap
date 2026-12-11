# shellcheck shell=bash
# Optional ctcache (clang-tidy-cache) for scripts/check-cxx-style.sh.
# Install: brew install ctcache
# Off by default (see clang_tidy_cache compile-command errors on generated compile DB).
# Enable: QUANTAP_CTCACHE=1./scripts/test.sh
# Cache dir: CTCACHE_DIR or ${TMPDIR}/quantap-ctcache
# https://github.com/matus-chochlik/ctcache

if [[ -z "${CLANG_TIDY:-}" ]]; then
  echo "error: ctcache-wrap.sh requires CLANG_TIDY" >&2
  return 1 2>/dev/null || exit 1
fi

# Disable by default until compile_commands + ctcache are verified on all Native TUs.
# Enable: QUANTAP_CTCACHE=1./scripts/test.sh (requires brew install ctcache)
if [[ "${QUANTAP_CTCACHE:-0}" == "0" ]] || ! command -v clang-tidy-cache >/dev/null 2>&1; then
  QUANTAP_CLANG_TIDY=("$CLANG_TIDY")
  return 0 2>/dev/null || exit 0
fi

export CTCACHE_DIR="${CTCACHE_DIR:-${TMPDIR:-/tmp}/quantap-ctcache}"
mkdir -p "$CTCACHE_DIR"
# Store stdout so cache hits skip clang-tidy entirely on clean TUs.
export CTCACHE_SAVE_OUTPUT="${CTCACHE_SAVE_OUTPUT:-1}"
# shellcheck disable=SC2034
QUANTAP_CLANG_TIDY=(clang-tidy-cache "$CLANG_TIDY")
echo "ctcache: CTCACHE_DIR=$CTCACHE_DIR"
