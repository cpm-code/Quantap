@testable import Quantap
import XCTest

/// Pipe / Hunt / DSP / Egress / Fanout coordinator surfaces.
final class SessionCoordinatorTests: XCTestCase {
    @MainActor
    func testLocalDACStartRefusesUnsafeMonitorAndAllowsTheDAC() {
        let session = StreamSession(preview: .idle)
        session.lan.outputMode = .localDAC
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
        session.devices.selectedMonitorID = hdmi.id
        XCTAssertFalse(session.output.canStartTap)
        session.devices.selectedMonitorID = dac.id
        XCTAssertTrue(session.output.canStartTap)
    }

    func testFourCoordinatorKinds() {
        XCTAssertEqual(SessionCoordinatorKind.allCases.map(\.rawValue), [
            "pipe", "hunt", "egress", "fanout",
        ])
    }

    func testPipeCoordinatorSurfaces() {
        // Concrete membership on PipeCoordinator (not alias tautologies).
        XCTAssertEqual(PipeCoordinator.intentAPI, "applyPipeMode")
        XCTAssertTrue(PipeCoordinator.writerFiles.contains("PipeCoordinatorHop.swift"))
        XCTAssertTrue(PipeCoordinator.writerFiles.contains("PipeCoordinatorCommit.swift"))
        XCTAssertTrue(PipeCoordinator.writerFiles.contains("PipeCoordinatorReady.swift"))
        XCTAssertTrue(PipeCoordinator.writerFiles.contains("HostPipeSwiftDispatch.swift"))
        XCTAssertTrue(PipeCoordinator.applyCallers.contains("DSPCoordinatorSettings.swift"))
        XCTAssertFalse(PipeCoordinator.applyCallers.contains("MixHuntChrome.swift"))
        XCTAssertTrue(PipeCoordinator.applyCallers.contains("StreamSessionDiagnostic.swift"))
        XCTAssertFalse(PipeCoordinator.applyCallers.contains("StreamSessionPipeMode.swift"))
        XCTAssertTrue(PipeCoordinator.ceilingWriters.contains("SessionOutputControllerRenderer.swift"))
        XCTAssertEqual(Array(PipeCoordinator.topology), [.tapPack, .dspOrNoop, .egressPack, .fanOut])
    }

    func testDSPCoordinatorSurfaces() {
        XCTAssertEqual(DSPCoordinator.settingsAPI, "applyDSPSettings")
        XCTAssertEqual(DSPCoordinator.reconcileAPI, "reconcileDSPWithEndpoint")
        XCTAssertTrue(DSPCoordinator.writerFiles.contains("DSPCoordinatorSettings.swift"))
        XCTAssertTrue(DSPCoordinator.writerFiles.contains("HostPipeSwiftDispatch.swift"))
        XCTAssertTrue(DSPCoordinator.writerFiles.contains("DSPCoordinatorEndpoint.swift"))
        XCTAssertTrue(DSPCoordinator.writerFiles.contains("DSPCoordinatorAB.swift"))
        XCTAssertTrue(DSPCoordinator.writerFiles.contains("DSPCoordinatorTone.swift"))
        XCTAssertFalse(DSPCoordinator.writerFiles.contains("StreamSessionHostPipeAlwaysBit.swift"))
        XCTAssertEqual(DSPCoordinator.pipeIntentFiles, PipeCoordinator.applyCallers.subtracting(["StreamSessionDiagnostic.swift"]))
    }

    func testEgressCoordinatorSurfaces() {
        // Concrete allow-list membership; do not assert alias == alias.
        XCTAssertEqual(EgressCoordinatorSurface.requestAPI, "requestEgress")
        XCTAssertEqual(EgressCoordinatorSurface.clockOnlyAPI, "requestEgressClockOnly")
        XCTAssertTrue(EgressCoordinatorSurface.writerFiles.contains("StreamSessionEgressClock.swift"))
        XCTAssertTrue(EgressCoordinatorSurface.requestCallers.contains("SessionOutputControllerMonitor.swift"))
        XCTAssertTrue(EgressCoordinatorSurface.requestCallers.contains("StreamSessionPipeMode.swift"))
        XCTAssertFalse(EgressCoordinatorSurface.requestCallers.contains("PipeCoordinatorCommit.swift"))
    }

    func testFanoutCoordinatorSurfaces() {
        XCTAssertEqual(FanoutCoordinator.barrierAPI, "wipePlayPathWithBarrier")
        XCTAssertEqual(FanoutCoordinator.resetBarrierAPI, "resetPlayPathWithBarrier")
        XCTAssertEqual(FanoutCoordinator.attachAPI, "attachOutputRings")
        XCTAssertEqual(FanoutCoordinator.playPackResetAPI, "resetPackedRings")
        XCTAssertEqual(FanoutCoordinator.barrierCallers, Set(["StreamSessionPostLock.swift"]))
        XCTAssertTrue(FanoutCoordinator.resetBarrierCallers.contains("SessionOutputControllerRings.swift"))
        XCTAssertTrue(FanoutCoordinator.attachCallers.contains("SessionOutputControllerRings.swift"))
        XCTAssertTrue(FanoutCoordinator.writerFiles.contains("SessionOutputControllerRings.swift"))
        XCTAssertTrue(FanoutCoordinator.adoptFormatCallers.contains("SessionDeviceControllerRefresh.swift"))
        XCTAssertTrue(FanoutCoordinator.adoptFormatCallers.contains("SessionExecutionControlLoop.swift"))
        XCTAssertTrue(FanoutCoordinator.adoptFormatCallers.contains("PipeCoordinatorHop.swift"))
        XCTAssertTrue(FanoutCoordinator.dlnaForbiddenDACClockTokens.contains("requestEgress("))
        XCTAssertTrue(FanoutCoordinator.dlnaForbiddenDACClockTokens.contains("kAudioDevicePropertyNominalSampleRate"))
    }

    func testPipeCeilingWritersAreOutputAndChromePreview() {
        XCTAssertEqual(
            PipeCoordinator.ceilingWriters,
            Set([
                "SessionOutputControllerRenderer.swift",
                "StreamSessionChromeSyncPreview.swift",
            ])
        )
    }

    func testHardCutAbsentOrUsesFanoutBarrier() {
        XCTAssertEqual(FanoutCoordinator.barrierAPI, "wipePlayPathWithBarrier")
    }

    func testWipeFromFirstOffTakesFanoutBarrier() {
        XCTAssertEqual(quantap_fanout_off_tail_barrier_before_stop(), 1)
        XCTAssertEqual(FanoutCoordinator.offTailBarrierBeforeStopPolicy, "quantap_fanout_off_tail_barrier_before_stop")
    }

    func testLivePackWipeRequiresFanoutBarrierBelt() {
        XCTAssertEqual(quantap_fanout_live_pack_wipe_requires_barrier(), 1)
        XCTAssertEqual(FanoutCoordinator.livePackWipeBarrierPolicy, "quantap_fanout_live_pack_wipe_requires_barrier")
        XCTAssertEqual(FanoutCoordinator.livePackWipeBarrierCheckScript, "scripts/check-fanout-live-pack-wipe-barrier.py")
        XCTAssertEqual(
            String(cString: quantap_fanout_live_pack_wipe_barrier_check_script()),
            FanoutCoordinator.livePackWipeBarrierCheckScript
        )
    }

    func testDSPLivePipelineAccessRequiresSnapshotBelt() {
        XCTAssertEqual(quantap_dsp_live_pipeline_access_requires_snapshot(), 1)
        XCTAssertEqual(DSPCoordinator.livePipelineAccessPolicy, "quantap_dsp_live_pipeline_access_requires_snapshot")
        XCTAssertEqual(DSPCoordinator.livePipelineAccessCheckScript, "scripts/check-dsp-pipeline-access.py")
        XCTAssertEqual(String(cString: quantap_dsp_live_pipeline_access_check_script()), DSPCoordinator.livePipelineAccessCheckScript)
    }

    func testHostPipeRunInlineHopsFromPipeCommitQueueToMainActor() async {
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
        XCTAssertEqual(seen.ran, 1)
        XCTAssertTrue(seen.onMain)
        XCTAssertFalse(seen.onFlowQueue)
        hostPipeRunInline { seen.ran += 1 }
        XCTAssertEqual(seen.ran, 2)
    }

    @MainActor
    func testHostFlowScratchFrameStackAndFormatLogConsume() {
        let session = StreamSession(preview: .idle)
        let scratch = session.hostPipeCommitScratch
        scratch.flow.hopActive = true
        scratch.flow.hopReason = "outer"

        scratch.pushFlowFrame()
        XCTAssertTrue(scratch.flow.hopActive)
        XCTAssertEqual(scratch.flow.hopReason, "outer")
        scratch.flow.hopActive = false
        scratch.flow.hopReason = "inner"

        scratch.popFlowFrame()
        XCTAssertFalse(scratch.flow.hopActive)
        XCTAssertEqual(scratch.flow.hopReason, "inner")

        session.hostPipeCommitHandleSetText(slot: Int32(quantapHostTextRebuildReason), text: "DSP L=4 · 176.4 kHz")
        XCTAssertEqual(scratch.rebuild.reason, "DSP L=4 · 176.4 kHz")

        scratch.cancel.reset()
        XCTAssertFalse(scratch.cancel.isCancelled)
        scratch.cancel.mark(false)
        XCTAssertFalse(scratch.cancel.isCancelled)
        scratch.cancel.mark(true)
        XCTAssertTrue(scratch.cancel.isCancelled)
        scratch.cancel.reset()
        XCTAssertFalse(scratch.cancel.isCancelled)
    }

    @MainActor
    func testHostPipeSingleHopEffectApplicatorsApplyCoalescedDuties() {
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
        XCTAssertEqual(session.dsp.upsampleMultiplier, 4)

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
        XCTAssertEqual(session.format, StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2))
    }

    @MainActor
    func testPlayBindingsAndClockIntentUseRegisteredHostPipeToken() {
        let session = StreamSession(preview: .idle)
        let expectedCtx = session.hostPipeCommitCtx()
        XCTAssertTrue(CBridgeTokenRegistry.lookup(UInt(bitPattern: expectedCtx), as: StreamSession.self) === session)

        let bindings = session.makeSessionExecutionPlayBindings()
        XCTAssertEqual(bindings.engineCtx, expectedCtx)
        XCTAssertEqual(bindings.hostSession, expectedCtx)
        XCTAssertNil(bindings.ctx)
        XCTAssertEqual(session.output.sourceToSinkClockIntentCtx(), expectedCtx)
    }
}
