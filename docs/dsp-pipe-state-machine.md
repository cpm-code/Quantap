# DSP pipe state machine (`PipeMode`)

**Status:** normative (issue #315 / audit P0 #321). Single-writer + noop hop + cold one-reconcile + remote intent: clamp / restore / Diagnostic / Volume / remote profile route through `applyPipeMode`; Off Ready commit is `commitPipeReady`; On Ready commit is `commitPipeReadyOn` (A2); handshake owns the first transition.  
**Code:** `PipeMode` / `PipeModeReadyHandoff` in `PipeMode.swift`; `DSPPipeGeneration` in Capture TCC MixClock diag; session API `StreamSession.applyPipeMode` (`PipeCoordinatorHop/Commit/Ready/ReadyHandoff`); parameters/engine in `DSPCoordinator+*`.  
**Orthogonal to:** grid hunt (`docs/grid-hunt-e2e.md`, `docs/grid-session-state-machine.md`). Hunt Sets Mix + Mix-side pack only — never programs Mix×L.

Where this note disagrees with older DSP-off gate comments on **pack / USB / AUHAL client ownership**, this note wins.

---

## Topology (locked)

```text
TAP → pack → (DSP | noop) → pack → fan-out
```

Same hop count on or off. Hunt pack identity = **Mix always**. DSP owns ×L (or identity noop when off). Egress pack is Mix (`mixReady`) or Mix×L (`mix×LReady`).

---

## Machine

```text
mixReady ⇄ mix×LReady
    │           │
    │ toggle / clamp / restore (intent only)
    ▼           ▼
 transitioningOff / transitioningOn   ← mute, gen bump, join writer
    │           │
    ▼           ▼
 commit pack + USB Nominal + AUHAL client as ONE transaction (egress rate R)
    │           │
    ▼           ▼
mixReady     mix×LReady
```

Orthogonal to hunt phases `idle / hunting / held / handingOff / playing`. Hunt never enters `PipeMode` writers for Mix×L.

### States

| State | Capture egress | USB Nominal | AUHAL client | Capture dspOn |
|-------|----------------|-------------|--------------|---------------|
| `mixReady` | Mix pack | Mix | Mix | false (noop hop) |
| `mix×LReady` | Mix×L pack | Mix×L | Mix×L | true |
| `transitioningOff` | join Mix×L writer; no new ×L | hold / mute | held | intent off |
| `transitioningOn` | arm ingress Mix; build ×L | hold / mute | held | intent on |

### Invariants (Ready states)

1. **One egress rate R** shared by: play pack `buffer.format`, `ringFormat`, USB Nominal, AUHAL Input client. Break any → silence or choppy.
2. **Hunt pack identity = Mix always** (even in `mix×LReady`).
3. **DSP hop always present**: real DSP or identity noop — never a different topology.
4. **Single writer** for pipe mode: `applyPipeMode` owns capture flip + USB + client restart. Volume / Wire / hunt Play / endpoint reconcile **request** mode; they must not Set Nominal themselves when mode disagrees.
5. **Generation** (`DSPPipeGeneration`) covers the whole transition; stale transition aborts and restores the **target** Ready state, not a half-shrunk pack.
6. **Integer AUHAL retry (P1-3):** every Ready commit clears sticky `integerDeclined` and restarts the Input client at R; chrome shows decline status + rate. Float is never treated as healthy for the integer grid.

### Transition recipe

**Off (`mix×LReady` → `mixReady`):**

1. Intent off + bump gen + mute  
2. Join Mix×L writer (`runDSPOffPrepareAndStamp`); retain pipeline across run join (no process-after-destroy / smooth OOB)  
3. If gen stale or intent flipped → abort / restore ×L  
4. Shrink pack to Mix, flip capture dspOff **inside** commit  
5. When the rate is already proven, one silent `requestEgress(.pipeReadyOff)` sets USB + AUHAL client + `ringFormat` to Mix together (not a Volume/Wire restamp), including when the previous DSP rate is itself a grid step (44.1×4 = 176.4). That program leaves clock, client, and ring matched; the rebuild in the same Off does not Set again. While the rate is unproven (hunt / held), the DAC stays silent at its current rate — clear the final rate, do not Set USB.  
6. Unmute / resume accepting only while `DSPPipeGeneration.mayCommitPrepare` (this Off job gen + session Off) — matches On’s `mayCommitOn` before `mixTimesLReady` (#831)  
7. → `mixReady`

**On (`mixReady` → `mix×LReady`):** mirror — arm ×L before any USB Set; never leave Mix pack under Mix×L clock.

**Cold launch (P0-3):** `handshakeRendererCaps` is the sole first transition:

1. Caps settle (HAL / GetProtocolInfo). Cached remote caps are reused only for the same renderer (`RendererCapabilities.reusesCachedRemoteCaps`, #812).
2. Local DAC prefs seed (L mode / bits / volume) — **no** pipe flip.
3. **One** `reconcileDSPWithEndpoint` → at most one `applyPipeMode` (clamp-off **or** restore-on **or** keep).
4. If still on after reconcile: `computeAndApplyDSPMultiplier` — reconfigure FIR only on **keep-on** (`quantap_dsp_cold_should_reconfigure_after_reconcile`). Restore/clamp already own their Tasks.

Init `restoreDSP` adopts prefs + arms clocks only — **no** early `Task { reconfigureDSP }` (`quantap_dsp_cold_reconfigure_before_first_handshake` is 0). Do not call multiplier before reconcile (`quantap_dsp_cold_multiplier_before_reconcile` is 0) — that clamped Off then raced restore On (field #314). While endpoint caps are still unresolved (`quantap_dsp_caps_unresolved`) the enable gate never blocks, so the clamp and the multiplier pass leave a restored On alone and the reconcile after caps land decides. A clamp on a known-unsupported endpoint runs the session Off without writing prefs, so the saved On survives.

---

## Why this exists (field)

Session pain (#306–#314) was fixed by overlapping gates, not one owner:

| Concern | Fragmented owners (pre-SM) |
|--------|----------------------------|
| Session intent | `isUpsamplingEnabled`, `dspUserChoseOff`, UserDefaults global, per-UID `dspEnabled` |
| Capture path | `capture.isUpsamplingEnabled`, ingress vs egress rings, `adoptMixPipeAfterDSPOffPrepare` |
| USB / AUHAL clock | `allowOversampledClockForDSPOn`, oversample epoch, `quantap_local_dac_dsp_off_follow_pack_rate`, `dspOffMixHz` |
| Play client | `ringFormat`, AUHAL Input client rate, `clientMatchesPlayRate` early-return |
| Async serialize | `DSPPipeGeneration`, oversample stamp epoch |

Each gate fixed one race; the next lived in a **different owner**. `PipeMode` collapses Ready-state truth to one egress rate R under one writer.

---

## API

```text
applyPipeMode → applyPipeTransition → commitPipeReady (Off) | commitPipeReadyOn (On)
restampPipeEgressIfReady  // Volume / Wire at R while Ready
```

Passthrough rule: **one intent in, one R out.** UI / clamp / restore / Diagnostic / **remote profile & menu** call `applyPipeMode` only (P0-5: never assign `isUpsamplingEnabled` from `applyRemoteRendererProfileSettings` / `applyProfileDSPIntent`). Off Ready stamp is `commitPipeReady`; hop unmute after Off prepare is gen-gated with `mayCommitPrepare` before `mixReady` (#831); On Ready stamp is `commitPipeReadyOn` (A2 — gen-gated `mayCommitOn` before `mixTimesLReady`). Volume restamps at R while Ready — never a side bridge to Mix×L.

`adoptDSPSettings` / launch `restoreDSP` may assign enable as bulk prefs before the pipe is live.

### Topology progress (P0-2)

Hops: `tapPack → dspOrNoop → egressPack → fanOut`.

Ready states install the Process hop (`PipeProcessHop`):

- `mixReady` → **noop** — TAP packs Mix into the `dspIngress` ring and writes Mix into ingress; when Off aliases shared format, ingress is the egress ring (P2-e one write).
- `mix×LReady` → **dsp** — TAP packs Mix int32 into the `dspIngress` ring; Quantap.DSP writes Mix×L egress. A healthy ingress wait is not a starve. `quantap_dsp_loop_starve_note` counts a wait only when a block is late.

Off no longer short-circuits to TAP→egress. Same hop count on or off; toggle swaps identity ↔ ×L and egress rate R.

Hunt Play/Step: Mix Set + Mix-side pack only — out of scope for this SM.

---


---

## Intent store (P1-6)

Runtime Ready truth is **only** `pipeMode` + session `isUpsamplingEnabled` under `applyPipeMode`.

Persisted hierarchy (`DSPIntentTruth`):

1. `dspUserChoseOff` — sticky user veto (blocks restoreOnFromStore)
2. Global `isUpsamplingEnabled` UserDefaults — launch / toggle persist
3. Per-UID `dspEnabled` — must not contradict (1) or (2); heal on reconcile / launch restore

Downstream mirrors (not independent stores):

- `capture.isUpsamplingEnabled` — via `pushDSPSettingsToCapture` only
- LocalDAC oversample allow — Ready-derived clock gates

`LocalDACEndpointStore.storedDSPEnabled` and reconcile heal use this hierarchy so a stale UID `true` cannot re-arm Mix×L after the user turned DSP off.

---

## Software↔USB silent switch (P1-7)

PipeMode-adjacent transaction (`DACSilentSwitchTransaction` / `withSilentSwitch`):

```text
mute → restamp R (if idle hog) → waitForDeviceRate → latch Feature Unit → resume accepting=1
```

`settlesDeviceRateBeforeResume` (#661): Volume/Wire silent restamp waits for Nominal/physical before unmute. Always resume even when restamp is skipped (live IO Nominal stays in adopt-in-place). Nested restamp inside an outer silent window writes the clock only.

Live Nominal-lag reopen (`reopenLocalDACIfNominalLagsPipe` in `SessionOutputControllerMonitor`): `mayReopenClockOnly(dacIOLive:)` — live → silent Ready adopt only; idle hog may clock-only (#661; FileSplit peel #662; preferred-appear reopen #657).

### Local DAC IO phase (`DACIOPhase`)

Ready → Reopening → Settling → Ready. One writer for Nominal / physical / ASBD / AUHAL Stop·Start / Feature Unit heal. Field: headphones click on **reconfigs**, and field often hears two bursts (lock-in + before-music) — not a two-Set blessing. `DACIOPhaseMachine` coalesces rate-change storms (skip Settling-same-R; `mayProgramEgress` softens a second huntPlay when R already owned — **#870** still forces program when !live or ring not at want; session `egressPlayOrHog` coalesces only when `isRendering` + physical clock match). `waitForDeviceRate` publishes Ready only via `afterPhysicalSettle` when USB physical matches want; timeout or unknown/miss stays Settling + requested target so same-R storms `skipSettlingSame` (not a false Ready ahead of USB — #845). A later different want is `clockDecision == .program` (`testDACIOPhaseTimeoutReadyAtAProgramsDifferentWant`). Nominal-lag reopen does not invent Ready. **Downstream:** `present` vs `absent` — teardown/`releaseHog` calls `afterDownstreamLost()` (Ready, targetHz=0) so unplug → next attach needsProgram; when Ready/Settling owns `wantHz` while present (`alreadySettled`): **Settling** + owned want → refuse (coalesce) even when client cleared (#723 — #708 stamp client-clear must not re-arm Stop·Start mid-settle; field DAC clicks / DSP Off @44.1 chop); **Ready/Reopening** skip Nominal/heal/Stop·Start only when **clock+client both match** (#708) — even if HAL ASBD bit-width still disagrees (depth deferred to the real rate hop / `pipeReadyOn`). DSP-off stamp Mute·Stop zeroes `clientSampleRate` while target often already equals Mix want; soft reopen without StreamFormat left stale client vs Mix ring — `mayRestartAUHAL` / `mayProgramEgress` on Ready/Reopening must still allow StreamFormat adopt when client/clock disagree. Every Nominal / ASBD / Stop·Start / heal logs one program line with its reason; program only when something real changes (Hz owned + present ≠ bit-width-only re-Set). Hunt Steps never USB-program; adopt owns the one restart while Settling.

**Oversampling coalesce:** when DSP is on, `EgressClock.resolve` upscales Mix want → Mix×L (`multiplier`) so the DAC is not programmed at source rate then again at OS egress. `quantap_local_dac_dsp_off_follow_pack_rate` never snaps Mix×L → Mix pack while OS is armed (pack may still be Mix during On Ready rebuild).

**Design A (locked):** sequential blocks before clean play — (1) Source ready (Mix/Cadence rate known); (2) OS On/Off → final egress Hz (Mix or Mix×L) decided before any DAC USB (`armStoredOSBeforeDACProgramIfNeeded` + `intendedFinalEgressHz` at handingOff; Off = noop through pack→fan-out, On = DSP in path, DAC = fan-out only); (3) **one** DAC program via this SM at that Hz (Downstream / ClockDecision / `skipMixPendingFinal`; huntPlay owns USB when store-restore armed); (4) clear buffers / unmute — **#870:** post-lock `dacReadyTimeout` fail-closes mute (no clear→unmute) when Local DAC never rendered the locked pipe; **#872:** Ready wait/retry poll the pipe restamp actually programmed after OS arm (Mix×L), not the hunt’s pre-arm Mix; refresh the cached physical ASBD on already-rendering play skip / park-silent resume / openEgressOnly; **#874:** PipeMode Ready handoff locks unmute order — Source confirm (`waitPipeModeSourceRateConfirmed`) → configure / On prepare (`mayConfigureOn`) → DAC Ready while held → Play-0 flush (`playZeroWipeOpen` / `playZeroWipeDone`; a ring wipe only — it never seeks Music. Play-from-zero stays closed until Music is playing, and only a hunt that found the rate may open it (`quantap_play_from_zero_permits`)) → open (`PipeModeReadyHandoff.mayOpen`); streaming On does not push DSP until Source confirms; miss → silence. **#875:** while PipeMode is transitioning, `applyReadyOutput` stays silent (`!pipeMode.isReady`) so Off/On prepare cannot open Mix×L residual before Play-0; locked unmute settle skips `rebuildDownstreamDepth` when `ownsLockRate`; Off `apply()` arms Mix noop ingress for TapPath honesty. Forbidden: audible Mix play then late Mix×L hop (#685 failure mode). Hunt/pack stay Mix; DAC USB only at final — SM gates every Mix Set when `finalEgressHz` is Mix×L (belt under `writeDACOutputClock`). coldStart / pipeReadyOff USB deferred while store wants On (launch leaves DAC alone; post-lock one Mix×L huntPlay). **#882:** coldStart is true first bring-up only — once huntPlay programmed Mix×L for the lock, `startLocalDACPlayback` forbids coldStart and re-arms huntPlay silent:false (`mustForbidColdStart`). Adopt `alreadySettled` / `!mayRestartAUHAL`: Settling + owned want → no USB even when client cleared (#723 coalesce); Ready/Reopening → no USB **only when clock+client both match** (#708). Stamp Mute·Stop cleared client must still StreamFormat-adopt on Ready/Reopening (not soft reopen stale). Stop while **Ready** (owned R) parks digital silence and keeps AUHAL Started (`shouldParkSilentKeepAUHAL` / `ioParkedSilentKeepAUHAL` — no Stop·Uninitialize edge; Settling and Reopening take the full Stop — #847); Start resumes open egress only. Soft Initialize+Start only when the unit was actually Stopped (legacy idle-hog path). Live+settled: open egress / staySilent (rebind ring; no muteStop). Monitoring DSP Off: stamp Mute·Stop only (no USB; clears Mix×L client / isLive); play skips muteStop when already stopped and owns one USB+Init·Start; staySilent Ready defers Feature Unit heal to unmute/monitoring restore; On hop defers client restart when Ready commit follows. Callers pass final R once via `EgressClock.resolve` before `requestEgress`. **#747 locks:** `writeDACOutputClock` is assert-only on that want (Debug `debugAssertWantAlreadyResolved`; `quantap_local_dac_dsp_off_follow_pack_rate`/`gatedRate` stay belts until field 1–3/9b green — do not delete on CI alone); `commitPipeReady`/`commitPipeReadyOn` call `PipeModeEgress.debugFailUnlessAllMatch` after the USB transaction (defer coldStart returns without program/assert); oversample-allow assigns ⊆ `{armDSPOffOversampleGate, allowOversampledClockForDSPOn}` (Design A `armStoredOSBeforeDACProgramIfNeeded` is the enable side bridge); Egress chrome `—` when phys≠logical or nil snapshot while program in flight — DAC hero does not fall back to packed rate in that window.

## Non-goals

- No more Mix×L hard-block patches without this SM.  
- Hunt stays Mix → Cadence → Play|Step (see hunt e2e).  
- Analyser / clicks remain parked. A spectrum lane stops at its own Nyquist ([`analyser-align-bin.md`](analyser-align-bin.md)).  
- TAP→DAC feeder RT is always on (see [`realtime-audio-path.md`](realtime-audio-path.md)).

---

## Related

- Hunt: [`grid-hunt-e2e.md`](grid-hunt-e2e.md)  
- Session phases: [`grid-session-state-machine.md`](grid-session-state-machine.md)
