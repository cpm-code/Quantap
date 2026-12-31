import Foundation

/// Runs `body` inline on `@MainActor` when already on the main thread; returns `false` off-main without blocking.
@discardableResult
private func hostPipeRunOnMainIfCurrent(_ body: @MainActor () -> Void) -> Bool {
    guard Thread.isMainThread else { return false }
    MainActor.assumeIsolated(body)
    return true
}

/// Runs `body` on `@MainActor` without blocking off-main callers: inline when already on the main thread, or via an async `@MainActor` task otherwise.
func hostPipeRunOnMainAsync(_ body: @escaping @MainActor () -> Void) {
    if hostPipeRunOnMainIfCurrent(body) {
        return
    }
    Task { @MainActor in
        body()
    }
}

func hostPipeOnMainSessionAsync(
    _ ctx: UnsafeMutableRawPointer,
    _ body: @escaping @MainActor (StreamSession) -> Void
) {
    let ctxBits = UInt(bitPattern: ctx)
    hostPipeRunOnMainAsync {
        guard let session = CBridgeTokenRegistry.lookup(ctxBits, as: StreamSession.self) else { return }
        body(session)
    }
}

enum HostPipeSwiftDispatch {
    static func dispatchSample(ctx: UnsafeMutableRawPointer, kind: Int32, facts: UnsafeMutableRawPointer) {
        let index = Int(quantap_host_pipe_sample_swift_dispatch_index(kind))
        guard index >= 0, index < quantapHostPipeSampleDispatchCount else { return }
        let ctxBits = UInt(bitPattern: ctx)
        let factsBits = UInt(bitPattern: facts)
        // Bound off-main callers sample from C++ published facts; never block on MainActor.
        hostPipeRunOnMainIfCurrent {
            guard let session = CBridgeTokenRegistry.lookup(ctxBits, as: StreamSession.self),
                  let raw = UnsafeMutableRawPointer(bitPattern: factsBits) else { return }
            switch index {
            case quantapHostPipeSampleDispatchPrepareMay:
                session.sampleDSPPrepareCommitMay(raw.assumingMemoryBound(to: QuantapDSPPrepareCommitSession.self))
            case quantapHostPipeSampleDispatchPrepareAfter:
                session.sampleDSPPrepareCommitAfter(raw.assumingMemoryBound(to: QuantapDSPPrepareCommitSession.self))
            case quantapHostPipeSampleDispatchMuteSwitch:
                session.samplePipeMuteSwitch(raw.assumingMemoryBound(to: QuantapPipeMuteSwitchSession.self))
            case quantapHostPipeSampleDispatchPackedRebuild:
                session.samplePackedPipeRebuild(raw.assumingMemoryBound(to: QuantapPackedPipeRebuildSession.self))
            case quantapHostPipeSampleDispatchPackedRebuildMixLive:
                session.samplePackedPipeRebuildMixLive(raw.assumingMemoryBound(to: QuantapPackedPipeRebuildSession.self))
            case quantapHostPipeSampleDispatchDSPTapClockAdopt:
                session.sampleDSPTapClockAdopt(raw.assumingMemoryBound(to: QuantapDSPTapClockAdoptSession.self))
            case quantapHostPipeSampleDispatchDSPMultiplier:
                session.sampleDSPMultiplier(raw.assumingMemoryBound(to: QuantapDSPMultiplierSession.self))
            case quantapHostPipeSampleDispatchPipeCommit:
                session.samplePipeCommit(raw.assumingMemoryBound(to: QuantapPipeCommitSession.self))
            case quantapHostPipeSampleDispatchPipeReadyHandoff:
                session.samplePipeReadyHandoff(raw.assumingMemoryBound(to: QuantapPipeReadyHandoffSession.self))
            case quantapHostPipeSampleDispatchEgress:
                session.output.sampleEgress(raw.assumingMemoryBound(to: QuantapEgressSession.self))
            case quantapHostPipeSampleDispatchPipeModeHop:
                session.samplePipeModeHop(raw.assumingMemoryBound(to: QuantapPipeModeHopSession.self))
            case quantapHostPipeSampleDispatchPipelineHTTP:
                session.output.fillPipelineHTTP(raw.assumingMemoryBound(to: QuantapPipelineHTTPFacts.self))
            case quantapHostPipeSampleDispatchDownstreamPipe:
                session.fillDownstreamPipe(raw.assumingMemoryBound(to: QuantapDownstreamPipeFacts.self))
            case quantapHostPipeSampleDispatchRestore:
                session.fillRestoreFacts(raw.assumingMemoryBound(to: QuantapRestoreFacts.self))
            default:
                break
            }
            session.publishHostPipeOffMainFacts()
        }
    }

    static func dispatchPerform(ctx: UnsafeMutableRawPointer, action: Int32) {
        let index = Int(quantap_host_pipe_perform_swift_dispatch_index(action))
        guard index >= 0, index < quantapHostPipePerformDispatchCount else { return }
        // Capture any thread-local C++ effect by value before hopping off-main asynchronously.
        let capturedEffect: QuantapHostEffect? = Thread.isMainThread ? nil : StreamSession.currentHostEffect()
        hostPipeOnMainSessionAsync(ctx) { session in
            switch index {
            case quantapHostPipePerformDispatchDSPPrepareCommit:
                session.applyDSPPrepareCommitHostEffect(capturedEffect)
            case quantapHostPipePerformDispatchPackedPipeRebuild:
                session.applyPackedPipeRebuildHostEffect(capturedEffect)
            case quantapHostPipePerformDispatchDSPMultiplier:
                session.applyDSPMultiplierHostEffect(capturedEffect)
            case quantapHostPipePerformDispatchPipeCommit:
                session.applyPipeCommitHostEffect(capturedEffect)
            default:
                break
            }
            session.publishHostPipeOffMainFacts()
        }
    }
}

extension StreamSession {
    nonisolated static func currentHostEffect() -> QuantapHostEffect? {
        quantap_host_pipe_bound_effect()?.pointee
    }

    func noteHostEffectClamped(_ didClamp: Int32) {
        quantap_host_pipe_note_effect_clamped(didClamp)
    }

    @discardableResult
    func applyPipeMode(
        _ target: PipeModeTarget,
        reason: String,
        persist: Bool = true
    ) -> QuantapPipeModePlanResult {
        registerHostPipeCommitCallbacksIfNeeded()
        let flow = hostPipeCommitScratch.flow
        let callerValues = flow.beginHop(target: target, reason: reason, persist: persist)
        let slot = PipeModePlanMemory()
        fillPipeModeHostWork(slot.work)
        PipeModePlanStack.slots.append(slot)
        defer {
            PipeModePlanStack.slots.removeLast()
            bindTopPipeModePlan()
        }
        applyPendingHostPipePerforms()
        quantap_pipe_mode_hop_flow(hostPipeCommitCtx())
        applyPendingHostPipePerforms()
        finishPipeModePlan(slot, reason: reason)
        let result = slot.result.pointee
        flow.endHop(callerValues: callerValues)
        return result
    }

    func pipeModeHopLiveSample(bindPlan: Bool = true) -> (QuantapPipeModeHopLiveSampleIn, String) {
        if bindPlan {
            bindTopPipeModePlan()
        }
        let flow = hostPipeCommitScratch.flow
        let gate = dspEnableGateSample()
        var chrome = QuantapSourceToSinkDSPChrome()
        _ = SourceToSinkDeadlineBridge.copyDSPChrome(&chrome)
        let live = QuantapPipeModeHopLiveSampleIn(
            bitExactDiagnostic: diagnostics.bitExactDiagnosticActive ? 1 : 0,
            persistIntent: flow.hopPersist ? 1 : 0,
            wantOn: flow.hopTarget.wantsDSPOn ? 1 : 0,
            sessionOn: dsp.isUpsamplingEnabled ? 1 : 0,
            engineOn: chrome.dspLive != 0 ? 1 : 0,
            pipeMode: pipeMode.nativePipeModeCode,
            blocked: gate.blocked,
            blockCode: gate.blockCode,
            streaming: enginePlaying ? 1 : 0,
            isPreview: isPreview ? 1 : 0,
            holdIsHolding: mixLocalDACHoldCause.isHolding ? 1 : 0,
            huntPhase: gridHuntState.trackRatePhaseCode
        )
        return (live, flow.hopReason)
    }

    func samplePipeModeHop(_ session: UnsafeMutablePointer<QuantapPipeModeHopSession>) {
        var live = pipeModeHopLiveSample().0
        quantap_pipe_mode_hop_live_sample_fill(&live, session)
        bindPipeModeHopReason(session)
    }

    func bindPipeModeHopReason(_ session: UnsafeMutablePointer<QuantapPipeModeHopSession>) {
        quantap_pipe_mode_hop_bind_reason(session, hostPipeCommitScratch.flow.hopReason)
    }
}
