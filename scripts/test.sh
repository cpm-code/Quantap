#!/bin/bash
# Official Quantap test runner — used by CI and local `xcodebuild test`.
# Serial XCTest: parallel xcodebuild on macos-15 drops the XCTAssert line
# (A/B gateHelp failed in ~1s with no message). Disable workers so a miss
# is named.
#
# Fail-fast is the default: a failed prelude or native-C++ stage skips later
# stages (including xcodebuild). Set QUANTAP_TEST_FAIL_FAST=0 to run every
# stage and print a full summary, as before.
#
# scripts/test-load-schedule.sh samples the cores busy outside this run (a
# background sampler over a 20 s window) and sizes every stage from it. Compile
# stages (native build, sanitizer builds, xcodebuild, clang-tidy, cppcheck) take
# every free core, capped by free memory per job. Native shards stay at
# QUANTAP_TEST_SAFE_WIDTH (default 4) or fewer, and overlap
# `xcodebuild build-for-testing` only when that budget fits. They finish before
# `xcodebuild test-without-building`. clang-format / clang-tidy / cppcheck
# overlap native tests / build-for-testing so the XCTest run takes the machine
# alone at full width. Tidy does not overlap the native compile (together they
# can get the runner killed, exit 137). Wall-clock deadline belts stay serial
# and run after XCTest, with headroom reserved.
# Set QUANTAP_TEST_OVERLAP_CXX=0 to
# run them serially (cxx-style, then native tests, then `xcodebuild test`).
# QUANTAP_TEST_XCTEST_ONLY=1 runs only `xcodebuild test`.
# QUANTAP_TEST_SKIP_XCTEST=1 runs the prelude, native C++ tests, and C++ style,
# but not `xcodebuild test` (used by local-ci when XCTest is skipped).
# scripts/local-ci.sh calls this script for every hard gate, so C++ style
# overlaps native tests / build-for-testing; XCTest runs alone afterward.
#
# A passing stage prints one line. The full log is kept for a failure.
# QUANTAP_TEST_VERBOSE=1 streams every stage log as it runs.
set -uo pipefail
export PYTHONDONTWRITEBYTECODE=1
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=test-load-schedule.sh
source "$(dirname "$0")/test-load-schedule.sh"
# shellcheck source=lib/ci-progress.sh
source "$(dirname "$0")/lib/ci-progress.sh"
ci_progress_claim_fd

_BG_PIDS=()
_BG_FILES=()
_BG_DIRS=()
_LAST_XCODE_STATUS=0
_LAST_XCODE_ELAPSED=0
_LAST_XCODE_DETAIL=""
kill_bg_tree() {
  local pid="$1"
  pkill -P "$pid" 2>/dev/null || true
  kill "$pid" 2>/dev/null || true
}
untrack_bg_pid() {
  local drop="$1"
  local -a kept=()
  local pid
  for pid in "${_BG_PIDS[@]+"${_BG_PIDS[@]}"}"; do
    if [[ "$pid" != "$drop" ]]; then
      kept+=("$pid")
    fi
  done
  _BG_PIDS=("${kept[@]+"${kept[@]}"}")
}
cleanup_bg() {
  for pid in "${_BG_PIDS[@]+"${_BG_PIDS[@]}"}"; do
    kill_bg_tree "$pid"
    wait "$pid" 2>/dev/null || true
  done
  for f in "${_BG_FILES[@]+"${_BG_FILES[@]}"}"; do
    rm -f "$f"
  done
  for d in "${_BG_DIRS[@]+"${_BG_DIRS[@]}"}"; do
    rm -rf "$d"
  done
}
trap cleanup_bg EXIT
quantap_load_sampler_start $$
if [[ -n "${QUANTAP_LOAD_SAMPLER_PID:-}" ]]; then
  _BG_PIDS+=("$QUANTAP_LOAD_SAMPLER_PID")
  _BG_FILES+=("$QUANTAP_LOAD_FILE" "$QUANTAP_LOAD_FILE.s" "$QUANTAP_LOAD_FILE.s.tmp" "$QUANTAP_LOAD_FILE.tmp")
fi
echo "test-load: $(quantap_ncpu) cores ($(sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || echo ?) performance + $(sysctl -n hw.perflevel1.physicalcpu 2>/dev/null || echo ?) efficiency), $(quantap_mem_avail_mb) MB free, sampling outside load over ${QUANTAP_TEST_LOAD_WINDOW_SEC}s"

# Free memory one job needs, in MB (clang++ with sanitizers, swift-frontend,
# clang-tidy). The measured peak for tidy is about 400 MB.
QUANTAP_XCODE_MB_PER_JOB="${QUANTAP_XCODE_MB_PER_JOB:-2048}"
QUANTAP_LINT_MB_PER_JOB="${QUANTAP_LINT_MB_PER_JOB:-1024}"
# Deny-list for TSan (289/301 belts run; 3 perf-budget deadline belts skipped under QUANTAP_NATIVE_DEADLINE_PHASE=skip).
QUANTAP_NATIVE_TSAN_EXCLUDE='CBridgeBoundaryFuzzTests|DSPQuantizer|UpsamplerDesignFitPolicyTests|AnalyserTimingAlignPolicyTests'

FAIL_FAST=1
if [[ "${QUANTAP_TEST_FAIL_FAST:-1}" == "0" ]]; then
  FAIL_FAST=0
fi
OVERLAP_CXX=1
if [[ "${QUANTAP_TEST_OVERLAP_CXX:-1}" == "0" ]]; then
  OVERLAP_CXX=0
fi
SKIP_XCTEST=0
if [[ "${QUANTAP_TEST_SKIP_XCTEST:-0}" == "1" ]]; then
  SKIP_XCTEST=1
fi

STAGE_RESULTS=()
STAGE_FAILED=0

print_summary() {
  echo ""
  echo "======== test.sh stage summary ========"
  for line in "${STAGE_RESULTS[@]}"; do
    echo "  $line"
  done
}

fail_fast_exit() {
  if [[ "$FAIL_FAST" -eq 1 && "$STAGE_FAILED" -ne 0 ]]; then
    print_summary
    exit 1
  fi
}

stage_verbose() {
  [[ "${QUANTAP_TEST_VERBOSE:-0}" == "1" ]]
}

run_progress_stage() {
  local weight="$1"
  local label="$2"
  local name="$3"
  shift 3
  ci_progress_start "$weight" "$label"
  local t0 t1 log st
  log="$(mktemp "${TMPDIR:-/tmp}/quantap-stage.XXXXXX")"
  t0="$(date +%s)"
  set +e
  if stage_verbose; then
    "$@" 2>&1 | tee "$log"
    st=${PIPESTATUS[0]}
  else
    "$@" >"$log" 2>&1
    st=$?
  fi
  set -u
  t1="$(date +%s)"
  local elapsed=$((t1 - t0))
  if [[ "$st" -ne 0 ]]; then
    STAGE_FAILED=1
    STAGE_RESULTS+=("$name: FAILED (exit $st, ${elapsed}s)")
    echo "---- $name: FAILED (exit $st, ${elapsed}s) ----" >&2
    cat "$log" >&2
    ci_progress_done "$weight" "FAIL" "$elapsed" "$label" "exit ${st}"
  else
    STAGE_RESULTS+=("$name: ok (${elapsed}s)")
    grep -E '^test-load:' "$log" || true
    echo "---- $name: ok (${elapsed}s) ----"
    ci_progress_done "$weight" "PASS" "$elapsed" "$label"
  fi
  rm -f "$log"
  fail_fast_exit
}

_stages=(
  "test-load-schedule ./scripts/test-load-schedule.sh --self-test"
  "check-privacy-preflight python3 scripts/check-privacy-preflight.py"
  "check-adhoc-signing python3 scripts/check-adhoc-signing.py"
  "check-naming python3 scripts/check-naming.py"
  "check-previous-product-name python3 scripts/check-previous-product-name.py"
  "check-unused-parameters python3 scripts/check-unused-parameters.py"
  "check-swift-warnings-as-errors python3 scripts/check-swift-warnings-as-errors.py"
  "check-host-duty-opcodes python3 scripts/check-host-duty-opcodes.py"
  "check-swift-c-calls python3 scripts/check-swift-c-calls.py"
  "check-swift-c-bridge-audit python3 scripts/gen-swift-c-bridge.py --check"
  "check-c-bridge-fuzz-gen python3 scripts/gen-c-bridge-fuzz.py --check"
  "check-cxx-dead-exports python3 scripts/cxx-dead-code-report.py --fail-on-totally-unused"
  "check-scripts-lint ./scripts/check-scripts-lint.sh"
  "check-no-source-grep-tests python3 scripts/check-no-source-grep-tests.py"
)
if [[ -n "${FILESPLIT_BASE:-}" ]]; then
  _stages+=("check-filesplit-caps python3 scripts/check-filesplit-caps.py --base $FILESPLIT_BASE")
else
  _stages+=("check-filesplit-caps python3 scripts/check-filesplit-caps.py")
fi
_stages+=(
  "check-no-partn-peels python3 scripts/check-no-partn-peels.py"
  "check-no-intermediate-swift-peel python3 scripts/check-no-intermediate-swift-peel.py"
  "check-xcode-target-membership python3 scripts/check-xcode-target-membership.py"
  "check-swift-hal-bypass python3 scripts/check-swift-hal-bypass.py"
  "check-no-spectrum-hop-gather-swift python3 scripts/check-no-spectrum-hop-gather-swift.py"
  "check-analyser-leftovers-gone python3 scripts/check-analyser-leftovers-gone.py"
  "check-testing-inventory python3 scripts/check-testing-inventory.py"
  "check-localization python3 scripts/check-localization.py"
  "check-fanout-live-pack-wipe-barrier python3 scripts/check-fanout-live-pack-wipe-barrier.py"
  "check-spectrum-ring-publish-no-writer-lock python3 scripts/check-spectrum-ring-publish-no-writer-lock.py"
  "check-nslock-off-rt-paths python3 scripts/check-nslock-off-rt-paths.py"
  "check-dsp-pipeline-access python3 scripts/check-dsp-pipeline-access.py"
  "check-signed-cap-casts python3 scripts/check-signed-cap-casts.py"
  "check-detached-task-hygiene python3 scripts/check-detached-task-hygiene.py"
  "check-swift-concurrency-escapes python3 scripts/check-swift-concurrency-escapes.py"
  "check-native-pointer-identity python3 scripts/check-native-pointer-identity.py"
  "check-session-ownership python3 scripts/check-session-ownership.py"
  "check-source-boundary python3 scripts/check-source-boundary.py"
  "check-rt-contract python3 scripts/check-rt-contract.py"
  "check-integer-after-tap python3 scripts/check-integer-after-tap.py"
  "check-swift-style env QUANTAP_FORMAT_CHECK_ONLY=1 ./scripts/check-swift-style.sh"
  "build-native-modules ./scripts/build-native-modules.sh"
)

XCTEST_ONLY=0
if [[ "${QUANTAP_TEST_XCTEST_ONLY:-0}" == "1" ]]; then
  XCTEST_ONLY=1
  _stages=()
fi

if ! ci_progress_is_managed; then
  if [[ "$XCTEST_ONLY" -eq 1 ]]; then
    ci_progress_init 1 100
  elif [[ "$SKIP_XCTEST" -eq 1 ]]; then
    ci_progress_init 7 100
  elif [[ "$OVERLAP_CXX" -eq 1 ]]; then
    ci_progress_init 8 89
  else
    ci_progress_init 8 100
  fi
fi

if [[ "${#_stages[@]}" -gt 0 ]]; then
  _prelude_weight=5
  if [[ "$SKIP_XCTEST" -eq 1 ]]; then
    _prelude_weight=8
  fi
  ci_progress_start "$_prelude_weight" "Prelude checks & native modules (${#_stages[@]} checks)"
  _prelude_t0="$(date +%s)"
  _prelude_failed_names=()
  _p_dir="$(mktemp -d "${TMPDIR:-/tmp}/quantap-prelude.XXXXXX")"
  _BG_DIRS+=("$_p_dir")
  _p_pids=()
  _p_names=()
  _p_idx=0
  for _entry in "${_stages[@]}"; do
    _name="${_entry%% *}"
    _cmd="${_entry#* }"
    _p_names+=("$_name")
    _plog="$_p_dir/${_p_idx}.log"
    _pmeta="$_p_dir/${_p_idx}.meta"
    (
      _t0="$(date +%s)"
      set +e
      # shellcheck disable=SC2086
      $_cmd >"$_plog" 2>&1
      _st=$?
      _t1="$(date +%s)"
      printf '%d %d\n' "$_st" "$((_t1 - _t0))" >"$_pmeta"
    ) 3>&- &
    _p_pids+=("$!")
    _BG_PIDS+=("$!")
    _p_idx=$((_p_idx + 1))
  done
  for _pid in "${_p_pids[@]}"; do
    wait "$_pid" 2>/dev/null || true
    untrack_bg_pid "$_pid"
  done
  for (( _i = 0; _i < ${#_p_names[@]}; _i++ )); do
    _name="${_p_names[$_i]}"
    _plog="$_p_dir/${_i}.log"
    _pmeta="$_p_dir/${_i}.meta"
    _st=1
    _elapsed=0
    if [[ -f "$_pmeta" ]]; then
      read -r _st _elapsed <"$_pmeta"
    fi
    if [[ "$_st" -ne 0 ]]; then
      STAGE_FAILED=1
      _prelude_failed_names+=("$_name")
      STAGE_RESULTS+=("$_name: FAILED (exit $_st, ${_elapsed}s)")
      echo "---- $_name: FAILED (exit $_st, ${_elapsed}s) ----" >&2
      cat "$_plog" >&2
    else
      STAGE_RESULTS+=("$_name: ok (${_elapsed}s)")
      if stage_verbose; then
        cat "$_plog"
      fi
      echo "---- $_name: ok (${_elapsed}s) ----"
    fi
  done
  rm -rf "$_p_dir"
  _prelude_elapsed=$(($(date +%s) - _prelude_t0))
  if [[ "${#_prelude_failed_names[@]}" -gt 0 ]]; then
    ci_progress_done "$_prelude_weight" "FAIL" "$_prelude_elapsed" "Prelude checks & native modules" "failed: ${_prelude_failed_names[*]}"
  else
    ci_progress_done "$_prelude_weight" "PASS" "$_prelude_elapsed" "Prelude checks & native modules" "${#_stages[@]} checks"
  fi
  fail_fast_exit
fi

xcodebuild_common_args() {
  # Shared destination / signing flags. The action is passed separately so
  # compile (`build-for-testing`) never shares RAM with clang-tidy.
  DESTINATION="${DESTINATION:-platform=macOS,arch=arm64}"
  # Persist under build/ so incremental compiles survive TMPDIR cleanup.
  DERIVED_DATA="${DERIVED_DATA:-$PWD/build/DerivedData-ci}"
  mkdir -p "$DERIVED_DATA"
  printf '%s\n' \
    -project Quantap.xcodeproj \
    -scheme Quantap \
    -destination "$DESTINATION" \
    -derivedDataPath "$DERIVED_DATA" \
    CODE_SIGN_IDENTITY="-" \
    CODE_SIGNING_REQUIRED=NO \
    CODE_SIGNING_ALLOWED=NO \
    QUANTAP_HOLD_REVISION=YES
}

run_xcodebuild_action() {
  local action="$1"
  local name="$2"
  local -a args
  args=("$action")
  # xcodebuild_common_args runs in a process-substitution subshell, so bind
  # DERIVED_DATA here before reading the arg list (set -u).
  DERIVED_DATA="${DERIVED_DATA:-$PWD/build/DerivedData-ci}"
  mkdir -p "$DERIVED_DATA"
  while IFS= read -r line; do
    args+=("$line")
  done < <(xcodebuild_common_args)
  if [[ "$action" != "build-for-testing" ]]; then
    RESULT_BUNDLE="${RESULT_BUNDLE:-${TMPDIR:-/tmp}/QuantapTests.xcresult}"
    rm -rf "$RESULT_BUNDLE"
    args+=(-parallel-testing-enabled NO -resultBundlePath "$RESULT_BUNDLE")
  fi
  local xjobs="${QUANTAP_XCODEBUILD_JOBS:-}"
  if [[ -z "$xjobs" ]]; then
    if quantap_wait_for_stage 1 "xcodebuild ${action}"; then
      xjobs="$(quantap_jobs_for "$QUANTAP_XCODE_MB_PER_JOB")"
    else
      xjobs=1
    fi
  fi
  if [[ "$xjobs" -lt 1 ]]; then
    xjobs=1
  fi
  args+=(-jobs "$xjobs")
  echo "---- ${name}: xcodebuild -jobs ${xjobs} ($(quantap_load_describe)) ----"

  local t0 t1
  t0="$(date +%s)"
  local log="${DERIVED_DATA}/xcodebuild-${action}.log"
  set +e
  if stage_verbose; then
    if [[ "$action" != "build-for-testing" ]]; then
      TEST_RUNNER_MallocScribble=1 TEST_RUNNER_MallocPreScribble=1 xcodebuild "${args[@]}" 2>&1 | tee "$log"
    else
      xcodebuild "${args[@]}" 2>&1 | tee "$log"
    fi
    local status=${PIPESTATUS[0]}
  else
    if [[ "$action" != "build-for-testing" ]]; then
      TEST_RUNNER_MallocScribble=1 TEST_RUNNER_MallocPreScribble=1 xcodebuild "${args[@]}" >"$log" 2>&1
    else
      xcodebuild "${args[@]}" >"$log" 2>&1
    fi
    local status=$?
  fi
  set -u
  t1="$(date +%s)"
  local elapsed=$((t1 - t0))

  # Some Swift diagnostic groups are not escalated by -warnings-as-errors.
  if [[ "$status" -eq 0 && -f "$log" ]]; then
    local swift_warnings
    swift_warnings="$(grep -E '\.swift:[0-9]+:[0-9]+: warning:' "$log" || true)"
    if [[ -n "$swift_warnings" ]]; then
      status=1
      echo "---- $name: Swift compiler warnings are treated as errors ----" >&2
      echo "$swift_warnings" >&2
    fi
  fi

  # SwiftGeneratePch can fail without failing xcodebuild (for example #pragma once
  # in the bridging header), so its error lines in the log fail the stage.
  if [[ "$status" -eq 0 && -f "$log" ]]; then
    local pch_errors
    pch_errors="$(grep -E 'error: #pragma once in main file|emitted errors but did not return a nonzero exit code' "$log" || true)"
    if [[ -n "$pch_errors" ]]; then
      status=1
      echo "---- $name: compiler errors that xcodebuild did not report as a failure ----" >&2
      echo "$pch_errors" >&2
    fi
  fi

  _LAST_XCODE_STATUS="$status"
  _LAST_XCODE_ELAPSED="$elapsed"
  _LAST_XCODE_DETAIL=""
  if [[ "$status" -ne 0 ]]; then
    STAGE_FAILED=1
    STAGE_RESULTS+=("$name: FAILED (exit $status, ${elapsed}s)")
    echo "---- $name: FAILED (exit $status, ${elapsed}s) ----" >&2
    if [[ -f "$log" ]]; then
      grep -E 'error:|fatal error:|TEST FAILED|Failing tests:|failed \(' "$log" | tail -n 80 >&2 || true
      echo "---- $name: log tail ($log) ----" >&2
      tail -n 40 "$log" >&2
    fi
    if [[ "$action" != "build-for-testing" && -d "${RESULT_BUNDLE:-}" ]]; then
      echo "---- xcresult test-results ($RESULT_BUNDLE) ----"
      {
        xcrun xcresulttool get test-results tests --path "$RESULT_BUNDLE" 2>/dev/null \
          || xcrun xcresulttool get --legacy --format json --path "$RESULT_BUNDLE" 2>/dev/null \
          || true
      } | head -c 200000
    fi
  else
    STAGE_RESULTS+=("$name: ok (${elapsed}s)")
    echo "---- $name: ok (${elapsed}s) ----"
    if [[ -f "$log" ]]; then
      local passed st_count
      passed="$(grep -E 'Executed [0-9]+ tests, with 0 failures' "$log" | tail -1 || true)"
      st_count="$(awk '/Test run with [0-9]+ tests.* passed/ { for (i = 1; i <= NF; i++) if ($i == "with" && $(i+1) ~ /^[0-9]+$/) s += $(i+1) } END { print s + 0 }' "$log" 2>/dev/null || echo 0)"
      if [[ "$st_count" -gt 0 ]]; then
        _LAST_XCODE_DETAIL="${st_count} tests passed"
      elif [[ -n "$passed" && "$passed" != *"Executed 0 tests"* ]]; then
        _LAST_XCODE_DETAIL="${passed#"${passed%%[![:space:]]*}"}"
      fi
      if [[ -n "$passed" ]]; then
        echo "  ${passed#"${passed%%[![:space:]]*}"}"
      fi
    fi
  fi
  return "$status"
}

cap_overlap_jobs() {
  # Kept for QUANTAP_TEST_OVERLAP_CXX experiments. The default path starts
  # cxx-style earlier (with native/build) so xcodebuild test needs no reserve.
  # If style must overlap XCTest again, leave two cores for xcodebuild + host.
  local free_jobs mem_jobs jobs
  free_jobs=$(($(quantap_compile_jobs) - 2))
  if [[ "$free_jobs" -lt 1 ]]; then
    free_jobs=1
  fi
  mem_jobs="$(quantap_mem_jobs "$QUANTAP_LINT_MB_PER_JOB")"
  jobs="$free_jobs"
  if [[ "$jobs" -gt "$mem_jobs" ]]; then
    jobs="$mem_jobs"
  fi
  if [[ -z "${QUANTAP_CLANG_TIDY_JOBS:-}" ]]; then
    export QUANTAP_CLANG_TIDY_JOBS="$jobs"
  fi
  if [[ -z "${QUANTAP_CPPCHECK_JOBS:-}" ]]; then
    export QUANTAP_CPPCHECK_JOBS="$jobs"
  fi
  quantap_report_width "overlap lint" "tidy ${QUANTAP_CLANG_TIDY_JOBS} jobs, cppcheck ${QUANTAP_CPPCHECK_JOBS} jobs"
}

native_fail_fast_if_done() {
  local weight="${1:-7}"
  local label="${2:-Native C++ tests}"
  if [[ ! -f "${_native_meta:-}" ]]; then
    return 0
  fi
  read -r _native_status _native_elapsed <"$_native_meta"
  if [[ "$_native_status" -eq 0 || "$FAIL_FAST" -ne 1 ]]; then
    return 0
  fi
  echo "---- run-native-cpp-tests (background log) ----" >&2
  cat "$_native_log" >&2 || true
  STAGE_FAILED=1
  STAGE_RESULTS+=("run-native-cpp-tests: FAILED (exit ${_native_status}, ${_native_elapsed}s)")
  echo "---- run-native-cpp-tests: FAILED (exit ${_native_status}, ${_native_elapsed}s) ----" >&2
  ci_progress_done "$weight" "FAIL" "${_native_elapsed}" "$label" "exit ${_native_status}"
  rm -f "$_native_log" "$_native_meta"
  fail_fast_exit
}

require_homebrew_llvm() {
  local stage="$1"
  local llvm_prefix=""
  llvm_prefix="$(brew --prefix llvm 2>/dev/null || true)"
  if [[ -n "$llvm_prefix" && -x "$llvm_prefix/bin/clang++" ]]; then
    return 0
  fi
  if [[ -n "${CI:-}${GITHUB_ACTIONS:-}" ]] && command -v brew >/dev/null 2>&1; then
    echo "$stage: installing llvm via Homebrew (CI)"
    brew install llvm
    llvm_prefix="$(brew --prefix llvm 2>/dev/null || true)"
    if [[ -n "$llvm_prefix" && -x "$llvm_prefix/bin/clang++" ]]; then
      return 0
    fi
  fi
  STAGE_FAILED=1
  STAGE_RESULTS+=("$stage: FAILED (Homebrew llvm not installed)")
  echo "---- $stage: FAILED (Homebrew llvm not installed) ----" >&2
  return 1
}

run_rtsan_stage() {
  local weight="${1:-11}"
  if require_homebrew_llvm run-native-cpp-rtsan-tests; then
    run_progress_stage "$weight" "Native C++ RTSan" run-native-cpp-rtsan-tests \
      env QUANTAP_NATIVE_RTSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip ./scripts/run-native-cpp-tests.sh
  else
    ci_progress_start "$weight" "Native C++ RTSan"
    ci_progress_done "$weight" "FAIL" 0 "Native C++ RTSan" "Homebrew llvm missing"
    fail_fast_exit
  fi
}

run_fuzz_parsers_stage() {
  local weight="${1:-5}"
  if require_homebrew_llvm fuzz-parsers-smoke; then
    run_progress_stage "$weight" "Parser fuzz smoke" fuzz-parsers-smoke \
      ./scripts/fuzz-parsers.sh "${QUANTAP_FUZZ_SECONDS:-5}"
  else
    ci_progress_start "$weight" "Parser fuzz smoke"
    ci_progress_done "$weight" "FAIL" 0 "Parser fuzz smoke" "Homebrew llvm missing"
    fail_fast_exit
  fi
}

if [[ "$XCTEST_ONLY" -eq 1 ]]; then
  ci_progress_start 100 "Xcode XCTest suite"
  run_xcodebuild_action test "xcodebuild test" || true
  if [[ "$_LAST_XCODE_STATUS" -eq 0 ]]; then
    ci_progress_done 100 "PASS" "$_LAST_XCODE_ELAPSED" "Xcode XCTest suite" "$_LAST_XCODE_DETAIL"
  else
    ci_progress_done 100 "FAIL" "$_LAST_XCODE_ELAPSED" "Xcode XCTest suite" "exit ${_LAST_XCODE_STATUS}"
  fi
elif [[ "$SKIP_XCTEST" -eq 1 ]]; then
  run_progress_stage 18 "Native C++ tests" run-native-cpp-tests ./scripts/run-native-cpp-tests.sh
  run_progress_stage 18 "Native C++ ASan" run-native-cpp-asan-tests env QUANTAP_NATIVE_ASAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip ./scripts/run-native-cpp-tests.sh
  run_progress_stage 20 "Native C++ TSan" run-native-cpp-tsan-tests env QUANTAP_NATIVE_TSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip QUANTAP_NATIVE_TEST_EXCLUDE="$QUANTAP_NATIVE_TSAN_EXCLUDE" ./scripts/run-native-cpp-tests.sh
  run_rtsan_stage 15
  run_fuzz_parsers_stage 6
  run_progress_stage 15 "C++ style (clang-format, clang-tidy, cppcheck)" check-cxx-style ./scripts/check-cxx-style.sh
elif [[ "$OVERLAP_CXX" -eq 1 ]]; then
  run_progress_stage 5 "Native C++ test build" build-native-cpp-tests env QUANTAP_NATIVE_BUILD_ONLY=1 ./scripts/run-native-cpp-tests.sh
  # Overlap ASan and RTSan (both non-deadline) on half the sanitizer budget each.
  ci_progress_start 14 "Native C++ ASan + RTSan"
  _san_pair_t0="$(date +%s)"
  _san_total="$(quantap_sanitizer_run_width 8)"
  _san_pair=$((_san_total / 2))
  if [[ "$_san_pair" -lt 1 ]]; then
    _san_pair=1
  elif [[ "$_san_pair" -gt 4 ]]; then
    _san_pair=4
  fi
  _san_compile_total="$(quantap_jobs_for 1536)"
  _san_compile_pair=$((_san_compile_total / 2))
  if [[ "$_san_compile_pair" -lt 1 ]]; then
    _san_compile_pair=1
  fi
  _asan_tmp="$(mktemp -d "${TMPDIR:-/tmp}/quantap-asan-tmp.XXXXXX")"
  _rtsan_tmp="$(mktemp -d "${TMPDIR:-/tmp}/quantap-rtsan-tmp.XXXXXX")"
  _BG_DIRS+=("$_asan_tmp" "$_rtsan_tmp")
  _asan_log="${TMPDIR:-/tmp}/quantap-asan-$$.log"
  _asan_meta="${TMPDIR:-/tmp}/quantap-asan-meta-$$.txt"
  _rtsan_log="${TMPDIR:-/tmp}/quantap-rtsan-$$.log"
  _rtsan_meta="${TMPDIR:-/tmp}/quantap-rtsan-meta-$$.txt"
  echo "---- run-native-cpp-asan-tests + run-native-cpp-rtsan-tests: ${_san_pair} shards each (${_san_compile_pair} compile jobs each) ----"
  set +e
  (
    _at0="$(date +%s)"
    env TMPDIR="$_asan_tmp" QUANTAP_NATIVE_ASAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip \
      QUANTAP_TEST_RUN_WIDTH="$_san_pair" QUANTAP_NATIVE_CPP_COMPILE_JOBS="$_san_compile_pair" \
      ./scripts/run-native-cpp-tests.sh >"$_asan_log" 2>&1
    _ast=$?
    _at1="$(date +%s)"
    printf '%d %d\n' "$_ast" "$((_at1 - _at0))" >"$_asan_meta"
  ) 3>&- &
  _asan_pid=$!
  _BG_PIDS+=("$_asan_pid")
  _BG_FILES+=("$_asan_log" "$_asan_meta")
  if require_homebrew_llvm run-native-cpp-rtsan-tests; then
    (
      _rt0="$(date +%s)"
      env TMPDIR="$_rtsan_tmp" QUANTAP_NATIVE_RTSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip \
        QUANTAP_TEST_RUN_WIDTH="$_san_pair" QUANTAP_NATIVE_CPP_COMPILE_JOBS="$_san_compile_pair" \
        ./scripts/run-native-cpp-tests.sh >"$_rtsan_log" 2>&1
      _rst=$?
      _rt1="$(date +%s)"
      printf '%d %d\n' "$_rst" "$((_rt1 - _rt0))" >"$_rtsan_meta"
    ) 3>&- &
    _rtsan_pid=$!
    _BG_PIDS+=("$_rtsan_pid")
    _BG_FILES+=("$_rtsan_log" "$_rtsan_meta")
  else
    _rtsan_pid=""
  fi
  set -u
  wait "$_asan_pid" 2>/dev/null || true
  untrack_bg_pid "$_asan_pid"
  if [[ -n "$_rtsan_pid" ]]; then
    wait "$_rtsan_pid" 2>/dev/null || true
    untrack_bg_pid "$_rtsan_pid"
  fi
  rm -rf "$_asan_tmp" "$_rtsan_tmp"
  _asan_st=1
  _asan_el=0
  if [[ -f "$_asan_meta" ]]; then
    read -r _asan_st _asan_el <"$_asan_meta"
  fi
  if [[ "$_asan_st" -ne 0 ]]; then
    STAGE_FAILED=1
    STAGE_RESULTS+=("run-native-cpp-asan-tests: FAILED (exit ${_asan_st}, ${_asan_el}s)")
    echo "---- run-native-cpp-asan-tests: FAILED (exit ${_asan_st}, ${_asan_el}s) ----" >&2
    cat "$_asan_log" >&2
  else
    STAGE_RESULTS+=("run-native-cpp-asan-tests: ok (${_asan_el}s)")
    grep -E '^test-load:' "$_asan_log" || true
    echo "---- run-native-cpp-asan-tests: ok (${_asan_el}s) ----"
  fi
  rm -f "$_asan_log" "$_asan_meta"
  if [[ -n "$_rtsan_pid" ]]; then
    _rtsan_st=1
    _rtsan_el=0
    if [[ -f "$_rtsan_meta" ]]; then
      read -r _rtsan_st _rtsan_el <"$_rtsan_meta"
    fi
    if [[ "$_rtsan_st" -ne 0 ]]; then
      STAGE_FAILED=1
      STAGE_RESULTS+=("run-native-cpp-rtsan-tests: FAILED (exit ${_rtsan_st}, ${_rtsan_el}s)")
      echo "---- run-native-cpp-rtsan-tests: FAILED (exit ${_rtsan_st}, ${_rtsan_el}s) ----" >&2
      cat "$_rtsan_log" >&2
    else
      STAGE_RESULTS+=("run-native-cpp-rtsan-tests: ok (${_rtsan_el}s)")
      grep -E '^test-load:' "$_rtsan_log" || true
      echo "---- run-native-cpp-rtsan-tests: ok (${_rtsan_el}s) ----"
    fi
    rm -f "$_rtsan_log" "$_rtsan_meta"
  else
    _rtsan_st=1
  fi
  _san_pair_el=$(($(date +%s) - _san_pair_t0))
  if [[ "$_asan_st" -ne 0 || "$_rtsan_st" -ne 0 ]]; then
    ci_progress_done 14 "FAIL" "$_san_pair_el" "Native C++ ASan + RTSan" "ASan=${_asan_st} RTSan=${_rtsan_st}"
  else
    ci_progress_done 14 "PASS" "$_san_pair_el" "Native C++ ASan + RTSan"
  fi
  fail_fast_exit
  run_progress_stage 11 "Native C++ TSan" run-native-cpp-tsan-tests env QUANTAP_NATIVE_TSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip QUANTAP_NATIVE_TEST_EXCLUDE="$QUANTAP_NATIVE_TSAN_EXCLUDE" ./scripts/run-native-cpp-tests.sh
  # Overlap fuzz smoke with native tests / build-for-testing / cxx-style.
  ci_progress_start 16 "Xcode build-for-testing (+ native tests, C++ style, fuzz)"
  _bft_stage_t0="$(date +%s)"
  _fuzz_log="${TMPDIR:-/tmp}/quantap-fuzz-$$.log"
  _fuzz_meta="${TMPDIR:-/tmp}/quantap-fuzz-meta-$$.txt"
  _fuzz_pid=""
  _fuzz_missing_llvm=0
  if require_homebrew_llvm fuzz-parsers-smoke; then
    set +e
    (
      _ft0="$(date +%s)"
      ./scripts/fuzz-parsers.sh "${QUANTAP_FUZZ_SECONDS:-5}" >"$_fuzz_log" 2>&1
      _fst=$?
      _ft1="$(date +%s)"
      printf '%d %d\n' "$_fst" "$((_ft1 - _ft0))" >"$_fuzz_meta"
    ) 3>&- &
    _fuzz_pid=$!
    _BG_PIDS+=("$_fuzz_pid")
    _BG_FILES+=("$_fuzz_log" "$_fuzz_meta")
    set -u
  else
    _fuzz_missing_llvm=1
  fi
  _native_status=1
  _native_elapsed=0
  _cxx_status=1
  _cxx_elapsed=0
  _shard_jobs=1
  _xcode_jobs=0
  if quantap_wait_for_stage 1 "native tests"; then
    read -r _shard_jobs _xcode_jobs <<<"$(quantap_overlap_plan)"
    _xcode_mem_jobs="$(quantap_mem_jobs "$QUANTAP_XCODE_MB_PER_JOB")"
    if [[ "$_xcode_jobs" -gt "$_xcode_mem_jobs" ]]; then
      _xcode_jobs="$_xcode_mem_jobs"
    fi
  fi
  echo "---- test-load: safe width ${QUANTAP_TEST_SAFE_WIDTH}, concurrent ${_shard_jobs}, xcodebuild build ${_xcode_jobs} (${QUANTAP_TEST_LOAD_WINDOW_SEC}s: $(quantap_load_describe)) ----"
  _native_log="${TMPDIR:-/tmp}/quantap-native-cpp-$$.log"
  _native_meta="${TMPDIR:-/tmp}/quantap-native-meta-$$.txt"
  echo "---- run-native-cpp-tests: ${_shard_jobs} shards ----"
  set +e
  (
    _nt0="$(date +%s)"
    if [[ "$_xcode_jobs" -gt 0 ]]; then
      env QUANTAP_NATIVE_SKIP_BUILD=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip \
        QUANTAP_TEST_RUN_WIDTH="$_shard_jobs" \
        ./scripts/run-native-cpp-tests.sh >"$_native_log" 2>&1
    else
      env QUANTAP_NATIVE_SKIP_BUILD=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip \
        ./scripts/run-native-cpp-tests.sh >"$_native_log" 2>&1
    fi
    _nst=$?
    _nt1="$(date +%s)"
    printf '%d %d\n' "$_nst" "$((_nt1 - _nt0))" >"$_native_meta"
  ) 3>&- &
  _native_pid=$!
  _BG_PIDS+=("$_native_pid")
  _BG_FILES+=("$_native_log" "$_native_meta")
  set -u
  # Style overlaps native tests / build-for-testing so xcodebuild test can take the machine alone.
  if [[ -z "${QUANTAP_CLANG_TIDY_JOBS:-}" || -z "${QUANTAP_CPPCHECK_JOBS:-}" ]]; then
    _style_jobs="$(quantap_jobs_for "$QUANTAP_LINT_MB_PER_JOB")"
    if [[ "$_xcode_jobs" -gt 0 ]]; then
      _style_jobs=$((_style_jobs / 2))
      if [[ "$_style_jobs" -lt 1 ]]; then _style_jobs=1; fi
    fi
    if [[ -z "${QUANTAP_CLANG_TIDY_JOBS:-}" ]]; then
      export QUANTAP_CLANG_TIDY_JOBS="$_style_jobs"
    fi
    if [[ -z "${QUANTAP_CPPCHECK_JOBS:-}" ]]; then
      export QUANTAP_CPPCHECK_JOBS="$_style_jobs"
    fi
  fi
  quantap_report_width "early cxx-style" "tidy ${QUANTAP_CLANG_TIDY_JOBS} jobs, cppcheck ${QUANTAP_CPPCHECK_JOBS} jobs (overlaps native/build; xcodebuild test runs alone)"
  echo "---- check-cxx-style: overlapping native tests / build-for-testing (${QUANTAP_CLANG_TIDY_JOBS} tidy jobs, ${QUANTAP_CPPCHECK_JOBS} cppcheck jobs) ----"
  _cxx_log="${TMPDIR:-/tmp}/quantap-cxx-style-$$.log"
  _cxx_meta="${TMPDIR:-/tmp}/quantap-cxx-meta-$$.txt"
  set +e
  (
    _ct0="$(date +%s)"
    env QUANTAP_FORMAT_CHECK_ONLY=1 ./scripts/check-cxx-style.sh >"$_cxx_log" 2>&1
    _cst=$?
    _ct1="$(date +%s)"
    printf '%d %d\n' "$_cst" "$((_ct1 - _ct0))" >"$_cxx_meta"
  ) 3>&- &
  _cxx_pid=$!
  _BG_PIDS+=("$_cxx_pid")
  _BG_FILES+=("$_cxx_log" "$_cxx_meta")
  set -u
  _bft_st=0
  if [[ "$_xcode_jobs" -gt 0 ]]; then
    QUANTAP_XCODEBUILD_JOBS="$_xcode_jobs" run_xcodebuild_action build-for-testing "xcodebuild build-for-testing" || true
    _bft_st="$_LAST_XCODE_STATUS"
    if [[ "$_bft_st" -ne 0 ]]; then
      ci_progress_done 16 "FAIL" "$(($(date +%s) - _bft_stage_t0))" "Xcode build-for-testing" "exit ${_bft_st}"
    else
      ci_progress_done 16 "PASS" "$(($(date +%s) - _bft_stage_t0))" "Xcode build-for-testing"
    fi
    if [[ "$_bft_st" -ne 0 && "$FAIL_FAST" -eq 1 ]]; then
      kill_bg_tree "$_native_pid"
      kill_bg_tree "$_cxx_pid"
      if [[ -n "${_fuzz_pid:-}" ]]; then kill_bg_tree "$_fuzz_pid"; fi
      wait "$_native_pid" 2>/dev/null || true
      untrack_bg_pid "$_native_pid"
      wait "$_cxx_pid" 2>/dev/null || true
      untrack_bg_pid "$_cxx_pid"
      if [[ -n "${_fuzz_pid:-}" ]]; then
        wait "$_fuzz_pid" 2>/dev/null || true
        untrack_bg_pid "$_fuzz_pid"
      fi
      rm -f "$_native_log" "$_native_meta" "$_cxx_log" "$_cxx_meta" "$_fuzz_log" "$_fuzz_meta"
      fail_fast_exit
    fi
  else
    wait "$_native_pid" 2>/dev/null || true
    untrack_bg_pid "$_native_pid"
    native_fail_fast_if_done 16 "Xcode build-for-testing (+ native tests)"
    run_xcodebuild_action build-for-testing "xcodebuild build-for-testing" || true
    _bft_st="$_LAST_XCODE_STATUS"
    if [[ "$_bft_st" -ne 0 ]]; then
      ci_progress_done 16 "FAIL" "$(($(date +%s) - _bft_stage_t0))" "Xcode build-for-testing" "exit ${_bft_st}"
    else
      ci_progress_done 16 "PASS" "$(($(date +%s) - _bft_stage_t0))" "Xcode build-for-testing"
    fi
    if [[ "$_bft_st" -ne 0 && "$FAIL_FAST" -eq 1 ]]; then
      kill_bg_tree "$_cxx_pid"
      if [[ -n "${_fuzz_pid:-}" ]]; then kill_bg_tree "$_fuzz_pid"; fi
      wait "$_cxx_pid" 2>/dev/null || true
      untrack_bg_pid "$_cxx_pid"
      if [[ -n "${_fuzz_pid:-}" ]]; then
        wait "$_fuzz_pid" 2>/dev/null || true
        untrack_bg_pid "$_fuzz_pid"
      fi
      rm -f "$_cxx_log" "$_cxx_meta" "$_fuzz_log" "$_fuzz_meta"
      fail_fast_exit
    fi
  fi
  ci_progress_start 7 "Native C++ tests + C++ style + fuzz"
  _join_t0="$(date +%s)"
  _fuzz_st="$_fuzz_missing_llvm"
  wait "$_native_pid" 2>/dev/null || true
  untrack_bg_pid "$_native_pid"
  native_fail_fast_if_done 7 "Native C++ tests + C++ style + fuzz"
  wait "$_cxx_pid" 2>/dev/null || true
  untrack_bg_pid "$_cxx_pid"
  if [[ -f "$_cxx_meta" ]]; then
    read -r _cxx_status _cxx_elapsed <"$_cxx_meta"
  fi
  rm -f "$_cxx_meta"
  if [[ "$_cxx_status" -ne 0 || "${QUANTAP_TEST_VERBOSE:-0}" == "1" ]]; then
    echo "---- check-cxx-style (background log) ----" >&2
    if [[ -f "$_cxx_log" ]]; then cat "$_cxx_log" >&2; fi
  fi
  rm -f "$_cxx_log"
  if [[ "$_cxx_status" -ne 0 ]]; then
    STAGE_FAILED=1
    STAGE_RESULTS+=("check-cxx-style: FAILED (exit ${_cxx_status}, ${_cxx_elapsed}s)")
    echo "---- check-cxx-style: FAILED (exit ${_cxx_status}, ${_cxx_elapsed}s) ----" >&2
  else
    STAGE_RESULTS+=("check-cxx-style: ok (${_cxx_elapsed}s)")
    echo "---- check-cxx-style: ok (${_cxx_elapsed}s) ----"
  fi
  if [[ -n "${_fuzz_pid:-}" ]]; then
    wait "$_fuzz_pid" 2>/dev/null || true
    untrack_bg_pid "$_fuzz_pid"
    _fuzz_st=1
    _fuzz_el=0
    if [[ -f "$_fuzz_meta" ]]; then
      read -r _fuzz_st _fuzz_el <"$_fuzz_meta"
    fi
    if [[ "$_fuzz_st" -ne 0 ]]; then
      STAGE_FAILED=1
      STAGE_RESULTS+=("fuzz-parsers-smoke: FAILED (exit ${_fuzz_st}, ${_fuzz_el}s)")
      echo "---- fuzz-parsers-smoke: FAILED (exit ${_fuzz_st}, ${_fuzz_el}s) ----" >&2
      if [[ -f "$_fuzz_log" ]]; then cat "$_fuzz_log" >&2; fi
    else
      STAGE_RESULTS+=("fuzz-parsers-smoke: ok (${_fuzz_el}s)")
      echo "---- fuzz-parsers-smoke: ok (${_fuzz_el}s) ----"
    fi
    rm -f "$_fuzz_log" "$_fuzz_meta"
  fi
  if [[ -f "$_native_meta" ]]; then
    read -r _native_status _native_elapsed <"$_native_meta"
  fi
  rm -f "$_native_meta"
  if [[ "$_native_status" -ne 0 || "${QUANTAP_TEST_VERBOSE:-0}" == "1" ]]; then
    echo "---- run-native-cpp-tests (background log) ----" >&2
    if [[ -f "$_native_log" ]]; then cat "$_native_log" >&2; fi
  fi
  rm -f "$_native_log"
  if [[ "$_native_status" -ne 0 ]]; then
    STAGE_FAILED=1
    STAGE_RESULTS+=("run-native-cpp-tests: FAILED (exit ${_native_status}, ${_native_elapsed}s)")
    echo "---- run-native-cpp-tests: FAILED (exit ${_native_status}, ${_native_elapsed}s) ----" >&2
  else
    STAGE_RESULTS+=("run-native-cpp-tests: ok (${_native_elapsed}s)")
    echo "---- run-native-cpp-tests: ok (${_native_elapsed}s) ----"
  fi
  _join_el=$(($(date +%s) - _join_t0))
  if [[ "$_native_status" -ne 0 || "$_cxx_status" -ne 0 || "$_fuzz_st" -ne 0 ]]; then
    ci_progress_done 7 "FAIL" "$_join_el" "Native C++ tests + C++ style + fuzz" "native=${_native_status} style=${_cxx_status} fuzz=${_fuzz_st}"
  else
    ci_progress_done 7 "PASS" "$_join_el" "Native C++ tests + C++ style + fuzz"
  fi
  fail_fast_exit
  set -u
  if [[ "$_bft_st" -eq 0 ]]; then
    ci_progress_start 25 "Xcode XCTest suite"
    quantap_wait_for_stage 1 "xcodebuild test" || true
    _xcode_test_jobs="$(quantap_jobs_for "$QUANTAP_XCODE_MB_PER_JOB")"
    if [[ "$_xcode_test_jobs" -lt 1 ]]; then
      _xcode_test_jobs=1
    fi
    quantap_report_width "xcodebuild test" "${_xcode_test_jobs} jobs (cxx-style already finished; no overlap reserve)"
    QUANTAP_XCODEBUILD_JOBS="$_xcode_test_jobs" run_xcodebuild_action test-without-building "xcodebuild test" || true
    if [[ "$_LAST_XCODE_STATUS" -eq 0 ]]; then
      ci_progress_done 25 "PASS" "$_LAST_XCODE_ELAPSED" "Xcode XCTest suite" "$_LAST_XCODE_DETAIL"
    else
      ci_progress_done 25 "FAIL" "$_LAST_XCODE_ELAPSED" "Xcode XCTest suite" "exit ${_LAST_XCODE_STATUS}"
    fi
    fail_fast_exit
  else
    ci_progress_done 25 "SKIPPED" 0 "Xcode XCTest suite" "build-for-testing failed"
  fi
  ci_progress_start 6 "Native C++ deadline tests"
  echo "---- run-native-deadline-tests: after the other stages ----"
  _dt0="$(date +%s)"
  set +e
  QUANTAP_NATIVE_SKIP_BUILD=1 QUANTAP_NATIVE_DEADLINE_PHASE=only ./scripts/run-native-cpp-tests.sh
  _dst=$?
  set -u
  _dt1="$(date +%s)"
  _dt_el=$((_dt1 - _dt0))
  if [[ "$_dst" -ne 0 ]]; then
    STAGE_FAILED=1
    STAGE_RESULTS+=("run-native-deadline-tests: FAILED (exit ${_dst}, ${_dt_el}s)")
    echo "---- run-native-deadline-tests: FAILED (exit ${_dst}, ${_dt_el}s) ----" >&2
    ci_progress_done 6 "FAIL" "$_dt_el" "Native C++ deadline tests" "exit ${_dst}"
  else
    STAGE_RESULTS+=("run-native-deadline-tests: ok (${_dt_el}s)")
    echo "---- run-native-deadline-tests: ok (${_dt_el}s) ----"
    ci_progress_done 6 "PASS" "$_dt_el" "Native C++ deadline tests"
  fi
else
  run_progress_stage 10 "C++ style (clang-format, clang-tidy, cppcheck)" check-cxx-style ./scripts/check-cxx-style.sh
  run_progress_stage 12 "Native C++ tests" run-native-cpp-tests ./scripts/run-native-cpp-tests.sh
  run_progress_stage 13 "Native C++ ASan" run-native-cpp-asan-tests env QUANTAP_NATIVE_ASAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip ./scripts/run-native-cpp-tests.sh
  run_progress_stage 15 "Native C++ TSan" run-native-cpp-tsan-tests env QUANTAP_NATIVE_TSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip QUANTAP_NATIVE_TEST_EXCLUDE="$QUANTAP_NATIVE_TSAN_EXCLUDE" ./scripts/run-native-cpp-tests.sh
  run_rtsan_stage 11
  run_fuzz_parsers_stage 5
  ci_progress_start 29 "Xcode XCTest suite"
  run_xcodebuild_action test "xcodebuild test" || true
  if [[ "$_LAST_XCODE_STATUS" -eq 0 ]]; then
    ci_progress_done 29 "PASS" "$_LAST_XCODE_ELAPSED" "Xcode XCTest suite" "$_LAST_XCODE_DETAIL"
  else
    ci_progress_done 29 "FAIL" "$_LAST_XCODE_ELAPSED" "Xcode XCTest suite" "exit ${_LAST_XCODE_STATUS}"
  fi
  fail_fast_exit
fi

print_summary

if [[ "$STAGE_FAILED" -ne 0 ]]; then
  exit 1
fi
exit 0
