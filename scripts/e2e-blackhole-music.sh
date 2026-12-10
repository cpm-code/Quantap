#!/bin/bash
# E2E: BlackHole 2ch + Music → Quantap Source (Music-app TAP).
#
# Asserts (App status JSON via QUANTAP_E2E_STATUS_PATH):
#   Slice 1:
#   1) known-rate album reaches Play lock (gridPhase == playing)
#   2) DSP off omits DSP from Signal Path (no pathHopIds "dsp"; no "DSP Off")
#   3) pause / unpause while locked does not rehunt (phase stays playing)
#   Slice 2:
#   4) lock hold — ownsLockRate true + lockedHz > 0 after Play, and the phase
#      stays playing with lockedHz stable through an album soak
#   5) DSP Off wording still banned while dspOn false (slice 1 hop omit holds)
#
# Capture stays Music-app TAP — Music plays via BlackHole; Quantap taps Music.
# Do not add non-Music capture sources.
#
# Prerequisites:
#   - BlackHole 2ch installed and set as System Settings → Sound → Output
#   - Apple Music Automation allowed for Quantap (System Settings → Privacy)
#   - Quantap.app running with DSP **off**, Source started (Allow-once done)
#   - Launch Quantap with QUANTAP_E2E_STATUS_PATH set, e.g.:
#       QUANTAP_E2E_STATUS_PATH=/tmp/quantap-e2e-status.json open -a Quantap
#     or from Xcode scheme env vars.
#   - A known-rate lossless track queued / current in Music
#     (optional: QUANTAP_E2E_SEARCH="artist track" to play via Music search)
#
# Usage:
#   ./scripts/e2e-blackhole-music.sh
# QUANTAP_E2E_STATUS_PATH=/tmp/quantap-e2e-status.json./scripts/e2e-blackhole-music.sh
# QUANTAP_E2E_LOCK_TIMEOUT=120./scripts/e2e-blackhole-music.sh
#
# CI: not-CI (Music AppleEvents + live TAP). Companion contracts in
# QuantapTests/BlackHoleMusicE2ETests. See docs/testing.md § BlackHole + Music.
set -euo pipefail

STATUS_PATH="${QUANTAP_E2E_STATUS_PATH:-/tmp/quantap-e2e-status.json}"
LOCK_TIMEOUT="${QUANTAP_E2E_LOCK_TIMEOUT:-90}"
PAUSE_SETTLE="${QUANTAP_E2E_PAUSE_SETTLE:-3}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }
info() { echo "— $*"; }

music_state() {
  osascript -e 'tell application "Music" to player state as string' 2>/dev/null \
    || echo "unavailable"
}

music_track() {
  osascript -e 'tell application "Music"
    try
      return name of current track & " — " & artist of current track
    on error
      return ""
    end try
  end tell' 2>/dev/null || true
}

music_play() {
  osascript -e 'tell application "Music"
    if player state is not playing then play
  end tell' >/dev/null
}

music_pause() {
  osascript -e 'tell application "Music"
    if player state is playing then pause
  end tell' >/dev/null
}

music_search_play() {
  local q="$1"
  osascript -e "tell application \"Music\"
    set results to search playlist \"Library\" for \"$q\"
    if (count of results) is 0 then error \"no results for $q\"
    play item 1 of results
  end tell"
}

read_status() {
  if [[ ! -f "$STATUS_PATH" ]]; then
    echo "{}"
    return
  fi
  cat "$STATUS_PATH"
}

status_field() {
  # python for portable JSON (jq may be absent)
  local key="$1"
  python3 -c "import json,sys; d=json.load(sys.stdin); v=d.get('$key'); print('' if v is None else v)" <<<"$(read_status)"
}

status_hop_ids() {
  python3 -c "import json,sys; d=json.load(sys.stdin); print(','.join(d.get('pathHopIds') or []))" <<<"$(read_status)"
}

status_hop_labels() {
  python3 -c "import json,sys; d=json.load(sys.stdin); print(' | '.join(d.get('pathLabels') or []))" <<<"$(read_status)"
}

# Polls the app's status file once a second: a shell script has no event from the app.
wait_phase() {
  local want="$1"
  local seconds="$2"
  local i=0
  while (( i < seconds )); do
    local phase
    phase="$(status_field gridPhase)"
    if [[ "$phase" == "$want" ]]; then
      return 0
    fi
    sleep 1
    i=$((i + 1))
  done
  return 1
}

info "BlackHole + Music E2E slices 1–2"
info "status file: $STATUS_PATH"

if ! pgrep -xq Quantap && ! pgrep -xq "Quantap.debug"; then
  # Xcode Debug host may show as Quantap
  if ! pgrep -q -f '/Quantap\.app/Contents/MacOS/Quantap'; then
    fail "Quantap.app is not running — Start streaming with DSP off, then re-run.
  Launch with status dump armed, e.g.:
    QUANTAP_E2E_STATUS_PATH=$STATUS_PATH open -n path/to/Quantap.app"
  fi
fi

# BlackHole present (HAL name / driver)
if ! system_profiler SPAudioDataType 2>/dev/null | grep -qi 'BlackHole'; then
  fail "BlackHole not found — brew install --cask blackhole-2ch (reboot), set as Sound Output"
fi
info "BlackHole present"

# Prefer default output = BlackHole (warn only if not — Quantap may still Mix Set)
if system_profiler SPAudioDataType 2>/dev/null | grep -A2 'BlackHole 2ch:' | grep -q 'Default Output Device: Yes'; then
  info "BlackHole 2ch is Default Output"
else
  info "WARN: BlackHole 2ch is not Default Output — set System Settings → Sound → Output"
fi

state="$(music_state)"
[[ "$state" != "unavailable" ]] || fail "Music AppleScript unavailable — grant Automation for Quantap → Music"

if [[ -n "${QUANTAP_E2E_SEARCH:-}" ]]; then
  info "Music search play: $QUANTAP_E2E_SEARCH"
  music_search_play "$QUANTAP_E2E_SEARCH" || fail "Music search failed for '$QUANTAP_E2E_SEARCH'"
else
  track="$(music_track)"
  [[ -n "$track" ]] || fail "No current Music track — queue a known-rate lossless album, or set QUANTAP_E2E_SEARCH"
  info "current track: $track"
  music_play
fi

# Ensure status file will appear (user must have launched with env)
info "waiting up to ${LOCK_TIMEOUT}s for status dump + Play lock…"
if [[ ! -f "$STATUS_PATH" ]]; then
  # Give chrome a few syncs after play
  for _ in $(seq 1 15); do
    [[ -f "$STATUS_PATH" ]] && break
    sleep 1
  done
fi
[[ -f "$STATUS_PATH" ]] || fail "no status at $STATUS_PATH — relaunch Quantap with QUANTAP_E2E_STATUS_PATH=$STATUS_PATH"

# Assert 1: Play lock

if ! wait_phase playing "$LOCK_TIMEOUT"; then
  fail "Play lock not reached (gridPhase=$(status_field gridPhase) lockedHz=$(status_field lockedHz))
  Ensure Quantap Source is started, DSP off, known-rate track playing via BlackHole."
fi
locked="$(status_field lockedHz)"
pass "Play lock (gridPhase=playing lockedHz=$locked)"

# Assert 2: DSP off omits DSP hop

dsp_on="$(status_field dspOn)"
hops="$(status_hop_ids)"
labels="$(status_hop_labels)"
if [[ "$dsp_on" == "True" || "$dsp_on" == "true" || "$dsp_on" == "1" ]]; then
  fail "DSP is on (dspOn=$dsp_on) — turn DSP off for this slice (expect hop omitted)"
fi
echo "$hops" | grep -qw dsp && fail "DSP hop present in pathHopIds ($hops) — off must omit (no DSP Off)"
echo "$labels" | grep -qi 'DSP Off' && fail "status labels contain DSP Off: $labels"
echo "$labels" | grep -qi 'DSP · Off' && fail "status labels contain DSP · Off: $labels"
pass "DSP off omits DSP hop (pathHopIds=$hops)"

# Assert 3: pause / unpause does not rehunt

info "pause Music…"
music_pause
# Observation window: asserting no re-hunt needs time to pass, not an event.
sleep "$PAUSE_SETTLE"
phase_paused="$(status_field gridPhase)"
[[ "$phase_paused" == "playing" ]] || fail "pause left gridPhase=$phase_paused (want playing / pauseHold — not hunting)"

info "unpause Music…"
music_play
sleep "$PAUSE_SETTLE"
phase_after="$(status_field gridPhase)"
[[ "$phase_after" == "playing" ]] || fail "unpause left gridPhase=$phase_after (rehunt?)"

# Confirm we never saw hunting in a short poll window after unpause
saw_hunt=0
for _ in $(seq 1 5); do
  p="$(status_field gridPhase)"
  if [[ "$p" == "hunting" ]]; then
    saw_hunt=1
    break
  fi
  sleep 1
done
(( saw_hunt == 0 )) || fail "rehunt observed (gridPhase=hunting) after pause/unpause"
pass "pause/unpause while locked — no rehunt"

# Assert 4: lock ownership + stable lockedHz

owns="$(status_field ownsLockRate)"
locked2="$(status_field lockedHz)"
phase2="$(status_field gridPhase)"
[[ "$phase2" == "playing" ]] || fail "slice 2: gridPhase=$phase2 (want playing)"
[[ "$owns" == "True" || "$owns" == "true" || "$owns" == "1" ]]   || fail "slice 2: ownsLockRate=$owns (want true — Cadence blink must not leave-lock)"
python3 -c "import sys; hz=float(sys.argv[1] or 0); sys.exit(0 if hz >= 8000 else 1)" "$locked2"   || fail "slice 2: lockedHz=$locked2 (want live Mix lock)"
# lockedHz must match the Play-lock stamp (Cadence blink must not clear lock).
[[ "$locked2" == "$locked" ]]   || fail "slice 2: lockedHz drifted $locked → $locked2 after pause/unpause"
pass "slice 2 lock hold (ownsLockRate=$owns lockedHz=$locked2 — Cadence blink field: stay playing)"

# Assert 5: DSP still off after lock hold

dsp_on2="$(status_field dspOn)"
hops2="$(status_hop_ids)"
if [[ "$dsp_on2" == "True" || "$dsp_on2" == "true" || "$dsp_on2" == "1" ]]; then
  fail "slice 2: DSP turned on mid-run (dspOn=$dsp_on2) — leave Off for this soak"
fi
echo "$hops2" | grep -qw dsp && fail "slice 2: DSP hop reappeared ($hops2)"
pass "slice 2 DSP still omitted (pathHopIds=$hops2)"

echo
pass "BlackHole + Music E2E slices 1–2 OK"
echo "  track: $(music_track)"
echo "  lockedHz: $(status_field lockedHz)  ownsLockRate: $(status_field ownsLockRate)  mix: $(status_field mixName)"
echo "  path: $(status_hop_labels)"
echo "  Field note: locked album Cadence blink (#8b) — watch phase stays playing / lockedHz stable."
