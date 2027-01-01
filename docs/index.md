# Documentation index

Every maintained Quantap document lives here. If a doc is not listed on this page, it is not maintained.

## User guide

| Document | What it covers |
| --- | --- |
| [`README.md`](../README.md) | What Quantap is, requirements, BlackHole 2ch setup, quick start, Local Library, DSD/DoP 1.1, Profiles & Settings Inspector, outputs, DSP/EQ/Crossfeed/Equal-Loudness, Analyser & meters, volume safety, Notes, and glossary |
| [`audio-engine-deep-dive.md`](audio-engine-deep-dive.md) | Technical deep dive for audiophiles & engineers: bit-perfect 16/24-bit grid recovery, integer-family upsampling & MQT 75%-overlap HPSS, source-rate 64-bit EQ (`GEQ`/`PEQ`/`IR`), mastering DSP chain, DSD/DoP 1.1 & L1D-tiled decimation, latency-aligned Metal FFT & VU metering, and Apple Silicon `768 kHz` headroom |
| [`field-checklist.md`](field-checklist.md) | Hands-on smoke checklist (hunt, DSP, Local Library, DSD/DoP 1.1, Profiles, Crossfeed, Analyser, Signal Path, outputs, Curves, Notes) before calling a build field-proven |

In-app help (tooltips, info popovers, DSP guide pages, and Settings descriptions) complements these guides and is kept in sync with the app.

## Technical documentation

### Start here

| Document | What it covers |
| --- | --- |
| [`architecture.md`](../architecture.md) | Design A boundary (C++ audio/gates vs Swift UI/chrome), module map, coordinators & clock writers, threads, Analyser, and Allow-once |
| [`BUILDING.md`](../BUILDING.md) | Prerequisites, XcodeGen project generation, formatting, local CI gates, sandbox-off rationale, versioning, and releases |
| [`CONTRIBUTING.md`](../CONTRIBUTING.md) | Onboarding, coding standards, git hooks, and PR workflow |

### Playback, hunt, and DSP

| Document | What it covers |
| --- | --- |
| [`grid-hunt-e2e.md`](grid-hunt-e2e.md) | Grid hunt end to end: Mix → Cadence → Play / Step, IOProc allowances, tap-probe log, and float-PCM vote |
| [`grid-session-state-machine.md`](grid-session-state-machine.md) | Grid session phases and state transitions |
| [`track-change-matrix.md`](track-change-matrix.md) | Track-switch behavior while playing and track → rate lookup |
| [`dsp-pipe-state-machine.md`](dsp-pipe-state-machine.md) | DSP pipe (`PipeMode`) On / Off / Ready transitions |
| [`lock-owned-playback-pipeline.md`](lock-owned-playback-pipeline.md) | Lock-owned Source→Sink playback pipeline |
| [`session-execution-main-actor-exchange.md`](session-execution-main-actor-exchange.md) | Hunt / mix / play mailbox between the control loop and the SwiftUI actor |
| [`realtime-audio-path.md`](realtime-audio-path.md) | Realtime threads, sample-path rules, and audio deadlines |
| [`fanout-flush-barrier.md`](fanout-flush-barrier.md) | Fan-out wipe barrier coordination |
| [`analyser-align-bin.md`](analyser-align-bin.md) | Analyser inputs, timing, alignment, binning, and defaults |

### Code conventions and testing

| Document | What it covers |
| --- | --- |
| [`source-layout.md`](source-layout.md) | Repository directory layout and `TypeRole` file splitting |
| [`naming-conventions.md`](naming-conventions.md) | C ABI / C++ / Swift naming rules (`scripts/check-naming.py`) |
| [`swift-c-callsite-convention.md`](swift-c-callsite-convention.md) | Swift → C call-site ownership (`scripts/check-swift-c-calls.py`) and generated bridge |
| [`testing.md`](testing.md) | Test gates, harnesses, how to run, coverage map, and adding tests |

### Diagrams

User-facing pipeline diagrams live in [`diagrams/audio-pipeline.svg`](diagrams/audio-pipeline.svg) and [`diagrams/building-blocks.svg`](diagrams/building-blocks.svg). The internal hunt/clock Mermaid diagram lives in [`architecture.md`](../architecture.md#data-flow).
