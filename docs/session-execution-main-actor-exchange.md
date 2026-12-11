# Session execution MainActor exchange

This is the hunt / mix / play **mailbox**, not a second protocol to copy. The general UI ↔ C++ shape is MVVM in [`architecture.md`](../architecture.md#design-a-status): one shared struct, the model replaces the snapshot and the message list, Swift applies posted messages and writes results back. Do not add another resume loop beside this runner.

Normative boundary for these runs: C++ owns sequencing and internal execution state; Swift owns `@MainActor` session state, user approvals, Automation tells, and single-hop `QuantapHostEffect` / `pipeModeEffect` applicators. C++ never calls back into async Swift, and Swift never stashes raw pointers to C stack frames. A segment reads only its C++ run handle and calls nothing in Swift, so it does not depend on the thread it runs on.

Source of truth for the Design A boundary: [`architecture.md`](../architecture.md#design-a-status).

## Why

The earlier design ran the plan on a worker queue and called `effectApply` back into `@MainActor` Swift while Main pumped its run loop. A `Task` started inside a MainActor job never runs under that pump, so a run that queued an async effect deadlocked. The step machine has no worker thread, no run-loop pump, no semaphores, and no nested `Task`.

## Contract (`HostInputs` + `Snapshot` + `HostEffect`)

| Piece | Owner | Responsibility |
|-------|-------|----------------|
| **HostInputs** | Swift host (Main) | Borrow a pooled `SessionExecutionRun` (owner of a C++ `QuantapSessionExecutionRunHandle`), fill `shared.context` (`postLock`, `gridProveRunInputs`, `pipeModeSession`), then `begin` copies the plan and rewinds the cursor. Before every resume, refresh `parkEpoch`, `taskCancelled`, and the hunt-pack fields. |
| **Segment & Snapshot** | C++ control loop | `SessionExecutionControl.step` / `syncStep` posts `quantapControlCommandSessionExecutionStep`; the loop thread calls `quantap_session_execution_run_handle_step`. C++-internal cluster Scratch structs live privately inside `QuantapSessionExecutionRunHandle` (never exposed on `shared`) and publish into `QuantapSessionExecutionSnapshot` (`SessionOrchestrationState`). |
| **HostEffect** | Swift host (Main) | Only effects that genuinely require a Swift / Main-actor step cross the boundary: `shared.pipeModeEffect` (yielding `NeedsEffect` for deferred Mute, Prepare, and Decide, plus `WaitSourceRate` / `RestoreReady`, off the soft-RT control loop) and value-typed `QuantapHostEffect` payloads (`quantap_host_perform_effect` → `apply*HostEffect()`). |

```mermaid
sequenceDiagram
    participant Host as Swift host (Main)
    participant Run as C++ run segment
    participant Queue as Effect queue

    Host->>Run: run.step()
    Run->>Queue: push(op, payload); resume.yielded = 1
    Run-->>Host: NeedsEffect (cursor saved in resume)
    Host->>Host: await perform(queued ops); refresh inputs
    Host->>Run: run.step() (resume)
    Run-->>Host: Finished / Stopped
```

## Threads and ownership

- No thread waits on another. Main suspends on a continuation registered before the post; the loop never calls Swift except the one main-queue nudge it enqueues.
- While a segment is posted the loop owns the run handle. Main touches `shared` again only after the completion.
- The sync hard-leave path steps inline on Main: a segment touches only its handle, so that is safe.
- `QuantapControlSnapshot.sessionExecutionSteps` / `lastSessionExecutionStatus` publish loop progress.
- Mix-dump Nominal Get/Set uses `quantapControlCommandMixClockRequest` on the control loop. Main posts through `SessionExecutionControl.mixClockRequest`, reads the rate and `didSet` from that command's completion (the snapshot only mirrors the latest write), and never blocks on the capture HAL worker for that HAL. TAP-source Gets stay on `tapProbeQueue` so they do not share the control loop's HAL work.
- `quantapControlCommandRun` runs a posted function on the loop thread and completes with its return value. `SessionExecutionControl.run` boxes a Swift closure for it; under the test host (`XCTestConfigurationFilePath` set) the manual pump runs it inline on Main.

## Resume cursor (`QuantapSessionExecutionResume`)

- `opIndex` — next plan op. `opPhase` — sub-step of the op at `opIndex` (non-zero means that op is mid-flight and resumes there; its abort check is skipped).
- `yielded` — set by the transport when an effect is queued; the runner checks it after each op.
- `resume == NULL` — batch mode: effects only accumulate and the run never suspends (native tests).

Play-path and hunt mutations (`PlayPathHoldDownstream`, `PlayPathGateDownstreamStep`, `GridHuntSetProvenRate`, `SessionExecutionControlState` / `SessionExecutionControlCommit`) run natively inside `QuantapSessionExecutionRunHandle` with the play bindings taken at `begin` and publish into `QuantapSessionExecutionSnapshot` without exposing C++-internal execution state on `QuantapSessionExecutionRunShared`.

Flat plans (mix clock write, allow-once, apply wake, hard leave after commit job) queue every effect in one segment because no C++ step reads an effect result. Grid hunt mix / play yield after any op that queued an effect. Rebuild pack is two-phase: C++ `yield_for_host` (no transport 18), host refreshes pack fields on `prepareResume`, then phase 1 queues `HuntPackApply`.

## Entry patterns

- **Async** (`runSessionExecution`): every grid hunt, apply wake, keep-prove, hard-leave commit, prove apply, and PipeMode On/Off entry (`quantap_pipe_mode_exec_run_segment`). Loop: segment → `await applyPipeModeHostEffectIfNeeded` → `prepareSessionExecutionResume` → segment → `commitSessionExecutionRunSnapshot`. With `deferPlanApply`, Mute and Prepare yield the same way Decide does; the host applies them after the segment returns.
- **Pre-sampled off-main handoff** (`runPipeReadyHandoff` → `quantap_pipe_ready_handoff_flow_presampled`): pre-samples `QuantapPipeReadyHandoffSession` + `QuantapRestoreFacts` on `@MainActor`, runs the two-source-block pre-roll + `waitDACReady` poll purely in C++ (`quantap_host_post_lock_sense_dac` + `SourceToSink` chrome) with zero `DispatchQueue.main.sync` callbacks and no `quantap_host_perform`, and syncs `SessionOrchestrationState` + pan/dB chrome when `await` resumes on `@MainActor`.

## C++ surface

- `quantap_session_execution_run_handle_*` — create / begin / step / shared (`SessionExecutionRunHandle.*`). Every `step` populates `shared.snapshot` via `quantap_session_orch_read_snapshot`.
- `quantap_session_execution_run_context_bind_host_session` / `quantap_session_execution_run_shared_prepare_resume` — host session binding and resume refresh (`SessionExecutionHostRunBind.cpp`).
- `quantap_session_orch_read_snapshot` — single-lock snapshot read of `SessionOrchestrationState` + bound `PipeSourceSnapshot` (`SessionOrchestrationState.*`).

## Out of scope (do not route here)

## Explicitly deferred (item 2.3)

**Not done:** a single async step machine that runs **entirely** on the Quantap control thread (state commit + host `perform` + Swift work inlined or posted back without Main owning the loop).

**Today (accepted):** the control loop advances the run handle (`SessionExecutionControl.step`); **Main** mirrors `QuantapSessionExecutionSnapshot`, handles `shared.pipeModeEffect` (`WaitSourceRate` and blocking `RestoreReady` DAC poll off the soft-RT control loop), and runs value-typed `QuantapHostEffect` applicators. A full command queue retries the post and leaves the handle step on the control loop. Do not “fix” by moving `run.step()` back onto Main in production, and do not run blocking `PipeReadyHandoffFlow` sleeps on the soft-RT `QuantapControl` thread.

**Rule: C++ play/engine stays non-isolated.** TAP IOProc, pack, DSP process, and DAC render must never be wrapped in `@MainActor` or hop through this runner. That is already enforced by play-path no-alloc, integer-after-TAP, and `AudioDeadlineTests.testCallbackSourceDoesNotEnterSwiftOrTakeALock`.

**Rule: high-frequency UI/meter data uses other handoffs.** Session execution steps are coarse policy transitions (mix set, pack apply, post-lock, pipe mode), not 60+ Hz streams. VU / analyser / buffer bars use lock-free meter state and Metal (120 Hz); chrome snapshots use timer-driven reads (~2 Hz) — not per-sample `Task { @MainActor }` from C++.
