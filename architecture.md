# Project Overview

**Goal:** macOS (Apple Silicon) bit-perfect Source capture (Apple Music process tap and Local File Library) and UPnP/DLNA streamer with integer-L DSP upscaling and DSD/DoP 1.1 support.

**Product (locked):** Source → pack → (DSP | noop) → pack → fan-out. Lowest-capable fan-out endpoint caps Source rate and whether DSP may be on. **Hunt** = Mix Set → **Cadence** (±2%) → **Play** only on 16|24, else **Step**. One egress rate **R** under PipeMode (Mix or Mix×L). Mix dump Sets are hunt only (Follow Music / grid hunt). `why=vol` / `maxVolumeMean` is meter-only. Clock ownership: see [Coordinators & clock writers](#coordinators--clock-writers).

**Contents:** [Design A](#design-a-status) · [Stages](#stages-overview) · [Module map](#module-map) · [Coordinators & clock writers](#coordinators--clock-writers) · [Threads](#threads-a6) · [Data flow](#data-flow) · [Analyser](#analyser) · [Allow once](#allow-once-tcc) · [Critical sequences](#critical-sequences). Every other doc is listed in [`docs/index.md`](docs/index.md).

Vocabulary lives once in the hunt glossary; this file does not restate essays.

## Design A status

**Design A is complete.** C++ owns decide, order, and control-queue execution for Music capture, grid hunt, prove, hard-leave (including HAL/device notify keep-or-proceed in the `play_hold` window), Start ingest (`SourceToSinkStart`), Mix-clock HAL/route (`MixHALFlow`), PipeMode / DSP / rebuild / egress host flows, and post-lock (except Apple Events). Source→Sink is the only playback engine: a same-device monitor pick must not retarget (that job starts with Stop).

**Rule:** C++ owns audio processing, timing, real-time paths, data production, and every audio or session gate (hunt, lock, mute, Listen, play path, device and rate decisions). Swift owns UI chrome, settings storage, and UI-only presentation: display formatting and whether a view or control is shown or enabled (such as Music Insight).

**Standing UI ↔ C++ (MVVM) boundary (`HostInputs` + `Snapshot` + `HostEffect`):** Swift is UI chrome, settings persistence, TCC / System Audio Recording approval sheets, Music Automation tells, Local DAC AUHAL lifecycle on `engineQueue`, and a thin dispatch surface (`SessionExecution` + `HostPipeSwiftDispatch`) that feeds `HostInputs`, mirrors `QuantapSessionExecutionSnapshot`, and applies value-typed `QuantapHostEffect` / `pipeModeEffect` payloads into `@Observable` session chrome ([`docs/session-execution-main-actor-exchange.md`](docs/session-execution-main-actor-exchange.md)). C++-internal execution scratch stays private to `QuantapSessionExecutionRunHandle`, and Swift never stashes raw pointers to C stack frames or reintroduces per-opcode `switch` trees.

## Playback goals (lock-owned)

1. **Do not play wrong** — wrong mix rate/depth must not reach the listener (`play_hold` then hard-leave commit mute/wipe/gate).
2. **Hunt as fast as correctness allows** — same-rate splice must not block Leave when TAP proves wrong clock.

**Normative audio path:** [`docs/lock-owned-playback-pipeline.md`](docs/lock-owned-playback-pipeline.md) (TAP pack → keep/scrub IOProc dials → hard leave → egress pre-roll → DAC). Field rows: [`docs/track-change-matrix.md`](docs/track-change-matrix.md).

**PROVE:** same-rate splice → one allowance **N** inside play_hold (`GridHuntAllowanceBridge`); early exit = clean dial; failure = Leave. Wrong clock → immediate Drop/Leave. **No notify repark**. Measured Hz may dip outside ±2% briefly on tk change/scrub then recover while **pack@lock** holds; Leave needs **sustained** Off/scrub credit, not one window.

---

## Source layout

CamelCase filenames + nested folders: [`docs/source-layout.md`](docs/source-layout.md).

## Stages (overview)

**Source (Input):** Either Apple Music's Core Audio process tap (post-decryption) or the Local File Library feeder (`Audio/Native/File`: FLAC, WAV, AIFF, ALAC, DSD/DoP 1.1, CUE sheets, ReplayGain, and gapless switching). User chrome says **Source**; internals may still say TAP / CATap. User chrome **TAP** means only a **FIR tap** count in DSP. Source stays on the track's native clock (16/24-bit PCM 44.1–192 kHz, or DoP 1.1 carrier for DSD64–DSD256). Rates below `StreamFormat.minRate` (44.1 kHz) are not real PCM clocks.

**Process:** Same topology with DSP on or off — integer-L FIR (L ∈ {2,4,8,16}) or identity **noop**. Live DSP is never 1×. Ingress pack is Mix-side; egress pack is Mix or Mix×L under PipeMode. Fractional resampling is forbidden on the Music path. Convolution IR rate hops are control-side `quantap_ir_resample` (Kaiser SRC; gain `fromRate/toRate`; anti-alias) — never on the play path. Quality is king: never step L, never shorten taps, never demote last-stage under load.

**Output:** Packed ring fans out to Local DAC (AUHAL), Local renderer, and optional HTTP remote. Concurrent Local DAC + remote share one packed format (cap intersection). Local renderer and Local DAC both hog the DAC — exclusive.

**DAC volume (C++ control loop):** Feature Unit writes, software/hardware handoffs, fade and silent windows, and System Default route/restore run in `DACControl` on the session control thread. Swift `LocalDACOutput` posts commands and reads `quantap_control_dac_snapshot`; AUHAL lifecycle, physical restamp, and `quantapDACFx*` effect execution stay on `engineQueue`.


Deep DSP / volume / Wire / thread detail: code + thin docs above — not restated here.

---

## Module map

| Tree | Owns |
| --- | --- |
| `Quantap/` | App (SwiftUI + `StreamSession` chrome, `ProfileSettingsRegistry`, Audio/HAL/DSP/File/Library Swift shells, Music, Network, and `Audio/Native` C++23 core with 11 domain static archives including `File/` and `ThirdParty/`). |
| `QuantapCore/` | Pure-Swift framework (`LockedBoundedCache`, `QuantapCorePanelOrder`) with hostless tests. |
| `QuantapTests/` | App-hosted Swift Testing (`TEST_HOST` → `Quantap.app`) — [`docs/testing.md`](docs/testing.md). |
| `QuantapCoreTests/` | Hostless Swift Testing for `QuantapCore`. |

Project: Swift 6, C++ `gnu++23`, C `gnu23`, macOS **15.0+**, declared in [`project.yml`](project.yml) (regenerated via `./scripts/generate-xcodeproj.sh`). Live math stays Accelerate `vDSP_*D` (64-bit) + `-O3` C++ where goldens lock. Native C++23 static archives build via `./scripts/build-native-modules.sh`; full CI runs `./scripts/local-ci.sh` on `macos-15`.

---

## Standing: C++ play-path no-alloc

Official `scripts/check-rt-contract.py` locks TAP IOProc / pack / DAC render (`QUANTAP_RT` roots; no malloc, new, resize, or free on those paths). DSP process still has overlap waits, so it is not a contract root; runtime alloc is covered by the RT alloc guard tests. Allocate at arm / rebuild / prepare / create only.

- Non-Music **`quantap_src_stream_process` never allocates**.
- IOProc / loopback AUHAL copies into a **preallocated slot** (slot allocated in `quantap_tap_handoff_create`); pack takes the lowest Ready publish seq (`TapPathHandoff.cpp`); slot holders (pack + probe) empty only on last release. Loopback `quantapLoopbackAURender` must not pack.
- DAC / TAP deadline headers and `AudioDeadlineTests` lock the never-malloc callback bodies.

Lock: `AudioDeadlineTests` render / IOProc malloc greps, `scripts/check-rt-contract.py`, `QUANTAP_NATIVE_RTSAN=1` (runtime RT sanitizer), and `scripts/fuzz-parsers.sh` (parser fuzzer smoke). File length and naming are CI (`scripts/check-filesplit-caps.py`, `scripts/check-naming.py`). Periphery is a hard gate in `scripts/local-ci.sh` (`scripts/check-periphery-baseline.py`, baseline `0 / 0`). Under XCTest, `AppSettingsStore.defaults` isolates preferences to `com.quantap.app.xctest`.

---

## Coordinators & clock writers

One writer per clock domain. Hunt never programs Mix×L; PipeMode never Sets the Mix dump.

| Product rule | Owner |
| --- | --- |
| Source → pack → (DSP \| noop) → pack → fan-out | PipeMode Ready + process hop (noop \| dsp) — [`docs/dsp-pipe-state-machine.md`](docs/dsp-pipe-state-machine.md) |
| Lowest armed endpoint caps Source + DSP | **PipeCeiling** (`PipeCeilingBridge`): rates/depths ∩, `dspAllowed` / max L; published from the renderer/DAC handshake (`handshakeRendererCaps`) |
| Hunt Mix → Cadence → Play\|Step | C++ grid hunt (`GridHunt*`) — Mix dump only — [`docs/grid-hunt-e2e.md`](docs/grid-hunt-e2e.md) |
| One egress rate R (Mix or Mix×L) | **EgressClock** (`StreamSessionEgressClock` → C++ `quantap_local_dac_program_*`): Local DAC USB Nominal, AUHAL client, ring format |
| Fan-out copy to HTTP + Local DAC | `PCMFanoutRT` + flush barrier — [`docs/fanout-flush-barrier.md`](docs/fanout-flush-barrier.md) |

| Clock | Writer | Authority |
| --- | --- | --- |
| Music Mix dump Nominal | `requestMixClock` → `MixHALBridge` | grid hunt only (Follow Music); `.musicLog` is stamp-only |
| Local DAC USB egress | EgressClock | PipeMode Ready / Play restamp |
| Source aggregate / stream identity | `TapHALBridge` at Start / rebind | never Mix×L |

---

## Threads (A6)

Sample-path vs control-path (A6). Whole TAP→DAC feeder RT is **always on** — no Settings / Diagnostics Off switch ([`docs/realtime-audio-path.md`](docs/realtime-audio-path.md)).

| Lane | Priority |
| --- | --- |
| HAL TAP IOProc | system RT |
| TAP pack feeder | feeder RT (`quantap_prefer_feeder`) |
| DSP / FIR Process | feeder RT (`quantap_prefer_path_worker`) |
| Fanout feeder | feeder RT |
| Local DAC IOProc | system RT |
| HAL control / Local DAC engine / TAP format listener | queue QoS only — control work, never pinned to the realtime band |
| Control loop / Capture HAL worker | soft RT (`quantap_prefer_soft_rt`; short preemptible time-constraint — not feeder band; falls back to USER_INTERACTIVE) |
| HTTP pace | USER_INTERACTIVE↑ (not feeder RT) |
| Spectrum / VU / chrome | utility / UI — never RT |

RT contract (one rule set for every audio path):
- Audio quality first, then CPU. Every audio-path buffer is sized and allocated before the thread starts; RT code does not allocate, lock, block or make syscalls (`QUANTAP_RT`, `scripts/check-rt-contract.py`, empty baseline).
- Control → RT handoffs use `RTHandoff.hpp` (`Seqlock`, `RTRing`, `RTMailbox`). A control call that swaps memory the RT side reads (DSP run rings) returns only after the RT side acknowledges the swap, so the caller may free the old memory.
- Grid hunt state has one owner thread: the TapPath side thread claims it on its first window and is the only thread that applies hunt commands until it stops. Other threads post commands and read; nothing on an RT thread waits for another thread.
- Dither only where precision drops: DSP float output and Software volume below unity. Bit-perfect paths are never dithered.

No further demotion of sample-path work without a measured engineering A/B (private debug build only). Feeder RT does not own Mix vs Mix×L — PipeMode does.

- FTZ/DAZ: sticky on dedicated feeder pthreads via `quantap_prefer_feeder` / `quantap_prefer_path_worker`. TAP IOProc / Local DAC AU / loopback AU use `QuantapFTZScope` (restore on exit). Control loop / Capture HAL worker use soft RT (`quantap_prefer_soft_rt`; preemptible, not feeder band). Locked by `FeederFTZDAZPolicyTests`.

---

## Data flow

```mermaid
flowchart LR
  gridHunt[GridMixHunt] --> mixClock[requestMixClock]
  musicLog[MusicLog] -->|stamp_only| mixClock
  mixClock --> tapIO[Source_IOProc]
  tapIO --> ingest[Ingest_grid]
  ingest --> packIn[pack_Mix]
  packIn --> hop["DSP or noop"]
  hop --> packOut[pack_egress]
  packOut --> fanout[Fanout]
  fanout --> http[HTTP_GET]
  fanout --> auhal[AUHAL_DAC]
```

Same hop count on or off (noop = identity). Music unified log is chrome / Start bootstrap only — **stamp-only** (does not Set Mix Nominal). Grid hunt (`.gridHunt`) owns Nominal; Mix is Follow Music only (manual picker retired). Hunt pack identity = **Mix always**; egress pack is Mix or Mix×L under PipeMode Ready. Normative: [`docs/grid-hunt-e2e.md`](docs/grid-hunt-e2e.md), [`docs/dsp-pipe-state-machine.md`](docs/dsp-pipe-state-machine.md), [`docs/fanout-flush-barrier.md`](docs/fanout-flush-barrier.md). Product pictures (SVGs): [`docs/diagrams/`](docs/diagrams/), shown in the README. The mermaid above is the internal control/data-flow view (hunt, Mix clock, stamp-only Music log) — a different layer from those pictures.

---

## Analyser

Every trace is timed on the fan-out ingress and stamped with the Source stamp; with DSP on, Source is the pre-PEQ Hold lane delayed by the DSP latency. Gathering, stamp matching, hop catch-up, and the presentation clock are C++ (`AnalyserUtility*`, `SpectrumPresentClock`); Swift paints. Setup → Settings **VU and spectrum refresh** (Auto / 30 / 60 / 120) chooses how often the meters and the plot draw; the gather pump stays at 120 Hz. A zoomed trace holds to both plot edges unless the lane is past its own Nyquist. Normative: [`docs/analyser-align-bin.md`](docs/analyser-align-bin.md).

---

## Allow once (TCC)

One System Audio Recording grant binds the process tap for the session. After Allow:

- Mix **`NominalSampleRate`** only via `AudioCaptureEngine.requestMixClock(to:authority:)` with `.gridHunt`.
- `.musicLog` is stamp-only — never Sets Nominal.
- Local DAC clock writes live in C++ (`quantap_local_dac_program_*`). A mix dump must not Set Nominal. Hunt stays on `requestMixClock`.
- Local DAC USB / packed pipe follow egress **R**; they do not write Mix HAL.
- First Create: Music CreateProcessTap binds dump stream 0 when a UID exists (mixdown=0 @ Music rate — 236); stereo mixdown is the no-UID fallback. Still Music process float PCM — not loopback AUHAL / Mix-bind. Start packs at mix/cold park Hz; hunt owns Nominal thereafter.

Hunt lock / Cadence / post-lock scrub: [`docs/grid-hunt-e2e.md`](docs/grid-hunt-e2e.md), [`docs/grid-session-state-machine.md`](docs/grid-session-state-machine.md). Track→rate: [`docs/track-change-matrix.md`](docs/track-change-matrix.md#track-rate-lookup).

---

## Critical sequences

Pointer-only — behaviour lives in the thin docs and coordinators:

| Sequence | Where |
| --- | --- |
| First Allow / tap mint | CaptureTCC AllowOnce; this Allow-once section |
| Start / Stop ingest | TapLifecycle + ingest; not Destroy on every Stop |
| Grid hunt Mix rate | [`docs/grid-hunt-e2e.md`](docs/grid-hunt-e2e.md) — Mix → Cadence → Play\|Step |
| 16↔24 same Hz | Int32 packed **container** + content bits (#1000); `NativeCommit` depth / packed handoff (not mix HAL); mid-session confirmed Int24 via `SourcePackRefresh` (skip same-rate depth hold — #973) |
| DSP / L / Always-24 / Always-32 / Wire | [`docs/dsp-pipe-state-machine.md`](docs/dsp-pipe-state-machine.md); PipeCoordinator / DSPCoordinator |
| Display timer vs policy | Chrome paint vs `runSessionPolicy`; UI never enters the audio path |
| USB ↔ software volume | Local DAC Wire / Feature Unit — product path in Audio/ |

---

## Related

- Docs index (user guide + technical): [`docs/index.md`](docs/index.md)
- Product picture and glossary: [`README.md`](README.md)
- Build, test, release: [`BUILDING.md`](BUILDING.md)
