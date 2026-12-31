import Dispatch
@testable import Quantap
import Synchronization
import Testing

/// Pipe / Hunt / DSP / Egress / Fanout coordinator surfaces.
struct SessionCoordinatorTests {
    @MainActor
    @Test func localDACStartRefusesUnsafeMonitorAndAllowsTheDAC() {
        let session = StreamSession(preview: .idle)
        session.lan.setOutputModeState(.localDAC)
        session.output.rendererReady = true
        let hdmi = HALAudioDevice(
            previewID: 7,
            name: "HDMI",
            uid: "hdmi",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.dvdRate]
        )
        let dac = HALAudioDevice(
            previewID: 8,
            name: "USB DAC",
            uid: "usb-dac",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate, 96_000]
        )
        session.devices.monitorDevices = [hdmi, dac]
        session.devices.setSelectedMonitorID(hdmi.id)
        #expect(!(session.output.canStartTap))
        session.devices.setSelectedMonitorID(dac.id)
        #expect(session.output.canStartTap)
    }

    @Test func fourCoordinatorKinds() {
        #expect(SessionCoordinatorKind.allCases.map(\.rawValue) == [
            "pipe", "hunt", "egress", "fanout",
        ])
    }

    @Test func pipeCoordinatorSurfaces() {
        // Concrete membership on PipeCoordinator (not alias tautologies).
        #expect(PipeCoordinator.intentAPI == "applyPipeMode")
        #expect(PipeCoordinator.writerFiles.contains("PipeCoordinatorHop.swift"))
        #expect(PipeCoordinator.writerFiles.contains("PipeCoordinatorCommit.swift"))
        #expect(PipeCoordinator.writerFiles.contains("PipeCoordinatorReady.swift"))
        #expect(PipeCoordinator.writerFiles.contains("HostPipeSwiftDispatch.swift"))
        #expect(PipeCoordinator.applyCallers.contains("DSPCoordinatorSettings.swift"))
        #expect(!(PipeCoordinator.applyCallers.contains("MixHuntChrome.swift")))
        #expect(PipeCoordinator.applyCallers.contains("StreamSessionDiagnostic.swift"))
        #expect(!(PipeCoordinator.applyCallers.contains("StreamSessionPipeMode.swift")))
        #expect(PipeCoordinator.ceilingWriters.contains("SessionOutputControllerRenderer.swift"))
        #expect(Array(PipeCoordinator.topology) == [.tapPack, .dspOrNoop, .egressPack, .fanOut])
    }

    @Test func dSPCoordinatorSurfaces() {
        #expect(DSPCoordinator.settingsAPI == "applyDSPSettings")
        #expect(DSPCoordinator.reconcileAPI == "reconcileDSPWithEndpoint")
        #expect(DSPCoordinator.writerFiles.contains("DSPCoordinatorSettings.swift"))
        #expect(DSPCoordinator.writerFiles.contains("HostPipeSwiftDispatch.swift"))
        #expect(DSPCoordinator.writerFiles.contains("DSPCoordinatorEndpoint.swift"))
        #expect(DSPCoordinator.writerFiles.contains("DSPCoordinatorAB.swift"))
        #expect(DSPCoordinator.writerFiles.contains("DSPCoordinatorTone.swift"))
        #expect(!(DSPCoordinator.writerFiles.contains("StreamSessionHostPipeAlwaysBit.swift")))
        #expect(DSPCoordinator.pipeIntentFiles == PipeCoordinator.applyCallers.subtracting(["StreamSessionDiagnostic.swift"]))
    }

    @Test func fanoutCoordinatorSurfaces() {
        #expect(FanoutCoordinator.barrierAPI == "wipePlayPathWithBarrier")
        #expect(FanoutCoordinator.resetBarrierAPI == "resetPlayPathWithBarrier")
        #expect(FanoutCoordinator.attachAPI == "attachOutputRings")
        #expect(FanoutCoordinator.playPackResetAPI == "resetPackedRings")
        #expect(FanoutCoordinator.barrierCallers == Set(["StreamSessionPostLock.swift"]))
        #expect(FanoutCoordinator.resetBarrierCallers.contains("SessionOutputControllerRings.swift"))
        #expect(FanoutCoordinator.attachCallers.contains("SessionOutputControllerRings.swift"))
        #expect(FanoutCoordinator.writerFiles.contains("SessionOutputControllerRings.swift"))
        #expect(FanoutCoordinator.adoptFormatCallers.contains("SessionDeviceControllerRefresh.swift"))
        #expect(FanoutCoordinator.adoptFormatCallers.contains("SessionExecutionControlLoop.swift"))
        #expect(FanoutCoordinator.adoptFormatCallers.contains("PipeCoordinatorHop.swift"))
        #expect(FanoutCoordinator.dlnaForbiddenDACClockTokens.contains("requestEgress("))
        #expect(FanoutCoordinator.dlnaForbiddenDACClockTokens.contains("kAudioDevicePropertyNominalSampleRate"))
    }

    @Test func pipeCeilingWritersAreOutputAndChromePreview() {
        #expect(PipeCoordinator.ceilingWriters == Set([
            "SessionOutputControllerRenderer.swift",
            "StreamSessionChromeSyncPreview.swift",
        ]))
    }

    @Test func hardCutAbsentOrUsesFanoutBarrier() {
        #expect(FanoutCoordinator.barrierAPI == "wipePlayPathWithBarrier")
    }

    @MainActor
    @Test func hostPipeSwiftDispatchNeverBlocksMainFromOffMainQueue() {
        let session = StreamSession(preview: .idle)
        let ctxBits = UInt(bitPattern: session.hostPipeCommitCtx())

        // On MainActor, dispatchSample runs inline synchronously.
        var mainMute = QuantapPipeMuteSwitchSession()
        withUnsafeMutablePointer(to: &mainMute) { ptr in
            HostPipeSwiftDispatch.dispatchSample(
                ctx: UnsafeMutableRawPointer(bitPattern: ctxBits)!,
                kind: Int32(quantapHostSampleMuteSwitch),
                facts: ptr
            )
        }
        #expect(mainMute.packRing != nil)

        // Off-main, dispatchSample and dispatchPerform must return without blocking even while MainActor is synchronously waiting.
        let done = DispatchSemaphore(value: 0)
        let ok = Mutex(false)
        hostPipeCommitFlowQueue.async {
            var offMainMute = QuantapPipeMuteSwitchSession()
            withUnsafeMutablePointer(to: &offMainMute) { ptr in
                HostPipeSwiftDispatch.dispatchSample(
                    ctx: UnsafeMutableRawPointer(bitPattern: ctxBits)!,
                    kind: Int32(quantapHostSampleMuteSwitch),
                    facts: ptr
                )
            }
            HostPipeSwiftDispatch.dispatchPerform(
                ctx: UnsafeMutableRawPointer(bitPattern: ctxBits)!,
                action: Int32(quantapDSPMultiplierHostApplyEffect)
            )
            ok.withLock { $0 = offMainMute.packRing == nil && !Thread.isMainThread }
            done.signal()
        }
        #expect(done.wait(timeout: .now() + 2.0) == .success)
        #expect(ok.withLock { $0 })
    }

    @MainActor
    @Test func hostFlowStateFrameStackAndFormatLogConsume() {
        let session = StreamSession(preview: .idle)
        let scratch = session.hostPipeCommitScratch
        scratch.flow.hopActive = true
        scratch.flow.hopReason = "outer"

        scratch.pushFlowFrame()
        #expect(scratch.flow.hopActive)
        #expect(scratch.flow.hopReason == "outer")
        scratch.flow.hopActive = false
        scratch.flow.hopReason = "inner"

        scratch.popFlowFrame()
        #expect(!(scratch.flow.hopActive))
        #expect(scratch.flow.hopReason == "inner")

        session.hostPipeCommitHandleSetText(slot: Int32(quantapHostTextRebuildReason), text: "DSP L=4 · 176.4 kHz")
        #expect(scratch.rebuild.reason == "DSP L=4 · 176.4 kHz")

        scratch.cancel.reset()
        #expect(!(scratch.cancel.isCancelled))
        scratch.cancel.mark(false)
        #expect(!(scratch.cancel.isCancelled))
        scratch.cancel.mark(true)
        #expect(scratch.cancel.isCancelled)
        scratch.cancel.reset()
        #expect(!(scratch.cancel.isCancelled))
    }

    @MainActor
    @Test func hostPipeSingleHopEffectApplicatorsApplyCoalescedDuties() {
        let session = StreamSession(preview: .idle)
        let scratch = session.hostPipeCommitScratch

        var prepEffect = QuantapHostEffect()
        prepEffect.action = Int32(quantapDSPPrepareCommitHostApplyEffect)
        prepEffect.duties = UInt32(quantapDSPPrepareCommitDutyPush | quantapDSPPrepareCommitDutyApplyBuffer)
        session.applyDSPPrepareCommitHostEffect(prepEffect)

        var multEffect = QuantapHostEffect()
        multEffect.action = Int32(quantapDSPMultiplierHostApplyEffect)
        multEffect.liveMultiplier = 4
        multEffect.duties = UInt32(quantapDSPMultiplierDutyApply | quantapDSPMultiplierDutySyncAB)
        session.applyDSPMultiplierHostEffect(multEffect)
        #expect(session.dsp.upsampleMultiplier == 4)

        var commitEffect = QuantapHostEffect()
        commitEffect.action = Int32(quantapPipeCommitHostApplyEffect)
        commitEffect.duties = UInt32(quantapPipeCommitDutyPublishFormat)
        session.applyPipeCommitHostEffect(commitEffect)

        scratch.rebuild.target = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        var rebuildEffect = QuantapHostEffect()
        rebuildEffect.action = Int32(quantapPackedPipeRebuildHostApplyEffect)
        rebuildEffect.duties = UInt32(
            quantapPackedPipeRebuildDutyAssignFormat | quantapPackedPipeRebuildDutySyncUI
        )
        session.applyPackedPipeRebuildHostEffect(rebuildEffect)
        #expect(session.format == StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2))
    }

    @MainActor
    @Test func playBindingsAndClockIntentUseRegisteredHostPipeToken() {
        let session = StreamSession(preview: .idle)
        let expectedCtx = session.hostPipeCommitCtx()
        #expect(CBridgeTokenRegistry.lookup(UInt(bitPattern: expectedCtx), as: StreamSession.self) === session)

        let bindings = session.makeSessionExecutionPlayBindings()
        #expect(bindings.engineCtx == expectedCtx)
        #expect(bindings.hostSession == expectedCtx)
        #expect(bindings.ctx == nil)
        #expect(session.output.sourceToSinkClockIntentCtx() == expectedCtx)
    }

    @MainActor
    @Test func mixHALListenerTrampolineRunsSafelyOffMainActor() async throws {
        let session = StreamSession(preview: .idle)
        defer {
            session.http.stop()
            session.setIsStreaming(false)
        }
        let ctxBits = UInt(bitPattern: session.hostPipeCommitCtx())
        let queue = DispatchQueue(label: "test.quantap.mix-hal-listener")
        await withCheckedContinuation { continuation in
            queue.async {
                if let ctx = UnsafeMutableRawPointer(bitPattern: ctxBits) {
                    quantapMixHALListenerTrampoline(ctx, 96_000)
                }
                continuation.resume()
            }
        }
        let deadline = Date().addingTimeInterval(2)
        while session.devices.loopbackSampleRate != 96_000, Date() < deadline {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(session.devices.loopbackSampleRate == 96_000)
    }
}
