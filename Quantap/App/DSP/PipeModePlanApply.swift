import Foundation

final class PipeModePlanMemory {
    let work: UnsafeMutablePointer<QuantapPipeModeHostWork>
    let result: UnsafeMutablePointer<QuantapPipeModePlanResult>

    init() {
        work = .allocate(capacity: 1)
        result = .allocate(capacity: 1)
        work.initialize(to: QuantapPipeModeHostWork())
        result.initialize(to: QuantapPipeModePlanResult())
    }

    deinit {
        work.deinitialize(count: 1)
        work.deallocate()
        result.deinitialize(count: 1)
        result.deallocate()
    }
}

@MainActor
enum PipeModePlanStack {
    static var slots: [PipeModePlanMemory] = []
}

private func pipeModePlanDidClamp(
    _ ctx: UnsafeMutableRawPointer?,
    _ work: UnsafeMutablePointer<QuantapPipeModeHostWork>?
) {
    guard let ctx, let work else { return }
    let workBits = UInt(bitPattern: work)
    guard let session = CBridgeTokenRegistry.lookup(UInt(bitPattern: ctx), as: StreamSession.self) else { return }
    MainActor.assumeIsolated {
        guard let hostWork = UnsafeMutablePointer<QuantapPipeModeHostWork>(bitPattern: workBits) else { return }
        session.applyPipeModePlanClamp(hostWork)
    }
}

extension StreamSession {
    func fillPipeModeHostWork(_ work: UnsafeMutablePointer<QuantapPipeModeHostWork>) {
        let music = analyser.tapClockFormat()
        work.pointee.musicHz = music.sampleRate
        work.pointee.musicBits = Int32(music.bitDepth)
        work.pointee.musicChannels = Int32(music.channels)
        work.pointee.currentEnabled = dsp.isUpsamplingEnabled ? 1 : 0
        work.pointee.currentMultiplier = Int32(dsp.upsampleMultiplier)
        work.pointee.generation = dsp.dspPipeGeneration
        work.pointee.modeWire = Int32(dsp.upsampleMultiplierMode.rawValue)
        work.pointee.blocked = dspEnableGateSample().blocked
        work.pointee.enginePlaying = enginePlaying ? 1 : 0
        work.pointee.tapIOStartArmed = captureModel.tapIOStartArmed ? 1 : 0
        work.pointee.syncMs = SessionOutputController.clampedSyncMs(telemetry.syncOffsetMs)
        work.pointee.lanLeadSeconds = HTTPStreamPace.lanLeadSeconds
        work.pointee.usesRemoteHTTP = usesRemoteHTTP ? 1 : 0
        work.pointee.needsFanout = outputRouter.needsFanout ? 1 : 0
        work.pointee.bufferTapRate = LocalDACClock.liveRate(devices.tapSampleRate, or: self.music.lastMusicFormat.sampleRate)
        work.pointee.leadRate = output.tapEgressLeadRate
        work.pointee.mixHzOff = mixHzForDSPOff()
        work.pointee.clockIntent = output.sourceToSinkClockIntentCtx()
        if let loop = output.sourceToSinkControlLoop() {
            work.pointee.control = UnsafeMutableRawPointer(loop)
        }
        work.pointee.fanout = UnsafeMutableRawPointer(fanout.rawFanout)
        work.pointee.clampFn = pipeModePlanDidClamp
        work.pointee.clampCtx = CBridgeTokenRegistry.rawContext(hostPipeToken)
        work.pointee.hasSettings = 1
        work.pointee.settings = pipeModeSettingsTemplate()
        work.pointee.hasVolume = 1
        work.pointee.volume = volume.dacVolumeRequest(allowClientRestart: false)
        work.pointee.kernel = sourceToSinkControlDSPKernelSnap()
        work.pointee.liveRun = pipeModeLiveRun(on: false)
        work.pointee.liveRunOn = pipeModeLiveRun(on: true)
        if let hop = analyser.musicFormatForDSPHop() {
            work.pointee.hasMultiplier = 1
            work.pointee.multiplier = pipeModeMultiplierSample(musicHz: hop.sampleRate)
        }
        let allowed = DSPLive.allowedMultipliers.map { Int32(clamping: $0) }
        let caps = analyser.endpointCaps()
        allowed.withUnsafeBufferPointer { allowedBuf in
            caps.formatArrays { rates, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
                quantap_pipe_mode_host_work_copy_caps(
                    work,
                    rates,
                    rateCount,
                    modeRates,
                    modeDepths,
                    modeCount,
                    depths,
                    depthCount,
                    allowedBuf.baseAddress,
                    Int32(allowedBuf.count)
                )
            }
        }
    }

    func bindTopPipeModePlan() {
        if let top = PipeModePlanStack.slots.last {
            quantap_pipe_mode_plan_bind_hop(top.work, top.result)
        } else {
            quantap_pipe_mode_plan_bind_hop(nil, nil)
        }
    }

    func applyStagedPipeModePlan(_ run: SessionExecutionRun) {
        guard run.shared.pointee.pipeModeSession.stagedPlanValid != 0 else { return }
        let slot = PipeModePlanMemory()
        fillPipeModeHostWork(slot.work)
        var plan = run.shared.pointee.pipeModeSession.stagedPlan
        withUnsafeMutablePointer(to: &run.shared.pointee.pipeModeSession) { session in
            quantap_pipe_mode_plan_apply_exec(session, &plan, slot.work, slot.result)
        }
        if slot.result.pointee.enabledValid != 0 {
            run.shared.pointee.pipeModeSession.isUpsamplingEnabled = slot.result.pointee.isUpsamplingEnabled
        }
        if slot.result.pointee.generationValid != 0 {
            run.shared.pointee.pipeModeSession.dspPipeGeneration = slot.result.pointee.dspPipeGeneration
        }
        finishPipeModePlan(slot, reason: "")
    }

    func commitPipeModePlanPosts(
        _ work: UnsafeMutablePointer<QuantapPipeModeHostWork>,
        _ result: UnsafeMutablePointer<QuantapPipeModePlanResult>
    ) {
        quantap_pipe_mode_plan_commit_posts(work, result)
    }

    func pipeModeSourceVolumeGateLabel() -> String {
        QuantapCString.decode(quantap_pipe_mode_exec_source_volume_gate_label())
    }

    func applyPipeModePlanClamp(_ work: UnsafeMutablePointer<QuantapPipeModeHostWork>) {
        _ = dsp.applyDSPClamp()
        work.pointee.currentEnabled = dsp.isUpsamplingEnabled ? 1 : 0
        work.pointee.currentMultiplier = Int32(dsp.upsampleMultiplier)
        work.pointee.generation = dsp.dspPipeGeneration
        work.pointee.modeWire = Int32(dsp.upsampleMultiplierMode.rawValue)
        work.pointee.kernel = sourceToSinkControlDSPKernelSnap()
        work.pointee.liveRunOn = pipeModeLiveRun(on: true)
        work.pointee.multiplier.currentMultiplier = work.pointee.currentMultiplier
        work.pointee.multiplier.isAuto = dsp.upsampleMultiplierMode.isAuto ? 1 : 0
        work.pointee.multiplier.modeFactorOrZero = Int32(dsp.upsampleMultiplierMode.factor ?? 0)
    }

    func finishPipeModePlan(_ slot: PipeModePlanMemory, reason: String) {
        let result = slot.result.pointee
        let previousMultiplier = dsp.upsampleMultiplier
        if result.multiplierValid != 0 {
            dsp.setUpsampleMultiplier(Int(result.upsampleMultiplier))
        }
        if result.enabledValid != 0 {
            dsp.setIsUpsamplingEnabled(result.isUpsamplingEnabled != 0)
            let allowRestart = slot.result.pointee.volumePending != 0 && slot.result.pointee.volume.allowClientRestart != 0
            let refreshed = volume.dacVolumeRequest(allowClientRestart: allowRestart)
            slot.work.pointee.volume = refreshed
            slot.result.pointee.volume = refreshed
            slot.work.pointee.liveRun = pipeModeLiveRun(on: false)
            slot.work.pointee.liveRunOn = pipeModeLiveRun(on: true)
            if !volume.usesHardwareVolume, result.spawn != 1 {
                slot.result.pointee.volumePending = 1
            }
        } else if result.multiplierValid != 0, (previousMultiplier > 1) != (dsp.upsampleMultiplier > 1) {
            volume.syncUnitVolumeDACBump()
        }
        if result.generationValid != 0 {
            dsp.dspPipeGeneration = result.dspPipeGeneration
        }
        if result.pipeModeValid != 0 {
            pipeMode = playbackEngine.usesHostPackedPipe
                ? PipeModeState(nativePipeModeCode: result.pipeMode)
                : (dsp.isUpsamplingEnabled ? .mixTimesLReady : .mixReady)
        }
        if result.userChoseOff == 1 {
            dsp.dspUserChoseOff = true
        } else if result.userChoseOff == 2 {
            dsp.dspUserChoseOff = false
        }
        if result.clearAutoOff != 0 { dsp.dspAutoOffNotice = nil }
        if result.holdMixHuntWait != 0 { mixLocalDACHoldCause = .mixHuntWait }
        if result.refreshHoldChrome != 0 { syncSessionOrchestrationChrome() }
        if result.clearDSPAB != 0 { clearDSPAB() }
        if result.ditherValid != 0 {
            adoptDSPLastStage(multiplier: max(dsp.upsampleMultiplier, 1))
        }
        if result.profileValid != 0 {
            lan.updateSelectedRemoteRendererProfile { $0.dspEnabled = result.profileOn != 0 }
        }
        if result.persistEnabledValid != 0, DSPEnablePersist.mayWriteEnabled(fromAutoClamp: false) {
            persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: result.persistEnabled != 0))
        }
        let block = quantapBridgedFixedCString(result.blockLog)
        if !block.isEmpty { log(.format, block) }
        let enabled = quantapBridgedFixedCString(result.enabledLog)
        if !enabled.isEmpty { log(.format, enabled) }
        applyPipeModeChainResult(result)
        if result.bufferValid != 0 {
            buffer.setLiveSeconds(result.liveSeconds, fillCeiling: result.packedCeiling)
            httpRing.setLiveSeconds(result.liveSeconds, fillCeiling: result.packedCeiling)
            rendererFillCeilingSeconds = result.dacCeiling
            output.refreshTapEgressLead()
        }
        if result.clockArmedOn != 0 {
            QuantapLog.mixClock(.general, "localDAC-clock DSP-on Mix×L armed", component: .mixClock)
        }
        if result.clockCleared != 0 {
            QuantapLog.mixClock(.general, "DACIOPhase finalEgress=0 (DSP-off arm)", component: .mixClock)
        }
        var pan = slot.result.pointee.volumePending != 0
        if pan, result.volumeNeedsUSBGate != 0,
           !reenterPipeReadyUSBGate(label: pipeModeSourceVolumeGateLabel()) {
            slot.result.pointee.volumePending = 0
            pan = false
        }
        if pan, volume.usesDSPSoftwareVolume {
            volume.applyPanAndPublishDecibels()
        }
        commitPipeModePlanPosts(slot.work, slot.result)
        if pan, !volume.usesDSPSoftwareVolume { volume.applyPanAndPublishDecibels() }
        if result.publishDelay != 0 { analyser.publishDSPDelayVisual() }
        if result.syncAB != 0 { syncDSPABCompareAfterLiveChange() }
        if !playbackEngine.usesHostPackedPipe {
            pipeMode = dsp.isUpsamplingEnabled ? .mixTimesLReady : .mixReady
            if result.spawn != 0 {
                _ = playbackEngine.handleControlSession(op: Int32(quantapControlSessionSettings))
            }
            return
        }
        if result.spawn == 1 {
            spawnPipeModeHopPlan(
                wantsOn: true,
                jobGeneration: result.spawnJob,
                offEpoch: 0,
                deferShrink: result.spawnDeferShrink != 0,
                willRebuild: result.spawnWillRebuild != 0,
                reason: reason
            )
        } else if result.spawn == 2 {
            spawnPipeModeHopPlan(
                wantsOn: false,
                jobGeneration: result.spawnJob,
                offEpoch: result.spawnOffEpoch,
                deferShrink: result.spawnDeferShrink != 0,
                willRebuild: result.spawnWillRebuild != 0,
                reason: reason
            )
        }
    }

    func pipeModeLiveRun(on: Bool) -> QuantapSourceToSinkLiveRun {
        var live = QuantapSourceToSinkLiveRun()
        live.limitCeilingDb = dsp.dspLimitCeiling.db
        live.soloDelta = dsp.dspSoloDelta ? 1 : 0
        live.crossfeedCode = dsp.dspCrossfeed
        live.binauralCode = dsp.dspBinaural
        live.loudnessCode = currentLoudnessCode(dspEnabledOverride: on)
        if on {
            dspAB.stageSourceToSinkControlAB(&live)
        }
        return live
    }

    func pipeModeMultiplierSample(musicHz: Double) -> QuantapDSPMultiplierApplySampleIn {
        let caps = analyser.endpointCaps()
        let mode = dsp.upsampleMultiplierMode
        var sample = QuantapDSPMultiplierApplySampleIn()
        sample.musicHz = musicHz
        sample.modeTyped = 1
        sample.modeFactorOrZero = Int32(mode.factor ?? 0)
        sample.modeRaw = 0
        sample.currentMultiplier = Int32(clamping: dsp.upsampleMultiplier)
        sample.isPreview = isPreview ? 1 : 0
        sample.dspLoopIsLive = captureModel.signalPathDSPLiveAttached ? 1 : 0
        sample.isAuto = mode.isAuto ? 1 : 0
        sample.maxRendererRate = Int32(caps.rates.max() ?? 0)
        sample.capsUnknown = caps.isUnknown ? 1 : 0
        sample.ratesEmpty = caps.rates.isEmpty ? 1 : 0
        sample.pcmRateOpen = caps.pcmRateOpen ? 1 : 0
        sample.noSharedModes = caps.noSharedModes ? 1 : 0
        return sample
    }

    func pipeModeSettingsTemplate() -> QuantapControlSessionPayload {
        makeControlSessionPayload(op: Int32(quantapControlSessionSettings))
    }
}
