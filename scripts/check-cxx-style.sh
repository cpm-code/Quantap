#!/bin/bash
# clang-format + clang-tidy + cppcheck gate for./scripts/test.sh (CI and local Mac).
# Install (Homebrew): brew install clang-format cppcheck llvm ccache ctcache
#   clang-tidy often lives in $(brew --prefix llvm)/bin — this script looks there.
# Local runs format Native in place first (scripts/format-sources.sh).
# CI stays a dry-run so an unformatted commit still fails.
# clang-tidy: verify-config, then analyze Native via a generated compile_commands.json
# (macOS SDK + Accelerate/AudioToolbox/CoreAudio). WarningsAsErrors from.clang-tidy.
# Parallel: run-clang-tidy -j (override with QUANTAP_CLANG_TIDY_JOBS). Falls back
# to xargs -P when the runner is not next to clang-tidy.
# cppcheck uses the same core count (-j, thread executor). Override with
# QUANTAP_CPPCHECK_JOBS.
set -euo pipefail
cd "$(dirname "$0")/.."

resolve_clang_tidy() {
  if [[ -n "${CLANG_TIDY:-}" && -x "${CLANG_TIDY}" ]]; then
    return 0
  fi
  if command -v clang-tidy >/dev/null 2>&1; then
    CLANG_TIDY=$(command -v clang-tidy)
    return 0
  fi
  if command -v brew >/dev/null 2>&1; then
    _llvm_prefix="$(brew --prefix llvm 2>/dev/null || true)"
    if [[ -n "$_llvm_prefix" && -x "$_llvm_prefix/bin/clang-tidy" ]]; then
      CLANG_TIDY="$_llvm_prefix/bin/clang-tidy"
      return 0
    fi
  fi
  CLANG_TIDY=""
}

ensure_tools() {
  resolve_clang_tidy
  if command -v clang-format >/dev/null 2>&1 \
    && command -v cppcheck >/dev/null 2>&1 \
    && [[ -n "${CLANG_TIDY}" ]]; then
    return 0
  fi
  if [[ -n "${CI:-}${GITHUB_ACTIONS:-}" ]] && command -v brew >/dev/null 2>&1; then
    echo "cxx-style: installing clang-format + cppcheck + llvm via Homebrew (CI)"
    brew install clang-format cppcheck llvm
    _llvm_prefix="$(brew --prefix llvm 2>/dev/null)"
    if [[ -n "$_llvm_prefix" && -d "$_llvm_prefix/bin" ]]; then
      export PATH="$_llvm_prefix/bin:$PATH"
    fi
    resolve_clang_tidy
    return 0
  fi
  echo "error: clang-format/cppcheck/clang-tidy not on PATH — brew install clang-format cppcheck llvm" >&2
  echo "  (clang-tidy is often at \$(brew --prefix llvm)/bin)" >&2
  exit 1
}

ensure_tools
command -v clang-format >/dev/null 2>&1 || { echo "error: clang-format missing after install" >&2; exit 1; }
command -v cppcheck >/dev/null 2>&1 || { echo "error: cppcheck missing after install" >&2; exit 1; }
resolve_clang_tidy
if [[ -z "${CLANG_TIDY}" ]]; then
  echo "error: clang-tidy missing after install — brew install llvm" >&2
  exit 1
fi

# shellcheck source=ctcache-wrap.sh
source "$(dirname "$0")/ctcache-wrap.sh"

NATIVE="Quantap/Audio/Native"
# bash 3.2–safe (macOS /bin/bash): no mapfile
CXX_FILES=()
while IFS= read -r f; do
  CXX_FILES+=("$f")
done <<EOF_FIND
$(find "$NATIVE" -path "$NATIVE/ThirdParty" -prune -o \( -name '*.c' -o -name '*.cpp' -o -name '*.h' -o -name '*.hpp' \) -print | LC_ALL=C sort)
EOF_FIND
if [[ "${#CXX_FILES[@]}" -eq 0 ]]; then
  echo "error: no Native C/C++ sources under $NATIVE" >&2
  exit 1
fi

echo "clang-format $(clang-format --version 2>/dev/null | head -1)"
if [[ -z "${CI:-}${GITHUB_ACTIONS:-}" && "${QUANTAP_FORMAT_CHECK_ONLY:-0}" != "1" ]]; then
  ./scripts/format-sources.sh --cxx --require-clean
fi
# xargs: ARG_MAX-safe (161+ Native files)
printf '%s\0' "${CXX_FILES[@]}" | xargs -0 clang-format --dry-run -Werror -style=file
echo "clang-format: clean"

echo "clang-tidy $("$CLANG_TIDY" --version 2>/dev/null | head -1)"
"$CLANG_TIDY" --verify-config --config-file="$PWD/.clang-tidy"

# Lightweight compile DB for Native (no full Xcode build). Regenerated each run.
# shellcheck source=lib/macos-sdk.sh
source "$(dirname "$0")/lib/macos-sdk.sh"
SDK="$(resolve_macos_sdk)"
if ! APPLE_CLANGXX="$(xcrun --sdk macosx --find clang++ 2>/dev/null)" || [[ ! -x "$APPLE_CLANGXX" ]]; then
  echo "error: Apple clang++ not found via xcrun --sdk macosx" >&2
  exit 1
fi
CDB_DIR="${QUANTAP_TIDY_CDB_DIR:-$PWD/build/cxx-style-cdb}"
mkdir -p "$CDB_DIR"

if [[ -n "${QUANTAP_CLANG_TIDY_JOBS:-}" ]]; then
  TIDY_JOBS="$QUANTAP_CLANG_TIDY_JOBS"
elif command -v sysctl >/dev/null 2>&1; then
  TIDY_JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
else
  TIDY_JOBS="$(nproc 2>/dev/null || echo 4)"
fi
if [[ "$TIDY_JOBS" -lt 1 ]]; then
  TIDY_JOBS=1
fi

TIDY_BIN="$CLANG_TIDY"
USE_BUILTIN_TIDY_CACHE=0
TIDY_CACHE_DIR=""
TIDY_CONFIG_HASH=""
if [[ "${#QUANTAP_CLANG_TIDY[@]}" -gt 1 ]]; then
  TIDY_BIN="$CDB_DIR/clang-tidy-cached"
  {
    echo '#!/bin/bash'
    printf 'exec'
    for arg in "${QUANTAP_CLANG_TIDY[@]}"; do
      printf ' %q' "$arg"
    done
    printf ' "$@"\n'
  } >"$TIDY_BIN"
  chmod +x "$TIDY_BIN"
elif [[ "${QUANTAP_CXX_STYLE_NOCACHE:-0}" != "1" ]]; then
  USE_BUILTIN_TIDY_CACHE=1
  TIDY_CACHE_DIR="${QUANTAP_TIDY_CACHE_DIR:-$PWD/build/cxx-style-cache/clang-tidy}"
  mkdir -p "$TIDY_CACHE_DIR"
  TIDY_CONFIG_HASH="$({
    "$CLANG_TIDY" --version 2>/dev/null
    cat "$PWD/.clang-tidy"
  } | shasum -a 256 | awk '{print $1}')"
fi

# warning stays on. performance is the extra group the tree can be made clean
# for without changing heard audio. The stamp includes the enable list so a
# cached clean tree cannot hide a newly enabled check.
CPPCHECK_ENABLE="warning,performance"
CPPCHECK_STAMP=""
CPPCHECK_BUILD_DIR=""
CPPCHECK_CACHE_ARGS=()
if [[ "${QUANTAP_CXX_STYLE_NOCACHE:-0}" != "1" ]]; then
  CPPCHECK_BUILD_DIR="${QUANTAP_CPPCHECK_BUILD_DIR:-$PWD/build/cxx-style-cache/cppcheck}"
  mkdir -p "$CPPCHECK_BUILD_DIR"
  CPPCHECK_STAMP="$({
    cppcheck --version 2>/dev/null
    printf '%s\n' "$CPPCHECK_ENABLE"
    printf '%s\n' "-D__has_feature(x)=0"
    cat "$PWD/scripts/cppcheck-suppressions.txt"
  } | shasum -a 256 | awk '{print $1}')"
  if [[ ! -f "$CPPCHECK_BUILD_DIR/.stamp" ]] || [[ "$(cat "$CPPCHECK_BUILD_DIR/.stamp")" != "$CPPCHECK_STAMP" ]]; then
    rm -rf "$CPPCHECK_BUILD_DIR"
    mkdir -p "$CPPCHECK_BUILD_DIR"
    printf '%s\n' "$CPPCHECK_STAMP" >"$CPPCHECK_BUILD_DIR/.stamp"
  fi
  CPPCHECK_CACHE_ARGS=(--cppcheck-build-dir="$CPPCHECK_BUILD_DIR")
fi

# Single-pass compile_commands.json + transitive header digest filter + cppcheck tree digest.
# Zero per-TU Python / clang++ -E spawns on cold, incremental, or warm runs.
_PLAN_OUT="$(python3 - \
  "$PWD" "$NATIVE" "$SDK" "$APPLE_CLANGXX" "$CDB_DIR" \
  "$USE_BUILTIN_TIDY_CACHE" "$TIDY_CACHE_DIR" "$TIDY_CONFIG_HASH" "$CPPCHECK_STAMP" <<'PY'
import hashlib, json, pathlib, re, subprocess, sys
from typing import Optional

root, native, sdk, clangxx, cdb_dir, use_cache_s, tidy_cache_dir, tidy_cfg_hash, cppcheck_stamp = sys.argv[1:10]
use_cache = use_cache_s == "1"
root_p = pathlib.Path(root)
manifest = json.loads(subprocess.check_output([sys.executable, str(root_p / "scripts" / "native-build-manifest.py")], text=True))
native_p = root_p / native
cdb_p = pathlib.Path(cdb_dir)

cxx_std = manifest["cxx_std"]
subdirs = manifest["subdirs"]
subdir_paths = [native_p / s for s in subdirs]
tests_p = native_p / "NativeTests"

inc_flags = ["-I", str(native_p)]
prod_tus = []
for sp in subdir_paths:
    inc_flags += ["-I", str(sp)]
    prod_tus += list(sp.glob("*.c")) + list(sp.glob("*.cpp"))
prod_tus = sorted(prod_tus)
test_tus = sorted(tests_p.glob("*.cpp"))

fw = sdk + "/System/Library/Frameworks"
base = [
    clangxx, f"-std={cxx_std}", "-x", "c++",
    "-isysroot", sdk, *inc_flags, "-DNDEBUG",
    "-F", fw,
    "-framework", "Accelerate",
    "-framework", "AudioToolbox",
    "-framework", "CoreAudio",
    "-framework", "CoreFoundation",
]
objcxx_flags = [
    clangxx, f"-std={cxx_std}", "-x", "objective-c++",
    "-isysroot", sdk, *inc_flags, "-DNDEBUG",
    "-F", fw,
    "-framework", "Foundation",
    "-framework", "CoreFoundation",
]
objcxx = {name: objcxx_flags for name in manifest["objcxx_files"]}
objcxx["HTTPWireRead.cpp"] = [clangxx, f"-std={cxx_std}", *inc_flags, "-DNDEBUG"]

full_db = []
for f in prod_tus:
    args = objcxx.get(f.name, base)
    full_db.append((f, False, {"directory": root, "file": str(f), "arguments": args + ["-c", str(f)]}))
for f in test_tus:
    args = base + ["-I", str(tests_p), "-DQUANTAP_TEST_HOOKS=1", "-DQUANTAP_NATIVE_CPP_TEST=1"]
    full_db.append((f, True, {"directory": root, "file": str(f), "arguments": args + ["-c", str(f)]}))

all_native_files = sorted(
    p for p in native_p.rglob("*")
    if p.is_file() and p.suffix in {".c", ".cpp", ".h", ".hpp"}
)
file_bytes: dict[pathlib.Path, bytes] = {}
rel_str: dict[pathlib.Path, str] = {}
for p in all_native_files:
    file_bytes[p] = p.read_bytes()
    rel_str[p] = str(p.relative_to(root_p))

cppcheck_tree_hash = ""
if cppcheck_stamp:
    ch = hashlib.sha256()
    ch.update(cppcheck_stamp.encode())
    ch.update(b"\0")
    for p in all_native_files:
        ch.update(rel_str[p].encode())
        ch.update(b"\0")
        ch.update(file_bytes[p])
        ch.update(b"\0")
    cppcheck_tree_hash = ch.hexdigest()

if not use_cache:
    (cdb_p / "compile_commands.json").write_text(json.dumps([e for _, _, e in full_db], indent=2))
    (cdb_p / "pending-tidy-digests.txt").write_text("")
    (cdb_p / "pending-tu-files.txt").write_text("")
    print(f"{len(full_db)} {len(full_db)} {cppcheck_tree_hash}")
    raise SystemExit(0)

inc_re = re.compile(rb'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.MULTILINE)
direct_includes: dict[tuple[pathlib.Path, bool], list[pathlib.Path]] = {}

def resolve_inc(owner: pathlib.Path, target: str, is_test: bool) -> Optional[pathlib.Path]:
    search_dirs = [owner.parent, native_p, *subdir_paths]
    if is_test:
        search_dirs.append(tests_p)
    for d in search_dirs:
        cand = (d / target)
        if cand in file_bytes:
            return cand
        try:
            rc = cand.resolve()
        except OSError:
            continue
        if rc in file_bytes:
            return rc
    return None

def get_direct(p: pathlib.Path, is_test: bool) -> list[pathlib.Path]:
    key = (p, is_test)
    if key in direct_includes:
        return direct_includes[key]
    found: list[pathlib.Path] = []
    for m in inc_re.finditer(file_bytes[p]):
        target = m.group(1).decode("utf-8", errors="replace")
        rp = resolve_inc(p, target, is_test)
        if rp is not None:
            found.append(rp)
    direct_includes[key] = found
    return found

cache_root = pathlib.Path(tidy_cache_dir)
pending_entries = []
pending_digests = []
pending_files = []

for f, is_test, entry in full_db:
    seen: set[pathlib.Path] = set()
    stack = list(get_direct(f, is_test))
    while stack:
        cur = stack.pop()
        if cur in seen:
            continue
        seen.add(cur)
        stack.extend(get_direct(cur, is_test))
    h = hashlib.sha256()
    h.update(tidy_cfg_hash.encode())
    h.update(b"\0")
    for tok in entry["arguments"]:
        h.update(tok.encode())
        h.update(b"\0")
    h.update(rel_str[f].encode())
    h.update(b"\0")
    h.update(file_bytes[f])
    h.update(b"\0")
    for hdr in sorted(seen, key=lambda x: rel_str[x]):
        h.update(rel_str[hdr].encode())
        h.update(b"\0")
        h.update(file_bytes[hdr])
        h.update(b"\0")
    digest = h.hexdigest()
    marker = cache_root / digest[:2] / f"{digest}.ok"
    if not marker.is_file():
        pending_entries.append(entry)
        pending_digests.append(digest)
        pending_files.append(str(f))

(cdb_p / "compile_commands.json").write_text(json.dumps(pending_entries, indent=2))
(cdb_p / "pending-tidy-digests.txt").write_text("\n".join(pending_digests) + ("\n" if pending_digests else ""))
(cdb_p / "pending-tu-files.txt").write_text("\n".join(pending_files) + ("\n" if pending_files else ""))
print(f"{len(full_db)} {len(pending_entries)} {cppcheck_tree_hash}")
PY
)"
read -r TOTAL_TU_COUNT PENDING_TU_COUNT CPPCHECK_TREE_HASH <<<"$_PLAN_OUT"
echo "clang-tidy: compile_commands.json (${PENDING_TU_COUNT}/${TOTAL_TU_COUNT} TUs pending)"

RUN_CLANG_TIDY="${CLANG_TIDY%/*}/run-clang-tidy"
if [[ ! -x "$RUN_CLANG_TIDY" ]]; then
  RUN_CLANG_TIDY="$(command -v run-clang-tidy || true)"
fi

echo "clang-tidy: ${TIDY_JOBS} jobs"
# Fail the gate on any clang-tidy diagnostic (WarningsAsErrors: '*' in.clang-tidy).
if [[ "$PENDING_TU_COUNT" -eq 0 ]]; then
  echo "clang-tidy: clean (cached ${TOTAL_TU_COUNT} TUs)"
else
  if [[ -n "$RUN_CLANG_TIDY" && -x "$RUN_CLANG_TIDY" ]]; then
    "$RUN_CLANG_TIDY" \
      -clang-tidy-binary "$TIDY_BIN" \
      -p "$CDB_DIR" \
      -config-file "$PWD/.clang-tidy" \
      -j "$TIDY_JOBS" \
      -quiet \
      -hide-progress
  else
    TU_FILES=()
    while IFS= read -r f; do
      [[ -n "$f" ]] && TU_FILES+=("$f")
    done <"$CDB_DIR/pending-tu-files.txt"
    if [[ "${#TU_FILES[@]}" -eq 0 ]]; then
      while IFS= read -r f; do
        TU_FILES+=("$f")
      done <<EOF_TU
$(find "$NATIVE" -path "$NATIVE/ThirdParty" -prune -o \( -name '*.c' -o -name '*.cpp' \) -print | LC_ALL=C sort)
EOF_TU
    fi
    printf '%s\0' "${TU_FILES[@]}" | xargs -0 -n 1 -P "$TIDY_JOBS" \
      "$TIDY_BIN" -p "$CDB_DIR" --config-file="$PWD/.clang-tidy" -quiet
  fi
  if [[ "$USE_BUILTIN_TIDY_CACHE" -eq 1 && -s "$CDB_DIR/pending-tidy-digests.txt" ]]; then
    python3 - "$TIDY_CACHE_DIR" "$CDB_DIR/pending-tidy-digests.txt" <<'PY'
import os, pathlib, sys
cache_root = pathlib.Path(sys.argv[1])
for line in pathlib.Path(sys.argv[2]).read_text().splitlines():
    d = line.strip()
    if not d:
        continue
    bucket = cache_root / d[:2]
    bucket.mkdir(parents=True, exist_ok=True)
    tmp = bucket / f"{d}.{os.getpid()}.tmp"
    tmp.write_bytes(b"ok\n")
    os.replace(tmp, bucket / f"{d}.ok")
PY
  fi
  echo "clang-tidy: clean"
fi

echo "cppcheck $(cppcheck --version 2>/dev/null | head -1)"
if [[ -n "${QUANTAP_CPPCHECK_JOBS:-}" ]]; then
  CPPCHECK_JOBS="$QUANTAP_CPPCHECK_JOBS"
else
  CPPCHECK_JOBS="$TIDY_JOBS"
fi
if [[ "$CPPCHECK_JOBS" -lt 1 ]]; then
  CPPCHECK_JOBS=1
fi
echo "cppcheck: ${CPPCHECK_JOBS} jobs"
CPPCHECK_INC_ARGS=()
while IFS= read -r _inc; do
  [[ -n "$_inc" ]] && CPPCHECK_INC_ARGS+=(-I "$_inc")
done < <(python3 scripts/native-build-manifest.py include_dirs)
CPPCHECK_EXCLUDES=(
  "$NATIVE/Spectrum/AnalyserUtilityPumpBridge.cpp"
  "$NATIVE/Support/AudioTimingDAC.cpp"
  "$NATIVE/Network/HTTPWireServer.cpp"
  "$NATIVE/Host/FormatCoordinatorBridge.cpp"
)
while IFS= read -r _objcxx; do
  [[ -n "$_objcxx" ]] && CPPCHECK_EXCLUDES+=("$_objcxx")
done < <(python3 scripts/native-build-manifest.py objcxx_paths)
CPPCHECK_EXCLUDE_ARGS=()
for _ex in "${CPPCHECK_EXCLUDES[@]}"; do
  CPPCHECK_EXCLUDE_ARGS+=(-i "$_ex")
done
if [[ -n "$CPPCHECK_TREE_HASH" && -n "$CPPCHECK_BUILD_DIR" && -f "$CPPCHECK_BUILD_DIR/.clean-tree-sha256" ]] \
  && [[ "$(cat "$CPPCHECK_BUILD_DIR/.clean-tree-sha256")" == "$CPPCHECK_TREE_HASH" ]]; then
  echo "cppcheck: clean (cached)"
else
  # Fail on warning and performance (Homebrew Mac 2.22+ and Linux).
  # Suppressions stay shrink-only. Check level stays normal.
  # -j starts one thread per core. --executor=thread keeps that on threads
  # (a single job ignores the executor). Skip ObjC++ TUs — cppcheck has no
  # objective-c++ mode (syntaxError on blocks / @autoreleasepool).
  # cppcheck 2.23 treats __has_feature as defined and then cannot evaluate it.
  cppcheck --enable="$CPPCHECK_ENABLE" --error-exitcode=1 --inline-suppr \
    --suppressions-list=scripts/cppcheck-suppressions.txt \
    "${CPPCHECK_CACHE_ARGS[@]+"${CPPCHECK_CACHE_ARGS[@]}"}" \
    "${CPPCHECK_INC_ARGS[@]}" \
    -D'__has_feature(x)=0' \
    --std=c++20 -q \
    -j "$CPPCHECK_JOBS" --executor=thread \
    "${CPPCHECK_EXCLUDE_ARGS[@]}" \
    "$NATIVE"
  if [[ -n "$CPPCHECK_TREE_HASH" && -n "$CPPCHECK_BUILD_DIR" ]]; then
    printf '%s\n' "$CPPCHECK_TREE_HASH" >"$CPPCHECK_BUILD_DIR/.clean-tree-sha256"
  fi
  echo "cppcheck: clean"
fi
