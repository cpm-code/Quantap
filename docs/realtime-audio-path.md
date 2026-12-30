# Realtime audio path — threads, deadlines, rules

**Status:** normative. The whole TAP→DAC sample path runs at feeder realtime, **always on**: no Settings / Diagnostics switch, no prefs key, no ship toggle. Lane priorities and the RT contract are in [`architecture.md` § Threads](../architecture.md#threads-a6); this file holds the wiring, the sample-path rules, and the deadline-module ownership map.

Every worker that touches the sample after Source pack toward DAC / HTTP fan-out pins a preemptible `THREAD_TIME_CONSTRAINT` band. Fanout uses the feeder pin. TAP pack uses the soft pin. Pack writes the egress ring; the DAC callback leaves the play lead unread and reads one period from that ring, so the callback is not the first place a sample can be late. A Source overload is a TAP cycle that never entered the ring. A DAC overload is the device missing its own period. The lead is why those counts are not the same events. `preemptible` stays set so the HAL Source / Local DAC IOProcs can cut in. Spectrum / VU / chrome never join this band. Feeder RT does not own Mix vs Mix×L — PipeMode does.

## Sample path: no file / network / ARC

Normative for the TAP→DAC sample path (HAL TAP IOProc, pack feeder, DSP Process,
fanout feeder, Local DAC IOProc):

| Allowed on sample path | Forbidden on sample path |
| --- | --- |
| `quantap_quantap_rt_log_push` (lock-free MPSC POD) | `FileHandle` / `fopen` / disk append |
| Ring / deadline / pack POD work | `URLSession` / sockets / NW |
| Pre-sized scratch / grow-once create | Swift ARC objects / `NSLog` / heap per buffer |

File and OSLog formatting stay on the utility probe drain (`QuantapRTLogDrainBridge` on the control path).

## Wiring

| Role | Call |
|------|------|
| TAP pack | `quantap_prefer_ftz_daz` then `quantap_prefer_soft_rt` at thread start |
| Fanout feeder | `quantap_prefer_feeder` at thread start |
| DSP / FIR / overlap | `quantap_prefer_path_worker` / `_refresh` (`USER_INTERACTIVE` + FTZ/DAZ) |
| HAL control, Local DAC engine, TAP format listener | none (GCD queues are no longer pinned) |
| Control loop / Capture HAL worker | `quantap_prefer_soft_rt` at thread start (soft / preemptible; **not** feeder-band `prefer_path_worker`) |

Soft RT is a preemptible time-constraint with a 50 ms period for threads that block between wakes (TAP pack, control, capture). The kernel floors computation at half the period, so that period is a long slice and must not be used by a thread that runs without blocking. Fanout uses the feeder pin: a 1 ms period, whose stored slice is 0.5 ms, under a 4096-frame cycle at 705.6 kHz (5.8 ms) and 768 kHz (5.3 ms). DSP, FIR, and the overlap feeders intentionally run at `QOS_CLASS_USER_INTERACTIVE` (standard policy + FTZ/DAZ) rather than `THREAD_TIME_CONSTRAINT_POLICY`, because 15–25 ms compute bursts at `pri = 97` (1 ms EDF) starve `coreaudiod`'s `5.8 ms` DAC IO thread and cause `DAC_Overload` misses (verified via System Trace). Soft RT must never pin Main and never enable sticky FTZ. Spectrum / HTTP / health / Music stay off both pins.

The four DSP stereo-overlap stages (`QuantapOverlapFeeder.hpp`: `DSPToneEQSOSOverlap`, `DSPToneGraphicFFTOverlap`, `HPSSOverlap`, `TruePeakLimiterCascade`) intentionally call `feeder.wait()` on the dedicated DSP worker thread—never on CoreAudio IOProcs—to parallelize L/R across two cores. Keep this overlap intact and do not serialize it during RT-contract cleanups. Light PEQ blocks (`frames * nSections < 8192`) run directly on single-core NEON `sosStereoTiledNeon` to avoid semaphore wakeup overhead.

Quantap targets **Apple Silicon (`arm64`) exclusively** with unconditional NEON (`<arm_neon.h>`) and Apple Accelerate (`vDSP` / `vForce`). Release builds compile native C/C++ with `-O3`, ThinLTO (`LLVM_LTO = YES_THIN`), and `-fno-math-errno` under strict IEEE-754 semantics (no `-ffast-math`). Hot native paths use a 4-phase NEON complex-MAC partitioned interpolator (`InterpolatorDSPProcess.cpp`), cache-line-isolated CoreAudio DAC IOProc counters with ~125 Hz steady-state `status` publishing (`DACDeadlineInternal.hpp`), fused NEON `preLimiterGain` + DC blocking (`DSPBlock.cpp`), NEON file-feeder peak scanning (`FilePlaybackFeederLoop.cpp`), and epoch-gated workgroup refreshes (`QuantapThreadPolicy.hpp`). When `ingest == 0`, the DSP worker sleeps in `20 ms` intervals (50 wakeups/s) and wakes immediately on resume via `run->wake`.

Linear-phase EQ (`GEQ` / `PEQ`) FIR synthesis scales by octave with input sample rate (`8,191` taps @ 44.1/48 kHz up to `131,071` taps @ 705.6/768 kHz, `kHistCap = 131,072`) using a symmetric NEON Kaiser `β = 8.0` window (`DSPToneEQSOSOverlap.cpp`) over partitioned FFT convolution (`QuantapDSPToneGraphicFFT`). Pre-volume DSP/DAC VU metering (`dspBlockPreOutGainPeaksRT` via `vDSP_maxmgvD`, NaN-safe NEON Dry Hold peak scans, and continuous `alignOutGain` on `com.quantap.meters`), post-FIR software `alignHoldDelay`, and post-seek `TapPath` `egressHold` pre-seek flushing keep DAC output jitter-free and free of pre-seek snippets.

Stderr logs `Quantap feeder realtime on|off` from the pin helper (kernel policy stuck vs applied) — useful when validating, not a Settings mirror.

## Engineering A/B (measurement only)

**There is no in-app On/Off path.** There is no Diagnostics toggle, prefs key, or C flag. The retired key `audioPathRealtimeEnabled` is only purged at launch (settings catalog).

To compare feeder RT **on** (product) vs **off** for latency / glitches / macOS scheduling:

1. Use a **private local debug branch** only — never merge Off into `main`.
2. Temporarily route path workers off feeder RT (e.g. point `quantap_prefer_path_worker` at `quantap_prefer_interactive` in that private build). Leave Fanout on `quantap_prefer_feeder` and TAP pack on `quantap_prefer_soft_rt` if you want the product baseline.
3. Rebuild, play through heavy AppKit (menus / About), note xruns, dropouts, and stderr pin lines.
4. Discard the branch. Do **not** reintroduce a Settings / Diagnostics control.

If AppKit starvation ever returns under always-on, fix the chrome / QoS owners — do not ship an Off switch.

## Deadline headers (declarations)

| Header | Owns |
|--------|------|
| `DACDeadline.h` | Local DAC create/transport/gain/fill/status, dither helpers used by fill, host ABL frame clamp (`quantap_dac_render_bound_frames`), VU peak read (`quantap_dac_deadline_take_peaks` / `quantap_dac_deadline_hal_live`) |
| `TapPath.h` | Music TAP path, sliding grid mailbox, probe, egress hold, hunt wire |
| `TapPathHandoff.h` | HAL handoff slots + TAP IOProc |
| `LoopbackPull.h` | Input AUHAL pull → handoff |
| `PCMFanoutRT.h` | Fanout thread, wipe barrier, framed `pcm_ring_read` / `write`, sink narrow `quantap_pcm_ring_read_sink` |
| `TapGrid.h` | Grid classify + `tap_pack_*` C API |
| `TapGridConvert.hpp` | C++ `packFloatCore` (includes `TapGrid.h`) |
| `AudioDeadlinePolicy.h` | Rate label, stream-cap, DSP emit, packed content/container/sink depth + hop codes, DAC-follow width (**not RT**) |
| `ReclockState.h` | Reclock POD + tap-card labels |
| `AudioDeadlineShared.h` | Shared constants / helpers for `.cpp` only (`kPCMMinRate`, scratch). Not Swift. |
| `AudioDeadline.h` | Thin umbrella — includes the seams above. Prefer the seam you use. |

## Implementation ownership (one writer each)

| TU | Owns | Thread / notes |
|----|------|----------------|
| `DACDeadline*.cpp` | Local DAC AUHAL render, integer fill, gain/fade mailbox, egress accepting, host ABL frame clamp (`quantap_dac_render_bound_frames`; Swift thin `LocalDACRenderBound`), VU peak read (`quantap_dac_deadline_take_peaks` / `quantap_dac_deadline_hal_live`; Swift `VUMeterStore` always-bound, no slice/latch fallback) | HAL render callback is sole writer of fade progress |
| `TapGridConvertPack*.cpp` | Classify / NEON convert+zip+pack into grid words | Pack path |
| `TapPath.cpp` | TAP path, sliding grid (reset mailbox applied at the next pack window), probe, egress wire, hunt wire into deadline | Pack |
| `TapPathHandoff.cpp` | IOProc slot copy, capture-ordered pack thread, slot holders (pack + probe borrow) | IOProc / Pack |
| `LoopbackPull.cpp` | Input AUHAL pull; copy into TAP handoff | Capture |
| `PCMFanoutRT.cpp` | Fanout thread + PCM ring peaks | Fanout RT |
| `PCMFanoutRTSink.cpp` | HTTP/file sink: read int32 pipe frames, narrow to content BPS | Fanout / HTTP |
| `AudioDeadlinePolicyPCM.cpp` | Rate label / DAC-follow width policy | **Not RT** |
| `AudioDeadlinePolicyPacked.cpp` | Packed content vs container vs sink depth + hop codes (`quantap_sink_content_depth`; Always-24 / Always-32 sink-only) | **Not RT** |
| `ReclockState.cpp` | Reclock POD + tap-card labels | Policy / chrome |

## Related

- Fan-out barrier: [`fanout-flush-barrier.md`](fanout-flush-barrier.md)
- Hunt Cadence: [`grid-hunt-e2e.md`](grid-hunt-e2e.md); PipeMode Ready: [`dsp-pipe-state-machine.md`](dsp-pipe-state-machine.md)
- Tests: `AudioDeadlineTests`; RT contract `scripts/check-rt-contract.py`; file length and naming `scripts/check-filesplit-caps.py`, `scripts/check-naming.py`.
