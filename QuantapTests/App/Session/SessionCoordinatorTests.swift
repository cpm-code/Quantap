@testable import Quantap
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

    @Test func egressCoordinatorSurfaces() {
        // Concrete allow-list membership; do not assert alias == alias.
        #expect(EgressCoordinatorSurface.requestAPI == "requestEgress")
        #expect(EgressCoordinatorSurface.clockOnlyAPI == "requestEgressClockOnly")
        #expect(EgressCoordinatorSurface.writerFiles.contains("StreamSessionEgressClock.swift"))
        #expect(EgressCoordinatorSurface.requestCallers.contains("SessionOutputControllerMonitor.swift"))
        #expect(EgressCoordinatorSurface.requestCallers.contains("StreamSessionPipeMode.swift"))
        #expect(!(EgressCoordinatorSurface.requestCallers.contains("PipeCoordinatorCommit.swift")))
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

    @Test func wipeFromFirstOffTakesFanoutBarrier() {
        #expect(quantap_fanout_off_tail_barrier_before_stop() == 1)
        #expect(FanoutCoordinator.offTailBarrierBeforeStopPolicy == "quantap_fanout_off_tail_barrier_before_stop")
    }

    @Test func livePackWipeRequiresFanoutBarrierBelt() {
        #expect(quantap_fanout_live_pack_wipe_requires_barrier() == 1)
        #expect(FanoutCoordinator.livePackWipeBarrierPolicy == "quantap_fanout_live_pack_wipe_requires_barrier")
        #expect(FanoutCoordinator.livePackWipeBarrierCheckScript == "scripts/check-fanout-live-pack-wipe-barrier.py")
        #expect(String(cString: quantap_fanout_live_pack_wipe_barrier_check_script()) == FanoutCoordinator.livePackWipeBarrierCheckScript)
    }

    @Test func dSPLivePipelineAccessRequiresSnapshotBelt() {
        #expect(quantap_dsp_live_pipeline_access_requires_snapshot() == 1)
        #expect(DSPCoordinator.livePipelineAccessPolicy == "quantap_dsp_live_pipeline_access_requires_snapshot")
        #expect(DSPCoordinator.livePipelineAccessCheckScript == "scripts/check-dsp-pipeline-access.py")
        #expect(String(cString: quantap_dsp_live_pipeline_access_check_script()) == DSPCoordinator.livePipelineAccessCheckScript)
    }

    @Test func hostPipeRunInlineHopsFromPipeCommitQueueToMainActor() async {
        final class Seen: @unchecked Sendable {
            var ran = 0
            var onMain = false
            var onFlowQueue = true
        }
        let seen = Seen()
        await withCheckedContinuation { (continuation: CheckedContinuation<Void, Never>) in
            hostPipeCommitFlowQueue.async {
                hostPipeRunInline {
                    seen.ran += 1
                    seen.onMain = Thread.isMainThread
                    seen.onFlowQueue = hostPipeCommitFlowQueue.isCurrentQuantapSerial
                }
                continuation.resume()
            }
        }
        #expect(seen.ran == 1)
        #expect(seen.onMain)
        #expect(!(seen.onFlowQueue))
        hostPipeRunInline { seen.ran += 1 }
        #expect(seen.ran == 2)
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
