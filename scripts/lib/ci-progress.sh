#!/bin/bash
# Duration-weighted stage progress formatter for scripts/local-ci.sh and scripts/test.sh.
#
# When sourced by both local-ci.sh (parent) and test.sh (child), state is shared
# via QUANTAP_CI_PROGRESS_STATE so stage numbers (N/M), weighted percent (0-100%),
# and elapsed time (MM:SS) advance smoothly across the full CI run while detailed
# tool output stays redirected to per-stage log files.
#
# Usage (self-test):
#   ./scripts/lib/ci-progress.sh --self-test

_CI_PROG_TOTAL_STAGES="${QUANTAP_CI_TOTAL_STAGES:-0}"
_CI_PROG_TOTAL_WEIGHT="${QUANTAP_CI_TOTAL_WEIGHT:-0}"
_CI_PROG_START_EPOCH="${QUANTAP_CI_PROGRESS_START_EPOCH:-}"
_CI_PROG_FD="${QUANTAP_PROGRESS_FD:-}"
_CI_PROG_DONE_STAGES=0
_CI_PROG_DONE_WEIGHT=0

ci_progress_claim_fd() {
  if [[ -n "${QUANTAP_PROGRESS_FD:-}" ]]; then
    _CI_PROG_FD="$QUANTAP_PROGRESS_FD"
    unset QUANTAP_PROGRESS_FD
  fi
}

ci_progress_fmt_elapsed() {
  local secs="${1:-0}"
  if [[ -z "$secs" || "$secs" -lt 0 ]] 2>/dev/null; then
    secs=0
  fi
  local h=$((secs / 3600))
  local m=$(((secs % 3600) / 60))
  local s=$((secs % 60))
  if [[ "$h" -gt 0 ]]; then
    printf '%d:%02d:%02d' "$h" "$m" "$s"
  else
    printf '%02d:%02d' "$m" "$s"
  fi
}

ci_progress_pct() {
  local done_w="${1:-0}"
  local total_w="${2:-0}"
  local done_s="${3:-0}"
  local total_s="${4:-0}"
  if [[ "$total_w" -le 0 ]]; then
    if [[ "$total_s" -gt 0 && "$done_s" -ge "$total_s" ]]; then
      echo 100
    else
      echo 0
    fi
    return 0
  fi
  if [[ "$total_s" -gt 0 && "$done_s" -ge "$total_s" ]]; then
    echo 100
    return 0
  fi
  if [[ "$done_w" -le 0 ]]; then
    echo 0
    return 0
  fi
  local pct=$(((done_w * 100) / total_w))
  if [[ "$pct" -ge 100 ]]; then
    pct=99
  elif [[ "$pct" -lt 0 ]]; then
    pct=0
  fi
  echo "$pct"
}

_ci_progress_state_load() {
  local sf="${QUANTAP_CI_PROGRESS_STATE:-}"
  if [[ -n "$sf" && -r "$sf" ]]; then
    local ds="" dw=""
    if read -r ds dw <"$sf" 2>/dev/null && [[ -n "$ds" && -n "$dw" ]]; then
      _CI_PROG_DONE_STAGES="$ds"
      _CI_PROG_DONE_WEIGHT="$dw"
    fi
  fi
}

_ci_progress_state_save() {
  local sf="${QUANTAP_CI_PROGRESS_STATE:-}"
  if [[ -n "$sf" ]]; then
    printf '%d %d\n' "$_CI_PROG_DONE_STAGES" "$_CI_PROG_DONE_WEIGHT" >"${sf}.tmp" \
      && mv "${sf}.tmp" "$sf"
  fi
}

_ci_progress_emit() {
  local line="$1"
  if [[ "${QUANTAP_CI_PROGRESS_QUIET:-0}" == "1" ]]; then
    return 0
  fi
  local fd="${_CI_PROG_FD:-${QUANTAP_PROGRESS_FD:-}}"
  if [[ "$fd" == "3" ]]; then
    printf '%s\n' "$line" >&3
  else
    printf '%s\n' "$line"
  fi
}

_ci_progress_elapsed_now() {
  local now="${QUANTAP_CI_PROGRESS_NOW_EPOCH:-$(date +%s)}"
  local start="${_CI_PROG_START_EPOCH:-$now}"
  local dt=$((now - start))
  if [[ "$dt" -lt 0 ]]; then
    dt=0
  fi
  ci_progress_fmt_elapsed "$dt"
}

ci_progress_init() {
  local total_stages="$1"
  local total_weight="$2"
  local state_file="${3:-}"
  _CI_PROG_TOTAL_STAGES="$total_stages"
  _CI_PROG_TOTAL_WEIGHT="$total_weight"
  _CI_PROG_START_EPOCH="${QUANTAP_CI_PROGRESS_NOW_EPOCH:-$(date +%s)}"
  _CI_PROG_DONE_STAGES=0
  _CI_PROG_DONE_WEIGHT=0
  export QUANTAP_CI_TOTAL_STAGES="$_CI_PROG_TOTAL_STAGES"
  export QUANTAP_CI_TOTAL_WEIGHT="$_CI_PROG_TOTAL_WEIGHT"
  export QUANTAP_CI_PROGRESS_START_EPOCH="$_CI_PROG_START_EPOCH"
  if [[ -n "$state_file" ]]; then
    export QUANTAP_CI_PROGRESS_STATE="$state_file"
    _ci_progress_state_save
  fi
}

ci_progress_is_managed() {
  [[ -n "${QUANTAP_CI_PROGRESS_STATE:-}" && "${QUANTAP_CI_TOTAL_STAGES:-0}" -gt 0 ]]
}

ci_progress_sync_to() {
  local stages="$1"
  local weight="$2"
  _ci_progress_state_load
  if [[ "$_CI_PROG_DONE_STAGES" -lt "$stages" ]]; then
    _CI_PROG_DONE_STAGES="$stages"
  fi
  if [[ "$_CI_PROG_DONE_WEIGHT" -lt "$weight" ]]; then
    _CI_PROG_DONE_WEIGHT="$weight"
  fi
  _ci_progress_state_save
}

ci_progress_start() {
  local _weight="$1"
  local label="$2"
  _ci_progress_state_load
  local total_s="${QUANTAP_CI_TOTAL_STAGES:-$_CI_PROG_TOTAL_STAGES}"
  local total_w="${QUANTAP_CI_TOTAL_WEIGHT:-$_CI_PROG_TOTAL_WEIGHT}"
  local idx=$((_CI_PROG_DONE_STAGES + 1))
  if [[ "$total_s" -gt 0 && "$idx" -gt "$total_s" ]]; then
    idx="$total_s"
  fi
  local pct
  pct="$(ci_progress_pct "$_CI_PROG_DONE_WEIGHT" "$total_w" "$_CI_PROG_DONE_STAGES" "$total_s")"
  local elapsed
  elapsed="$(_ci_progress_elapsed_now)"
  local width="${#total_s}"
  local line
  if [[ "$total_s" -gt 0 ]]; then
    line="$(printf '[stage %*d/%d · %3d%% · %s] %s — starting' "$width" "$idx" "$total_s" "$pct" "$elapsed" "$label")"
  else
    line="$(printf '[stage · %s] %s — starting' "$elapsed" "$label")"
  fi
  _ci_progress_emit "$line"
}

ci_progress_done() {
  local weight="$1"
  local status="$2"
  local stage_secs="$3"
  local label="$4"
  local detail="${5:-}"
  _ci_progress_state_load
  _CI_PROG_DONE_STAGES=$((_CI_PROG_DONE_STAGES + 1))
  _CI_PROG_DONE_WEIGHT=$((_CI_PROG_DONE_WEIGHT + weight))
  _ci_progress_state_save
  local total_s="${QUANTAP_CI_TOTAL_STAGES:-$_CI_PROG_TOTAL_STAGES}"
  local total_w="${QUANTAP_CI_TOTAL_WEIGHT:-$_CI_PROG_TOTAL_WEIGHT}"
  local idx="$_CI_PROG_DONE_STAGES"
  if [[ "$total_s" -gt 0 && "$idx" -gt "$total_s" ]]; then
    idx="$total_s"
  fi
  local pct
  pct="$(ci_progress_pct "$_CI_PROG_DONE_WEIGHT" "$total_w" "$_CI_PROG_DONE_STAGES" "$total_s")"
  local elapsed
  elapsed="$(_ci_progress_elapsed_now)"
  local width="${#total_s}"
  local suffix="${stage_secs}s"
  if [[ -n "$detail" ]]; then
    suffix="${suffix} · ${detail}"
  fi
  local line
  if [[ "$total_s" -gt 0 ]]; then
    line="$(printf '[stage %*d/%d · %3d%% · %s] %s — %s (%s)' "$width" "$idx" "$total_s" "$pct" "$elapsed" "$label" "$status" "$suffix")"
  else
    line="$(printf '[stage · %s] %s — %s (%s)' "$elapsed" "$label" "$status" "$suffix")"
  fi
  _ci_progress_emit "$line"
}

ci_progress_self_test() {
  local fail=0
  local got=""
  _cp_expect() {
    local want="$1"
    shift
    got="$("$@")"
    if [[ "$got" != "$want" ]]; then
      echo "ci-progress: $* -> '${got}', want '${want}'" >&2
      fail=1
    fi
  }

  _cp_expect "00:00" ci_progress_fmt_elapsed 0
  _cp_expect "00:00" ci_progress_fmt_elapsed -5
  _cp_expect "00:45" ci_progress_fmt_elapsed 45
  _cp_expect "02:05" ci_progress_fmt_elapsed 125
  _cp_expect "1:01:05" ci_progress_fmt_elapsed 3665

  _cp_expect "0" ci_progress_pct 0 100 0 4
  _cp_expect "25" ci_progress_pct 25 100 1 4
  _cp_expect "99" ci_progress_pct 100 100 3 4
  _cp_expect "100" ci_progress_pct 100 100 4 4
  _cp_expect "100" ci_progress_pct 90 100 4 4

  local st_file out_file
  st_file="$(mktemp "${TMPDIR:-/tmp}/quantap-ci-prog-state.XXXXXX")"
  out_file="$(mktemp "${TMPDIR:-/tmp}/quantap-ci-prog-out.XXXXXX")"

  (
    unset QUANTAP_PROGRESS_FD QUANTAP_CI_PROGRESS_QUIET QUANTAP_CI_PROGRESS_STATE \
      QUANTAP_CI_TOTAL_STAGES QUANTAP_CI_TOTAL_WEIGHT QUANTAP_CI_PROGRESS_START_EPOCH
    _CI_PROG_FD=""
    export QUANTAP_CI_PROGRESS_NOW_EPOCH=1000
    ci_progress_init 3 100 "$st_file"
    ci_progress_start 20 "Prelude"
    export QUANTAP_CI_PROGRESS_NOW_EPOCH=1012
    ci_progress_done 20 "PASS" 12 "Prelude"
    # Simulate child process writing to FD 3 while stdout is redirected,
    # then claiming FD 3 so nested children do not inherit QUANTAP_PROGRESS_FD.
    (
      export QUANTAP_PROGRESS_FD=3
      ci_progress_claim_fd
      if [[ -n "${QUANTAP_PROGRESS_FD:-}" ]]; then
        echo "ci-progress: claim_fd did not unset QUANTAP_PROGRESS_FD" >&2
        exit 1
      fi
      export QUANTAP_CI_PROGRESS_NOW_EPOCH=1012
      ci_progress_start 50 "Child stage"
      export QUANTAP_CI_PROGRESS_NOW_EPOCH=1072
      ci_progress_done 50 "PASS" 60 "Child stage" "2446 tests"
    ) 3>&1 >/dev/null
    export QUANTAP_CI_PROGRESS_NOW_EPOCH=1072
    ci_progress_start 30 "Final"
    export QUANTAP_CI_PROGRESS_NOW_EPOCH=1080
    ci_progress_done 30 "PASS" 8 "Final"
  ) >"$out_file"

  local want_lines
  want_lines=$'[stage 1/3 ·   0% · 00:00] Prelude — starting\n[stage 1/3 ·  20% · 00:12] Prelude — PASS (12s)\n[stage 2/3 ·  20% · 00:12] Child stage — starting\n[stage 2/3 ·  70% · 01:12] Child stage — PASS (60s · 2446 tests)\n[stage 3/3 ·  70% · 01:12] Final — starting\n[stage 3/3 · 100% · 01:20] Final — PASS (8s)'
  local got_lines
  got_lines="$(cat "$out_file")"
  if [[ "$got_lines" != "$want_lines" ]]; then
    echo "ci-progress: formatted output mismatch:" >&2
    echo "--- got ---" >&2
    echo "$got_lines" >&2
    echo "--- want ---" >&2
    echo "$want_lines" >&2
    fail=1
  fi

  # Simulate early failure in child followed by sync_to before final stage.
  local sync_st sync_out
  sync_st="$(mktemp "${TMPDIR:-/tmp}/quantap-ci-prog-sync.XXXXXX")"
  sync_out="$(mktemp "${TMPDIR:-/tmp}/quantap-ci-prog-sync-out.XXXXXX")"
  (
    unset QUANTAP_PROGRESS_FD QUANTAP_CI_PROGRESS_QUIET QUANTAP_CI_PROGRESS_STATE \
      QUANTAP_CI_TOTAL_STAGES QUANTAP_CI_TOTAL_WEIGHT QUANTAP_CI_PROGRESS_START_EPOCH
    _CI_PROG_FD=""
    export QUANTAP_CI_PROGRESS_NOW_EPOCH=2000
    ci_progress_init 4 100 "$sync_st"
    ci_progress_start 10 "Prelude"
    ci_progress_done 10 "FAIL" 2 "Prelude" "exit 1"
    ci_progress_sync_to 3 90
    export QUANTAP_CI_PROGRESS_NOW_EPOCH=2005
    ci_progress_start 10 "Report"
    ci_progress_done 10 "PASS" 1 "Report"
  ) >"$sync_out"
  if ! grep -Fq "[stage 4/4 · 100% · 00:05] Report — PASS (1s)" "$sync_out"; then
    echo "ci-progress: sync_to did not advance stage/pct cleanly:" >&2
    cat "$sync_out" >&2
    fail=1
  fi
  rm -f "$sync_st" "${sync_st}.tmp" "$sync_out"

  rm -f "$st_file" "${st_file}.tmp" "$out_file"
  unset -f _cp_expect
  if [[ "$fail" -ne 0 ]]; then
    echo "ci-progress: self-test failed" >&2
    return 1
  fi
  echo "ci-progress: self-test ok"
  return 0
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
  set -uo pipefail
  case "${1:-}" in
    --self-test) ci_progress_self_test ;;
    *)
      echo "usage: scripts/lib/ci-progress.sh --self-test" >&2
      exit 2
      ;;
  esac
fi
