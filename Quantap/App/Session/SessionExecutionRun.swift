import Foundation

/// Reusable C++ step-machine handle; C++ owns `shared` during `step` and Swift owns it between steps.
final class SessionExecutionRun {
    let handle: OpaquePointer?
    let shared: UnsafeMutablePointer<QuantapSessionExecutionRunShared>
    private let ownedShared: UnsafeMutablePointer<QuantapSessionExecutionRunShared>?
    var playBindings = QuantapSessionExecutionPlayBindings()
    var pipeMode: PipeModeRun?

    init() {
        handle = Self.makeHandle()
        if let sharedPtr = Self.sharedState(of: handle) {
            shared = sharedPtr
            ownedShared = nil
            return
        }
        let orphan = UnsafeMutablePointer<QuantapSessionExecutionRunShared>.allocate(capacity: 1)
        orphan.initialize(to: QuantapSessionExecutionRunShared())
        ownedShared = orphan
        shared = orphan
    }

    private static func makeHandle() -> OpaquePointer? {
        quantap_session_execution_run_handle_create()
    }

    private static func sharedState(of handle: OpaquePointer?) -> UnsafeMutablePointer<QuantapSessionExecutionRunShared>? {
        quantap_session_execution_run_handle_shared(handle)
    }

    deinit {
        quantap_session_execution_run_handle_destroy(handle)
        if let ownedShared {
            ownedShared.deinitialize(count: 1)
            ownedShared.deallocate()
        }
    }

    // swiftformat:disable:next opaqueGenericParameters
    func begin<Plan>(kind: Int32, plan: Plan?, jobEpoch: UInt64 = 0) -> Bool {
        guard let handle else { return false }
        guard var copy = plan else {
            return quantap_session_execution_run_handle_begin(handle, kind, jobEpoch, nil, 0) == 1
        }
        let size = UInt32(MemoryLayout<Plan>.stride)
        return withUnsafePointer(to: &copy) { planPtr in
            quantap_session_execution_run_handle_begin(handle, kind, jobEpoch, planPtr, size) == 1
        }
    }

    /// Caller-thread step used when a posted command left no completion.
    func step() -> Int32 {
        guard let handle else { return Int32(quantapSessionExecRunStopped) }
        return quantap_session_execution_run_handle_step(handle)
    }
}

extension StreamSession {
    func borrowSessionExecutionRun() -> SessionExecutionRun {
        let run = sessionExecutionRunPool.popLast() ?? SessionExecutionRun()
        run.playBindings = QuantapSessionExecutionPlayBindings()
        run.pipeMode = nil
        return run
    }

    func recycleSessionExecutionRun(_ run: SessionExecutionRun) {
        run.playBindings = QuantapSessionExecutionPlayBindings()
        run.pipeMode = nil
        if sessionExecutionRunPool.count < 2 {
            sessionExecutionRunPool.append(run)
        }
    }

    func runSessionExecution(_ run: SessionExecutionRun) async -> Int32 {
        publishSessionExecutionPlayBindings(run)
        seedSessionExecutionPipeMode(run)
        defer {
            unbindSessionExecutionPipeMode(run)
        }
        let cancelFlag = hostPipeCommitScratch.cancel
        var status: Int32 = 0
        await withTaskCancellationHandler {
            status = await sessionExecutionRunUntilIdle(run)
        } onCancel: {
            Self.setSessionExecutionPostLockCancel(cancelFlag, true)
        }
        return status
    }

    private func stepSessionExecutionSegment(_ run: SessionExecutionRun) async -> Int32 {
        if run.pipeMode != nil {
            bindSessionExecutionHostPipeCtx(hostPipeCommitCtx())
        }
        defer {
            if run.pipeMode != nil {
                bindSessionExecutionHostPipeCtx(nil)
            }
        }
        let status = await SessionExecutionControl.active.step(run)
        applyPendingHostPipePerforms()
        return status
    }

    private func sessionExecutionRunUntilIdle(_ run: SessionExecutionRun) async -> Int32 {
        var status = await stepSessionExecutionSegment(run)
        while status == Int32(quantapSessionExecRunNeedsEffect) {
            await applyPipeModeHostEffectIfNeeded(run)
            prepareSessionExecutionResume(run)
            status = await stepSessionExecutionSegment(run)
        }
        commitSessionExecutionRunSnapshot(run.shared.pointee.snapshot)
        return status
    }

    private func applyPipeModeHostEffectIfNeeded(_ run: SessionExecutionRun) async {
        let step = run.shared.pointee.pipeModeEffect.pendingStep
        guard step >= 0 else { return }
        run.shared.pointee.pipeModeEffect.pendingStep = -1
        run.shared.pointee.pipeModeEffect.pendingPoint = -1
        switch step {
        case Int32(quantapPipeModeExecStepWaitSourceRate):
            let confirmed = await waitPipeModeSourceRateConfirmed()
            run.shared.pointee.pipeModeSession.sourceConfirmed = confirmed ? 1 : 0
        case Int32(quantapPipeModeExecStepRestoreReady):
            await restorePlaybackAfterPipeModeReady()
        case Int32(quantapPipeModeExecStepApplyPlan):
            applyStagedPipeModePlan(run)
        case Int32(quantapPipeModeExecStepMute),
             Int32(quantapPipeModeExecStepPrepareOn),
             Int32(quantapPipeModeExecStepPrepareOff):
            applyYieldedPipeModeStep(run, step)
        default:
            break
        }
    }

    /// Mute and Prepare yield off the control loop so they run inline on `@MainActor` with live facts.
    private func applyYieldedPipeModeStep(_ run: SessionExecutionRun, _ step: Int32) {
        withUnsafeMutablePointer(to: &run.shared.pointee.pipeModeSession) { session in
            quantap_pipe_mode_exec_apply_yielded_step(hostPipeCommitCtx(), session, step)
        }
    }

    private nonisolated static func setSessionExecutionPostLockCancel(
        _ cancelFlag: HostCancelFlag,
        _ on: Bool
    ) {
        quantap_host_post_lock_cancel_set(on ? 1 : 0)
        cancelFlag.mark(on)
    }

    private func bindSessionExecutionHostPipeCtx(_ ctx: UnsafeMutableRawPointer?) {
        quantap_host_pipe_bind_ctx(ctx)
    }

    private func seedSessionExecutionPipeMode(_ run: SessionExecutionRun) {
        guard let args = run.pipeMode else { return }
        registerHostPipeCommitCallbacksIfNeeded()
        hostPipeCommitScratch.cancel.reset()
        if Task.isCancelled {
            hostPipeCommitScratch.cancel.mark(true)
        }
        var session = QuantapPipeModeExecStepSession()
        session.wantsOn = args.wantsOn ? 1 : 0
        session.jobGeneration = args.jobGeneration
        session.offEpoch = args.offEpoch
        session.deferShrink = args.deferShrink ? 1 : 0
        session.willRebuild = args.willRebuild ? 1 : 0
        session.sourceConfirmed = args.sourceConfirmed ? 1 : 0
        session.dspPipeGeneration = dsp.dspPipeGeneration
        session.isUpsamplingEnabled = dsp.isUpsamplingEnabled ? 1 : 0
        session.isStreaming = enginePlaying ? 1 : 0
        session.mixHzOff = mixHzForDSPOff()
        session.deferPlanApply = 1
        quantapBridgedCopyFixedCString(&session.reason, args.reason)
        run.shared.pointee.pipeModeSession = session
        run.shared.pointee.context.isStreaming = session.isStreaming
        publishHostPipeOffMainFacts()
    }

    private func unbindSessionExecutionPipeMode(_ run: SessionExecutionRun) {
        guard run.pipeMode != nil else { return }
        run.pipeMode?.sourceConfirmed = run.shared.pointee.pipeModeSession.sourceConfirmed != 0
        bindSessionExecutionHostPipeCtx(nil)
    }

    /// Copy after `begin`, which zeroes `shared.pointee.playBindings`.
    private func publishSessionExecutionPlayBindings(_ run: SessionExecutionRun) {
        run.shared.pointee.playBindings = run.playBindings
    }

    private func prepareSessionExecutionResume(_ run: SessionExecutionRun) {
        quantap_session_execution_run_shared_prepare_resume(run.shared, gridHuntParkEpoch, Task.isCancelled ? 1 : 0, "", "", "")
        refreshSessionExecutionHuntPackRunContext(&run.shared.pointee.context)
        publishHostPipeOffMainFacts()
    }
}
