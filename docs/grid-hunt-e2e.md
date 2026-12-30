# Grid hunt — end to end

**Status:** normative (IOProc allowances; dial floors = defaults).  
**Code:** `GridHuntListen.cpp` (+Order / Policy / Vote / IOProc / Log; vote in Vote); dial defaults and floors in `GridHuntIOProc.cpp`; Settings UI `IOProcAllowance` / `IOProcDial` (`SetupView.swift`). Session shells apply Mix Set, pack rebuild, and DAC chrome; hunt decide is C++.  
**Related:** `docs/grid-session-state-machine.md` (phases), `docs/dsp-pipe-state-machine.md` (DSP on/off pipe — orthogonal), [Float PCM unit-dyadic vote](#float-pcm-unit-dyadic-vote) (below), `architecture.md` (pipeline).

Where this note disagrees with older hunt docs on **Step / Play / pack**, this note wins.

---

## Naming glossary (do not confuse)

**Canonical vocabulary** for hunt / PipeMode / analyser / UI waits. Prefer this table; README and `architecture.md` point here rather than restating essays.

Product term for Mix → Cadence → Play|Step is **Hunt** (not “walk”). Candidate ladder = **hunt order**.

| Name in code / chrome | Means | Not |
|------------------------|--------|-----|
| **Hunt** | Mix → Cadence → Play\|Step end-to-end. Exhaust → `held` at the last rate; one fresh clean 16\|24 window there → Play (#897). | UI “walk” (EQ/spectrum iterate). |
| **Hunt order** | Candidate ladder: `GridHuntRate`, `GridHuntOrder`, `gHuntOrder`, `quantap_grid_hunt_order_*`. Prefs: `gridHuntOrderPreset` / `gridHuntOrderCustom` (one-shot migrate from `gridHuntWalk*`). | EQ/spectrum bin walks. |
| **Cadence** | Hunt wait after Mix Set: **wall-clock IOProc measure** (`measuredHz` ±2% at candidate). Chrome `"cadence"`. `cadence_tight_*` / `cadence_ready`; `liveAfterCadenceFrames`. Sole hunt **rate truth** with System Out Mix clock (#655) — Cadence≠candidate → wrongHz-Step from **measured** Cadence rate. Cadence owns the wait until Play\|Step. | UI `scrollIdle` / `dacReadyBeforeScrub` / FIR decay samples; TAP-claimed/`tapHz` ASBD. |
| **Play / Step** | After Cadence: Play when the clean-to-lock dial is met and those same clean IOProcs have a 16 or 24 depth. Step (`gridOff`) when post-Cadence off IOProcs reach the hunt-wait dial. One IOProc is 2048 real frames. Settings: IOProc allowances. Not a wall-clock park timer. Skip-why: `gridOff` / `musicIdle` (`musicIO=0`). | A separate 16-bit Play window; the retired flat-4 depth-window clear-out; `noWindow` label (removed). |
| **Mix** | Shared Music/Source Nominal sample rate. Hunt **pack identity** = Mix always. | Mix×L egress; analyser Same-PCM gold. |
| **Mix×L** | Mix rate × integer L after the interpolator. DSP-owned egress under PipeMode On. | Hunt pack rebuild rate; Mix dump Nominal. |
| **Egress R** | One packed egress rate under PipeMode Ready — **Mix** (DSP off / noop) or **Mix×L** (DSP on). Local DAC USB / AUHAL follow R via EgressClock. | Mix Nominal Set; hunt Cadence band. |
| **PipeMode Ready** | DSP on/off intent committed at one egress R (generation-gated). `PipeCoordinator`. | Hunt lock / Cadence. |
| **Same-PCM / `samePCMMix*`** | Analyser Mix-rate gold for Source / Unshaped / Shaped (`samePCMMixScratch`, `samePCMMixHop` = ÷L). | Hold/ZOH ×L Images; Solo undecimated FIR. |
| **`tapHuntNativeHz` / log `tapNative`** | TAP-claimed / phys ASBD Hz (chrome + sensors). **Not** Step authority (#655) — do not wait on TAP native before Cadence/Play; ignore `sensors.tapHz` for wrongHz-Step when Cadence==candidate. | Spectrum `tapNyquist`; test FFT locals sometimes called `tapN`; Mix wall-clock `measuredHz`. |
| **`egressAccepting`** | Local DAC render flag — 1 accepts PCM; 0 → silenceABL. | Hunt hard gate. |
| **`silence_egress` / `open_egress` / `egress_gated`** | Hunt hard gate through Mix/Cadence until post-lock unmute — DSP pack emit, DAC render, fan-out, and HTTP pump all drop while gated (#843). | Mute / `egressAccepting` alone. |
| **`scrollIdleDelay` / `finishIdleIfQuiet` / scrollIdle** | UI LiveScroll debounce only — chrome/layout gate while `isActive`. | Hunt Cadence. |
| **`dacReadyBeforeScrub`** | Post-lock DAC ready before Music scrub. | Hunt Cadence. |
| **`HALPressure.quietCallbacks`** | HAL load quiet threshold before pressure. | Hunt Cadence / UI scrollIdle. |
| **pack-lag absorb** | `may_absorb` while pack lags Mix. | Cadence ready / Play. |
| **Grid** | Sample-rate / 16\|24 integrity domain — sliding classifier, hunt, lock. | Lattice (retired alias). |
| **soft keep** | Lock-owned join: stay locked, no mute, no wipe (`keepLock`) — Design B: Music/DB seed never hard-leaves while `ownsLockRate`. | Hard leave commit. |
| **hard leave** | TAP/grid leave proof: **arm** → play_hold → **commit** mute → stop fanout → wipe → gate (mute on commit). | Soft keep / keep-prove abort. |
| **wipe** | Empty the play ring (claim catches write). | Silence (zeros while ring may still hold PCM). |

Searching for `settle` or `walk` also hits FIR decay and EQ/spectrum iterate — hunt wait is **Cadence**; candidate ladder is **hunt order**. Prefer the table.

### Cadence vs UI lifecycle

| Domain | Names | Role |
|--------|-------|------|
| **Hunt wait** | Cadence (`cadence_tight_*`, `cadence_ready`, chrome `"cadence"`) | After Mix Set until Play\|Step. |
| **UI scrollIdle** | `LiveScrollGate.scrollIdleDelay`, `finishIdleIfQuiet`, `allowsLayout` | Debounce chrome/layout; never gates Source/DAC. |
| **Post-lock DAC / unmute** | `dacReadyBeforeScrub`, `quantap_host_post_lock_wait_dac_ready`, `quantap_music_post_lock_is_dac_ready`; pack via `MixHuntPackGate.liveHz` (never `requestedFormat`) | USB/AUHAL ready before Music scrub; unmute fail-closes on live pack or DAC miss (#842). **#870:** `dacReadyTimeout` after one `huntPlay` fail-closes mute (no unmute / openHuntEgressAfterWipe); Design A OS Ready — coalesce only when rendering + physical match. **#872:** wait/retry poll programmed pipe after OS arm (not the hunt’s pre-arm Mix); `isRenderingRate`; physical cache refresh on play-skip/park/openEgressOnly; fail-close Source-may-move / DSP-silent. **#874:** PipeMode Ready handoff — Source → DAC held → Play-0 flush → open; pack-contract Mix restamp settle before unmute; belt `testPipeModeReadyHandoffSequenceLocked`. **#875:** `applyReadyOutput` silent while PipeMode transitioning; locked unmute skips `rebuildDownstreamDepth`; `mayOpen` stays closed until the Play-0 flush succeeds. **#882:** forbid coldStart after huntPlay Mix×L for lock — `mustForbidColdStart`; re-arm huntPlay silent:false; belts `testMustForbidColdStartAfterHuntPlayMixLForLock` / `testStartLocalDACPlaybackForbidsColdStartAfterHuntPlayMixL`. **#911:** mid-hunt DAC swap / depth retarget opens at current nominal + zeros while `holdsUntilLock` — never `.huntPlay` / Set / owned-R; Play programs once at the proven rate; belts `testBeltMidHuntDACSwapOpensNominalNoProgramPlayProgramsOnce` / `testBeltWalkDirtyPackTapRateGuessNeverApplies`. **#912:** first Start while `holdsUntilLock` opens at nominal + zeros — no `coldStart` / Set before Play; Play programs once; belts extend `testStartLocalDACPlaybackForbidsColdStartAfterHuntPlayMixL` / `testBeltFirstStartHuntHoldNoColdStartPlayProgramsOnce`. |
| **HAL quiet** | `HALPressure.quietCallbacks` | Load-warn / pressure floor — not hunt Cadence. |

Name UI/HAL waits with the rows above — not Cadence.

### Mix vs Mix×L vs egress R

| Rate | Who sets / owns | Used for |
|------|-----------------|----------|
| **Mix** | Hunt via `writeMixClock` (Follow Music only) | Music/Source Nominal; hunt pack rebuild; Cadence band |
| **Mix×L** | DSP interpolator under PipeMode On | Egress pack / Local DAC when DSP is on |
| **R** | PipeMode Ready (`requestEgress` / EgressClock) | Sole fan-out packed rate — equals Mix or Mix×L |

---

## Goal

Find the file’s true Mix rate **as fast as possible**, without locking a wrong Mix, and without **stepping past** the true rate when the grid is actually clean bit-perfect.

Balance: **Mix clock → Cadence (wall-clock measure) → look back, then Play or Step in IOProc units.** Hunting: Cadence≠candidate → Step to **measured** Cadence rate. After Cadence, clean IOProcs lock the rate and the 16|24 depth together; off IOProcs Step after the hunt-wait dial. The first 2048 frames after the Set are discarded. Look-back does not spend the hunt-wait. Locked low byte 00 holds; classified non-00 uses the scrub dial; unclassified / hard / pack / tap leave on one depth window. Never freeze the hunt on pack lag or TAP-claimed lag. Cadence owns the wait.

---

## Pipeline (who owns what)

```text
Apple Music ──(Mix Nominal / shared clock)──► TAP/Source (float @ Mix)
                                                    │
                                                    ▼
                                        pack (int @ Mix)   ← hunt rebuild identity
                                                    │
                                                    ▼
                              DSP (×L)  or  identity no-op (DSP off)  ← same hop count
                                                    │
                                                    ▼
                                        pack / egress (Mix or Mix×L)
                                                    │
                                                    ▼
                                            DAC / HTTP / grid
```

| Piece | Owner | Role |
|-------|--------|------|
| **Mix Nominal** | Quantap hunt apply | Sets Music's clock via Core Audio Mix. |
| **TAP / Source** | Core Audio + Music | Float PCM at whatever Mix we set. Cadence follows Mix after Mix Set. |
| **Pack** | Quantap hunt | Mix-side integer pipe after TAP float (**before** DSP). Hunt rebuild + `packHz` sensors use this rate — **never** Mix×L. |
| **DSP** | Quantap DSP | Owns oversampling (×L) or identity no-op when off — same TAP→pack→(DSP|noop)→egress→fan-out topology. Ingress Mix pack; egress Mix or Mix×L. Hunt does not compare Mix×L as pack. |
| **Hunt vote** | C++ `on_window` | Mix→Cadence→IOProc: look-back can lock early when the clean count and a 16|24 depth are already in hand; otherwise off IOProcs Step after the hunt-wait dial (`gridOff`). 16 and 24 share that clean count. Silence waits (`musicIdle`). Locked: low byte 00 holds; classified non-00 leaves after the scrub dial; unclassified / hard / pack / tap leave after one depth window. Held: one fresh clean window at the parked rate → Play (data only); a complete dirty live window or a Cadence-measured rate change → Park and the walk runs again on the hunt-wait dial (#908); silence waits (#897). |
| **Hunt apply** | Swift | Mix Set, **Mix-side pack rebuild** (+ DSP ingress adopt when DSP on), arm, DAC mute/hold, chrome. |

`tapNative == cand` after Cadence is tight is **normal**: Music plays *through* Mix. It does **not** mean “this is the file’s true rate.”

---

## Hunt loop

```text
1. Park / Step → choose candidate Hz
2. Swift: Mix Set to candidate (+ pack rebuild async — must catch up)
3. Measure Cadence (wall-clock IOProc ±2% — not TAP-claimed rate):
     • Cadence≠candidate + live Music → wrongHz-Step to measured Cadence rate
     • Cadence==candidate → chrome stays "cadence"; TAP-claimed/`tapHz` ignored for Step
     • bit-perfect IOProcs during Cadence credit the prove (positive only)
     • non-BP during Cadence must not burn the post-tight prove budget
4. After Cadence is in band — IOProc allowances (2048 real frames):
     look-back already has the clean count and a 16|24 depth → Play early
     clean IOProcs reach the clean-to-lock dial, with 16|24 → Play
     off IOProcs reach the hunt-wait dial, counted from Cadence → Step (`gridOff`)
     clean count met but depth still unset → Wait (do not Step)
     musicIO=0 / sparse / silence → Wait (frames not counted)
     seek / rate change → fresh Set (discard the first 2048 frames again)
5. Repeat until Play
```

### The verdict is binary (three IOProc classes, nothing else)

After the Mix clock moves there is a clear-cut point where Music is playing at the new rate with no SRC in the IOProc. The hunt only has to find it without being hasty about the clear-out:

| IOProc | Meaning | Hunt |
|---|---|---|
| **Off** — an IOProc with a bad sample | SRC, or a messy residual. | Counted only after Cadence. The hunt-wait dial of these IOProcs → **Step**. Look-back off frames do not spend that dial. |
| **Clean** — an IOProc with bad count 0 | No SRC in that callback. | Counts toward the clean-to-lock dial. **16 and 24 lock on that same count.** Depth: 24 can fold on one material stray; 16 folds only after one full depth window of pad-only samples. `quantap_grid_hunt_play_windows` still reports 24 → 1 and 16 → 2 for the classifier. That pair is not the lock timer — the clean-to-lock dial is. |
| **No information** — digital silence, `musicIO=0`, lost, or a sparse window | Proof of nothing. | Frames are not counted. Wait. |
| **Clean grid, depth still unset** — bad count 0, no 16 and no 24 | Not an off IOProc. | Wait. It does not Step when the off allowance is also full. |

One IOProc is `quantapTapIOProcFrames` (2048) real frames at every rate. Two 1024 callbacks are one unit; one 4096 callback is two. The first 2048 frames after each Set are discarded. When Cadence opens, the hunt looks back through the IOProcs since the Set. If that look-back already holds the clean count and a 16 or 24 depth, it locks early. Otherwise the hunt-wait dial is counted from Cadence, not from the Set and not from the look-back. Clean frames and off frames accumulate independently. Pack match, unset pack, and pack lag all read the hunt-wait dial (`lock_confirm_needed`). Play still requires pack at the candidate. A Cadence miss (outside ±2 %) still leaves immediately. `MixClockCadenceWait` multiplies one depth-window duration by the hunt-wait count; that poll is not the hunt's IOProc millisecond budget.

Defaults (Settings → Stability → **IOProc allowances**). Labels: “Wait before next rate”, “Clean IOProcs to lock”, “Scrub allowance”, with the resulting milliseconds at each rate in the family. Families share a dial. Milliseconds are `count × 2048 / Hz`.

| Rate | Hunt wait | Clean to lock | Scrub | Samples (wait / clean / scrub) | ms (wait / clean / scrub) | Cadence band |
|---|---:|---:|---:|---|---|---|
| 44.1 kHz | 2 | 2 | 2 | 4096 / 4096 / 4096 | 92.88 / 92.88 / 92.88 | ±882 Hz |
| 48 kHz | 2 | 2 | 2 | 4096 / 4096 / 4096 | 85.33 / 85.33 / 85.33 | ±960 Hz |
| 88.2 kHz | 4 | 2 | 4 | 8192 / 4096 / 8192 | 92.88 / 46.44 / 92.88 | ±1764 Hz |
| 96 kHz | 4 | 2 | 4 | 8192 / 4096 / 8192 | 85.33 / 42.67 / 85.33 | ±1920 Hz |
| 176.4 kHz | 8 | 4 | 8 | 16384 / 8192 / 16384 | 92.88 / 46.44 / 92.88 | ±3528 Hz |
| 192 kHz | 8 | 4 | 8 | 16384 / 8192 / 16384 | 85.33 / 42.67 / 85.33 | ±3840 Hz |

Defaults are also the floors: CD **2 / 2 / 2**, mid **4 / 2 / 4**, hi **8 / 4 / 8** (wait / clean / scrub). Reset to defaults restores them. Clean-to-lock is an independent dial (2 / 2 / 4 by family); it is not a fraction of `quantap_grid_depth_window_frames`. The unit is 2048 real frames. Each dial clamps from its family floor up to 64. UserDefaults key `ioprocAllowances`. The old `srcClearOutWindows` key is retired. The proving hover reads the live scrub dial (`IOProcAllowance.provingMark`).

### tap-probe.log

`QuantapRTLog` kind Note, drained by `TapProbeLog`. `grid-hunt ioproc` lines log immediately when the verdict or off count changes; while only the clean count grows they log once every **200** clean IOProcs. State transitions are never dropped. The Source sliding-feed `classify-off` diagnostic logs only when its values change (and still at most once every 5 s). `bits` on the lock line is the 16|24 decision.

```text
grid-hunt set hz=%d discard=1 ioproc (%d smp) huntWait=%d cleanNeed=%d scrub=%d
grid-hunt cadence hz=%d measured=%d err=%+.2f%% sinceSet=%d ioproc (%d smp %.2f ms) huntWait=%d cleanNeed=%d scrub=%d
grid-hunt look-back hz=%d examined=%d ioproc clean=%d off=%d need=%d
grid-hunt wait hz=%d off=%d/%d
grid-hunt ioproc hz=%d phase=hunt|locked verdict=clean|off clean=%d/%d off=%d/%d
grid-hunt lock hz=%d bits=%d early=%d clean=%d/%d
grid-hunt off-grid hz=%d why=gridOff allowance=%d/%d next=%d
grid-hunt scrub hz=%d off=%d/%d
grid-hunt scrub-clean hz=%d
grid-hunt leave hz=%d why=%s off=%d/%d next=%d
grid-hunt hold00 hz=%d low=00
```

`why` on leave is `allowance`, `hard`, or `immediate`. The keep counter uses the same line with `why=keep-unproven` or `why=wrong-rate`. `early=1` means the look-back already held the clean count when Cadence opened.

16 vs 24 at the lock: `bit_perfect_bits(confirm16, confirm24, depthFoldedBits)`, and if that is neither 16 nor 24, `depthFoldedBits` when it is 16 or 24. The lock line logs `bits=`. A 16-bit confirm of 1 is below `play_windows(16) == 2`, so the classifier returns 0 and the depth fold supplies 16. That is the same clean count as 24. Do not add a longer 16-bit clean dial. Post-lock, a messy run whose recovered word rounds to low byte 00 holds; 01, 02, FE, FF and other material bytes use the scrub dial. Unclassified offs, a hard residual, pack≠lock, and tap native on another rate still leave after one depth window. `wrongHz` leaves on that window.

A false Play never reaches a listener: egress opens after a ring wipe (a new ring generation, so no byte packed before it can land after it), the DAC restarts its pre-roll and holds two source blocks before it outputs, and a committed leave-lock hard-gates DSP pack emit / DAC / fanout / HTTP and drops the rings (#843).

**Locked:** while locked at the same rate, an unclassified off run still leaves after one depth window (8 × the live read quantum). A classified non-00 off (ULP 01/02/FE/FF, or any other material low byte including 0xFD) leaves after the scrub dial of real frames. Low byte 00 holds for the episode. A dyadic-clean IOProc clears the scrub count. Hard residual, pack≠lock, and tap native≠lock leave on the one-window path. A rate change (Cadence ≠ lock) still re-hunts immediately. Keep-prove counts the same 2048-frame IOProcs from the keep arm: clean pack-ready callbacks release once the clean-to-lock dial is met; a wrong rate drops immediately; if the clean count is not met within the scrub-allowance dial, including while pack depth or rate is still rebuilding, the keep logs `grid-hunt leave why=keep-unproven` and the hunt restarts. Belts `GridSourceLeaveLockBeltTests` and `GridProveMaskTests.testDepthNeverRebuildsLeavesKeepWithinScrubAllowanceEveryRate`.

**Held (#897):** when the hunt is exhausted (Step with no next rate) the mix stays at the last rate in `held`. Held still counts its own clean and dirty listens in complete depth windows (`heldCleanWindowAtCandidate`). A complete window with every listen clean 16|24 → Play: data only, no Set, no reseed park, candidate unchanged. Held is not terminal on off-grid: a complete live window that carried dirt (partial, silent, lost and sparse listens never Park) or a Cadence-measured rate change (`wrongHz`, immediate) resumes with a Park. The re-hunt then uses the hunt-wait IOProc dial at each rate, opening rung and later rung alike. Silence (`musicIO=0`, silent, lost) is no evidence — no Park. Belts in `GridMixHuntTests` (`testBeltWalkEndHeld*`, `testBelt203OffGridReWalksNeverTerminalCleanMidWalkPlays`, `testBeltHeld*`).

**Mid-hunt Local DAC (#911):** while the hunt holds the DAC (`holdsUntilLock`), a device swap or depth retarget opens the newly picked device at its current nominal and feeds zeros — no rate Set, no owned-R stamp, no `.huntPlay`. Play at the proven rate is the first program (skipped when the nominal already matches). A dirty walk window whose pack/TAP claims another rate never applies (`d.apply == 0`); only Cadence-measured `wrongHz` Parks.

**First Start Local DAC (#912):** while the hunt holds the DAC (`holdsUntilLock`), first Start opens the device at its current nominal and feeds zeros — no `coldStart`, no rate Set. Play is the first program (skipped when the nominal already matches). No usable nominal → skip Set. Post-Mix×L forbid-coldStart re-arm unchanged.

**Design A clear (Source→clear, #838):** while locked Source Off run is open (before leave-lock commit, #888), TAP ingest and `cutFrames` name the same Off tail — `quantap_tap_path_on_buffer` does not `ringWrite` an Off IOProc that `on_window` skipped (cadence miss/lost → reset before Off); keep only audio before `ioprocFirstOff`. `wipeFromFirstOff` and GridHuntVote `cutFrames` (from `ioprocFirstOff` on opening Off) remain the sole rewind owners. Outside that Off run, dyadic Off still packs so Spectrum chrome publishes. Off-tail wipe takes the fan-out barrier first via `wipeHuntEgressRings` → `wipePlayPath` before `fanout.stop` / disable ingest — no newest-discard while Fanout copies (#846).

### Rules (normative)

1. **Cadence owns wait** — chrome is Cadence until Play. Off/Play only after cadence is tight at the candidate. One cadence window **is** the 16/24 depth window: `noteCadence` closes when accumulated frames cover 8 live read quanta (4096 @44.1/48, 8192 @88.2/96, 16384 @176.4/192) and commits the depth fold on that close (`quantapGridHuntCadenceHopsPerWindow` stays 8 quanta; an unset rate still closes after 8 pinned callbacks). The close bumps `cadenceWindowSeq` even when an Off IOProc already voted on that callback — only the vote dedupes.
2. **Look-back does not spend the hunt-wait** — frames before Cadence, and the opening call's frames after the first 2048 are discarded, are look-back only. A clean look-back that already has the clean-to-lock count locks early. A messy look-back does not shorten the post-Cadence off allowance.
3. **Hunting off-grid is the hunt-wait dial** — after Cadence, off IOProcs of 2048 real frames (`musicIO=1`, not silent, not lost, not sparse) count toward Step (`gridOff`). Defaults 2 / 4 / 8 by family (#1665 floors). Opening and later rungs use that same count. There is no extra opening depth window. Silence consumes nothing (`musicIdle`). Do not treat `tapNative==cand` as “stay.” `parkToMs` is always −1.
4. **16 and 24 lock on the clean-to-lock dial.** The depth comes from `bit_perfect_bits`, or from `depthFoldedBits` when that classifier is still 0 and the fold is 16 or 24. `play_windows` (24 → 1, 16 → 2) stays inside the classifier. It is not a second timer. Play also needs a clean IOProc in hand and pack at the candidate. The Swift `tapGridConfirm*` counters are chrome only.
5. **A clean IOProc with no depth waits.** It does not Step just because the off allowance is full. Off frames and clean frames accumulate on their own counters. A single off does not zero the clean count.
6. **Pack must follow the candidate at Mix** — Swift rebuilds **Mix-side** pack after every park/step. DSP×L is not hunt pack. Pack lag is our gap, not Apple’s.
7. **Pack lag must not freeze Off→Step** — Play still requires Mix-rate pack match; leaving a wrong Mix must not wait forever on a stuck pack.
8. **Pack rebuild is async** because mute + ring adopt cannot run inside the RT IOProc. It should finish in tens of ms when always invoked; if it skips/aborts, fix the apply path — don’t block the hunt.
9. **DSP is downstream handoff** — when DSP is on, hunt adopts Mix-rate DSP ingress; egress at Mix×L is DSP-owned, not a hunt sensor.
10. **Leaving a lock cancels an unfinished live-rate handoff** — hunt leave clears the Source→Sink live-rate handoff flag and its poll count (`halCancelLiveRateHandoff`), as Stop already did, so a later lock cannot fail-open a stale handoff and program the DAC at the park rate while DSP is mid-rebuild.

---

## Pack lag (definition)

After Mix Steps (e.g. 48 → 44.1), Mix/TAP move first. Pack is rebuilt on the session path. Until that finishes:

```text
cand=44100  cad≈44100  tapNative=44100  pack=48000   ← pack lag
```

- **Play** stays blocked (correct — don’t emit the old container as the new rate).
- **Off→Step** must still be allowed (otherwise Cadence stuck forever — Money 2026-10-11).
- Swift must still **rebuild pack** so Play can open when 16|24 confirms.

---

## What not to use as “true rate”

| Sensor | Means |
|--------|--------|
| Mix wall-clock `measuredHz` (±2% Cadence) | **Sole** hunt rate truth with System Out Mix Set (#655). Cadence≠candidate → wrongHz-Step here. |
| `tapNative` / `sensors.tapHz` | TAP-claimed phys/ASBD — **never** Step authority. `tapNative == cand` only means Music is on our Mix. |
| Not 16\|24 after dyadic check | Step (Off/clean path after Cadence). |
| Hunting Off / dirty live window | After Cadence, counts toward the hunt-wait IOProc dial → Step (`gridOff`) (#887 / #1665). Locked leave-lock: Source one-window Off commit (#888). |
| Pack == cand | Pipe caught up; Play may proceed if 16\|24. |

---

## Field lessons

| Symptom | Cause |
|---------|--------|
| Speak stuck Cadence @ 48k, soft mess | Wrong Mix (192 SRC’d); old `#292` tapKnown shield blocked Step; pack lag blocked Cadence. |
| Money Step 48→44.1 then Cadence forever | Pack stayed 48; pack-gate froze further Off→Step. |
| Queen 44.1 SRC @176.4 never Played (`c16=c24=mod=0`) | Dyadic check then Step (no Play without 16|24). |
| Queen true 44.1 endless Step loop | Step before dyadic check (`c16=0`); wait grid windows then Play or Step. |
| True 96k first-arm miss (retry OK) | Cadence opened with `musicIO=0`, first live tick still hop-residue `ioprocBad` → Off→Step; ~140ms later `slide=on`. Hunting Off grace = one depth of live frames after Cadence open. |
| Have a Cigar 96→192 missed lock first hunt | Leave-lock / DB park at 192 with live Music: Cadence opened with `musicIO=1`, so old grace (musicIO=0 only) skipped; hop residue Off→Step past true 192; second hunt locked. Hunting Off grace now arms on every hunting Cadence open. |
| DSP-off 44.1 stuck at 192 Cadence | Continuous Off won listen → cadenceSeq frozen → seq-based Off grace never ended. Grace now counts live frames. |
| software→USB silence / no DAC VU after #308 | `holdSilentForSwitch` left `accepting=0`; restamp never resumed. Resume accepting + bit-perfect gain after silent USB restamp. |
| DSP-off choppy after Mix shrink | Capture stayed `dspOn` until late push → TapPath wrote stopped ingress ring; egress starved. Flip dspOff inside prepare; USB Mix stamp with clock write. |
| DSP-off Mix pack then USB `Set 705600` (~5–7s) | USB Mix stamp triggered device refresh/handshake; stale per-UID `dspEnabled=true` restored DSP on → Mix×L while pack stayed Mix. Global `false` wins over stale UID; stamp uses explicit Mix pipe. |
| Cold DSP-on → off choppy (Mix Set OK) | Stamp wrote Mix USB + `ringFormat` while AUHAL Input client stayed Mix×L; `playAndWait` early-returned on clock+ring and never restarted the client. Skip play only when client rate matches; rebuild forces adopt when `!clientMatchesPlayRate`. |
| DSP-on Cadence @ 48k, pack rebuild `want=768000` | Hunt used `pipeFormat` (Mix×L) as pack identity; sensors still Mix-side and lagged. Decouple: hunt pack = Mix only. |
| After Mix-only pack: `still-lagging want=44100 now=48000` | `rebuildDownstreamDepth` → `adoptCommittedFormat` HAL Get re-clobbered loopback; `reconfigureDSP` kept dsp ingress at old Mix. Stamp candidate + `reconfigureDSP(ingressHz:)`. |
| Music/Mix already @192, park-head cand 44.1 stuck Cadence forever | Old vote waited TAP-claimed native before Step; Cadence wall-clock already showed 192. **#655:** wrongHz-Step from **measured** Cadence rate when Cadence≠candidate — TAP-claimed is not authority. |
| Cadence @ cand, `tapNative` stuck at previous Mix, `cadReady=0` | `writeMixClock` stamped pre-Set ASBD into `tapHuntNativeHz`; cadence-tight gate reset forever. Clear tapNative on hunt Mix hop (historical; TAP no longer gates Cadence/Step — #655). |
| Cadence matched @192 then long Cadence again | MixClock cadence match / resolve stamped lagging phys (176.4) into cleared `tapNative` → C++ Cadence reset (Money serial wait). Keep unset while behind; stamp match/ahead only until phys catches up. |
| Rate hop Cadence ≥10s (44.1→176.4) | Leftover MixClock `waitForTapCadenceThenFinish` (200×50ms) raced hunt Cadence / behind tapN re-stamp after match. Cancel wait on park/step; yield while `holdsUntilLock`; refuse behind tapN; refresh tapN after Set. Wait is now **match-or-miss** inside one Cadence prove wall — miss logs `why=` (tap-behind / mix-not-at-want / …) instead of burning 10 s. |

---

## Owners checklist (apply path)

On every **park** and **step**:

1. Mix Set to candidate (clear `tapHuntNativeHz` on hunt hop — unset matches).  
2. `rebuildHuntPackIfLagging` (stamp Mix-side pack at candidate + DSP ingress adopt with explicit Hz; log want=Mix — never Mix×L; must not still-lag).

DSP-off: same topology with identity noop hop — Mix pack lands in `dspInputRing` and identity-copies into the egress buffer.
`preparePackedMixForDSPOff` joins Mix×L writer, shrinks egress to Mix, then flips
capture `isUpsamplingEnabled` **inside prepare** so TapPath packs TAP→buffer
immediately (no dead ingress starve before session push). `stampRingFormatForDSPOff`
is Mute·Stop only and clears owned R (`ioPhaseTargetHz = 0`); play owns the one Mix USB.
Design A: [`dsp-pipe-state-machine.md`](dsp-pipe-state-machine.md). `stampHuntMixPack`: DSP-on uses `dedicatedDSPIngressRing` + always `syncDSPRunCommands` (same topology as DSPLoop On; no inline `PCMRingBuffer` mint without rebind — #848); DSP-off must `buffer.reset` Mix.
  
3. Arm C++ listen at candidate.  

C++ vote does not rebuild pack; if pack still lags, Off→Step continues the hunt while Swift catches pack up.

## DSP-off prepare generation (cold clamp→restore)

Topology stays **TAP→Mix pack→(DSP|noop)→pack→fan-out**. Async `preparePackedMixForDSPOff` joins the Mix×L writer then shrinks egress to Mix. Cold launch often **clamps** DSP off (empty caps) then **restores** from store — the stale prepare must not commit after restore re-armed Mix×L (field: `dsp-off mix-pack ready` then `Set 705600`, cold DSP-on silence until toggle).

`DSPPipeGeneration` bumps on every DSP on/off intent. Prepare commits only while `mayCommitPrepare` (session off + generation current). After prepare, Off Ready (`mixReady`) and unmute (`restorePlaybackAfterPipeModeReady`) also require `mayCommitPrepare` with this Off job generation — `!isUpsamplingEnabled` alone must not open egress (#831). Abort after join restores Mix×L via `reconfigureDSP` + rebuild — never leave Mix pack under a Mix×L DAC clock.

## DSP-off egress clock (pack-follow)

Topology: TAP→Mix pack→(DSP|noop)→pack→fan-out. `followPackRate` / `gatedRate` stay belts. `writeDACOutputClock` does not apply them — Debug asserts want already matches `EgressClock.resolve` and `DACIOPhaseMachine.clockDecision`. Delete the belts after field rows 1–3 and 9b. Field @40b08c8: `dsp-off mix-pack ready out=44100` then `physical 705600` starved the Mix pack.

---

## Float PCM unit-dyadic vote

### Premise

Apple Music Hi-Res delivers **float32** PCM from the decoder. Samples land on float32 ULP unit-dyadic residuals (`0`, `~0.125`, `~0.25`, `~0.5`), but the legacy shape vote rejected windows on `24m ≥ 0.24` (`why=vol`) before the per-sample unit-dyadic check could run. Speak to Me @ 192 kHz is the canonical field case.

We accommodate Hi-Res float PCM **without** raising `maxVolumeMean` globally.

### Rule

After the usual residual histogram (`fixed[]`, `residual[]`, `meanBest`, bins) on **CATap float32** (`isFloatTap`):

1. Run the normal shape vote (`quantap_grid_on_window`). Any residual in the messy band `[0.3125, 0.45)` is off — the same per-sample veto as the sliding grid. A window mean under `0.12`, or a messy fraction under 8%, does not keep that window on-grid. `depth-lsb` `onGrid` follows this veto.
2. If it fails and `isFloatTap`, check **on the unit-dyadic grid** first (`quantap_grid_window_on_unit_dyadic`):
   - Every sample residual must land in unit-dyadic bins only (`hit` / `quarter` / `unitDyadic25` / `half`; messy band empty).
3. When on the unit-dyadic grid, run **float PCM unit-dyadic pass** (`quantap_grid_float_pcm_unit_dyadic_pass`):
   - Rejects constant-buffer volume smear (`meanBest ≥ maxVolumeMean` on a repeated float).
   - No 99% int24 round-trip majority.
4. On pass: window is **on-grid**, run `quantap_tap_lsb_zero_stats` / `depthVerdict` as today, set `floatPCMUnitDyadic`.
5. When **not** on the unit-dyadic grid, fall through to existing messy / vol / shape off-grid tags — do not remove `messyRate` from histogram bins (`z/q/d/m/h` logging stays).

Integer TAP (non-float ingest) is unchanged: no unit-dyadic override.

### Grid window

`windowFrames` is **16384** (`confirmWindows` is **2**). Two on-grid windows at 44.1 kHz is **744 ms** of clean audio. At 192 kHz one grid window is **85 ms**; two windows is **171 ms**.

### Hunt / chrome

- On-grid via unit-dyadic pass does **not** sticky-set `modified24` — shape-only off-grid must not fuel hunt step / locked rehunt when cadence and pack match.
- `shapeOffGridCountsAsModified` (`TapHuntGridBridge`) is the belt on the ingest path.
- Chrome: `floatPCMUnitDyadic` on `CaptureChrome` drives “Float PCM Hi-Res · confirming…” while grid confirm ramps; no orange from shape alone.

### Off-grid log tags

| Tag | Meaning |
|-----|---------|
| `unit-dyadic` | Float TAP, not on the unit-dyadic grid (messy below fader band or partial unit-dyadic mass) |
| `mess` | Messy band filled |
| `vol` | Volume-shaped residual (fader pile or integer TAP) |

### Code

- `quantap_grid_window_on_unit_dyadic` / `quantap_grid_float_pcm_unit_dyadic_pass` / `quantap_grid_probe(..., isFloatTap, ...)` in `TapGridBinsProbe.cpp` / `TapGridBinsTapRead.cpp` (`TapGridBins.h`)
- Swift chrome reader: `AudioFormatAnalyzer.isOnUnitDyadicWindow` (`DiagnosticsPanelPresent.swift`) — thin forwarder over the C vote

### Tests

- `AudioFormatAnalyzerGoldenTests`: exact i24→float on-grid via shape; unit-dyadic rescues high mean when on the unit-dyadic grid; fader / constant-buffer golden still off-grid; `why=unit-dyadic`/`mess`/`vol`.
- `GridMixHuntTests`: `shapeOffGridCountsAsModified`; high `m` with `modified24=false` does not strike.
- `CaptureChromeTests`: float PCM quality help string.
