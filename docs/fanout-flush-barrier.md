# Fanout wipe barrier (audit P2-3 / #321)

Passthrough lens: after TAP→pack→(DSP|noop)→pack, **fan-out** copies the play
pack into the HTTP ring. Format / rate hops must not race a feeder
still reading a stale chunk. The Source→Sink slot rings are not fed by fan-out and
are not behind this barrier.

## API

| Call | Role |
|------|------|
| `PCMFanout.wipePlayPathWithBarrier` | Swift: raise the barrier, wipe the pack / HTTP rings, end the barrier |
| `PCMFanout.resetPlayPathWithBarrier` | Swift: same, but reset the rings to a new format |
| `quantap_fanout_begin_wipe_barrier` | Raise `wipeBarrier` (seq_cst); wait until the feeder publishes `wipeIdle` |
| `quantap_fanout_end_wipe_barrier` | Clear barrier so feeder may copy again |
| `quantap_fanout_set_format` | Publish bpf / channels / depth / float / empty-poll to the RT feeder |

The feeder skips copy while the barrier is raised (`PCMFanoutRT.cpp`). The
barrier is taken in C++ and in Swift:

- C++ `quantap_source_to_sink_wipe_play_path` (`SourceToSinkPostLockSeek.cpp`): the one play-path
  wipe. It wipes the pack, HTTP and renderer rings, starts a new Source→Sink egress
  generation (which wipes the slot rings and resets the DAC preroll) and resets the
  bound deadline's preroll. Callers:
  - `wipePlayPathUnderBarrier` (`SessionExecutionPlayPath.cpp`): downstream hold and
    `quantap_session_execution_wipe_hunt_egress_rings`; also resets DSP and silences
    hunt through `quantap_source_to_sink_wipe_live_slot` (`silenceSlot = 1`)
  - `HostPipeFlowChromeDoor.cpp`: mute-switch play-path wipe
  - `SessionExecutionPlayPath.cpp`: mix-follow mute wipe (egress closed first)
  - `SourceToSinkPostLockPlayFromZero.cpp`: post-lock scrub wipe
- C++ `PackedPipeRebuildSampleDoor.cpp` `resetPackedRings`: packed-pipe format reset
- Swift `PCMFanout` (`PCMRingBufferRead.swift`): `wipePlayPathWithBarrier` /
  `resetPlayPathWithBarrier`

Hard leave also calls `quantap_source_to_sink_wipe_live_slot` directly.

## Callers (must use barrier)

| Call | When |
|------|------|
| `wipePlayPathWithBarrier` | Swift `StreamSession.wipePlayPath` (cross-track, hunt egress wipe) (A5) |
| `resetPlayPathWithBarrier` | `resetPackedRings` / `attachOutputRings` play-pack rate/depth hop (A5) |

- PipeMode / Mix pack rebuild (play-path format change) → `resetPackedRings`
- DSP on↔off hop when play ring rate changes → `resetPackedRings` / Ready commit
- Software↔USB restamp path (mute → restamp → resume; barrier if rings wipe)
- Cross-track / mute switch / post-lock scrub → Swift `wipePlayPath` or a C++
  barrier wipe above
- Off-tail wipe (`wipePlayPath`) before `fanout.stop` /
  disable ingest — newest-discard while Fanout copies is a stale-tail race (#846)
- HTTP / DLNA format change that resets the play pack (**never** Set Local DAC
  Nominal from DLNA when hunt / PipeMode owns clock — P2-10 / A5
  `FanoutCoordinator.dlnaForbiddenDACClockTokens`)

`stop()` alone does **not** wait for feeder idle — only the barrier waits on
the idle publish. Do not replace barrier with stop+reset. Off-tail wipe takes
the barrier first (#846); do not `discardNewest` while Fanout may still copy.

## Step-storm

Hunt Step can fire pack rebuilds in a burst. Barrier waits on the feeder
`wipeIdle` publish (seq_cst Dekker + `wipeWake`) — must not hang or leak
stale PCM across Steps.

CI: `PCMFanoutTests.testStepStormWipeBarrierDoesNotHangAndClearsStalePCM` runs the barrier. Do not add a source-text assert for the seq_cst pair.
`scripts/check-fanout-live-pack-wipe-barrier.py` (H2) fails bare `packRing.wipe()` / `reset()` and off-list barrier callers in production Swift.
`PCMFanoutTests.testStepStormWipeBarrierDoesNotHangAndClearsStalePCM`
runs dozens of back-to-back `wipePlayPathWithBarrier` calls while a writer
keeps feeding the pack ring, then proves the HTTP sink takes only post-storm
PCM. `SessionCoordinatorTests.testWipeFromFirstOffTakesFanoutBarrier` locks
Off-tail wipe to `wipePlayPath` (no `discardNewest`) (#846). Do **not**
drop the barrier to “go faster”; starve the DAC instead.

## Non-goals

- Hunt / PipeMode product rules unchanged
- Barrier does not replace PipeMode single-writer for Mix vs Mix×L
- Analyser / SpectrumPolicy split does not touch this path
