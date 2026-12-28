# Grid session state machine

**Status:** normative on `main`; hunt = Mix → Cadence → Play(16|24)|Step; whole-hunt timeout retired (#235)  
**Code:** `GridSession.swift`; C++ grid hunt bridges (`GridHuntApplyOrchestrator`, `GridHuntProveTick`); Swift paints `gridHuntState` from the Source chrome.  
**Also:** `architecture.md` § Allow once, `docs/track-change-matrix.md`

---
> **Hunt Step/Play/pack:** see [`grid-hunt-e2e.md`](grid-hunt-e2e.md) (IOProc allowances, 2026-10-31; dial floors #1665). That note wins on Off→Step, 16|24 lock, and pack lag.  
> **DSP on/off pipe:** see [`dsp-pipe-state-machine.md`](dsp-pipe-state-machine.md) (issue #315). Orthogonal to hunt — one egress rate R under `applyPipeMode`.


## Normative

1. Hunt/lock/chrome is Mix → Cadence → Play(16|24)|Step only. `why=vol` / `maxVolumeMean` = meter only.
2. **Mix Nominal drives TAP cadence** (Music SRC). Cadence-left is not the primary wrong-rate sensor.
3. **Hunt lock is the clean-to-lock IOProc dial** — rate and 16|24 come from the same clean IOProcs after Cadence (look-back can lock early). `play_windows` (24 → 1, 16 → 2) is the classifier inside `bit_perfect_bits`, not the lock timer; a depth fold of 16 or 24 is accepted when that classifier is still 0. Pack must match. Locked / held `may_play` = `slidingOn` + folded depth 16|24 (`depthFoldedBits`). `modified24` and the Swift `tapGridConfirm*` counters do not gate either (#236). See [`grid-hunt-e2e.md`](grid-hunt-e2e.md).
4. **Hunt step = post-Cadence off IOProcs** — the hunt-wait dial (defaults 2 / 4 / 8), not one sample and not an extra opening window. C++ `triedMask` / `nextHz`; Swift only applies. No whole-hunt wall timeout; hunt exhaust → `held` only. Held stays at the last rate; one fresh clean 16|24 window there → Play (data only, no Set); Held is not terminal on off-grid: a complete live window that carried dirt, or a Cadence-measured rate change (2% band, `wrongHz`, immediate), → Park and the walk runs again on the hunt-wait dial; a clean window at any visited rate → Play (#908); partial, lost and sparse listens are no evidence; silence (Music paused / no input) waits — no Park (#897).
5. **Wrong rate at lock = grid modified** → sustained high-mess streak → rehunt (rate-banded dwell 2/3/4 — see hunt doc).
6. **Playlist / album gapless** (same clock, grid clean): **keep lock** — no scrub, no play-from-0.
7. **Click another file**: short hold / prove on lock; different rate → hunt → lock → post-lock from 0.
8. **Unmute only when Local DAC pipeline ready** (mute → DAC clock/HAL idle/rendering → clear → scrub/play from 0 → confirm stream → unmute).

---

## Machine

```text
idle → hunting ⇄ held
         │ mayPlay (slidingOn + depthFoldedBits 16|24)
         │ step on slidingOff (unit-dyadic off at candidate)
         ▼
      handingOff  →  playing
         │                │
         │ unmute         ├── sustained modified → hunting (rate-banded hunt)
         │                ├── proven seed≠lock → adopt (never rehunt)
         │                ├── trackKeep + clean → keepLock (gapless; Design B: any seed while lock-owned)
         │                └── tapGridLeaveProof → hard leave arm→hold→commit → hunt
         │                    (Music/DB notify never reparks while lock-owned — #998)
         └── hunt exhaust → held (clean window at parked rate → handingOff, #897;
                                  dirty complete window | Cadence rate change → Park → hunting (re-hunt), #908)
```

### Phases

| Phase | Downstream | Notes |
|-------|------------|--------|
| `idle` | off | |
| `hunting` | muted | unit-dyadic only step on `slidingOff`; lock on `may_play` |
| `held` | muted | hunt exhausted (no whole-hunt timer); one fresh clean window at the parked rate → `handingOff` (#897); a complete dirty live window or a Cadence-measured rate change → Park → `hunting` (re-hunt at flat N per rate, unbounded — #908); silence waits (no Park, budget untouched). Chrome: hunt stays armed, so gridOff with Music IO hovers **Source off-grid** (#895) |
| `handingOff` | muted | post-lock or click prove; **rehunt illegal** |
| `playing` | unmuted | `pauseHold` / `proven` |

### Playing modes

| Mode | Action |
|------|--------|
| `proven` | Stay; poison seed → adopt; sustained modified → rehunt |
| `pauseHold` | Stay; clear rehunt streak |


### Cadence duties (phase-scoped)

Cadence is **not** one global gate. `GridCadenceDuty` / `GridSession.cadenceDuties(phase:)`:

| Phase | Duties | Meaning |
|-------|--------|---------|
| `idle` | — | Cadence ignored |
| `hunting` / `held` | `proveGate` + `packSafety` | Mix→Cadence→Play\|Step; dark Cadence pauses pack (Mix/TAP hop lag) |
| `handingOff` / `playing` | `meterOnly` | Cadence must **not** re-prove, flush, or leave-lock |

Leave-lock is sustained grid dirty (`rehuntArmed`) / Off / TAP/grid leave proof — never Cadence-left and never Music notify while lock-owned. **#888:** while locked same-rate, Source commits leave-lock only after one full Source window (8 × the live read quantum) of Off; egress gate runs only on that verdict (not on a raw Off blip). **#998 Design B:** while `ownsLockRate`, Music/DB seed always soft-keeps (no notify `switchTrackRepark`); TAP/grid leave proof **arms** hard leave, waits one `KeepProveDelay` / play_hold, then **commits** mute → fanout.stop → wipe → gate (mute on commit; epoch-gated abort; late keep cannot soft-restore after commit). **#972** srcBlock clear on leave-lock / hunt steps remains (dirty windows Step `why=gridOff`); notify repark-while-locked is superseded. Album Cadence blink while lock-owned soft-keeps via `sessionOwnsLockRate` (`TapPackClock.mayPackGaplessKeep` keeps packing). Helpers: `cadenceGatesProve`, `cadencePausesPack`, `cadenceMayDecideKeepWipe` (false when owns lock), `cadenceMayLeaveLock` (always false), `softAlbumKeepIgnoresCadence`. Keep-prove counts TAP IOProcs from the keep arm (clean-to-lock dial releases a same-rate On keep without a readout mute; scrub-allowance dial leaves with `why=keep-unproven` when pack depth or rate never matches, including a stuck rebuild). A cadence outside the 2% band or a hard residual drops immediately.

**Pause / unpause:** C++ `is_pause_or_silent` holds locked listen during Music pause / TAP silence. A locked song that is still in cadence, with a non-silent tap, does not count as a pause (`quantap_grid_hunt_locked_cadence_holds_dac`) — a dark tick (`musicIO=0`) while cadence is still at the lock must not close the pause gate. A silent tap still closes. A measurement that has left the lock is not a hold, so leave-lock still runs. Swift `GridSessionEvent.pause` / `.unpause` are normative table rows (cartesian tests); session does not route live pause through `transition` today. Post-scrub shield is `GridProveMask` scrub kind (same prove model as keep, counted in IOProcs).

### Hunt lock (`may_play`)

C++ `quantap_grid_hunt_may_play` (Swift `GridMixHunt.mayPlay`) requires all of:

- `slidingOn` (good-run of one live depth window; deduped same-rate re-park relaxes only this gate while hunting)
- `depthFoldedBits` ∈ {16, 24} from the sliding grid fold (Queen lock-lag path)
- cadence delivering at candidate (`gridMayAbsorb`, not `lost`, not `silent`)

`modified24`, the Swift `tapGridConfirm16`/`tapGridConfirm24`, and pack-lag confirm are **not** inputs to `may_play`. Those Swift counters drive chrome, playing-mode classify, notify / keep, post-lock prove, and store/`remember` gates — never the vote.

### Hunting Play (pack-thread grid confirm)

While `hunting`, `quantap_grid_hunt_on_window` Plays when `quantap_grid_ioproc_decide` sees the clean-to-lock count, a clean IOProc, pack at the candidate, and a depth of 16 or 24. The depth is `bit_perfect_bits(confirm16, confirm24, depthFoldedBits)`, or `depthFoldedBits` when that returns neither and the fold is 16 or 24. `confirm16` / `confirm24` are still the sliding grid's clean-window count. `play_windows` remains 24 → 1 and 16 → 2 inside that classifier only. The lock does not wait a second 16-bit window. 24 can fold on one material stray; 16 folds after one full pad-only depth window, which is the clean-to-lock default. Off-grid is the hunt-wait dial of real 2048-frame IOProcs counted after Cadence. Pack match, unset, and pack lag share that dial. Sparse, silent, and `musicIO=0` frames are not counted. A clean IOProc with no depth waits and does not Step. One thread, one set of IOProcs: the vote never reads a sampled Swift counter.

### Hunt step (unit-dyadic only)

While hunting, off IOProcs after the hunt-wait dial publish `quantapGridHuntActionStep`. C++ inserts the rejected rate into `triedMask` and publishes `nextHz` via `quantap_grid_hunt_next_candidate` (a Cadence miss may overwrite with the measured rate). Swift applies that rate only. A clean grid with `modified24` and no 16|24 does not step. High-mess modified streak is the locked **rehunt** path only.

### Hunt dwell (hunt-away / locked rehunt)

Grid `confirmWindows` stays flat **2** (sliding grid confirm ramp — chrome only, not `may_play`).

### Egress reopen (one owner)

DAC hard-gate (`quantap_audio_hunt_egress_gated`) closes on park/step, proven-before-open, Source-committed leave-lock (#888 — one window Off; raw same-rate Off does not gate), and locked pauseHold (Music pause or track-gap silence). Locked pauseHold **sticky-closes** `egressOpened`. **Pause resume reopens in C++** (`halQueuePauseHoldReopen`) once the live-rate handoff is idle. Scrub false-Off may clear unproven only while `egressOpened`. Post-lock `open_egress` is owned by the C++ Source→Sink path (`quantap_grid_hunt_apply_open_egress`); it is the sole opener while `.handingOff` (`GridSession.mayArmPendingKeepEgress` stays `.playing` only). The Swift open/reopen belt (`openHuntEgressAfterWipe`, `reopenSwiftDownstreamIfCutAfterHuntGateOpen`, `finishPostLockUnmute`) is gone (**#1671** / **#1694** / **#1696** history). Arming or firing keep-open in `.handingOff` (one stale `musicIO = 0` tick after the Mix hop, then 1; or a track-change keep landing mid-handoff) opened the DAC before the scrub — a snippet of mid-track audio, then the track from the top.

**#911 Mid-hunt Local DAC swap / depth retarget:** while `holdsUntilLock` (huntHoldsDAC), device swap or depth retarget opens the newly picked device at its current nominal and feeds zeros — no rate Set, no owned-R stamp, no `.huntPlay`. Play at the proven rate is the first program (skipped when the nominal already matches). No usable nominal → skip Set. Code: `openLocalDACAtNominalWhileHuntHolds` (`SessionOutputControllerMonitor.swift`). Belts `testBeltMidHuntDACSwapOpensNominalNoProgramPlayProgramsOnce` / `testBeltWalkDirtyPackTapRateGuessNeverApplies`.

**#912 First Start opens at nominal until Play:** while `holdsUntilLock` (huntHoldsDAC), `startLocalDACPlaybackNow` opens the Local DAC at its current nominal and feeds zeros — no `coldStart`, no rate Set. Play is the first program (skipped when the nominal already matches). No usable nominal → skip Set. Post-Mix×L `mustForbidColdStart` re-arm unchanged. Same code `openLocalDACAtNominalWhileHuntHolds`. Belts `testMustForbidColdStartAfterHuntPlayMixLForLock` + `testBeltFirstStartHuntHoldNoColdStartPlayProgramsOnce`.

### Handoff / post-lock

Runner (now C++ on the Source→Sink post-lock path; the Swift runner is gone): `holdSilent → restampDAC → waitDACReady → clear → [arm TAP seek gate → wipe → open hunt gate] → playFromZero → waitPostScrub(TAP Hz) → unmute`. Play-from-zero stays closed until Music is playing (`slot->playing`); a stopped session skips it. Only a hunt that found the rate may open it (`quantap_play_from_zero_permits`). **#870:** on `dacReadyTimeout` after one `huntPlay` retry, fail-close mute and return — skip clear / unmute / open while Local DAC never rendered. **#872:** `restampSilentAfterGridLock` returns the programmed pipe (Mix×L after OS arm); wait + one `huntPlay` retry poll that pipe; physical cache refreshed on play-skip / park-silent / openEgressOnly so Ready’s clock poll matches; fail-close still never unmute (ingest stays off — Source VU may move, DSP VU silent). **#874:** PipeMode Ready handoff (`restorePlaybackAfterPipeModeReady` / `PipeCoordinatorReady`) — DAC Ready held + Play-0 flush before open / unmute; streaming On waits Source confirm before configure; miss → silence. **#875:** `applyReadyOutput` silent while `!pipeMode.isReady`; locked unmute skips `rebuildDownstreamDepth` (`lockOwnsEgress`). **#882:** forbid coldStart after huntPlay Mix×L for lock — `mustForbidColdStart`; re-arm huntPlay silent:false + open accepting.

- Cadence gate uses **music/TAP** Hz (not DSP pipe rate).
- **The TAP write gate carries the seek** (`quantap_tap_path_arm_egress_for_seek`, `egressHoldAllowsWrite` states 3/4; hold + seek-scrub share one packed `egressHold` word — pack advances with compare-exchange, #823). Armed after the ring wipe and before the seek, with the hunt gate already open, it drops the pre-seek stream at the TAP and releases the first IOProc after Music's marker — the splice (an Off IOProc, Music's fade) then the first non-Off IOProc, or an all-zero IOProc (Music's output gap) then the first sample — whole. Field @176.4: splice (3 Off IOProcs) → ~260 ms of digital zeros → track; the release lands in the zeros, so nothing pre-seek is written and nothing of the track start is lost. No wipe after arming (the ring holds only post-seek audio). `player position` is the model: it reads 0 while Music's output buffer still carries one output latency of mid-track audio — that was the blip before the from-0 restart.
- Unmute gated on post-scrub stream ready: TAP gate released (or `postScrubSpliceWaitSeconds` = 0.3 s for a markerless seek — then the session disarms it), position ≈ 0 or nil, locked cadence, live `musicIO`. The hold never outlives the sequence: cancel / bound / timeout exits and the unmute all disarm.
- DSP on: `wipePlayPath` requests the DSP discontinuity reset **before** the barrier flush; `Quantap.DSP` drops a block whose input predates the request (checked before and after its pack write) — otherwise one block of old audio landed in a clean ring.
- Scrub shield (`GridProveMask` scrub kind) holds from the runner's arm until unmute (`gridProveScrubSeekPending`): pre-scrub windows are clean too, and a release there left the splice counting toward leave-lock unshielded. **#884:** after the seek, release also needs `ScrubFreshWindow` — a full `slidingOn` window that accrued wholly after the seek (sampled `confirm16/24` + `modified24` still describe pre-seek PCM and never release). Belts `testBeltScrubShieldHoldsOnStaleConfirmUntilFreshCleanWindow` / `testBeltScrubUnbrokenRunReleasesAfterOneWindow`. **#894/#967 (chrome):** while scrub-prove is unreleased (`GridProveMask.shieldsRehunt` → `scrubProving`), the Source hop always reads **proving** (hover **Proving Source.**) — even when `slidingOff`; never **Source off-grid** on a held lock — no bit-perfect / bit-direct, no Signal Path `24-bit lock`, menu-bar grid `.confirming`. The phase gate is unchanged: `syncLiveSessionPhase` still uses the unscoped bit-perfect check for Preparing→Playing, so the card can read Playing while the hop reads proving. **#895 (chrome):** unlocked (`!tapHasGridLock` — hunting, Park, Held) with the C++ hunt decision `gridOff` + `musicIO` on, the Source hop hover reads exactly **Source off-grid** (no cause); mutually exclusive with locked scrub-prove prove chrome.
- **Source→Sink (C++) same-format wipes** (open, leave, post-lock play-from-zero, stop) go through `halEgressNewGeneration`: a new ring generation (a late write from before it is refused, `stale+`), then a DAC preroll restart so the DAC refills its lead instead of treating the wipe as a starve (no gap fade, leftover discard or fade-in). The live-rate handoff begin does a plain wipe only; its caller's publish already took the new generation.
- Gated by `AllowOnce.Moment.postLockRestart` (sole `tell application "Music"` path besides Start volume force).

### Production wiring

- **Single writer:** the C++ grid hunt publishes `gridPhase` on the Source chrome → `gridHuntState`
- **Single hunt mix owner:** the C++ apply orchestrator (`GridHuntApplyOrchestrator`) hands Swift one apply at a time. Step/play capture the hunt generation and abort (`GridHuntGeneration.shouldAbortApply`) if a newer park landed (Us and Them leftover Step Set 44.1).
- **C++ listen:** `quantap_grid_hunt_*` votes on closed windows; Swift applies only
- **C++ locked** maps to `handingOff` or `playing` via the live-rate handoff flag (`liveRateHandoff`): `handingOff` while it is set (first lock, mid-play DSP on/off, or post-lock scrub), `playing` once the handoff completes or is cancelled while still locked

### Hunt ownership (C++ deterministic)

**Hunt tried set (D5 — consolidated).** C++ is the sole hunt-order owner for Park and Step. Park resolves via `quantap_grid_hunt_start_hz` / Swift `GridMixHunt.parkCandidateHz` (trusted DB seed or TAP native are hints only; `forceColdStart` parks `gHuntOrder[0]`). `applyHuntStep` inserts the rejected candidate into `triedMask` and publishes `nextHz` via `quantap_grid_hunt_next_candidate` (TAP-native jump may overwrite). Swift only Sets mix / rebuilds pack / restamps DAC from the `GridHuntApplyOrchestrator` apply — it never recomputes the next rate or keeps its own tried list. Park arms with mask 0; step/rearm pass `quantap_grid_hunt_tried_mask`.

**Grid confirm counters (D6 — consolidated).** The hunt's `confirm16` / `confirm24` are the sliding grid's clean-window count on the pack thread (`quantap_sliding_grid_confirm_windows` / `confirm_bits`; `quantap_tap_path_sliding_confirm_*` for probes). `publishHuntSensors()` carries no confirm. Swift `tapGridConfirm16` / `tapGridConfirm24` (engine + session chrome) mirror depth for chrome / playing-mode classify / notify / post-lock prove only; the synthetic-ingest Swift listen still fills the sensor struct from them because it has no pack path.
