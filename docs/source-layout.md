# Source layout & naming

**Convention:** CamelCase filenames only. No `Type+Role.swift`.
FileSplits of one type keep the type name as a prefix: `SessionDeviceControllerRefresh.swift`
holds an `extension StreamSession`. C++ peels use the same prefix style
(`GridHuntOrderPresetDoor.cpp`).

## Tree

```
Quantap/
  App/
    Shell/         entry, chrome, version, About, AppSettingsStore
    Dashboard/     live UI, spectrum view, stages, meters
    Setup/         setup + DSP setup UI
    Session/       StreamSession + owned domain controllers (SessionVolumeController,
                   SessionOutputController, SessionLANController,
                   SessionRemoteRendererController, SessionDeviceController,
                   SessionMusicController, SessionGridHuntController, SessionDSPModel);
                   SessionExecution* (run, control, snapshot apply);
                   thin hunt/hard-leave / mix-hunt pack forwarders
    Pipe/          PipeCoordinator* (Hop / Commit / Ready / ReadyHandoff)
    DSP/           DSPCoordinator* (UI-side) + host-perform policy shells
    Output/        OutputRouter, OutputStageCards
  Audio/
    Bridge/        GeneratedBridge.swift (`scripts/gen-swift-c-bridge.py --emit-live`)
    Capture/       engine, TCC, tap pack/probe; thin HAL / meter forwarders
    Format/        AudioFormat*
    HAL/           Swift HAL chrome around C++ doors
    Grid/          SessionCoordinators (ownership allow-lists), HardLeaveLog
    Spectrum/      analyser / FFT chrome
    DSP/           Swift DSP chrome around C++ process
    Output/        Local DAC Swift lifecycle around DACAUHALDoor
    Support/       deadlines, shared helpers
    Native/        C / C++ decide, order, execute, C ABI (10 modular static archives):
      Control/     QuantapControl, SessionExecution*, session orchestration
      DSP/         DSP blocks, FIR/HPSS/PEQ/crossfeed/limiter/quantizer/SRC
      Grid/        GridHunt*, KeepLeave*, EgressRate*, track-rate store/notify
      HAL/         DAC/Mix/Tap/USB HAL doors, volume policy, endpoint store
      Host/        HostPipe*, chrome/paint/version/settings/automation doors
      Network/     HTTPWire*, HTTPServe*, SSDP*, UPnP*, renderer capabilities
      SourceToSink/ Open→DAC Source→Sink flow, monitor, play, hunt, HTTP feed
      Spectrum/    SpectrumFFT*, analyser gather/publish/trace/meter doors
      Support/     atomics, RTHandoff, lock-free PCM ring, timing, policy tables
      Tap/         TapPath*, TapGrid*, TapSlidingGrid*, synthetic tap feed
      NativeTests/ native C++ policy & simulator belts
  Music/
    Insight/       MusicInsight* (Notes lookup, matching, formatting, and settings; Swift-only UI presentation under Design A)
    (root)         NowPlaying, playback settings, track-rate wrapper
  Network/         Swift HTTP / SSDP / UPnP / LAN / local-renderer shells around Native/Network

QuantapCore/       pure-Swift framework (`LockedBoundedCache`,
                   `QuantapCorePanelOrder`, `QuantapCoreWAV`)
QuantapCoreTests/  hostless Swift Testing suite for `QuantapCore`
project.yml        XcodeGen spec (`./scripts/generate-xcodeproj.sh`)
```

HTTP / SSDP / SOAP / AVTransport decide and wire I/O live in C++ (`UPnPDoor`,
`HTTPStreamPump`, `HTTPServeDoor`, `HTTPWireDoor`, `SSDPWireDoor`, `HTTPFetchDoor`).
Swift HTTP / SSDP / UPnP / local-renderer shells sit under `Network/`, while session-scoped
renderer state sits under `App/Session`. Grid hunt, hard-leave, Start ingest,
and Source→Sink decide live in `Audio/Native` (`GridHunt*`, `HardLeaveDoor`,
`StartIngestExecutionDoor`, `SourceToSink*`).

## Rules

1. **New Swift FileSplit** → pattern `TypeRole.swift` in the type’s folder (never `Type+Role`).
2. **New C++ peel** → `TypeRole.cpp` / shared `TypeInternal.hpp` (C++-only) under `Audio/Native/<Domain>/`. See [`naming-conventions.md`](naming-conventions.md).
3. **One public type home** — primary `Type.swift` sits beside its Role files.
4. **Bridging** — C headers imported as `Audio/Native/<Domain>/Header.h`.
5. **Contract** — `scripts/check-naming.py` refuses `+` in Swift names under `Quantap/` and `QuantapTests/` (PascalCase stems). File length is `scripts/check-filesplit-caps.py`. Periphery (`scripts/periphery-report.sh`) is report-only.
6. **Identifiers** — C ABI / C++ / Swift naming and acronym casing: [`naming-conventions.md`](naming-conventions.md), locked by `scripts/check-naming.py` in CI.

Xcode groups mirror this tree (`path =` per folder) for **both** `Quantap/` and `QuantapTests/`. Behaviour is unchanged by layout alone.

## Tests

`QuantapTests/` mirrors product domains (CamelCase, nested groups):

```
QuantapTests/
  App/
    Shell/         chrome, version, About, hover
    Dashboard/     stage/signal-path chrome, live scroll, VU
    Setup/         settings
    Session/       session coordinator
    Pipe/          PipeMode / ceiling / packed
    Output/        pipeline output, remote HTTP idle
  Audio/
    Capture/       TCC, tap lifecycle/probe/grid
    Format/        AudioFormat* + PCM / FormatCoordinator
    HAL/           HAL*
    Output/        Local DAC fill/ramp, egress, rings
    Grid/          hunt / session / mix-clock
    Spectrum/      Spectrum*
    DSP/           DSP goldens + OPRA / Convolution IR / HPSS / upsampler
    Support/       RT log, AudioDeadline
  DLNA/            UPnP / HTTP WAV
  Music/
    Insight/       MusicInsight* (Notes chrome and settings)
    (root)         NowPlaying, playback settings, track rate
  Support/         contracts, DomainTyping, TestSourceLayoutTestSupport
```

`TestSourceLayout.repoRoot()` walks up from `#filePath` until both `Quantap/` and `QuantapTests/` exist (any nest depth). Basename search still resolves product sources under `Quantap/`.

Coverage taxonomy and suite ids: [`testing.md`](testing.md) (`-only-testing:` is Target/ClassName; nest does not change ids).
