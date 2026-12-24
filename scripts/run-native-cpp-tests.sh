#!/bin/bash
# Pure C++ unit tests for Native policy (no XCTest). Mac hard gate: scripts/test.sh.
# Compile: parallel make -j from the load (override QUANTAP_NATIVE_CPP_COMPILE_JOBS).
# Run: up to 8 shard processes, at most QUANTAP_TEST_SAFE_WIDTH at once
# (fewer when load is high). QUANTAP_NATIVE_TEST_JOBS sets the shard count.
# QUANTAP_TEST_RUN_WIDTH caps how many of those run together. Wall-clock
# deadline belts then run in one process.
# A name filter uses those same shards. Each shard is its own process.
# QUANTAP_NATIVE_DEADLINE_PHASE=skip omits that section (test.sh runs it later).
# QUANTAP_NATIVE_DEADLINE_PHASE=only runs just that section.
set -euo pipefail
cd "$(dirname "$0")/.."
# shellcheck source=test-load-schedule.sh
source "$(dirname "$0")/test-load-schedule.sh"
# shellcheck source=lib/macos-sdk.sh
source "$(dirname "$0")/lib/macos-sdk.sh"

SDK="$(resolve_macos_sdk)"
if ! APPLE_CLANGXX="$(xcrun --sdk macosx --find clang++ 2>/dev/null)" || [[ ! -x "$APPLE_CLANGXX" ]]; then
  echo "error: Apple clang++ not found via xcrun --sdk macosx" >&2
  exit 1
fi

ASAN_BUILD=0
if [[ "${QUANTAP_NATIVE_ASAN:-0}" == "1" ]]; then
  ASAN_BUILD=1
fi
TSAN_BUILD=0
if [[ "${QUANTAP_NATIVE_TSAN:-0}" == "1" ]]; then
  TSAN_BUILD=1
fi
COV_BUILD=0
if [[ "${QUANTAP_NATIVE_COV:-0}" == "1" ]]; then
  COV_BUILD=1
fi
RTSAN_BUILD=0
if [[ "${QUANTAP_NATIVE_RTSAN:-0}" == "1" ]]; then
  RTSAN_BUILD=1
fi
if [[ "$((ASAN_BUILD + TSAN_BUILD + RTSAN_BUILD))" -gt 1 ]]; then
  echo "error: QUANTAP_NATIVE_ASAN=1, QUANTAP_NATIVE_TSAN=1, and QUANTAP_NATIVE_RTSAN=1 are mutually exclusive" >&2
  exit 1
fi

MANIFEST="scripts/native-build-manifest.py"
NATIVE="$(python3 "$MANIFEST" native_root)"
CXX_STD="$(python3 "$MANIFEST" cxx_std)"
NATIVE_TESTS="$NATIVE/NativeTests"
FW="$SDK/System/Library/Frameworks"
if [[ "$ASAN_BUILD" -eq 1 ]]; then
  OUT_DIR="${QUANTAP_NATIVE_CPP_OUT_DIR:-$PWD/build/native-cpp-tests-asan}"
elif [[ "$TSAN_BUILD" -eq 1 ]]; then
  OUT_DIR="${QUANTAP_NATIVE_CPP_OUT_DIR:-$PWD/build/native-cpp-tests-tsan}"
elif [[ "$COV_BUILD" -eq 1 ]]; then
  OUT_DIR="${QUANTAP_NATIVE_CPP_OUT_DIR:-$PWD/build/native-cpp-tests-cov}"
elif [[ "$RTSAN_BUILD" -eq 1 ]]; then
  OUT_DIR="${QUANTAP_NATIVE_CPP_OUT_DIR:-$PWD/build/native-cpp-tests-rtsan}"
else
  OUT_DIR="${QUANTAP_NATIVE_CPP_OUT_DIR:-$PWD/build/native-cpp-tests}"
fi
mkdir -p "$OUT_DIR"

NATIVE_SUBDIRS=()
while IFS= read -r _sub; do
  [[ -n "$_sub" ]] && NATIVE_SUBDIRS+=("$_sub")
done < <(python3 "$MANIFEST" subdirs)

MANIFEST_FRAMEWORKS=()
while IFS= read -r _fw; do
  [[ -n "$_fw" ]] && MANIFEST_FRAMEWORKS+=("-framework" "$_fw")
done < <(python3 "$MANIFEST" frameworks)

NATIVE_INC_FLAGS=(-I"$NATIVE")
for _sub in "${NATIVE_SUBDIRS[@]}"; do
  NATIVE_INC_FLAGS+=(-I"$NATIVE/$_sub")
done

CXXFLAGS=(
  -std="$CXX_STD" -O2 -fno-fast-math -Wall -Wextra -Werror -DDEBUG=1 -DQUANTAP_TEST_HOOKS=1 -DQUANTAP_NATIVE_CPP_TEST=1 -MMD -MP
  -isysroot "$SDK"
  "${NATIVE_INC_FLAGS[@]}"
  -I"$NATIVE_TESTS"
)
LDFLAGS=(
  -std="$CXX_STD"
  -isysroot "$SDK"
  -F"$FW"
  "${MANIFEST_FRAMEWORKS[@]}"
  -lsqlite3
)
if [[ "$ASAN_BUILD" -eq 1 ]]; then
  CXXFLAGS+=(-O1 -g -fno-omit-frame-pointer -DQUANTAP_NATIVE_ASAN_BUILD=1 "-fsanitize=address,undefined" -fno-sanitize-recover=all)
  LDFLAGS+=("-fsanitize=address,undefined" -fno-sanitize-recover=all)
fi
if [[ "$TSAN_BUILD" -eq 1 ]]; then
  CXXFLAGS+=(-O1 -g -fno-omit-frame-pointer -DQUANTAP_NATIVE_TSAN_BUILD=1 -fsanitize=thread)
  LDFLAGS+=(-fsanitize=thread)
fi
if [[ "$COV_BUILD" -eq 1 ]]; then
  CXXFLAGS+=(-O1 -g -fprofile-instr-generate -fcoverage-mapping)
  LDFLAGS+=(-fprofile-instr-generate -fcoverage-mapping)
fi
TARGET_CLANGXX="$APPLE_CLANGXX"
if [[ "$RTSAN_BUILD" -eq 1 ]]; then
  LLVM_PREFIX="$(brew --prefix llvm 2>/dev/null || true)"
  RTSAN_CLANGXX="$LLVM_PREFIX/bin/clang++"
  if [[ -z "$LLVM_PREFIX" || ! -x "$RTSAN_CLANGXX" ]]; then
    echo "error: QUANTAP_NATIVE_RTSAN=1 requires Homebrew llvm (clang++ not found)" >&2
    exit 1
  fi
  TARGET_CLANGXX="$RTSAN_CLANGXX"
  CXXFLAGS+=(-O1 -g -fno-omit-frame-pointer -DQUANTAP_NATIVE_RTSAN_BUILD=1 -fsanitize=realtime)
  LDFLAGS+=(-fsanitize=realtime)
fi

# shellcheck source=ccache-wrap.sh
source "$(dirname "$0")/ccache-wrap.sh"
if [[ "${QUANTAP_CLANGXX[0]:-}" == "ccache" ]]; then
  QUANTAP_CLANGXX=(ccache "$TARGET_CLANGXX")
else
  QUANTAP_CLANGXX=("$TARGET_CLANGXX")
fi
CLANGXX=("${QUANTAP_CLANGXX[@]}")
echo "native-cpp-tests: compiler=${CLANGXX[*]}"
echo "native-cpp-tests: sdk=$SDK"

# Production Native C++ sources excluded from the standalone C++ test binary
# (loaded from scripts/native-build-manifest.py).
PROD_CPP_EXCLUDES=()
while IFS= read -r _ex; do
  [[ -n "$_ex" ]] && PROD_CPP_EXCLUDES+=("$_ex")
done < <(python3 "$MANIFEST" standalone_test_excludes)

is_excluded_prod_cpp() {
  local name="$1"
  local ex
  for ex in "${PROD_CPP_EXCLUDES[@]}"; do
    if [[ "$name" == "$ex" ]]; then
      return 0
    fi
  done
  return 1
}

PROD_CPP_SOURCES=()
PROD_C_SOURCES=()
while IFS= read -r _name; do
  [[ -n "$_name" ]] || continue
  if ! is_excluded_prod_cpp "$_name"; then
    PROD_CPP_SOURCES+=("$_name")
  fi
done < <(
  for _sub in "${NATIVE_SUBDIRS[@]}"; do
    find "$NATIVE/$_sub" -maxdepth 1 -type f -name '*.cpp' -exec basename {} \;
  done | LC_ALL=C sort -u
)

while IFS= read -r _name; do
  [[ -n "$_name" ]] || continue
  PROD_C_SOURCES+=("$_name")
done < <(
  for _sub in "${NATIVE_SUBDIRS[@]}"; do
    find "$NATIVE/$_sub" -maxdepth 1 -type f -name '*.c' -exec basename {} \;
  done | LC_ALL=C sort -u
)

TEST_SOURCES=()
while IFS= read -r _name; do
  [[ -n "$_name" ]] || continue
  TEST_SOURCES+=("$_name")
done < <(
  find "$NATIVE_TESTS" -maxdepth 1 -type f -name '*.cpp' -exec basename {} \; | LC_ALL=C sort -u
)

CFLAGS=(
  -std=c11 -O0 -DNDEBUG -DQUANTAP_TEST_HOOKS=1 -DQUANTAP_NATIVE_CPP_TEST=1
  -isysroot "$SDK"
  "${NATIVE_INC_FLAGS[@]}"
  -I"$NATIVE_TESTS"
)

BIN="$OUT_DIR/quantap-native-cpp-tests"
MAKEFILE="$OUT_DIR/Makefile"
MAKEFILE_TMP="$OUT_DIR/Makefile.tmp.$$"
{
  printf '%s\n' "OUT_DIR := $OUT_DIR"
  printf '%s\n' "NATIVE := $NATIVE"
  printf '%s\n' "NATIVE_TESTS := $NATIVE_TESTS"
  printf '%s\n' "BIN := $BIN"
  printf 'CLANGXX_CMD :='
  printf ' %q' "${CLANGXX[@]}"
  printf '\n'
  printf 'CXXFLAGS :='
  printf ' %q' "${CXXFLAGS[@]}"
  printf '\n'
  printf 'CFLAGS :='
  printf ' %q' "${CFLAGS[@]}"
  printf '\n'
  printf 'LDFLAGS :='
  printf ' %q' "${LDFLAGS[@]}"
  printf '\n'
  printf '%s\n' "PROD_LIB := \$(OUT_DIR)/libquantap_native.a"
  printf 'PROD_OBJS :=\n'
  for src in "${PROD_CPP_SOURCES[@]}" "${PROD_C_SOURCES[@]}"; do
    base="$(basename "${src}" .cpp)"
    base="$(basename "$base" .c)"
    printf 'PROD_OBJS += $(OUT_DIR)/%s.o\n' "$base"
  done
  printf 'TEST_OBJS :=\n'
  for src in "${TEST_SOURCES[@]}"; do
    base="$(basename "${src}" .cpp)"
    printf 'TEST_OBJS += $(OUT_DIR)/%s.o\n' "$base"
  done
  printf '%s\n' 'OBJS := $(PROD_OBJS) $(TEST_OBJS)'
  cat <<'MAKE_RULES'
DEPS := $(OBJS:.o=.d)

vpath %.cpp $(NATIVE)/Control $(NATIVE)/DSP $(NATIVE)/File $(NATIVE)/Grid $(NATIVE)/HAL $(NATIVE)/Host $(NATIVE)/Network $(NATIVE)/SourceToSink $(NATIVE)/Spectrum $(NATIVE)/Support $(NATIVE)/Tap
vpath %.c $(NATIVE)/Control $(NATIVE)/DSP $(NATIVE)/File $(NATIVE)/Grid $(NATIVE)/HAL $(NATIVE)/Host $(NATIVE)/Network $(NATIVE)/SourceToSink $(NATIVE)/Spectrum $(NATIVE)/Support $(NATIVE)/Tap

$(OUT_DIR)/HTTPFetchDoor.o: $(NATIVE)/Network/HTTPFetchDoor.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -x objective-c++ -fobjc-arc -c $< -o $@
$(OUT_DIR)/HTTPFetchDoorWait.o: $(NATIVE)/Network/HTTPFetchDoorWait.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -x objective-c++ -fobjc-arc -c $< -o $@

$(OUT_DIR)/TapInstallDescription.o: $(NATIVE)/Tap/TapInstallDescription.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -x objective-c++ -fobjc-arc -c $< -o $@

$(OUT_DIR)/RTAllocGuard.o: $(NATIVE_TESTS)/RTAllocGuard.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -O0 -Wno-nonnull -c $< -o $@

$(OUT_DIR)/RTAllocGuardTests.o: $(NATIVE_TESTS)/RTAllocGuardTests.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -O0 -Wno-nonnull -c $< -o $@

$(OUT_DIR)/%.o: %.c
	$(CLANGXX_CMD) $(CXXFLAGS) -x c++ -c $< -o $@

$(OUT_DIR)/%.o: %.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -c $< -o $@

$(OUT_DIR)/%.o: $(NATIVE_TESTS)/%.cpp
	$(CLANGXX_CMD) $(CXXFLAGS) -Wno-nonnull -c $< -o $@

$(PROD_LIB): $(PROD_OBJS)
	rm -f $@ && ar rcs $@ $(PROD_OBJS)

$(BIN): $(TEST_OBJS) $(PROD_LIB)
	$(CLANGXX_CMD) $(LDFLAGS) $(TEST_OBJS) -Wl,-force_load,$(PROD_LIB) -o $@

-include $(DEPS)

.PHONY: all
all: $(BIN)
MAKE_RULES
} >"$MAKEFILE_TMP"
if [[ ! -f "$MAKEFILE" ]] || ! cmp -s "$MAKEFILE_TMP" "$MAKEFILE"; then
  mv "$MAKEFILE_TMP" "$MAKEFILE"
else
  rm -f "$MAKEFILE_TMP"
fi

if [[ "${QUANTAP_NATIVE_SKIP_BUILD:-0}" == "1" && -x "$BIN" ]]; then
  _t_built="$(date +%s)"
else
  if [[ -n "${QUANTAP_NATIVE_CPP_COMPILE_JOBS:-}" ]]; then
    COMPILE_JOBS="$QUANTAP_NATIVE_CPP_COMPILE_JOBS"
  elif quantap_wait_for_stage 1 "native compile"; then
    COMPILE_JOBS="$(quantap_jobs_for 1536)"
  else
    COMPILE_JOBS=1
  fi
  if [[ "$COMPILE_JOBS" -lt 1 ]]; then
    COMPILE_JOBS=1
  fi
  quantap_report_width "native compile" "${COMPILE_JOBS} jobs" >&2
  echo "native-cpp-tests: compile ${COMPILE_JOBS} jobs"
  _t_compile="$(date +%s)"
  make -f "$MAKEFILE" -j "$COMPILE_JOBS" all
  _t_built="$(date +%s)"
  echo "native-cpp-tests: built ${BIN} ($((_t_built - _t_compile))s compile)"
fi
if [[ "${QUANTAP_NATIVE_BUILD_ONLY:-0}" == "1" ]]; then
  exit 0
fi

if [[ "${QUANTAP_NATIVE_DEADLINE_PHASE:-}" == "only" ]]; then
  PARTITION=1
  WIDTH=1
else
  if [[ -n "${QUANTAP_NATIVE_TEST_JOBS:-}" ]]; then
    PARTITION="$QUANTAP_NATIVE_TEST_JOBS"
  else
    PARTITION="$(quantap_shard_partition)"
  fi
  if [[ "$PARTITION" -lt 1 ]]; then
    PARTITION=1
  fi
  if quantap_wait_for_stage 1 "native shards"; then
    WIDTH="$(quantap_run_width "$PARTITION")"
  else
    WIDTH=1
  fi
fi
if [[ "$WIDTH" -lt 1 ]]; then
  WIDTH=1
fi
if [[ "$WIDTH" -gt "$PARTITION" ]]; then
  WIDTH="$PARTITION"
fi

set +e
if [[ "$ASAN_BUILD" -eq 1 ]]; then
  export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_stack_use_after_return=1:abort_on_error=1}"
  export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1}"
elif [[ "$TSAN_BUILD" -eq 1 ]]; then
  export TSAN_OPTIONS="${TSAN_OPTIONS:-halt_on_error=1:second_deadlock_stack=1}"
else
  export MallocScribble="${MallocScribble:-1}"
  export MallocPreScribble="${MallocPreScribble:-1}"
fi
if [[ "$COV_BUILD" -eq 1 ]]; then
  export LLVM_PROFILE_FILE="${LLVM_PROFILE_FILE:-$OUT_DIR/profraw-%p.profraw}"
fi
_deadline_phase="${QUANTAP_NATIVE_DEADLINE_PHASE:-}"
# Deadline belts stay out of the parallel shards. A filter that cannot name
# one skips that serial tail, so the address-sanitizer pass does not pay for it.
_filter="${QUANTAP_NATIVE_TEST_FILTER:-}"
_hold_deadline=1
if [[ -n "$_filter" ]]; then
  _hold_deadline=0
  IFS='|' read -ra _filter_tokens <<< "$_filter"
  for _tok in "${_filter_tokens[@]}"; do
    [[ -z "$_tok" ]] && continue
    for _dead in PlaybackSim DSPCPUHeadroomTests DSPFullPathHighRatePerfTests DSPToneGraphicRateTests; do
      if [[ "$_dead" == *"$_tok"* ]]; then
        _hold_deadline=1
      fi
    done
  done
fi
if [[ "$_deadline_phase" == "only" ]]; then
  if [[ "$#" -gt 0 || -n "$_filter" || "${QUANTAP_NATIVE_DEADLINE_SERIAL:-0}" == "1" ]]; then
    quantap_wait_for_stage 1 "deadline belts" || \
      echo "native-cpp-tests: deadline belts starting with the machine still busy" >&2
    echo "native-cpp-tests: deadline belts, serial"
    "$BIN" "$@"
    _st=$?
  else
    _sim_width="$QUANTAP_TEST_SAFE_WIDTH"
    if [[ "$_sim_width" -gt 3 ]]; then
      _sim_width=3
    fi
    if [[ "$_sim_width" -lt 1 ]]; then
      _sim_width=1
    fi
    quantap_wait_for_stage "$_sim_width" "deadline PlaybackSim shards" || \
      echo "native-cpp-tests: PlaybackSim shards starting with the machine still busy" >&2
    echo "native-cpp-tests: PlaybackSim belts (${_sim_width} shards)"
    _st=0
    _pids=()
    _logs=()
    for (( _i=0; _i<_sim_width; _i++ )); do
      _shard_log="$OUT_DIR/deadline-sim-${_i}.log"
      _logs+=("$_shard_log")
      QUANTAP_NATIVE_DEADLINE_PHASE="" QUANTAP_NATIVE_TEST_FILTER=PlaybackSim "$BIN" --shard "${_i}/${_sim_width}" >"$_shard_log" 2>&1 &
      _pids+=("$!")
    done
    for (( _j=0; _j<${#_pids[@]}; _j++ )); do
      if ! wait "${_pids[_j]}"; then
        _st=1
        echo "---- native-cpp-tests PlaybackSim shard ${_j}/${_sim_width} FAILED ----" >&2
        cat "${_logs[_j]}" >&2
      fi
    done
    if [[ "$_st" -eq 0 ]]; then
      quantap_wait_for_stage 1 "deadline CPU belts" || \
        echo "native-cpp-tests: CPU deadline belts starting with the machine still busy" >&2
      echo "native-cpp-tests: CPU deadline belts, serial"
      QUANTAP_NATIVE_TEST_FILTER="DSPCPUHeadroomTests|DSPFullPathHighRatePerfTests|DSPToneGraphicRateTests" "$BIN"
      _st=$?
    fi
  fi
elif [[ "$#" -gt 0 || "$PARTITION" -eq 1 ]]; then
  echo "native-cpp-tests: running 1 process (safe width ${QUANTAP_TEST_SAFE_WIDTH})"
  "$BIN" "$@"
  _st=$?
else
  echo "native-cpp-tests: ${PARTITION} shards, ${WIDTH} at a time (safe width ${QUANTAP_TEST_SAFE_WIDTH})"
  _st=0
  _wave=0
  while [[ "$_wave" -lt "$PARTITION" ]]; do
    if [[ "$_wave" -gt 0 ]]; then
      quantap_wait_for_stage "$WIDTH" "native shard wave" || true
    fi
    _wave_end=$((_wave + WIDTH))
    if [[ "$_wave_end" -gt "$PARTITION" ]]; then
      _wave_end="$PARTITION"
    fi
    _pids=()
    _logs=()
    for (( _i=_wave; _i<_wave_end; _i++ )); do
      _shard_log="$OUT_DIR/shard-${_i}.log"
      _logs+=("$_shard_log")
      if [[ "$_hold_deadline" -eq 1 ]]; then
        QUANTAP_NATIVE_DEADLINE_PHASE=skip "$BIN" --shard "${_i}/${PARTITION}" >"$_shard_log" 2>&1 &
      else
        "$BIN" --shard "${_i}/${PARTITION}" >"$_shard_log" 2>&1 &
      fi
      _pids+=("$!")
    done
    for (( _j=0; _j<${#_pids[@]}; _j++ )); do
      if ! wait "${_pids[_j]}"; then
        _st=1
        echo "---- native-cpp-tests shard ${_wave}..${_wave_end}/${PARTITION} FAILED ----" >&2
        cat "${_logs[_j]}" >&2
      fi
    done
    _wave="$_wave_end"
  done
  if [[ "$_st" -eq 0 ]]; then
    echo "native-cpp-tests: pass (${PARTITION} shards, ${WIDTH} at a time)" >&2
  fi
  if [[ "$_deadline_phase" != "skip" && "$_hold_deadline" -eq 1 ]]; then
    quantap_wait_for_stage 1 "deadline belts" || \
      echo "native-cpp-tests: deadline belts starting with the machine still busy" >&2
    echo "native-cpp-tests: deadline belts, serial"
    QUANTAP_NATIVE_DEADLINE_PHASE=only "$BIN"
    if [[ "$?" -ne 0 ]]; then
      _st=1
    fi
  fi
fi
set -e
_t_done="$(date +%s)"
echo "native-cpp-tests: run $((_t_done - _t_built))s (exit ${_st})"
exit "${_st}"
