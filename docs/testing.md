# Testing Quantap

All automated testing runs locally via `./scripts/local-ci.sh`, which executes `./scripts/test.sh` and writes a dated `REPORT.md` under `build/style-report/` (set `QUANTAP_LOCAL_CI_SKIP_XCTEST=1` to skip the XCTest phase).

`./scripts/test.sh` runs fail-fast policy checks first, runs **ASan + RTSan in parallel** (half sanitizer budget each) followed by full-width `-O2` **TSan**, overlaps **fuzz-parsers-smoke**, native C++ tests, `xcodebuild build-for-testing`, and strict C++ static analysis (`clang-format` / `clang-tidy` / `cppcheck`) using a shared `10s / 5s` background load sampler (`scripts/test-load-schedule.sh`), and then runs `xcodebuild test-without-building` and `run-native-deadline-tests` strictly serial and alone. In `./scripts/local-ci.sh`, `cxx-dead-code-report.py` runs in parallel with `periphery-report.sh` + `check-periphery-baseline.py`.

### Automated checks in `./scripts/test.sh`

- **Policy & structure:** naming (`scripts/check-naming.py`), Swift warnings-as-errors (`scripts/check-swift-warnings-as-errors.py`), Swift→C call ownership (`scripts/check-swift-c-calls.py`), generated bridge drift (`scripts/gen-swift-c-bridge.py --check`), HAL bypass (`scripts/check-swift-hal-bypass.py`), source-grep ban (`scripts/check-no-source-grep-tests.py`), file-length caps (`scripts/check-filesplit-caps.py` — 800-line cap), `PartN` peel ban (`scripts/check-no-partn-peels.py`), Xcode Sources membership (`scripts/check-xcode-target-membership.py`), Spectrum hop-gather ban (`scripts/check-no-spectrum-hop-gather-swift.py`), and NSLock off RT paths (`scripts/check-nslock-off-rt-paths.py`).
- **Style & static analysis:** SwiftLint (`--strict`) + SwiftFormat (`--lint`) via `scripts/check-swift-style.sh`, and `clang-format` + `clang-tidy` + `cppcheck` via `scripts/check-cxx-style.sh` (`brew install swiftlint swiftformat clang-format cppcheck llvm xcodegen`).
- **Native & Swift Testing suites:** Native C++23 policy, ASan, TSan (Grid/HAL/Tap/Control/ring belts plus the original DSPLift/HTTP/PCMRing filter), RTSan (`QUANTAP_NATIVE_RTSAN=1`), parser fuzzer smoke (`scripts/fuzz-parsers.sh`, 5 s default via `QUANTAP_FUZZ_SECONDS`), and deadline suites (`scripts/run-native-cpp-tests.sh`), hostless `QuantapCoreTests`, and app-hosted `QuantapTests` (`Quantap` scheme, `platform=macOS`, `CODE_SIGNING_ALLOWED=NO`, `-parallel-testing-enabled NO`). RTSan and the parser fuzzer require Homebrew `llvm`; `./scripts/test.sh` fails when that compiler is missing. `./scripts/test.sh` also builds the standalone native domain archives with `./scripts/build-native-modules.sh`.

GitHub Actions (`.github/workflows/test.yml`) is **manual only** (`workflow_dispatch`) and runs the same script with a 60-minute cap plus Periphery (`scripts/periphery-report.sh`, gated at `0 / 0` by `scripts/check-periphery-baseline.py` in `./scripts/local-ci.sh`).

**Compile cache:** Install `ccache` (`brew install ccache`) to speed up native C++ test rebuilds (`build/ccache`; disable with `QUANTAP_CCACHE=0`). `clang-tidy` and `cppcheck` run in parallel per core (override with `QUANTAP_CLANG_TIDY_JOBS` / `QUANTAP_CPPCHECK_JOBS`). Xcode uses `-derivedDataPath build/DerivedData-ci`.

Live Allow-once (ad-hoc `Quantap.app`, Apple Music, TCC sheets, USB DAC) is **not** part of CI; C++ policy tables stand in.

Standing bar: full Swift Testing coverage of every branch — hold, timeout, skip, cadence-lost, 44.1 kHz floor, first-match priority, non-finite inputs, and success — plus `MixClockContract` policy tables. Standing rules live in [`architecture.md`](../architecture.md).

## Contents

1. [Taxonomy](#taxonomy)
2. [Test host (Quantap.app)](#test-host-quantapapp)
3. [PipeMode Ready R-match / remote intent](#pipemode-ready-r-match--remote-intent)
4. [Audio deadlines](#audio-deadlines)
5. [Live Signal Path feature harness](#live-signal-path-feature-harness)
6. [BlackHole + Music scripted E2E](#blackhole--music-scripted-e2e)
7. [C/C++ membership](#cc-membership-test_host)
8. [How to run](#how-to-run)
9. [Coverage map](#coverage-map)
10. [Playback chain simulator](#playback-chain-simulator)
11. [Not possible in CI](#not-possible-in-ci)
12. [Adding tests](#adding-tests)
13. [Analyser align + binning](#analyser-align--binning)


## Taxonomy

```mermaid
flowchart TB
  subgraph ci [Runs_in_CI]
    golden[golden_numeric]
    unit[unit]
    contract[policy_tables]
    perf[perf_identity_then_budget]
  end
  subgraph noCI [Not_possible_in_CI]
    tcc[TCC_sheets]
    catap[CATap_IOProc]
    mixSet[mix_NominalSampleRate_Set]
    dac[USB_DAC_HID]
    music[Music_AppleEvents]
    net[live_SSDP_SOAP]
    ui[SwiftUI_visual]
  end
```

| Kind | Role | Examples |
| --- | --- | --- |
| Golden | Lock numeric vectors / bit-perfect bytes | `DSP*GoldenTests`, `AudioFormatAnalyzerGoldenTests`, `DACIntegerFillTests` |
| Unit | Single-function behaviour | `RendererCapabilitiesTests`, `HTTPStreamBodyTests`, `HALDeviceVolumeTests` |
| Contract | Policy tables | `CaptureTCCTests`, `TapLifecycleTests`, `PackedPipeTests` |
| Source text | Banned. Call the code (`scripts/check-no-source-grep-tests.py`) | Two play-path locks only: `AudioDeadlineTests.testCallbackSourceDoesNotEnterSwiftOrTakeALock`, `testDSPIngressSourcePacksInt32` |
| Sim | Whole play chain in virtual time, judged by what the DAC plays | `PlaybackSimDSPHandoffTests`, `PlaybackSimHuntTests`, `PlaybackSimHuntHopTests`, `PlaybackSimSilenceTests`, `PlaybackSimStartKeepTests`, `PlaybackSimFirstPlayTests` ([playback simulator](#playback-chain-simulator)) |
| Perf | Bit-identity first; timing gated so CI load does not flake | `TapProbePerfTests` (incl. `pack16in24` / `packInt24` / `packInt32Shift` SIMD8 identity), `DSPToneEQPerfTests`, `DACIntegerFillTests` unity-fill microbench |

### Known taxonomy gaps

Honest status — do not invent green coverage for live HAL / USB / field cold-arm.

| Gap | Status | Do |
| --- | --- | --- |
| `PipeModeTests` | **Grown**: egress R, Ready R-match (`testAllMatchParameterized` — #747 P2-m), remote-intent (`testRemoteProfileDSPIntentParameterized`), cold launch (`testColdLaunchOneReconcilePolicy`), generation abort (`testDSPPipeGenerationAbortGate`), Off unmute gen-gate (`testMayCommitOnAndPrepareParameterized` — #831), intent truth, Ready handoff (`testPipeModeReadyHandoffSequenceLocked`); **#1060** egress/Ready-handoff decide tables native `PipeModeBridgePolicyTests` via `scripts/run-native-cpp-tests.sh` | Optional field-stable “remote profile flip → Ready” e2e still open |
| Analyser timing / alignment | **Native CI:** `AnalyserTimingAlignPolicyTests` (60 s of 120 Hz ticks over 44.1–192 kHz × L 1…16, late arm with dropped blocks, ring overrun reset, DSP-off newest Source), `AnalyserTimingStampMatchPolicyTests` (Compare B stamp match, source-stamp clock, no cold-start stand-in), `AnalyserTonePolicyTests` (Tone = Source on a flat curve, +6 dB at 1 kHz), `AnalyserPEQHandoffPolicyTests` (DSP-thread pre/post-PEQ chrome: Source/Hold is delayed dry, Tone is delayed post-PEQ only while `toneOn`, a mid-stream switch does not mix or leave a stale Tone feed, +6 dB at 1 kHz in post not pre); Swift `SpectrumPumpTests` / `SpectrumAlignBinTests`; see [`analyser-align-bin.md`](analyser-align-bin.md) | Display smoothness is field ([`field-checklist.md`](field-checklist.md)) |
| Remote profile → `applyPipeMode` | Partial (source contract in PipeMode / RemoteRenderer) | Optional e2e when field-stable |
| File **line budgets** | `scripts/check-filesplit-caps.py` reads `scripts/filesplit-caps.txt`: every Swift / C / C++ source under `Quantap/` and `QuantapTests/` stays ≤ `DEFAULT_CAP` 800 (0 grandfather rows). Naming is `scripts/check-naming.py`. Periphery is enforced at `0 / 0` via `scripts/check-periphery-baseline.py` in `local-ci.sh` | Peel methods into `TypeRole` siblings before exceeding 800; the ratchet stays green |
| Named grid Hz | `StreamFormat.cdRate`…`dvdTimes16` + `testNamedGridRatesMatchUSBGrid` | Prefer named constants in new AQ-path code (P2-12) |
| Mid-play rate switch (DSP on/off) | **Native CI:** `PlaybackSimDSPHandoffTests` plays a tone through TAP → DSP → egress → DAC render and checks pitch, silence, bit-perfect and rate programs; scenarios S1 (DSP on 96→768 kHz) and S2 (DSP off 768→96 kHz). Seek is `PlaybackSimSameRateSeekTests`. A same-rate next track and Hold then Compare are `PlaybackSimTrackABTests`, judged by the DAC tone | Real HAL timing stays field |
| Live DLNA / TCC / USB | not-CI (accepted) | [`field-checklist.md`](field-checklist.md) |
| Session / Pipe / DSP coordinators | Covered indirectly via `SessionCoordinatorTests` (`testHardCutAbsentOrUsesFanoutBarrier`) + grid / PipeMode suites; no dedicated UI-test target | Keep coordinator surface greps; live walk not-CI |

### Intentionally parked / not in CI

- **DSP stereo-overlap `feeder.wait()`:** Kept intentionally in [`QuantapOverlapFeeder.hpp`](../Quantap/Audio/Native/DSP/QuantapOverlapFeeder.hpp) (`DSPToneEQSOSOverlap`, `DSPToneGraphicFFTOverlap`, `HPSSOverlap`, `TruePeakLimiterCascade`). It runs on the dedicated DSP worker thread (never CoreAudio IOProcs) so L and R run in parallel across two cores; serializing it roughly doubles DSP wall-clock time on heavy filters/limiters.
- **`-Wfunction-effects`:** Not enabled globally on native C++ builds. `QUANTAP_RT` already expands to `noexcept [[clang::nonblocking]]`, but unannotated macOS SDK C calls (`semaphore_signal`, `vDSP_*`, `mach_absolute_time`) emit ~300 false-positive warnings across 40 TUs. Static `scripts/check-rt-contract.py` + runtime `QUANTAP_NATIVE_RTSAN=1` enforce RT safety instead.

### Contract / oracle hygiene

Prefer shared oracles over tautologies; close critical contract gaps in `PipeModeTests`, `EgressClockTests`, `PipeCeilingTests`, `SessionCoordinatorTests`, `FormatCoordinatorTests`.

Sandbox stays **off** — see [`BUILDING.md` § App sandbox stays off](../BUILDING.md#app-sandbox-stays-off) before any entitlements “harden” PR.

## Test host (Quantap.app)

`QuantapTests` uses `TEST_HOST` → `Quantap.app` since #367 (stopped dual-compiling app Swift into the test target). There was never a separate QuantapTest.app host — before #367, tests were logic tests with app sources compiled into the bundle (no Dock popup).

Under `XCTestConfigurationFilePath`, the host stays headless: `NSApp` activation policy `.prohibited`, no sole-instance activate/exit, `StreamSession.hosted` skips HAL like Preview, `AppSettingsStore.defaults` isolates preferences to suite `com.quantap.app.xctest`, test sockets bind loopback only (`127.0.0.1`) with Bonjour/SSDP browsing disabled so CI triggers zero macOS permission prompts, and the last-window-closed quit is disabled.

`SpectrumPump.runTick` is spectrum-queue-affine (sync when called off-queue). Same-PCM overlay goldens must not arm the 120 Hz timer (`notePumpWanted`) while calling `runTick` from the test thread — that race crashed TEST_HOST (Array CoW / `vDSP` FFTSetup).

## PipeMode Ready R-match / remote intent

`PipeModeTests.testAllMatchParameterized` locks Ready R-match (`pack ≡ ring ≡ USB ≡ client`, `<1 Hz`) including Mix / Mix×L, 0.999 vs 1.0 Hz edges, and miss axes. `testRemoteProfileDSPIntentParameterized` covers profile/caps/session → `.on` / `.off` / `.keep` → `pipeTarget`.

## Audio deadlines

Ownership map: [`realtime-audio-path.md`](realtime-audio-path.md). Declarations in `AudioDeadline.h`. `AudioDeadlineTests` lock the never-malloc callback bodies; the host ABL frame clamp (`quantap_dac_render_bound_frames`) is covered by native `DACDeadlineGainPolicyTests` via `scripts/run-native-cpp-tests.sh`.

## Live Signal Path feature harness

`SignalPathFeatureTests` + `SignalPathFeatureHarness` exercise Mocks **L–P** end-to-end on the live `StreamSession` stack under TEST_HOST (plus **B3** #717: `testB3SlidingGridMirrorUnlocksPathGreen` — CaptureChrome / path integrity read session `tapSlidingGrid*` mirrors synced in `syncCaptureUI`, never `@ObservationIgnored` `capture`; **#1674** chrome-boundary mirrors (`huntCadenceChrome` / `signalPathDSPLiveAttached` / `signalPathChrome` via `refreshSignalPathChrome` in `syncCaptureUI`) — locks in `SignalPathFeatureField2Locked192CadenceTests` (`testCaptureChromeReadsHuntCadenceMirrorNotCppLoad` / `testSignalPathDSPOnUsesLivePipelineMirror` / `testRefreshSignalPathChromeUpdatesHeaderSnapshot`); tests still assert computed `signalPathSnapshot` after `syncCaptureUI`; plus **#730** Stopped park: `testStoppedParkedKnownPathIsGreenNotUnknown` / `testStoppedTrulyUnknownStaysGrey` + `SignalPathSnapshotTests` color contract — Stop is parked not hunting; known Mix+sink green; grey only truly unknown; plus **#735** Music hygiene collapse: clean Lossless@100% → empty detail / hop label **Music** only — `testMusicHygieneCollapsesWhenConfirmedLossless` + Feature/Snapshot L–M asserts empty detail, not `Lossless · 100%`):

- **Real:** production `quantapTapIOProc` on `session.capture` (TAP pack handoff); `pushGridIOProc` drains the handoff so pack `on_buffer` has climbed before `syncCaptureUI` → `session.signalPathSnapshot` (same contract as SpectrumSamePCM / AudioDeadline handoff belts; #1618). Live paint uses the #1674 chrome mirrors; tests/E2E still assert the computed `signalPathSnapshot` after sync.
- **Mock edges only:** System Mixer (stamp Mix rate / locked Hz — no Mix Set) and DAC (sink name + volume parameters — no USB; optional `DACIntegerFill` from the packed ring).

Given/When/Then scenarios set Music hygiene / DSP ×L / volume mode / hunt vs Play / sink, feed IOProc, and assert observable path chrome + integrity. Path chrome shows DSP only when hop-confirmed On (`×L` + preset; no FIR / Off / PEQ wording) — DSP hop honesty requires session enable **and** a live pipeline; the feature harness attaches a matching pipeline before asserting ×L chrome (preview skips join — #849); off omits the DSP hop. Fixture-only Mocks L–P stay in `SignalPathSnapshotTests`.

**Covered beyond L–P:** rate hop 44.1↔96, DSP off→×L mid-stream (hop appears after live attach), multi-sink `PipeCeiling` DAC∩remote copy, DSP off omits hop (PEQ slot ignored — no PEQ chrome), DSP honesty without live pipeline (`SignalPathSnapshotTests.testSignalPathDSPHonestyRequiresLivePipeline` — #849).

**Field near-real E2E (no Music/DAC):**
1. Hunt walk keep-Stepping — `GridMixHuntTests.testFieldMoneyWalkKeepsSteppingUntilPlayAt192` (park 44.1 → non-BP prove → Step… → Play @192).
2. Locked@192 Cadence twitch — `GridProveMaskTests.testField192CadenceTwitchSoftKeepSkipsWipeAndGridReset` (soft keep → no wipe / grid reset) and `testFieldCadenceTwitchSoftKeepEveryHuntLockRate`; hunt-hop cadence dark and leave-lock-only-on-grid-dirty — `SignalPathFeatureTests.testField2bHuntHopCadenceDarkPausesPack` / `testField2cLeaveLockOnlyOnGridDirty`. KeepLock soft-ride (ownsLock soft-keeps any Music/DB seed; TAP/grid leave proof arms hard leave) — `TrackRateLookupTests.testOwnsLockSoftRidesJoinSRCWithoutAlbumOrPidGate`, `GridHardLeaveDesignBTests`; leave-lock walks to file cadence — `GridMixHuntTests.testLeaveLockWalkReachesFileCadenceWithoutSrcBlock`. Native decide tables: `KeepLeaveBridgePolicyTests`, `KeepLeaveBridgeFanoutParkPolicyTests`, `EgressRateBridgePolicyTests`, `DSPABBridgePolicyTests` and the `GridHunt*` belts via `scripts/run-native-cpp-tests.sh`.
3. DSP Off↔on restamp budget — `EgressClockTests.testDSPOffRestampBudgetPerGeneration` (≤1 USB Set per Off generation) and `testDSPOffRestampBudgetWhenMixNotLive` + `SignalPathFeatureTests.testField3bDSPOffRestampBudgetMixNotLive`; `testProvenPlayOffMatchesAndHuntDoesNotProgram` (play only; hunt/held does not Set). Confirm-adopt pack refresh does not open egress while PipeMode is transitioning or hunt holds — `testConfirmAdoptDoesNotOpenEgressWhilePipeOrHuntOwnsIt` / `PackedPipeTests.testConfirmAdoptRefreshesPackWithoutOpeningEgressDuringTransition`.
4. Leave-lock stale-mask ladder — `GridMixHuntTests` prove+stale twins @44.1/@48/@88.2/@96/@176.4 + Speak@192 down + requeue (`SignalPathFeatureTests.testField4LeaveLockStaleMaskLadderOwnedByGridMixHuntE2E`; #617/#621).
5. **BlackHole + Music** (live, not-CI) — `scripts/e2e-blackhole-music.sh` + `BlackHoleMusicE2ETests`; see [BlackHole + Music scripted E2E](#blackhole--music-scripted-e2e).

**Add the next scenario:** extend `SignalPathFeatureTests` with Given options → `whenArmTapIOProc` / `whenFeedIOProcUntilSourceProven` (or `whenFeedIOProcPacks` / `whenSyncChrome` / `whenToggleDSPFIR` / `whenCadence`) → assert `h.path` (or soft-keep / `usbSetsForDSPOffToggle`). Keep Mixer/DAC mocked at the edges only.


## Plugged USB DAC

`LiveDACCapabilitiesTests` runs when a USB output is present and skips otherwise (same shape as the KA3 HID dump). It checks the Local DAC format census and a unity integer fill at the device’s current physical format. It does not Set Nominal, move System Default, or start IO. No env flag.

## BlackHole + Music scripted E2E

First field slice with **real Music + BlackHole** (not CI). Capture stays Music-app TAP — Music plays via BlackHole; Quantap taps Music.

| Piece | Role |
| --- | --- |
| `scripts/e2e-blackhole-music.sh` | osascript Music play/pause; polls App status JSON |
| `QUANTAP_E2E_STATUS_PATH` | Env on Quantap.app → `StreamSessionE2EStatus` dumps grid / DSP / path hops |
| `BlackHoleMusicE2ETests` | CI contracts (script + hook + DSP-omit + pause SM); live opt-in `QUANTAP_LIVE_MUSIC_E2E=1` (same env gates `CaptureTCCTests.testMusicVolumeForceGateEveryBranch` live `forceAndConfirm` — #789) |

**Asserts (slice 1):** known-rate album → Play lock (`gridPhase=playing`); DSP off omits DSP hop (no `DSP Off`); pause/unpause while locked does not rehunt.

**Asserts (slice 2):** lock hold — `ownsLockRate` true + `lockedHz` stable after pause/unpause (Cadence blink / #8b soak readiness); DSP hop still omitted. CI strengthens BlackHole **2ch** Mix-dump preference (`pickLoopback` preview matrix) + status key contracts.

**How to run (Mac, field):**

```bash
# Terminal A — arm status dump (Debug .app from Xcode DerivedData, or Release)
QUANTAP_E2E_STATUS_PATH=/tmp/quantap-e2e-status.json open -n /path/to/Quantap.app
# In Quantap: DSP off, Allow-once, Start Source. System Output = BlackHole 2ch.
# Queue a known-rate lossless track in Music.

# Terminal B
./scripts/e2e-blackhole-music.sh
# optional: QUANTAP_E2E_SEARCH="Pink Floyd Money" ./scripts/e2e-blackhole-music.sh
# optional 10-minute zero-miss soak (asserts 0 DAC/Source overloads, 0 underruns, 0 abnormal stops, 0 TAP drops):
./scripts/e2e-blackhole-music.sh --soak 600
```

**Profiling DAC misses with Instruments (`os_signpost`):**

`TapPathHandoff`, `DSPBlockRun`, and `DACDeadlineInternalFill` emit lightweight `os_signpost` intervals (`TAP_IOProc`, `DSP_Block`, `DAC_Render`) and events (`TAP_Overload`, `DAC_Overload`, `DAC_Underrun`) under subsystem `com.quantap.audio` (`PointsOfInterest`), with zero overhead when not profiling:

```bash
xcrun xctrace record --template 'System Trace' --attach Quantap --time-limit 30s --output /tmp/quantap-miss.trace
open /tmp/quantap-miss.trace
```

Open **Points of Interest** alongside **Thread States** in Instruments to see whether a `DAC_Overload` / `DAC_Underrun` lines up with a `DSP_Block` spike, ring lead exhaustion, or HAL thread preemption.

Companion Swift Testing (CI-safe always; live Music gated):

```bash
xcodebuild test -project Quantap.xcodeproj -scheme Quantap -destination 'platform=macOS'   -only-testing:QuantapTests/BlackHoleMusicE2ETests   -parallel-testing-enabled NO   CODE_SIGN_IDENTITY="-" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO
# Live Music/BlackHole presence (+ CaptureTCC live Music volume force — #789):
QUANTAP_LIVE_MUSIC_E2E=1 ./scripts/test.sh   # or -only-testing as above with the env
```

Field checklist rows 8 + 10 stay the soak mirror. Near-real belts without Music/DAC remain under [Live Signal Path](#live-signal-path-feature-harness).

## C/C++ membership (TEST_HOST)

`QuantapTests` does **not** dual-compile app `.c`/`.cpp`. All C/C++ lives in the **Quantap** app target only; tests resolve symbols via `TEST_HOST` / `BUNDLE_LOADER` and the shared `Quantap/Quantap-Bridging-Header.h`. App Swift is not dual-compiled into the test target either. `scripts/check-xcode-target-membership.py` enforces both.

C++ policy belts that need no app host run in the native harness (`scripts/run-native-cpp-tests.sh`, sources under `Quantap/Audio/Native/NativeTests/`, registered with `QUANTAP_NATIVE_TEST` from `NativeTestAssert.hpp`). Regular native runs and `xcodebuild test` execute with `MallocScribble=1` and `MallocPreScribble=1`; `./scripts/test.sh` also runs `QUANTAP_NATIVE_ASAN=1` (`-fsanitize=address,undefined` with `detect_stack_use_after_return=1`) over the async-bridge lifetime, concurrency, control, session-execution, network, and host-pipe belts (`AsyncBridgeLifetimeTests` et al.) to catch heap use-after-free, returned-stack block captures, and lifetime races before manual Debug runs.

## How to run

```bash
python3 scripts/check-naming.py
python3 scripts/check-no-source-grep-tests.py
python3 scripts/check-filesplit-caps.py
./scripts/periphery-report.sh   # report-only; exit 0
./scripts/test.sh               # naming + caps, then xcodebuild test
./scripts/local-ci.sh           # every gate + xcodebuild test, with a dated REPORT.md
QUANTAP_NATIVE_RTSAN=1 QUANTAP_NATIVE_DEADLINE_PHASE=skip ./scripts/run-native-cpp-tests.sh   # RealtimeSanitizer (requires Homebrew llvm)
./scripts/fuzz-parsers.sh 15    # on-demand libFuzzer + ASan + UBSan for HTTPWireRead & UPnPBridge (requires Homebrew llvm)
```

`DESTINATION` defaults to `platform=macOS`. CI sets `RESULT_BUNDLE` under `$RUNNER_TEMP` in the test step env (job-level env cannot read `runner`) and uploads it on failure.

One class (`-only-testing:` is **Target/ClassName** — nested folders under `QuantapTests/` do not change suite ids):

```bash
xcodebuild test -project Quantap.xcodeproj -scheme Quantap -destination 'platform=macOS' \
  -only-testing:QuantapTests/MixClockContractTests \
  -parallel-testing-enabled NO \
  CODE_SIGN_IDENTITY="-" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO
```

Examples: `QuantapTests/PipeModeTests`, `QuantapTests/GridMixHuntTests`, `QuantapTests/SpectrumPumpTests`, `QuantapTests/OPRAApplyTests`.

## Coverage map

Generated from the tree: every Swift Testing suite file by domain folder (`-only-testing:` uses the suite name, not the folder). Native C++ policy belts are listed after.

**`QuantapTests/App/Dashboard/`** (37): `AnalyserBodyOffNoticeTests`, `AnalyserGroupRowTests`, `AppSettingsStoreTests`, `BlackHoleMusicE2ETests`, `CaptureChromeFormatMatchTests`, `CaptureChromeGridMenuTests`, `CaptureChromeHuntStatusTests`, `CaptureChromeQualityPausedTests`, `CaptureChromeTapPCTests`, `CaptureChromeTests`, `DashboardHostedUISmokeTests`, `DashboardInteractiveGateTests`, `DashboardKeyPolicyTests`, `DashboardListenMenuChromeTests`, `DashboardOutputSinkChromeTests`, `DashboardPanelOrderTests`, `DashboardStabilityChromeSurfaceTests`, `DashboardStabilitySetupWindowSectionsTests`, `DashboardStabilityStatusBadgeHidesTests`, `DashboardStabilityTests`, `DashboardStatusPresentationTests`, `DiagnosticsClarityTests`, `LiveScrollPaintTests`, `LiveScrollTests`, `MusicCardChromeHopOverflowTests`, `MusicCardChromeMusicCardArtTests`, `MusicCardChromeTests`, `PersistedSettingsCorruptionTests`, `SignalPathFeatureField2Locked192CadenceTests`, `SignalPathFeatureHarness`, `SignalPathFeatureTests`, `SignalPathSnapshotEgressDetailDashTests`, `SignalPathSnapshotTests`, `VUMeterGPUMeshTests`, `VUMeterMeshTestSupport`, `VUMeterStoreDSPTests`, `VUMeterStoreTests`

**`QuantapTests/App/Output/`** (4): `DACCardSilenceBadgeTests`, `PCMFanoutTests`, `RemoteHTTPIdleTests`, `RendererCapabilitiesTests`

**`QuantapTests/App/Pipe/`** (6): `PackedPipeDSPTests`, `PackedPipeHandoffDepthIsTests`, `PackedPipeTests`, `PipeCeilingTests`, `PipeModeRemoteProfileDTests`, `PipeModeTests`

**`QuantapTests/App/Session/`** (24): `DACHotplugDSPABToneEQTests`, `DoPHotplugAndVolumeCombinationTests`, `LibraryQueueLifecycleE2ETests`, `LiveRuntimeAsyncTransitionAndHotplugTests`, `LiveRuntimeTopologyE2ETests`, `OutputProfileFeatureCombinationTests`, `OutputProfileManagementTests`, `OutputProfileReplayGainFuzzTests`, `OutputProfileTests`, `PlaybackEngineTests`, `SessionABCompareAndSourceSwitchTests`, `SessionABRestageAndTransportGuardTests`, `SessionCoordinatorTests`, `SessionDomainControllersTests`, `SessionExecutionControlTests`, `SessionLibraryLifecycleTests`, `SessionOutputListenTests`, `SessionOwnershipAndTransitionCoordinatorTests`, `SessionRemoteStopSleepWakeTests`, `SessionRemoteVolumeAndMusicInsightTests`, `SessionTransitionFuzzTests`, `SourceBoundaryOwnershipTests`, `SwiftConcurrencyIsolationTests`, `SystemicGuardrailsTests`

**`QuantapTests/App/Setup/`** (4): `SettingsManagerBridgeTests`, `SettingsManagerListeningKeysTests`, `SettingsManagerTests`, `SetupOPRAShellAndVersionScriptTests`

**`QuantapTests/App/Shell/`** (5): `AppDelegateLifecycleTests`, `QuantapShellChromeTests`, `QuantapVersionAboutBumpTests`, `QuantapVersionReleaseGateTests`, `QuantapVersionTests`

**`QuantapTests/Audio/Capture/`** (23): `AllowOnceTestSupport`, `CaptureTCCAllowOnceBranchBTests`, `CaptureTCCClockDomainBranchBTests`, `CaptureTCCDSPBranchTests`, `CaptureTCCMiscBranchCTests`, `CaptureTCCMusicPostLockBranchCTests`, `CaptureTCCTests`, `ClockDomainPreRollTestSupport`, `ClockDomainUnderrunTestSupport`, `NativeCommitTestSupport`, `SyntheticTapPipelineBranchBTests`, `SyntheticTapPipelineTests`, `SyntheticTapPipelineTestSupport`, `TapGridPackBranchTests`, `TapGridPackParkBridgeTests`, `TapGridPackTests`, `TapGridPackTestSupport`, `TapLifecycleBranchTests`, `TapLifecycleTests`, `TapProbePerfBranchTests`, `TapProbePerfTests`, `TapProbeTestSupport`, `TapSlidingGridTests`

**`QuantapTests/Audio/DSP/`** (56): `DSPABCompareCompareKindMutexTests`, `DSPABComparePEQTests`, `DSPABCompareTests`, `DSPABDualPipelineTests`, `DSPABHoldHoldPackRepeatsTests`, `DSPABHoldTests`, `DSPABXReportTests`, `DSPAdvancedGoldenDSPTests`, `DSPAdvancedGoldenHybridHPTests`, `DSPAdvancedGoldenTests`, `DSPBinauralAndToneVoicingTests`, `DSPConvolutionIRTests`, `DSPFloatRingGoldenTests`, `DSPHybridGoldenHybridBandsSoloTests`, `DSPHybridGoldenTests`, `DSPHybridRuntimeTestSupport`, `DSPHybridTestSupport`, `DSPKernelGoldenShippedDSTests`, `DSPKernelGoldenTests`, `DSPLaneBlendApplyStartsUnprimedTests`, `DSPLaneBlendTests`, `DSPLastStagePolicyDSP2Tests`, `DSPLastStagePolicyTests`, `DSPLiveBlockPerfTests`, `DSPLiveGoldenHybridBandsLiveTests`, `DSPLiveGoldenTests`, `DSPLivePipelineTestSupport`, `DSPLiveWordEntryTests`, `DSPParametricEQGraphicFFTests`, `DSPParametricEQGraphicInterpolantTests`, `DSPParametricEQTests`, `DSPParametricEQTestSupport`, `DSPParametricEQToneDesignTests`, `DSPQuantizerGoldenRepeatSetDitherTests`, `DSPQuantizerGoldenTests`, `DSPRestoreHostNestTests`, `DSPSettingsApplyingEveryFactoryTests`, `DSPSettingsFromRestoreAtTests`, `DSPSettingsTests`, `DSPTapGridTests`, `DSPTapGridTestSupport`, `DSPToneCrossfadeGraphicEnginesAgreeTests`, `DSPToneCrossfadeTests`, `DSPToneDesignTestSupport`, `DSPToneEQPerfTests`, `DSPToneGoldenTests`, `DSPToneGoldenVicanekHighCutTests`, `DSPToneImportTests`, `DSPTruePeakLimiterEveryLHoldsTests`, `DSPTruePeakLimiterQuietTailReleasesTests`, `DSPTruePeakLimiterTests`, `HPSSDSPTests`, `OPRAApplyTests`, `ToneInterpExportTestSupport`, `UpsamplerDSPAssertPolyphaseMatchesTests`, `UpsamplerDSPTests`

**`QuantapTests/Audio/Format/`** (12): `AudioFormatAnalyzerCollectWorstMissesTestSupport`, `AudioFormatAnalyzerGoldenGridBinsCountTests`, `AudioFormatAnalyzerGoldenProbeULTests`, `AudioFormatAnalyzerGoldenTests`, `AudioFormatAnalyzerLSBCollectWorstMissesTests`, `AudioFormatAnalyzerLSBTests`, `AudioFormatAnalyzerPackTests`, `FormatCoordinatorTests`, `PCMRateConverterOutputCapTests`, `PCMRateConverterTests`, `PCMRateConverterTestSupport`, `TapGridProbeTestSupport`

**`QuantapTests/Audio/Grid/`** (43): `BitExactDiagnosticPolicyBranchBTests`, `BitExactDiagnosticPolicyBranchDTests`, `BitExactDiagnosticPolicyTests`, `GridHardLeaveDesignBTests`, `GridHuntDisruptionPolicyTests`, `GridHuntHandoffTests`, `GridHuntMusicLiveTests`, `GridHuntOrderBranchBTests`, `GridHuntOrderTests`, `GridHuntParkWalkTests`, `GridMixHuntCadenceBTests`, `GridMixHuntDecisionTestSupport`, `GridMixHuntDedupedTests`, `GridMixHuntHarness`, `GridMixHuntHuntOrderCTests`, `GridMixHuntHuntOrderTests`, `GridMixHuntLeaveLockTests`, `GridMixHuntLockedBTests`, `GridMixHuntLockedCTests`, `GridMixHuntLogTestSupport`, `GridMixHuntMayLockTests`, `GridMixHuntMiscCTests`, `GridMixHuntMonitoringTests`, `GridMixHuntPackTests`, `GridMixHuntParametricTestSupport`, `GridMixHuntProveBTests`, `GridMixHuntSkipTests`, `GridMixHuntStaleMusicTests`, `GridMixHuntStaleTapTests`, `GridMixHuntTests`, `GridMixHuntTestSupport`, `GridProveMaskBranchBTests`, `GridProveMaskBranchCTests`, `GridProveMaskBranchDTests`, `GridProveMaskBranchFTests`, `GridProveMaskBranchTests`, `GridProveMaskTests`, `GridProveTestSupport`, `GridSessionBranchBTests`, `GridSessionTests`, `GridSessionTestSupport`, `MixClockContractTests`, `ReclockGateTests`

**`QuantapTests/Audio/HAL/`** (13): `DACAUHALPolicyClaimTests`, `DACAUHALPolicyTests`, `HALDeviceVolumeDAC2Tests`, `HALDeviceVolumeDeclineIntegerRetryTests`, `HALDeviceVolumeIntegerClientTests`, `HALDeviceVolumeOutputClockSkipTests`, `HALDeviceVolumeTests`, `HALDeviceVolumeUSBTests`, `HALHealthLabelRecordIOTests`, `HALHealthLabelTests`, `HALMonitorListTests`, `HALMonitorPickTests`, `LiveDACCapabilitiesTests`

**`QuantapTests/Audio/Output/`** (13): `DACGainRampBranchTests`, `DACGainRampTests`, `DACIntegerFillBranchBTests`, `DACIntegerFillBranchDTests`, `DACIntegerFillTests`, `DACIntegerFillTestSupport`, `EgressClockBranchBTests`, `EgressClockPipeReadyTestSupport`, `EgressClockTests`, `EgressClockTestsPipeReadyAwaitTests`, `LockFreeRingBufferBranchTests`, `LockFreeRingBufferTests`, `PCMRingBufferStorageTests`

**`QuantapTests/Audio/Spectrum/`** (18): `SpectrumAlignBinImagesAboveMixTests`, `SpectrumAlignBinTests`, `SpectrumDisplayLaneTestSupport`, `SpectrumGPUMeshTestSupport`, `SpectrumGPUTraceTestSupport`, `SpectrumPlotExportTests`, `SpectrumPolicyBitFloorOverlayTests`, `SpectrumPolicyMeterSpanEveryTests`, `SpectrumPolicyOverlayLivePanelTests`, `SpectrumPolicyPlotPaintEveryTests`, `SpectrumPolicySixteenBitFloorTests`, `SpectrumPolicySpectrumGPTests`, `SpectrumPolicySpectrumRecordingFloorTests`, `SpectrumPolicyTests`, `SpectrumPumpHarness`, `SpectrumPumpMismatchedDSTests`, `SpectrumPumpTests`, `SpectrumTraceBuildTests`

**`QuantapTests/Audio/Support/`** (11): `AudioDeadlineDSPTests`, `AudioDeadlineHandoffLifetimeTests`, `AudioDeadlineLockedPreRollTests`, `AudioDeadlineNonMusicSameTests`, `AudioDeadlineTests`, `AudioDeadlineUSBTests`, `CBridgeTokenRegistryTests`, `DeinitTeardownAndMetalHostTests`, `QuantapRTLogTests`, `QuantapSerialQueueAndDisplayClockTests`, `TapGateSinkTestSupport`

**`QuantapTests/DLNA/`** (8): `HTTPStreamBodyTests`, `HTTPWAVParseReadCursorMatchesTests`, `HTTPWAVParseTests`, `NetworkRendererDisconnectAndTimeoutTests`, `PCMHTTPServerFormatSwitchTests`, `UPnPDiscoverySSDTests`, `UPnPDiscoveryTests`, `UPnPRenderingControlTests`

**`QuantapTests/Music/`** (7): `AlbumBadgeHuntHintTests`, `AlbumBadgeLookupTests`, `MusicBrainzRateLimiterTests`, `MusicPlaybackSettingsTests`, `TrackRateLookupRaceLatencyTests`, `TrackRateLookupStoreIdentityTests`, `TrackRateLookupTests`

**`QuantapTests/Music/Insight/`** (7): `MusicInsightArtworkDedupeTests`, `MusicInsightDiscogsTokenTests`, `MusicInsightGalleryFramesTests`, `MusicInsightMergeCatalogTests`, `MusicInsightNotesHonestChromeTests`, `MusicInsightStoryHeaderTests`, `MusicInsightTests`

**`QuantapTests/Support/`** (15): `AudioTestSupport`, `AudioTestSupportPackTestSupport`, `CaseIterableCoverageTests`, `DomainTypingDSPTests`, `DomainTypingMixDumpIdentityTests`, `DomainTypingTests`, `DomainTypingWAVTests`, `RuntimeTestSupport`, `SharedPrimitivesIsLiveRateTests`, `SharedPrimitivesTests`, `SignalPathMockTestSupport`, `TestingExpectationTestSupport`, `TestSourceLayoutTestSupport`, `TestTempAndHostTestSupport`, `UITestSupport`
**`QuantapTests/App/Library/`** (8): `LibraryFocusSheetAndIndexingTests`, `LocalLibraryBootstrapAndArtworkTests`, `LocalLibraryControllerTests`, `LocalLibraryCuePlaybackTests`, `LocalLibraryDoPPlaybackTests`, `LocalLibraryDSPSoftVolAndDSDGainTests`, `LocalLibrarySmartViewsAndDropTests`, `LocalLibraryStateMachineFuzzTests`
**`QuantapTests/Audio/File/`** (3): `CueSheetAndLibraryBrowseTests`, `DSDDoPTests`, `ReplayGainTests`
**`QuantapTests/App/DSP/`** (1): `AutoEQCatalogTests`

**Native C++ (`Quantap/Audio/Native/NativeTests/`, 260 belts as of 2026-12-19; `*More.cpp` peels and belt-run peels are not listed separately):** `AlbumBadgeHuntHintPolicyTests`, `AnalyserPEQHandoffPolicyTests`, `AnalyserTimingAlignPolicyTests`, `AnalyserTimingStampMatchPolicyTests`, `AnalyserTonePolicyTests`, `AnalyserUtilityBridgeMicroPolicyTests`, `AsyncBridgeLifetimeTests`, `AudioDeadlineMicroPolicyTests`, `AudioTimingDACTests`, `AudioTimingE2ETests`, `AudioTimingLogTests`, `AudioTimingTapTests`, `AudioTimingTests`, `CaptureChromeMenuBridgePolicyTests`, `ClockDomainLiveRingPolicyTests`, `ConcurrencyMediumPolicyTests`, `ControlPolicyTests`, `ControlSessionExecutionPolicyTests`, `ControlWaitTests`, `CrossoverOverlapTests`, `DACAUHALBridgePolicyTests`, `DACAUHALBridgeSoftVolumePolicyTests`, `DACCardBridgeTests`, `DACControlLiveVolumePolicyTests`, `DACControlMicroPolicyTests`, `DACDeadlineGainPolicyTests`, `DACDeadlineGainRenderPolicyTests`, `DACFillFloatRampPolicyTests`, `DACGainPCMWordMicroPolicyTests`, `DACQuitClosePolicyTests`, `DACVolumeExternalReadbackPolicyTests`, `DesignAExecutionPeelPolicyTests`, `DesignASessionExecutionPeelPolicyTests`, `DeviceVolumeWriteStatusPolicyTests`, `DSPABBridgePolicyTests`, `DSPABIsolationPolicyTests`, `DSPClampTapClockAdoptSessionPolicyTests`, `DSPCPUHeadroomTests`, `DSPCrossfeedDelayTests`, `DSPCrossfeedGoldenTests`, `DSPCrossfeedMathTests`, `DSPCrossfeedPipelineTests`, `DSPCrossfeedResponseTests`, `DSPCrossfeedRobustTests`, `DSPCrossfeedTransitionTests`, `DSPEndpointReconcileSessionPolicyTests`, `DSPEngineControlSessionPolicyTests`, `DSPFullPathHighRatePerfTests`, `DSPExplainerStoryPolicyTests`, `DSPHoldPackPolicyTests`, `DSPKernelBridgePolicyTests`, `DSPParameterSessionPolicyTests`, `DSPLiftProcessWordsPolicyTests`, `DSPLoudnessTests`, `DSPMultiplierPerformBridgePolicyTests`, `DSPMultiplierSessionPolicyTests`, `DSPOneXBlockTests`, `DSPOneXPolicyTests`, `DSPPolicyBridgePolicyTests`, `DSPPrepareCommitSessionPolicyTests`, `DSPQuantizerGoldenPolicyTests`, `DSPQuantizerPsychoacousticTests`, `DSPRemoteRendererMenuPolicyTests`, `DSPRestoreSessionPolicyTests`, `DSPToneGraphicConvFallbackTests`, `DSPToneGraphicConvOverlapTests`, `DSPToneGraphicRateTests`, `DSPToneMailboxTests`, `DSPToneSOSOverlapTests`, `DSPTruePeakLimiterGoldenTests`, `EgressHostOpsPolicyTests`, `EgressRateBridgePolicyTests`, `EgressSessionRunPolicyTests`, `FeederFTZDAZPolicyTests`, `FileDecodeEncodeBridgePolicyTests`, `FileDecodePackWidePolicyTests`, `FormatCoordinatorLifetimeTests`, `GridHuntHeldParkPolicyTests`, `GridHuntHuntingAllowanceTickMicroPolicyTests`, `GridHuntIOProcLockPolicyTests`, `GridHuntIOProcPolicyTests`, `GridHuntKeepProveMicroPolicyTests`, `GridHuntKeepScrubLogLinesPolicyTests`, `GridHuntLeaveLockPolicyTests`, `GridHuntMixExecutionBridgePolicyTests`, `GridHuntOpeningPrePlayPolicyTests`, `GridHuntOrchestratorMicroPolicyTests`, `GridHuntOrderPolicyTests`, `GridHuntPlayExecutionApplyTests`, `GridHuntPolicyCadencePolicyTests`, `GridSessionBridgePolicyTests`, `HALAudioDevicePolicyTests`, `HALHealthListenerPolicyTests`, `HALPressureBridgePolicyTests`, `HALScopedPropertyListenerLifetimeTests`, `HardLeaveBridgePolicyTests`, `HopCardOverflowBridgePolicyTests`, `HostPipeCommitPerformRoutePolicyTests`, `HostPipeDSPChromeBridgePolicyTests`, `HostPipeSamplePolicyBridgePolicyTests`, `HostPostLockFlowPolicyTests`, `HostTablePresentationBridgePolicyTests`, `HostTimingBridgePolicyTests`, `HPSSDSPPolicyTests`, `HPSSOverlapTests`, `HTTPServeBridgePolicyTests`, `HTTPStreamMathPolicyTests`, `HTTPStreamPumpPolicyTests`, `HTTPWireBridgePolicyTests`, `HTTPWireReceiveWaitPolicyTests`, `HuntIdentityCommitPolicyTests`, `HuntPackFlowPolicyMicroTests`, `HuntPackFlowRebuildPolicyTests`, `HuntPackFlowRunPolicyTests`, `HuntPackParkStatePolicyTests`, `InterpolatorWriteThroughPolicyTests`, `KeepLeaveBridgeFanoutParkPolicyTests`, `KeepLeaveBridgePolicyTests`, `LiveMeterMeshPolicyTests`, `LivePipelineBridgePolicyTests`, `LocalDACProgramPolicyTests`, `MeterSyntheticBridgePolicyTests`, `MeterTickHALPolicyTests`, `MixClockPlanTests`, `MixHALBridgePolicyTests`, `MixHopBridgeMicroPolicyTests`, `MixPlaybackBridgeDevicePickPolicyTests`, `MixPlaybackBridgeHALMonitorPolicyTests`, `MixPlaybackBridgeMonitorPickPolicyTests`, `MixPlaybackBridgePolicyTests`, `MusicAutomationBridgePolicyTests`, `MusicFileRateBridgePolicyTests`, `MusicPostLockBridgePolicyTests`, `MusicRateSeedBridgePolicyTests`, `OutputRestorePolicyTests`, `OwnedSerialQueueLifetimeTests`, `PackedPipeRebuildPerformBridgePolicyTests`, `PCMRingGenerationTests`, `PCMRingMeterBridgePolicyTests`, `PCMRingSinkRepackPolicyTests`, `PCMWordLoadPolicyTests`, `PipeCommitPerformBridgePolicyTests`, `PipeModeBridgePolicyTests`, `PipeModeExecStepFlowPolicyTests`, `PipeMuteSwitchSessionPolicyTests`, `PipeReadyHandoffPerformBridgePolicyTests`, `PipeReadyHandoffSessionPolicyTests`, `PlaybackSimDeviceLossTests`, `PlaybackSimDifferentRateSkipTests`, `PlaybackSimDSPHandoffTests`, `PlaybackSimFirstPlayTests`, `PlaybackSimHuntHopTests`, `PlaybackSimHuntTests`, `PlaybackSimKeptFillPrerollTests`, `PlaybackSimOneXTests`, `PlaybackSimPlayFromZeroTests`, `PlaybackSimProbeTests`, `PlaybackSimSameFormatRestartTests`, `PlaybackSimSameRateSeekTests`, `PlaybackSimSilenceTests`, `PlaybackSimStartKeepTests`, `PlaybackSimTrackABTests`, `QuantapDbLinPolicyTests`, `QuantapRTLogBridgeMicroPolicyTests`, `QuantapStereoMixPolicyTests`, `QuantapVersionFilePolicyTests`, `ReaderDrainConcurrencyTests`, `ReadSourceAndControlDrainLifetimeTests`, `ReadyOutputFlowPolicyTests`, `RendererCapabilitiesBridgePolicyTests`, `ResidualPolicyShellPolicyTests`, `RingSpliceGainPolicyTests`, `RTAllocGuardTests`, `RTHandoffFuzzTests`, `SeqlockAndUnifiedBridgeLifetimeTests`, `SerialQueueAndBridgeLifetimeTests`, `SessionExecutionControlStatePolicyTests`, `SessionExecutionHostRunBridgePolicyTests`, `SessionExecutionMixClockBridgePolicyTests`, `SessionExecutionRunContextLiveBridgePolicyTests`, `SessionExecutionRunHandlePolicyTests`, `SessionExecutionRunnerApplyPolicyTests`, `SessionOrchestrationStatePolicyTests`, `SettingsManagerBridgePolicyTests`, `SharedMeterBufferBridgeMicroPolicyTests`, `SignalPathPresentationBridgePolicyTests`, `SilenceKindBridgePresentationPolicyTests`, `SilenceKindBridgePolicyTests`, `SilenceKindBridgeTimingPolicyTests`, `SourceDepthHoldPolicyTests`, `SourceToSinkABPolicyTests`, `SourceToSinkDeviceChangeResumeTests`, `SourceToSinkHardLeaveWipeBeltPolicyTests`, `SourceToSinkListenHoldRetryTests`, `SourceToSinkListenOwnerPolicyTests`, `SourceToSinkListenPostLockRestartTests`, `SourceToSinkLiveHandoffPolicyTests`, `SourceToSinkLiveHandoffSessionTests`, `SourceToSinkLivePathLeakSessionTests`, `SourceToSinkNewTrackRateSessionTests`, `SourceToSinkPlayPathWipeBridgePolicyTests`, `SourceToSinkPolicyTests`, `SourceToSinkPostLockPlayFromZeroTests`, `SourceToSinkSameRateScrubSessionTests`, `SourceToSinkSleepWakePolicyTests`, `SourceToSinkStartClockSessionTests`, `SourceVUHoldPolicyTests`, `SpectrumFFTLoadGridMeterPolicyTests`, `SpectrumMeterKernelPolicyTests`, `SpectrumPolicyBridgePolicyTests`, `SpectrumPresentClockPolicyTests`, `SpectrumPumpPublishBridgePolicyTests`, `SpectrumTraceBuildPolicyTests`, `StartIngestExecutionBridgePolicyTests`, `SyntheticTapFeedTests`, `TapABLFloatPeakPolicyTests`, `TapExactInt24InterleavedPolicyTests`, `TapExactInt24PlanarPolicyTests`, `TapGenericSourceLoadPolicyTests`, `TapGridAccumulatePolicyTests`, `TapGridDitherPackPolicyTests`, `TapHALBridgePolicyTests`, `TapHandoffBridgePolicyTests`, `TapHuntGridBridgePolicyTests`, `TapInstallDescriptionPolicyTests`, `TapInt24PeakSilencePolicyTests`, `TapIntegerIngressInterleavedPolicyTests`, `TapIntegerIngressPlanarPolicyTests`, `TapMiscBridgePolicyTests`, `TapPathEgressHoldPolicyTests`, `TapPathIOHealthPolicyTests`, `TapPathMixClockSoftOffMicroPolicyTests`, `TapPathSlidingResetMailboxPolicyTests`, `TapPathSRCGatherPolicyTests`, `TapPathWriteSkipPolicyTests`, `TapSlidingGridDepthPolicyTests`, `TapSlidingGridDyCadenceSnapshotPolicyTests`, `TapSlidingGridFeedConfirmPolicyTests`, `TapSlidingGridIOProcBlockPolicyTests`, `TapSlidingGridIoprocPolicyTests`, `TapSlidingGridMetaPolicyTests`, `TrackRateNotifyPolicyTests`, `TrackRateRememberLockPolicyTests`, `TrackRateStoreBridgePolicyTests`, `UnfairLockLifetimeTests`, `UPnPDMRAndHTTPServePolicyTests`, `UPnPDMRRendererURIPolicyTests`, `UPnPBridgePolicyTests`, `UpsamplerDesignFitPolicyTests`, `USBChainBridgePolicyTests`, `USBPhysicalFormatBridgePolicyTests`, `VUMeterDSPLanePolicyTests`, `VUMeterPeakDelayPolicyTests`, `VUMeterRatePolicyTests`, `WidenTapIntegerABLPolicyTests`

## Playback chain simulator

`PlaybackSimDSPHandoffTests` (with `PlaybackSimWorld.hpp`, `PlaybackSimProbe.hpp`) runs the real native play chain in virtual time and listens to what the DAC would play.

- **Real:** TAP path consume, the DSP run and its thread, egress ring, prime/handoff, `halConfigureDSP`, control pump, AU render callback, local DAC clock writer.
- **Fake:** CoreAudio. The AU is the scripted fake from `DACAUHALBridgeTest` (the sim calls its render callback every 512 frames); the DAC is the scripted local-DAC clock writer whose physical rate follows each write. Time is a virtual clock; TAP, control and DAC events run in a fixed order, and the sim waits for the DSP thread to go idle before moving on, so a run is deterministic.
- **Signal:** a 997 Hz tone at -6 dBFS (right = -left). Old-plan bytes played at a new rate show as a clean pitch ratio (for example x8 when 96 kHz bytes reach a 768 kHz DAC).
- **Checks:** no old-plan audio (I1), first audio after an action within a bound and primed (I2), one DAC rate write per switch (I3), one rate across egress, client, deadline, DAC and plan (I4), no silence while TAP feeds (I5), bit-perfect with DSP off (I6), same digest on a second run (I7).
- **Debug hooks:** `halConfigureDSP` calls `testInterleave(point)` at points named in `SourceToSinkClockTest.h`; in test builds the sim runs TAP and DAC there to hit races. Release builds compile it out.
- **Test seams (slice 2):** S3 scripted mix `NominalSampleRate` via `AudioHALNominal.hpp` + `MixHALBridge` test hooks; S4 virtual behaviour clock via `QuantapNow.h` on TAP cadence / hunt arm / sliding-grid paint timestamps (not spin-waits). S2/S5/configure interleave unchanged.
- **Grid hunt:** `PlaybackSimHuntTests` (H1–H2: 44.1 → 192 walk, DSP off/on; cold start with DSP on is the first-play grid's cold row) and `PlaybackSimHuntHopTests` (H4 rapid hop during live handoff, H5 pause/resume and mid-handoff pause). Scenario names are **H1–H5** so they do not clash with silence-bridge cases **S3–S7** in `PlaybackSimSilenceTests`.
- **Ring generations:** egress and ingress admit one generation; a write from an older plan or producer is refused (`stale+`, TAP skip 9). The ghost-pack cases in `PlaybackSimStartKeepTests` land a pack loaded before DSP on (S8a) or a rate hop (S8b) after it and expect it refused; steady play must refuse nothing. Ring-level cases are in `PCMRingGenerationTests`.
- **First play grid:** `PlaybackSimFirstPlayTests` runs every scenario × source rate (44.1–192 kHz) × path (DSP on at the largest L under 768 kHz, or bit-perfect): cold play, pause/resume, re-hunt 300 / 20 ms after lock, play from zero, double DSP configure 19 ms apart, re-hunt via another rate, and a same-format restart with a late old-generation write (102 cases). Cold first play is the simulator repro for a silent opening: it requires first audio at every source rate with DSP on and off. A silence that appears only on a cold machine start is not reproduced here; that still needs a cold start on the machine that hears it. Each case stops once it passes. After a same-format restart with DSP off, output must be bit-perfect again within a per-rate limit: the time to refill `quantap_clock_domain_dac_frames` (160–232 ms by rate) plus a 50 ms recovery-probe capture plus a 25 ms scheduling margin. That refill is the play-path hold, not the live DSP unread lead of one output block. Any failure prints its full tuple. Source bit depth is not modelled (the TAP feeds float).
- **CPU headroom:** `expectHeadroom` fails when DSP time per block reaches 2× the block's real-time budget (S1, S2, H5b and a 44.1–768 kHz table). Bit-perfect output stays the real pass condition.
- **Silence bridge:** `World::traceSilence` reads the card silence verdict (`SilenceKindBridge`) every 16 ms between events without moving the control clock. `PlaybackSimSilenceTests` covers steady play and pause (S3), a TAP stall (S4, no input), exact zeros (S5), and TAP ingest off or DSP input diverted at 705.6 kHz (S7, dropped / stalled after the 2 s settle cap). S6 in `PlaybackSimDSPHandoffTests` replays S1 and S2 traced: only none / switching, and the digest matches the untraced run.
- **Add a scenario:** build a `World` from a `Config`, `start()`, run to steady state, `act(label, fn, hookPoint, hookNs)`, `runUntil(...)`, then use the shared checks. Run it twice and compare `probe().digest()`. A failure prints the last 20 sim events.

## Not possible in CI

| Surface | Why |
| --- | --- |
| Microphone / System Audio Recording / Automation sheets | Needs the running ad-hoc Quantap.app + user consent; each ad-hoc identity is its own TCC client |
| `CreateProcessTap` / first `AudioDeviceStart` / TAP IOProc | Needs Music + grants + real aggregate |
| Mix `NominalSampleRate` Set | Mutates the runner’s audio graph |
| USB DAC / Feature Unit / FiiO HID end-to-end | Hardware |
| Music.app Apple Events | Automation sheet + live Music; `MusicPostLockScript` / `MusicVolumeForceScript` (post-lock restart + Start volume 100) — live tell not exercised in QuantapTests unless `QUANTAP_LIVE_MUSIC_E2E=1` (volume force + BlackHole E2E); gate/parse + Allow-once tell-file contract covered (#789) |
| Live SSDP / SOAP / `PCMHTTPServer` sockets | Network + renderer |
| SwiftUI visual / window-focus TCC deferral | Headless |
| Full Start → TAP → DSP → DAC / HTTP | HAL + hog + device |

Manual Allow-once checklist stays the running ad-hoc `Quantap.app` + Music. Source of truth: `PolicyTables.cpp` and `CaptureTCCTests.testAllowOnceContract`.

## Adding tests

Place new test files under the matching domain in `QuantapTests/` (App / Audio / Music / DLNA / Support — see [`source-layout.md`](source-layout.md)).

Tests must exercise code. Never read a `.swift` source file and grep, `contains`, or regex it for text presence. `scripts/check-no-source-grep-tests.py` runs from `./scripts/test.sh` and fails that run. The only exceptions are `AudioDeadlineTests.testCallbackSourceDoesNotEnterSwiftOrTakeALock` and `testDSPIngressSourcePacksInt32` (play-path callbacks QuantapTests cannot execute). Do not add another.

- New after-Allow moment: extend `AllowOnce.permits` / `requires` **and** `testAllowOnceContract`. Do not add a HAL write.
- New TAP-gap / leftover / TAP-buffer branch: extend the `CaseIterable` tables in `CaptureTCCTests` (`ClockDomainUnderrun`, `TapIOBuffer`, `PackedPipe.heldSameRateContainer`).
- New `writeMixClock` authority: extend `MixClockAuthority` and the `MixClockContractTests` that call it.
- Perf: assert bit-identity unconditionally. Gate “must be faster than scalar” to `#if DEBUG` or skip on CI load.
- Language bump ≠ new DSP library: Swift 6 / `gnu++23` / `gnu23` keep Accelerate `vDSP_*D` + libm goldens. Do not add FFTW / `vForce_*` / BNNS / Metal FFT / SPM math.
- New Swift / C / C++ source over `DEFAULT_CAP` (800) needs a `scripts/filesplit-caps.txt` row equal to its live line count, or it must be shorter. Do not raise a row. `scripts/check-filesplit-caps.py` and `scripts/check-naming.py` run in `./scripts/test.sh`. Periphery is report-only.

C++ visible to tests: the app's `Quantap/Quantap-Bridging-Header.h` is the test target's bridging header too (interpolator, HPSS, quantizer, limiter, tone EQ, grid bins, lock-free ring, RT log, atomics, spectrum FFT). Add new audio headers there. HTTP, SSDP, and UPnP bridges go in `Quantap/Audio/Native/Network/NetworkBridge.h`, which that header imports once. Pure-Swift tests that do not need `Quantap.app` live in `QuantapCoreTests/` against `QuantapCore/`.

## Analyser align + binning

Normative: [`analyser-align-bin.md`](analyser-align-bin.md) — every trace on the fan-out ingress clock, hop catch-up, stamp matching, pre-PEQ Source/Hold, Tone, Solo Δ, Compare B, presentation clock, binning. Native belts: `AnalyserTimingAlignPolicyTests`, `AnalyserTimingStampMatchPolicyTests`, `AnalyserTonePolicyTests`, `AnalyserPEQHandoffPolicyTests`, `AnalyserUtilityBridgeMicroPolicyTests`. Swift: `SpectrumPumpTests`, `SpectrumPumpUnshapedAndShapedTests`, `SpectrumPumpMismatchedDSTests`, `SpectrumAlignBinTests`.
