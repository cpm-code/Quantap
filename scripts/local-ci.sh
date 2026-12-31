#!/bin/bash
# Local CI: every hard gate plus the full XCTest suite, with a dated report.
#
# Hard gates run through ./scripts/test.sh so C++ style overlaps XCTest
# instead of running after it. Hard gates fail this script when the
# underlying check fails. Periphery is report-only and reuses the test
# derived data (`--skip-build`) so it does not compile Quantap again. Sonar:
# official SonarLint has no supported headless whole-project CLI without a
# SonarQube/SonarCloud server; private SonarCloud is paid — we do not invent
# that setup. If `sonar-scanner` is on PATH with a working local SonarQube,
# set QUANTAP_SONAR_SCAN=1 to attempt a scan; otherwise the report notes
# Sonar as IDE-only (SonarQube for IDE / SonarLint).
#
# Usage:
#   ./scripts/local-ci.sh
# Report:
# build/style-report/<stamp>/REPORT.md (gitignored via build/)
# Optional:
# QUANTAP_LOCAL_CI_SKIP_PERIPHERY=1 — skip periphery
# QUANTAP_LOCAL_CI_SKIP_XCTEST=1 — skip the xcodebuild test suite
# QUANTAP_SONAR_SCAN=1 — try sonar-scanner if configured
# DERIVED_DATA — xcodebuild derived data (default: build/DerivedData-ci)
set -u
cd "$(dirname "$0")/.."
ROOT="$PWD"
# shellcheck source=lib/ci-progress.sh
source "$ROOT/scripts/lib/ci-progress.sh"

stamp="$(date +%Y%m%d-%H%M%S)"
REPORT_DIR="${QUANTAP_LOCAL_CI_OUT:-$ROOT/build/style-report/$stamp}"
mkdir -p "$REPORT_DIR"
REPORT="$REPORT_DIR/REPORT.md"
SUMMARY_RC=0
CI_T0="$(date +%s)"
_PROGRESS_STATE="$REPORT_DIR/.progress.state"
trap 'rm -f "$_PROGRESS_STATE" "${_PROGRESS_STATE}.tmp"' EXIT

head_sha="$(git rev-parse HEAD 2>/dev/null || echo unknown)"
head_short="$(git rev-parse --short=8 HEAD 2>/dev/null || echo unknown)"
branch="$(git rev-parse --abbrev-ref HEAD 2>/dev/null || echo unknown)"

_test_stages=8
_test_weight=89
if [[ "${QUANTAP_TEST_XCTEST_ONLY:-0}" == "1" ]]; then
  _test_stages=1
  _test_weight=100
elif [[ -n "${QUANTAP_LOCAL_CI_SKIP_XCTEST:-}" ]]; then
  _test_stages=7
  _test_weight=100
elif [[ "${QUANTAP_TEST_OVERLAP_CXX:-1}" == "0" ]]; then
  _test_stages=8
  _test_weight=100
fi
_ci_stages="$_test_stages"
_ci_weight="$_test_weight"
if [[ -z "${QUANTAP_LOCAL_CI_SKIP_PERIPHERY:-}" ]]; then
  _ci_stages=$((_ci_stages + 2))
  _ci_weight=$((_ci_weight + 8))
fi
if [[ -z "${QUANTAP_LOCAL_CI_SKIP_CXX_DEAD_CODE:-}" ]]; then
  _ci_stages=$((_ci_stages + 1))
  _ci_weight=$((_ci_weight + 2))
fi
_ci_stages=$((_ci_stages + 1))
_ci_weight=$((_ci_weight + 1))
ci_progress_init "$_ci_stages" "$_ci_weight" "$_PROGRESS_STATE"

echo "[local-ci] Starting Full Local CI (branch ${branch} @ ${head_short} · ${_ci_stages} stages · logs: ${REPORT_DIR#"$ROOT"/})"

# One section: run a command, log output to file, record pass/fail, and emit
# crisp stage progress. Pass weight=0 for commands that emit their own stages
# via QUANTAP_PROGRESS_FD=3 (scripts/test.sh).
# Args: section_id title hard|soft weight command...
run_section() {
  local id="$1"
  local title="$2"
  local mode="$3" # hard | soft
  local weight="$4"
  shift 4
  local log="$REPORT_DIR/${id}.log"
  local rc=0
  local t0 t1 elapsed
  t0="$(date +%s)"
  {
    echo "==== ${title} ===="
    echo "cmd: $*"
    echo "started: $(date '+%Y-%m-%d %H:%M:%S %Z')"
    echo
  } >"$log"
  if [[ "$weight" -gt 0 ]]; then
    ci_progress_start "$weight" "$title"
  fi
  set +e
  if [[ "$weight" -eq 0 ]]; then
    QUANTAP_PROGRESS_FD=3 "$@" 3>&1 >>"$log" 2>&1
    rc=$?
  else
    "$@" >>"$log" 2>&1
    rc=$?
  fi
  t1="$(date +%s)"
  elapsed=$((t1 - t0))
  {
    echo
    echo "finished: $(date '+%Y-%m-%d %H:%M:%S %Z')"
    echo "exit: ${rc}"
  } >>"$log"

  local status prog_status detail=""
  if [[ "$rc" -eq 0 ]]; then
    status="PASS"
    prog_status="PASS"
  elif [[ "$mode" == soft ]]; then
    status="SOFT-FAIL (report-only)"
    prog_status="SOFT-FAIL"
    detail="exit ${rc} · ${log#"$ROOT"/}"
  else
    status="FAIL"
    prog_status="FAIL"
    detail="exit ${rc} · ${log#"$ROOT"/}"
    SUMMARY_RC=1
  fi
  SECTIONS+=("${id}|${title}|${status}|${rc}|${log}")
  if [[ "$weight" -gt 0 ]]; then
    ci_progress_done "$weight" "$prog_status" "$elapsed" "$title" "$detail"
  elif [[ "$rc" -ne 0 ]]; then
    echo "[local-ci] ${status}: ${title} (exit ${rc}) → ${log#"$ROOT"/}"
  fi
  return 0
}

SECTIONS=()

# Persist xcodebuild derived data next to the report tree so incremental
# compiles and Periphery --skip-build survive TMPDIR cleanup.
if [[ -z "${DERIVED_DATA:-}" ]]; then
  export DERIVED_DATA="$ROOT/build/DerivedData-ci"
fi
mkdir -p "$DERIVED_DATA"

# Hard gates live in scripts/test.sh (prelude, native tests, C++ style
# overlapped with XCTest). One runner, so the gate list cannot drift.
if [[ -n "${QUANTAP_LOCAL_CI_SKIP_XCTEST:-}" ]]; then
  run_section test "scripts/test.sh (hard gates, no XCTest)" hard 0 \
    env QUANTAP_TEST_SKIP_XCTEST=1 ./scripts/test.sh
else
  run_section test "scripts/test.sh (hard gates)" hard 0 \
    ./scripts/test.sh
fi
# If test.sh exited early on fail-fast, align stage numbering for post-stages.
ci_progress_sync_to "$_test_stages" "$_test_weight"

# Fold test.sh's timed stage summary into the report table.
_test_log="$REPORT_DIR/test.log"
if [[ -f "$_test_log" ]]; then
  _parsed=()
  while IFS= read -r _line; do
    _line="${_line#"${_line%%[![:space:]]*}"}"
    case "$_line" in
      *': ok ('*'s)')
        _name="${_line%%: ok (*}"
        _rest="${_line#*: ok (}"
        _secs="${_rest%s)}"
        _parsed+=("test_${_name}|${_name} (${_secs}s)|PASS|0|${_test_log}")
        ;;
      *': FAILED ('*)
        _name="${_line%%: FAILED (*}"
        _parsed+=("test_${_name}|${_name}|FAIL|1|${_test_log}")
        ;;
    esac
  done < <(awk 'f&&NF{print} /^======== test.sh stage summary/{f=1}' "$_test_log")
  if [[ "${#_parsed[@]}" -gt 0 ]]; then
    _new=()
    for row in "${SECTIONS[@]}"; do
      # Row id is the first pipe field; `[[ == ]]` treats `|` as a literal.
      if [[ "$row" == "test|"* ]]; then
        _new+=("${_parsed[@]}")
      else
        _new+=("$row")
      fi
    done
    SECTIONS=("${_new[@]}")
  fi
fi

_cxx_dc_pid=""
_cxx_dc_rc_file=""
_cxx_dc_log=""
_cxx_dc_t0=0
if [[ -z "${QUANTAP_LOCAL_CI_SKIP_PERIPHERY:-}" && -z "${QUANTAP_LOCAL_CI_SKIP_CXX_DEAD_CODE:-}" ]]; then
  export CXX_DEAD_CODE_REPORT="$REPORT_DIR/cxx-dead-code.txt"
  _cxx_dc_log="$REPORT_DIR/cxx_dead_code.log"
  _cxx_dc_rc_file="$REPORT_DIR/.cxx_dead_code.rc"
  _cxx_dc_t0="$(date +%s)"
  {
    echo "==== cxx-dead-code-report.py (report-only) ===="
    echo "cmd: python3 ./scripts/cxx-dead-code-report.py --report-only --report $CXX_DEAD_CODE_REPORT"
    echo "started: $(date '+%Y-%m-%d %H:%M:%S %Z')"
    echo
  } >"$_cxx_dc_log"
  (
    set +e
    _sub_t0="$(date +%s)"
    python3 ./scripts/cxx-dead-code-report.py --report-only --report "$CXX_DEAD_CODE_REPORT" >>"$_cxx_dc_log" 2>&1
    _rc=$?
    _sub_el=$(($(date +%s) - _sub_t0))
    {
      echo
      echo "finished: $(date '+%Y-%m-%d %H:%M:%S %Z')"
      echo "exit: ${_rc}"
    } >>"$_cxx_dc_log"
    printf '%d %d\n' "$_rc" "$_sub_el" >"$_cxx_dc_rc_file"
  ) 3>&- &
  _cxx_dc_pid=$!
fi

if [[ -n "${QUANTAP_LOCAL_CI_SKIP_PERIPHERY:-}" ]]; then
  SECTIONS+=("periphery|periphery-report.sh|SKIPPED|0|")
  echo "[local-ci] SKIPPED: periphery (QUANTAP_LOCAL_CI_SKIP_PERIPHERY=1)"
else
  export PERIPHERY_REPORT="$REPORT_DIR/periphery.txt"
  if [[ -z "${QUANTAP_LOCAL_CI_SKIP_XCTEST:-}" ]]; then
    export QUANTAP_PERIPHERY_SKIP_BUILD=1
  fi
  run_section periphery "Periphery dead-code scan" soft 7 \
    ./scripts/periphery-report.sh
  run_section periphery_baseline "Periphery baseline hard gate" hard 1 \
    python3 ./scripts/check-periphery-baseline.py --log "$PERIPHERY_REPORT"
fi

if [[ -n "${QUANTAP_LOCAL_CI_SKIP_CXX_DEAD_CODE:-}" ]]; then
  SECTIONS+=("cxx_dead_code|cxx-dead-code-report.py|SKIPPED|0|")
  echo "[local-ci] SKIPPED: cxx-dead-code (QUANTAP_LOCAL_CI_SKIP_CXX_DEAD_CODE=1)"
elif [[ -n "$_cxx_dc_pid" ]]; then
  ci_progress_start 2 "C++ dead-code report (report-only)"
  wait "$_cxx_dc_pid" 2>/dev/null || true
  _dc_el=$(($(date +%s) - _cxx_dc_t0))
  _dc_rc=1
  if [[ -f "$_cxx_dc_rc_file" ]]; then
    read -r _dc_rc _dc_sub_el <"$_cxx_dc_rc_file"
    if [[ -n "${_dc_sub_el:-}" ]]; then
      _dc_el="$_dc_sub_el"
    fi
    rm -f "$_cxx_dc_rc_file"
  fi
  _dc_status="SOFT-FAIL (report-only)"
  _dc_prog="SOFT-FAIL"
  _dc_detail="exit ${_dc_rc} · ${_cxx_dc_log#"$ROOT"/}"
  if [[ "$_dc_rc" -eq 0 ]]; then
    _dc_status="PASS"
    _dc_prog="PASS"
    _dc_detail=""
  fi
  SECTIONS+=("cxx_dead_code|cxx-dead-code-report.py (report-only)|${_dc_status}|${_dc_rc}|${_cxx_dc_log}")
  ci_progress_done 2 "$_dc_prog" "$_dc_el" "C++ dead-code report (report-only)" "$_dc_detail"
else
  export CXX_DEAD_CODE_REPORT="$REPORT_DIR/cxx-dead-code.txt"
  run_section cxx_dead_code "C++ dead-code report (report-only)" soft 2 \
    python3 ./scripts/cxx-dead-code-report.py --report-only --report "$CXX_DEAD_CODE_REPORT"
fi

ci_progress_start 1 "Sonar & CI report"
_sonar_t0="$(date +%s)"

sonar_status="IDE-only"
sonar_detail="SonarQube for IDE / SonarLint has no supported headless whole-project CLI without SonarQube or SonarCloud. Private SonarCloud is paid — not configured. Use the IDE plugin on the Mac host; this local-ci does not invent a Cloud token setup."
sonar_log="$REPORT_DIR/sonar.log"
{
  echo "==== Sonar ===="
  echo "started: $(date '+%Y-%m-%d %H:%M:%S %Z')"
  echo
  if command -v sonar-scanner >/dev/null 2>&1; then
    echo "sonar-scanner: $(command -v sonar-scanner)"
    sonar-scanner --version 2>&1 || true
    if [[ -n "${QUANTAP_SONAR_SCAN:-}" ]]; then
      if [[ -f sonar-project.properties ]] || [[ -n "${SONAR_HOST_URL:-}" ]]; then
        echo "QUANTAP_SONAR_SCAN=1 — attempting scan"
        set +e
        sonar-scanner 2>&1
        sc_rc=$?
        set -e
        echo "sonar-scanner exit: ${sc_rc}"
        if [[ "$sc_rc" -eq 0 ]]; then
          sonar_status="INCLUDED (sonar-scanner exit 0)"
          sonar_detail="sonar-scanner ran successfully (local SonarQube or configured host)."
        else
          sonar_status="ATTEMPTED-FAIL (report-only)"
          sonar_detail="sonar-scanner present but exited ${sc_rc}; treat as IDE-only until a local SonarQube is green. No paid SonarCloud setup invented."
        fi
      else
        sonar_status="SKIPPED (scanner present, no host)"
        sonar_detail="sonar-scanner on PATH but no sonar-project.properties and no SONAR_HOST_URL — skip. IDE-only."
        echo "$sonar_detail"
      fi
    else
      sonar_status="SKIPPED (IDE-only default)"
      sonar_detail="sonar-scanner on PATH but QUANTAP_SONAR_SCAN unset — default IDE-only. Set QUANTAP_SONAR_SCAN=1 plus a local SonarQube host to attempt a headless scan."
      echo "$sonar_detail"
    fi
  else
    echo "sonar-scanner: not on PATH"
    echo "$sonar_detail"
  fi
  echo
  echo "finished: $(date '+%Y-%m-%d %H:%M:%S %Z')"
} >"$sonar_log" 2>&1
SECTIONS+=("sonar|Sonar (headless)|${sonar_status}|0|${sonar_log}")

{
  echo "# Quantap local CI report"
  echo
  echo "| | |"
  echo "| --- | --- |"
  echo "| **When** | $(date '+%Y-%m-%d %H:%M:%S %Z') |"
  echo "| **HEAD** | \`${head_sha}\` (\`${head_short}\`) |"
  echo "| **Branch** | \`${branch}\` |"
  echo "| **Script** | \`scripts/local-ci.sh\` |"
  echo "| **How to run** | \`./scripts/local-ci.sh\` (after \`brew install swiftlint swiftformat clang-format cppcheck llvm\`, \`PATH=\$(brew --prefix llvm)/bin:\$PATH\`) |"
  echo "| **Report dir** | \`${REPORT_DIR#"$ROOT"/}\` |"
  echo "| **Sonar** | ${sonar_status} |"
  echo "| **Overall** | $([[ $SUMMARY_RC -eq 0 ]] && echo PASS || echo FAIL) (exit ${SUMMARY_RC}) |"
  echo
  echo "## Sonar status"
  echo
  echo "${sonar_detail}"
  echo
  echo "## Tools run"
  echo
  echo "| Section | Status | Exit | Log |"
  echo "| --- | --- | --- | --- |"
  for row in "${SECTIONS[@]}"; do
    IFS='|' read -r id title status rc log <<<"$row"
    log_rel="${log#"$ROOT"/}"
    if [[ -z "$log" ]]; then
      log_rel="—"
    fi
    echo "| ${title} | ${status} | ${rc} | \`${log_rel}\` |"
  done
  echo
  echo "## Hard gates (fail the script)"
  echo
  echo "All hard gates run through \`scripts/test.sh\`. C++ style overlaps \`xcodebuild test-without-building\` after \`build-for-testing\`. Skip XCTest with \`QUANTAP_LOCAL_CI_SKIP_XCTEST=1\`."
  echo "- Periphery scan via \`scripts/periphery-report.sh\` is enforced as a hard gate by \`scripts/check-periphery-baseline.py\` (0 / 0 warnings ceiling in \`scripts/periphery-warnings-baseline.txt\`). After a test build it uses \`--skip-build\` on \`build/DerivedData-ci\`."
  echo
  echo "## Report-only"
  echo
  echo "- C++ / C-bridge dead-code audit via \`scripts/cxx-dead-code-report.py --report-only\` (writes \`cxx-dead-code.txt\`)."
  echo "- Sonar as above (IDE-only by default)."
  echo
  echo "## Next steps"
  echo
  echo "Open each \`*.log\` under this directory for tool stdout. Fix hard FAIL sections first; then shrink soft findings (cppcheck already strict inside check-cxx-style)."
} >"$REPORT"

_sonar_el=$(($(date +%s) - _sonar_t0))
ci_progress_done 1 "PASS" "$_sonar_el" "Sonar & CI report" "Sonar: ${sonar_status}"

_ci_elapsed="$(ci_progress_fmt_elapsed "$(($(date +%s) - CI_T0))")"
_ci_verdict="PASS"
if [[ "$SUMMARY_RC" -ne 0 ]]; then
  _ci_verdict="FAIL (exit ${SUMMARY_RC})"
fi
echo "[local-ci] COMPLETE · ${_ci_verdict} · ${_ci_elapsed} · report: ${REPORT#"$ROOT"/}"
exit "$SUMMARY_RC"
