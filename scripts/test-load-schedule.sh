#!/bin/bash
# Load gate for scripts/test.sh and scripts/run-native-cpp-tests.sh.
# Load is the number of cores busy with work outside this run, averaged over
# QUANTAP_TEST_LOAD_WINDOW_SEC (default 20). test.sh starts a background
# sampler (top, minus this run's own process tree) so a stage never mistakes
# the previous stage's tail for outside load. Without the sampler (or off
# macOS) the 1-minute load average is used.
# Compile stages (native build, sanitizer builds, xcodebuild, lint fan-out)
# take every core not busy outside the run, capped by free memory per job.
# Test stages stay narrower: QUANTAP_TEST_SAFE_WIDTH (default 4) is the most
# shards or overlap workers a timing stage may start. QUANTAP_TEST_LOAD_HEADROOM
# (default 2) cores stay free for them. A heavy stage waits until
# load + need + headroom <= ncpu.
# QUANTAP_TEST_LOAD_WAIT_SEC (default 180) is the wait; on expiry the stage
# starts at width 1.
if [[ -z "${QUANTAP_TEST_SAFE_WIDTH:-}" ]]; then
  QUANTAP_TEST_SAFE_WIDTH=4
fi
if [[ -z "${QUANTAP_TEST_LOAD_HEADROOM:-}" ]]; then
  QUANTAP_TEST_LOAD_HEADROOM=2
fi
if [[ -z "${QUANTAP_TEST_LOAD_WAIT_SEC:-}" ]]; then
  QUANTAP_TEST_LOAD_WAIT_SEC=180
fi
if [[ -z "${QUANTAP_TEST_LOAD_POLL_SEC:-}" ]]; then
  QUANTAP_TEST_LOAD_POLL_SEC=2
fi
if [[ -z "${QUANTAP_TEST_LOAD_WINDOW_SEC:-}" ]]; then
  QUANTAP_TEST_LOAD_WINDOW_SEC=10
fi
if [[ -z "${QUANTAP_TEST_LOAD_STALE_SEC:-}" ]]; then
  QUANTAP_TEST_LOAD_STALE_SEC=20
fi
if [[ -z "${QUANTAP_TEST_MEM_RESERVE_MB:-}" ]]; then
  QUANTAP_TEST_MEM_RESERVE_MB=2048
fi
export QUANTAP_TEST_SAFE_WIDTH QUANTAP_TEST_LOAD_HEADROOM
export QUANTAP_TEST_LOAD_WAIT_SEC QUANTAP_TEST_LOAD_POLL_SEC
export QUANTAP_TEST_LOAD_WINDOW_SEC QUANTAP_TEST_LOAD_STALE_SEC QUANTAP_TEST_MEM_RESERVE_MB
if [[ -z "${QUANTAP_TEST_LOAD_SAMPLE_GAP_SEC:-}" ]]; then
  QUANTAP_TEST_LOAD_SAMPLE_GAP_SEC=5
fi

quantap_ncpu() {
  local n=4
  if command -v sysctl >/dev/null 2>&1; then
    n="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
  elif command -v nproc >/dev/null 2>&1; then
    n="$(nproc 2>/dev/null || echo 4)"
  fi
  if [[ -z "$n" || "$n" -lt 1 ]]; then
    n=4
  fi
  echo "$n"
}

# The sampler file holds "epoch average samples". A stale file is ignored.
quantap_load_sample_read() {
  local ts avg n now
  [[ -n "${QUANTAP_LOAD_FILE:-}" && -r "$QUANTAP_LOAD_FILE" ]] || return 1
  read -r ts avg n <"$QUANTAP_LOAD_FILE" 2>/dev/null || return 1
  [[ -n "$ts" && -n "$avg" && -n "$n" ]] || return 1
  now="$(date +%s)"
  if (( now - ts > QUANTAP_TEST_LOAD_STALE_SEC )); then
    return 1
  fi
  echo "$avg $n"
}

# Instantaneous busy cores outside the process tree rooted at $1, from
# `ps -axo pid=,ppid=,pcpu=` (~20 ms). Unlike macOS's 1-minute vm.loadavg,
# exited build/lint processes drop out immediately instead of throttling shards.
quantap_ps_busy_cores_text() {
  local root="$1" ps_text="$2"
  printf '%s\n' "$ps_text" | LC_ALL=C awk -v root="$root" '
    NF >= 3 && $1 ~ /^[0-9]+$/ && $2 ~ /^[0-9]+$/ {
      n++; pid[n] = $1; parent[$1] = $2; cpu[n] = $3 + 0
    }
    function ours(p,   d) {
      if (root <= 0) { return 0 }
      for (d = 0; d < 64 && p > 1; d++) {
        if (p == root) { return 1 }
        p = parent[p]
      }
      return p == root
    }
    END {
      if (n == 0) { exit 1 }
      total = 0
      for (i = 1; i <= n; i++) {
        if (!ours(pid[i])) { total += cpu[i] }
      }
      printf "%.2f\n", total / 100
    }'
}

quantap_ps_busy_cores() {
  local root="${1:-${QUANTAP_LOAD_ROOT_PID:-$$}}"
  local ps_out
  command -v ps >/dev/null 2>&1 || return 1
  ps_out="$(LC_ALL=C ps -axo pid=,ppid=,pcpu= 2>/dev/null)" || return 1
  quantap_ps_busy_cores_text "$root" "$ps_out"
}

quantap_load_raw() {
  local raw="" sampled instant
  if sampled="$(quantap_load_sample_read)"; then
    echo "${sampled%% *}"
    return 0
  fi
  if [[ "${QUANTAP_TEST_USE_LOADAVG:-0}" != "1" ]] && instant="$(quantap_ps_busy_cores)"; then
    echo "$instant"
    return 0
  fi
  if command -v sysctl >/dev/null 2>&1; then
    raw="$(sysctl -n vm.loadavg 2>/dev/null || true)"
  fi
  if [[ -z "$raw" && -r /proc/loadavg ]]; then
    raw="$(cat /proc/loadavg)"
  fi
  if [[ -z "$raw" ]]; then
    echo "999"
    return 0
  fi
  printf '%s\n' "$raw"
}

quantap_load_describe() {
  local sampled instant
  if sampled="$(quantap_load_sample_read)"; then
    echo "${sampled%% *} cores busy outside this run (${QUANTAP_TEST_LOAD_WINDOW_SEC}s window, ${sampled##* } samples)"
  elif [[ "${QUANTAP_TEST_USE_LOADAVG:-0}" != "1" ]] && instant="$(quantap_ps_busy_cores)"; then
    echo "${instant} cores busy outside this run (instant ps)"
  else
    echo "load average $(quantap_load_ceil) (1 min)"
  fi
}

# Cores busy outside the process tree rooted at $1. $2 is `ps -axo pid=,ppid=`;
# $3 is the second sample of `top -l 2 -stats pid,ppid,cpu`. top lists the
# parent of a process that has already exited, so its own children stay ours.
quantap_external_busy() {
  local root="$1" ps_text="$2" top_text="$3"
  printf 'PS\n%s\nTOP\n%s\n' "$ps_text" "$top_text" | awk -v root="$root" '
    /^PS$/ { mode = "ps"; next }
    /^TOP$/ { mode = "top"; next }
    mode == "ps" && NF == 2 { parent[$1] = $2; next }
    mode == "top" {
      if ($1 == "PID") { hdr++; next }
      if (hdr == 2 && $1 ~ /^[0-9]+$/ && NF >= 3) {
        n++; pid[n] = $1; cpu[n] = $3
        if (!($1 in parent)) { parent[$1] = $2 }
      }
    }
    function ours(p,   d) {
      for (d = 0; d < 64 && p > 1; d++) {
        if (p == root) { return 1 }
        p = parent[p]
      }
      return p == root
    }
    END {
      total = 0
      for (i = 1; i <= n; i++) { if (!ours(pid[i])) { total += cpu[i] } }
      printf "%.2f\n", total / 100
    }'
}

quantap_load_sample_once() {
  local top_out ps_out
  top_out="$(top -l 2 -s 1 -stats pid,ppid,cpu 2>/dev/null)" || return 1
  ps_out="$(ps -axo pid=,ppid= 2>/dev/null)" || return 1
  quantap_external_busy "$1" "$ps_out" "$top_out"
}

# Appends one sample and rewrites the window average. $1 root pid, $2 file.
quantap_load_sampler_step() {
  local root="$1" file="$2" busy now
  busy="$(quantap_load_sample_once "$root")" || return 0
  [[ -n "$busy" ]] || return 0
  now="$(date +%s)"
  printf '%s %s\n' "$now" "$busy" >>"${file}.s"
  awk -v now="$now" -v win="$QUANTAP_TEST_LOAD_WINDOW_SEC" '
    now - $1 <= win { print }' "${file}.s" >"${file}.s.tmp" && mv "${file}.s.tmp" "${file}.s"
  awk -v now="$now" '{ s += $2; n++ } END { if (n > 0) printf "%d %.2f %d\n", now, s / n, n }' \
    "${file}.s" >"${file}.tmp" && mv "${file}.tmp" "$file"
}

# Starts the sampler in the background for the process tree rooted at $1
# (default: this shell). Needs a call in the shell that owns cleanup.
quantap_load_sampler_start() {
  local root="${1:-$$}"
  export QUANTAP_LOAD_ROOT_PID="$root"
  [[ "$(uname -s)" == "Darwin" ]] || return 0
  command -v top >/dev/null 2>&1 || return 0
  QUANTAP_LOAD_FILE="$(mktemp "${TMPDIR:-/tmp}/quantap-load.XXXXXX")"
  export QUANTAP_LOAD_FILE
  (
    while true; do
      quantap_load_sampler_step "$root" "$QUANTAP_LOAD_FILE"
      sleep "$QUANTAP_TEST_LOAD_SAMPLE_GAP_SEC"
    done
  ) 3>&- &
  # shellcheck disable=SC2034
  QUANTAP_LOAD_SAMPLER_PID=$!
}

quantap_load_ceil_text() {
  awk '{ gsub(/[{}]/, ""); c = int($1); if (($1 + 0) > c) c++; print c + 0 }' <<<"${1:-999}"
}

quantap_load_ceil() {
  quantap_load_ceil_text "$(quantap_load_raw)"
}

quantap_budget() {
  local ncpu="$1"
  local load="$2"
  local budget=$((ncpu - load - QUANTAP_TEST_LOAD_HEADROOM))
  if [[ "$budget" -lt 0 ]]; then
    budget=0
  fi
  echo "$budget"
}

# One timing stage: min(safe width, cores left after load and headroom), at least 1.
quantap_schedule_jobs() {
  local ncpu load budget jobs
  if [[ $# -ge 2 ]]; then
    ncpu="$1"
    load="$2"
  else
    ncpu="$(quantap_ncpu)"
    load="$(quantap_load_ceil)"
  fi
  budget="$(quantap_budget "$ncpu" "$load")"
  if [[ "$budget" -lt 1 ]]; then
    echo 1
    return 0
  fi
  jobs="$budget"
  if [[ "$jobs" -gt "$QUANTAP_TEST_SAFE_WIDTH" ]]; then
    jobs="$QUANTAP_TEST_SAFE_WIDTH"
  fi
  echo "$jobs"
}

# Compile uses every core not busy outside this run.
quantap_compile_jobs() {
  local ncpu load jobs
  if [[ $# -ge 2 ]]; then
    ncpu="$1"
    load="$2"
  else
    ncpu="$(quantap_ncpu)"
    load="$(quantap_load_ceil)"
  fi
  jobs=$((ncpu - load))
  if [[ "$jobs" -lt 1 ]]; then
    jobs=1
  fi
  if [[ "$jobs" -gt "$ncpu" ]]; then
    jobs="$ncpu"
  fi
  echo "$jobs"
}

# Memory that can be used without paging: free, inactive, speculative and
# purgeable pages on macOS, MemAvailable on Linux.
quantap_mem_avail_mb() {
  local mb=""
  if [[ -n "${QUANTAP_TEST_MEM_AVAIL_MB:-}" ]]; then
    echo "$QUANTAP_TEST_MEM_AVAIL_MB"
    return 0
  fi
  if command -v vm_stat >/dev/null 2>&1; then
    mb="$(vm_stat 2>/dev/null | awk '
      /page size of/ { ps = $8 }
      /^Pages (free|inactive|speculative|purgeable):/ { gsub(/\./, "", $NF); p += $NF }
      END { if (ps > 0) printf "%d", p * ps / 1048576 }')"
  elif [[ -r /proc/meminfo ]]; then
    mb="$(awk '/MemAvailable:/ { printf "%d", $2 / 1024; exit }' /proc/meminfo)"
  fi
  if [[ -z "$mb" || "$mb" -le 0 ]]; then
    mb=16384
  fi
  echo "$mb"
}

# Jobs that fit in free memory (minus a reserve) at $1 MB each, at least 1.
quantap_mem_jobs() {
  local per_job="$1" avail="${2:-}" jobs
  if [[ -z "$avail" ]]; then
    avail="$(quantap_mem_avail_mb)"
  fi
  jobs=$(((avail - QUANTAP_TEST_MEM_RESERVE_MB) / per_job))
  if [[ "$jobs" -lt 1 ]]; then
    jobs=1
  fi
  echo "$jobs"
}

# Compile width: free cores, capped by free memory at $1 MB per job.
quantap_jobs_for() {
  local jobs mem
  jobs="$(quantap_compile_jobs)"
  mem="$(quantap_mem_jobs "$1")"
  if [[ "$jobs" -gt "$mem" ]]; then
    jobs="$mem"
  fi
  echo "$jobs"
}

# One line for the CI log: what was chosen and the load it was chosen from.
quantap_report_width() {
  echo "test-load: $1: ${2} ($(quantap_ncpu) cores, $(quantap_load_describe), $(quantap_mem_avail_mb) MB free)"
}

# Historical shard count: one process per bucket, at most 8. Concurrency is separate.
quantap_shard_partition() {
  local ncpu="${1:-}"
  if [[ -z "$ncpu" ]]; then
    ncpu="$(quantap_ncpu)"
  fi
  local n="$ncpu"
  if [[ "$n" -gt 8 ]]; then
    n=8
  fi
  if [[ "$n" -lt 1 ]]; then
    n=1
  fi
  echo "$n"
}

# How many of those shard processes may run at once.
quantap_run_width() {
  local partition="$1"
  local width
  if [[ $# -ge 3 ]]; then
    width="$(quantap_schedule_jobs "$2" "$3")"
  else
    width="$(quantap_schedule_jobs)"
  fi
  if [[ -n "${QUANTAP_TEST_RUN_WIDTH:-}" && "$QUANTAP_TEST_RUN_WIDTH" -lt "$width" ]]; then
    width="$QUANTAP_TEST_RUN_WIDTH"
  fi
  if [[ "$width" -gt "$partition" ]]; then
    width="$partition"
  fi
  if [[ "$width" -lt 1 ]]; then
    width=1
  fi
  echo "$width"
}

# Non-deadline sanitizer runs can use all free cores after headroom (no 4-shard cap).
quantap_sanitizer_run_width() {
  local partition="$1"
  local width
  if [[ $# -ge 3 ]]; then
    width="$(quantap_budget "$2" "$3")"
  else
    width="$(quantap_budget "$(quantap_ncpu)" "$(quantap_load_ceil)")"
  fi
  if [[ -n "${QUANTAP_TEST_RUN_WIDTH:-}" && "$QUANTAP_TEST_RUN_WIDTH" -lt "$width" ]]; then
    width="$QUANTAP_TEST_RUN_WIDTH"
  fi
  if [[ "$width" -gt "$partition" ]]; then
    width="$partition"
  fi
  if [[ "$width" -lt 1 ]]; then
    width=1
  fi
  echo "$width"
}

# "concurrent_jobs xcode_jobs". xcode_jobs is 0 when the compile must wait.
# The timing stage takes the safe width first. xcodebuild takes every free core:
# the shards are short and not deadline-gated, and a build started narrow stays
# narrow for its whole run.
quantap_overlap_plan() {
  local ncpu load budget shard
  if [[ $# -ge 2 ]]; then
    ncpu="$1"
    load="$2"
  else
    ncpu="$(quantap_ncpu)"
    load="$(quantap_load_ceil)"
  fi
  budget="$(quantap_budget "$ncpu" "$load")"
  if [[ "$budget" -lt 1 ]]; then
    echo "1 0"
    return 0
  fi
  shard="$budget"
  if [[ "$shard" -gt "$QUANTAP_TEST_SAFE_WIDTH" ]]; then
    shard="$QUANTAP_TEST_SAFE_WIDTH"
  fi
  echo "$shard $(quantap_compile_jobs "$ncpu" "$load")"
}

quantap_stage_room_ok() {
  local need="$1"
  local ncpu="${2:-}"
  local load="${3:-}"
  if [[ -z "$ncpu" ]]; then
    ncpu="$(quantap_ncpu)"
  fi
  if [[ -z "$load" ]]; then
    load="$(quantap_load_ceil)"
  fi
  [[ $((load + need + QUANTAP_TEST_LOAD_HEADROOM)) -le "$ncpu" ]]
}

quantap_wait_for_stage() {
  local need="$1"
  local label="$2"
  local fixed_ncpu="${3:-}"
  local fixed_load="${4:-}"
  local deadline=$((SECONDS + QUANTAP_TEST_LOAD_WAIT_SEC))
  local announced=0
  local ncpu=""
  local load=""
  while true; do
    if [[ -n "$fixed_ncpu" ]]; then
      ncpu="$fixed_ncpu"
      load="$fixed_load"
    else
      ncpu="$(quantap_ncpu)"
      load="$(quantap_load_ceil)"
    fi
    if quantap_stage_room_ok "$need" "$ncpu" "$load"; then
      if [[ "$announced" -eq 1 ]]; then
        echo "test-load: ${label} starting (load ${load}, ncpu ${ncpu})" >&2
      fi
      return 0
    fi
    if (( SECONDS >= deadline )); then
      echo "test-load: ${label} starting with the machine still busy (load ${load}, need ${need}, ncpu ${ncpu})" >&2
      return 1
    fi
    if [[ "$announced" -eq 0 ]]; then
      echo "test-load: waiting to start ${label} (load ${load}, need ${need}, ncpu ${ncpu})" >&2
      announced=1
    fi
    sleep "$QUANTAP_TEST_LOAD_POLL_SEC"
  done
}

quantap_schedule_self_test() {
  local saved_width="${QUANTAP_TEST_SAFE_WIDTH}"
  local saved_head="${QUANTAP_TEST_LOAD_HEADROOM}"
  local saved_wait="${QUANTAP_TEST_LOAD_WAIT_SEC}"
  local fail=0
  local got=""
  QUANTAP_TEST_SAFE_WIDTH=4
  QUANTAP_TEST_LOAD_HEADROOM=2

  _tl_expect() {
    local want="$1"
    shift
    got="$("$@")"
    if [[ "$got" != "$want" ]]; then
      echo "test-load: $* → ${got}, want ${want}" >&2
      fail=1
    fi
  }

  _tl_expect 2 quantap_load_ceil_text "{ 1.10 0.50 0.20 }"
  _tl_expect 2 quantap_load_ceil_text "2.00 1.00 1.00"
  _tl_expect 0 quantap_load_ceil_text "0.00 0.00 0.00"
  _tl_expect 5 quantap_load_ceil_text "{ 4.01 3 3 }"
  _tl_expect 4 quantap_schedule_jobs 10 0
  _tl_expect 1 quantap_schedule_jobs 10 9
  _tl_expect 2 quantap_schedule_jobs 4 0
  _tl_expect 1 quantap_schedule_jobs 2 0
  _tl_expect 10 quantap_compile_jobs 10 0
  _tl_expect 6 quantap_compile_jobs 10 4
  _tl_expect 1 quantap_compile_jobs 10 10
  _tl_expect "4 8" quantap_overlap_plan 8 0
  _tl_expect "4 10" quantap_overlap_plan 10 0
  _tl_expect "4 16" quantap_overlap_plan 16 0
  _tl_expect "2 4" quantap_overlap_plan 8 4
  _tl_expect "1 0" quantap_overlap_plan 8 8
  _tl_expect "3 5" quantap_overlap_plan 10 5
  _tl_expect 6 quantap_mem_jobs 1024 8192
  _tl_expect 1 quantap_mem_jobs 4096 4096
  _tl_expect 1 quantap_mem_jobs 1024 100
  _tl_expect 8 quantap_shard_partition 10
  _tl_expect 4 quantap_shard_partition 4
  _tl_expect 1 quantap_shard_partition 1
  _tl_expect 8 quantap_shard_partition 32
  _tl_expect 4 quantap_run_width 8 10 0
  _tl_expect 8 quantap_sanitizer_run_width 8 10 0
  _tl_expect 4 quantap_sanitizer_run_width 8 10 4
  _tl_expect 1 quantap_run_width 8 10 9
  _tl_expect 2 quantap_run_width 2 10 0

  if quantap_stage_room_ok 4 10 0; then
    :
  else
    echo "test-load: room 4/10/0 should fit" >&2
    fail=1
  fi
  if quantap_stage_room_ok 4 10 5; then
    echo "test-load: room 4/10/5 should wait" >&2
    fail=1
  fi
  if quantap_stage_room_ok 1 10 7; then
    :
  else
    echo "test-load: room 1/10/7 should fit" >&2
    fail=1
  fi
  if quantap_stage_room_ok 1 10 8; then
    echo "test-load: room 1/10/8 should wait" >&2
    fail=1
  fi

  _ps_fix=$'  1 0\n 10 1\n 11 10\n 12 11\n 20 1\n 21 20'
  _top_fix=$'PID PPID %CPU\n11 10 5.0\n\nPID PPID %CPU\n12 11 300.0\n13 11 50.0\n21 20 120.0\n30 1 80.0\n'
  _tl_expect 2.00 quantap_external_busy 10 "$_ps_fix" "$_top_fix"
  _tl_expect 0.00 quantap_external_busy 99999 "" ""

  _ps_cpu_fix=$'  1 0 0.0\n 10 1 5.0\n 11 10 250.0\n 12 11 100.0\n 20 1 0.0\n 21 20 120.0\n 30 1 80.0\n'
  _tl_expect 2.00 quantap_ps_busy_cores_text 10 "$_ps_cpu_fix"
  _tl_expect 5.55 quantap_ps_busy_cores_text 0 "$_ps_cpu_fix"
  _tl_expect 0.15 quantap_ps_busy_cores_text 10 $' 10 1 400.0\n 42 1 15.0\n'
  if quantap_ps_busy_cores_text 10 "" >/dev/null 2>&1; then
    echo "test-load: empty ps output should fail so loadavg fallback runs" >&2
    fail=1
  fi

  _tl_file="$(mktemp "${TMPDIR:-/tmp}/quantap-load-test.XXXXXX")"
  QUANTAP_LOAD_FILE="$_tl_file"
  printf '%s 3.40 5\n' "$(date +%s)" >"$_tl_file"
  _tl_expect 4 quantap_load_ceil
  printf '%s 3.40 5\n' "$(( $(date +%s) - 3600 ))" >"$_tl_file"
  if quantap_load_sample_read >/dev/null; then
    echo "test-load: stale sampler file should be ignored" >&2
    fail=1
  fi
  rm -f "$_tl_file"
  unset QUANTAP_LOAD_FILE

  QUANTAP_TEST_SAFE_WIDTH=2
  _tl_expect 2 quantap_schedule_jobs 10 0
  _tl_expect "2 10" quantap_overlap_plan 10 0
  QUANTAP_TEST_SAFE_WIDTH=4

  local saved_run_width="${QUANTAP_TEST_RUN_WIDTH:-}"
  QUANTAP_TEST_RUN_WIDTH=1
  _tl_expect 1 quantap_run_width 8 10 0
  if [[ -n "$saved_run_width" ]]; then
    QUANTAP_TEST_RUN_WIDTH="$saved_run_width"
  else
    unset QUANTAP_TEST_RUN_WIDTH
  fi

  QUANTAP_TEST_LOAD_HEADROOM=0
  _tl_expect 8 quantap_compile_jobs 8 0
  _tl_expect 4 quantap_schedule_jobs 8 0
  QUANTAP_TEST_LOAD_HEADROOM=2

  QUANTAP_TEST_LOAD_WAIT_SEC=0
  if quantap_wait_for_stage 4 probe 10 8; then
    echo "test-load: wait should expire when the stage does not fit" >&2
    fail=1
  fi
  if quantap_wait_for_stage 1 probe 10 0; then
    :
  else
    echo "test-load: wait should return when the stage fits" >&2
    fail=1
  fi

  QUANTAP_TEST_SAFE_WIDTH="$saved_width"
  QUANTAP_TEST_LOAD_HEADROOM="$saved_head"
  QUANTAP_TEST_LOAD_WAIT_SEC="$saved_wait"
  unset -f _tl_expect
  if [[ "$fail" -ne 0 ]]; then
    echo "test-load: self-test failed" >&2
    return 1
  fi
  echo "test-load: self-test ok"
  return 0
}

if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
  set -uo pipefail
  case "${1:-}" in
    --self-test) quantap_schedule_self_test ;;
    *)
      echo "usage: scripts/test-load-schedule.sh --self-test" >&2
      exit 2
      ;;
  esac
fi
