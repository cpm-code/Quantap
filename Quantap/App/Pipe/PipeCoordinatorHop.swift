import Foundation

struct PipeModeRun {
    let wantsOn: Bool
    let jobGeneration: UInt64
    let offEpoch: UInt64
    let deferShrink: Bool
    let willRebuild: Bool
    let reason: String
    var sourceConfirmed = false
}

extension StreamSession {
    func runPipeModePlan(_ args: PipeModeRun) async {
        await withSessionExecutionRun(jobEpoch: 0) { run in
            run.pipeMode = args
            var plan = QuantapPipeModeExecutionPlan()
            plan.wantsOn = args.wantsOn ? 1 : 0
            plan.jobGeneration = args.jobGeneration
            guard run.begin(kind: Int32(quantapSessionExecutionPlanPipeMode), plan: plan) else {
                assertionFailure("PipeMode plan refused by the run handle")
                holdDownstreamPlayPath()
                return
            }
            _ = await runSessionExecution(run)
        }
    }

    func spawnPipeModeHopPlan(
        wantsOn: Bool,
        jobGeneration: UInt64,
        offEpoch: UInt64,
        deferShrink: Bool,
        willRebuild: Bool,
        reason: String
    ) {
        guard playbackEngine.usesHostPackedPipe else {
            pipeModeTask?.cancel()
            return
        }
        let run = PipeModeRun(
            wantsOn: wantsOn,
            jobGeneration: jobGeneration,
            offEpoch: offEpoch,
            deferShrink: deferShrink,
            willRebuild: willRebuild,
            reason: reason
        )
        let previous = pipeModeTask
        previous?.cancel()
        pipeModeTask = Task { [weak self] in
            await previous?.value
            guard !Task.isCancelled else { return }
            await self?.runPipeModePlan(run)
        }
    }
}

extension StreamSession {
    func samplePipeMuteSwitch(
        _ session: UnsafeMutablePointer<QuantapPipeMuteSwitchSession>
    ) {
        session.pointee.dacEngaged = quantap_host_pipe_dac_engaged_from_flags(
            output.sourceToSinkLive ? 1 : 0,
            output.sourceToSinkExclusive ? 1 : 0,
            0
        )
        session.pointee.isStreaming = enginePlaying ? 1 : 0
        session.pointee.digitallySilent = output.sourceToSinkDigitallySilent ? 1 : 0
        session.pointee.fadeThenWipe = HostPipePerformSwiftPolicy.fadeThenWipeFlag(
            digitallySilent: output.sourceToSinkDigitallySilent
        )
        session.pointee.fanout = UnsafeMutableRawPointer(fanout.rawFanout)
        session.pointee.packRing = buffer.rawRingPointer()
        session.pointee.httpRing = httpRing.rawRingPointer()
        session.pointee.rendererRing = localRenderer.playRing.rawRingPointer()
    }
}

extension StreamSession {
    func rebuildDownstreamDepth(_ target: StreamFormat, reason: String) async {
        rebuildDownstreamDepthNow(target, reason: reason)
    }

    func rebuildDownstreamDepthNow(_ target: StreamFormat, reason: String) {
        guard playbackEngine.usesHostPackedPipe else { return }
        var chrome: Int32 = 0
        var faded: Int32 = 0
        var audioDone: Int32 = 0
        var generation: UInt64 = 0
        var packNoted: Int32 = 0
        var httpNoted: Int32 = 0
        quantap_downstream_host(&chrome, &faded, nil, &audioDone, &generation, &packNoted, &httpNoted)
        guard isStreaming || audioDone == 0 else { return }
        let tapNative = analyser.nativeFormat(for: analyser.tapClockFormat())
        let gen: UInt64
        if audioDone != 0 {
            gen = generation != 0 ? generation : reclock.beginPackedPipeRebuild(tapRate: tapNative.sampleRate)
        } else {
            gen = reclock.beginPackedPipeRebuild(tapRate: tapNative.sampleRate)
            if faded == 0 {
                if HostPipePerformSwiftPolicy.fadeThenWipeFlag(digitallySilent: output.sourceToSinkDigitallySilent) != 0 {
                    output.muteFadeThenWipeNow()
                } else {
                    volume.sourceToSinkHoldSilentForSwitch()
                }
            }
            output.resetPackedRings(to: target)
        }
        reclockPhase = reclock.snapshot().phase
        phase = .preparing
        if httpNoted == 0 {
            httpAdoptPackedPipe(target)
        }
        format = target
        lan.setDLNAFormat(target)
        if packNoted == 0 {
            localRenderer.resetPlayRing(to: target)
        }
        guard reclock.snapshot().generation == gen else {
            var closed: Int32 = 0
            quantap_downstream_host(nil, nil, &closed, nil, nil, nil, nil)
            restoreOutputAfterAbortedReclockNow()
            if GridSession.holdsEgressUntilProven(phase: gridHuntState)
                || reclock.snapshot().phase != .ready {
                holdDownstreamPlayPath()
            }
            return
        }
        var open: Int32 = 1
        quantap_downstream_host(nil, nil, &open, nil, nil, nil, nil)
        log(.format, "\(reason): pipe \(target.shortLabel) (depth)")
    }
}

extension StreamSession {
    private func packedPipeRebuildFlowNow(
        reason: String,
        rebuildKernel: Bool,
        afterOffProgram: Bool
    ) {
        reason.withCString { cReason in
            quantap_packed_pipe_rebuild_flow(hostPipeCommitCtx(), cReason, rebuildKernel ? 1 : 0, afterOffProgram ? 1 : 0)
        }
    }

    func runPackedPipeRebuildSync(
        reason: String,
        rebuildKernel: Bool,
        afterOffProgram: Bool = false
    ) {
        guard playbackEngine.usesHostPackedPipe else { return }
        registerHostPipeCommitCallbacksIfNeeded()
        preparePackedPipeRebuildScratch(reason: reason)
        applyPendingHostPipePerforms()
        packedPipeRebuildFlowNow(reason: reason, rebuildKernel: rebuildKernel, afterOffProgram: afterOffProgram)
        applyPendingHostPipePerforms()
    }

    private func preparePackedPipeRebuildScratch(reason: String) {
        hostPipeCommitScratch.setRebuildReason(reason)
    }

    func rebuildPackedPipeNow(
        reason: String,
        rebuildKernel: Bool = true,
        afterOffProgram: Bool = false
    ) async {
        runPackedPipeRebuildSync(reason: reason, rebuildKernel: rebuildKernel, afterOffProgram: afterOffProgram)
    }

    func samplePackedPipeRebuild(
        _ session: UnsafeMutablePointer<QuantapPackedPipeRebuildSession>
    ) {
        let scratch = hostPipeCommitScratch.rebuild
        let tapNative = analyser.nativeFormat(for: analyser.tapClockFormat())
        scratch.target = analyser.pipeFormat(for: analyser.tapClockFormat())
        tapIOFormat = tapNative
        let reasonText = hostPipeCommitScratch.rebuildReason
        let labelText = scratch.target.shortLabel
        var bind = QuantapPackedPipeRebuildSampleBindOut()
        reasonText.withCString { reasonC in
            labelText.withCString { labelC in
                var policyIn = QuantapPackedPipeRebuildSampleBindIn(
                    life: quantapSnap(tapLifecycleSnapshot()),
                    usesLocalDAC: usesLocalDAC ? 1 : 0,
                    isExclusive: self.output.sourceToSinkExclusive ? 1 : 0,
                    isLive: self.output.sourceToSinkLive ? 1 : 0,
                    monitorLive: output.monitorLive ? 1 : 0,
                    huntPhase: gridHuntState.trackRatePhaseCode,
                    streaming: enginePlaying ? 1 : 0,
                    digitallySilent: self.output.sourceToSinkDigitallySilent ? 1 : 0,
                    sessionOn: dsp.isUpsamplingEnabled ? 1 : 0,
                    pipeMatches: self.analyser.outputPipeMatches(scratch.target) ? 1 : 0,
                    minRate: StreamFormat.minRate,
                    targetRate: scratch.target.sampleRate,
                    targetBits: Int32(scratch.target.bitDepth),
                    targetChannels: Int32(scratch.target.channels),
                    tapRate: tapNative.sampleRate,
                    tapBits: Int32(tapNative.bitDepth),
                    tapChannels: Int32(tapNative.channels),
                    reason: reasonC,
                    targetShortLabel: labelC
                )
                quantap_packed_pipe_rebuild_sample_bind(&policyIn, session, &bind)
            }
        }
    }

    func fillDownstreamPipe(_ out: UnsafeMutablePointer<QuantapDownstreamPipeFacts>) {
        let target = analyser.pipeFormat(for: analyser.tapClockFormat())
        let tap = analyser.nativeFormat(for: analyser.tapClockFormat())
        tapIOFormat = tap
        out.pointee.targetRate = target.sampleRate
        out.pointee.targetBits = Int32(target.bitDepth)
        out.pointee.targetChannels = Int32(target.channels)
        out.pointee.isFloat = target.isFloat ? 1 : 0
        out.pointee.bytesPerFrame = Int32(target.bytesPerFrame)
        out.pointee.tapRate = tap.sampleRate
        out.pointee.tapBits = Int32(tap.bitDepth)
        out.pointee.tapChannels = Int32(tap.channels)
        out.pointee.fadeThenWipe = HostPipePerformSwiftPolicy.fadeThenWipeFlag(
            digitallySilent: output.sourceToSinkDigitallySilent
        )
        out.pointee.needsFanout = outputRouter.needsFanout ? 1 : 0
        out.pointee.packHold = buffer.mode == .hold ? 1 : 0
        out.pointee.httpHold = httpRing.mode == .hold ? 1 : 0
        out.pointee.packCeilingSeconds = buffer.liveFillCeilingSeconds
        out.pointee.httpCeilingSeconds = httpRing.liveFillCeilingSeconds
        out.pointee.rendererCeilingSeconds = rendererFillCeilingSeconds
        out.pointee.contentBits = Int32(packedPipeSinkContentDepth(for: target))
    }

    func samplePackedPipeRebuildMixLive(
        _ session: UnsafeMutablePointer<QuantapPackedPipeRebuildSession>
    ) {
        let scratch = hostPipeCommitScratch.rebuild
        var mixIn = QuantapPackedPipeRebuildMixLiveSampleIn(
            sourceToSinkLive: output.sourceToSinkLive ? 1 : 0,
            clockMatches: sourceToSinkClockMatchesLockedRate(scratch.target) ? 1 : 0,
            clientMatches: sourceToSinkClientMatchesPlayRate(scratch.target) ? 1 : 0,
            ringMatches: sourceToSinkRingMatchesPlayFormat(scratch.target) ? 1 : 0,
            afterOffProgram: session.pointee.afterOffProgram
        )
        quantap_packed_pipe_rebuild_mix_live_sample_bind(&mixIn, session)
    }

    func applyPackedPipeRebuildHostEffect(_ effect: QuantapHostEffect? = nil) {
        let duties = Int((effect ?? Self.currentHostEffect())?.duties ?? 0)
        let scratch = hostPipeCommitScratch.rebuild
        if (duties & quantapPackedPipeRebuildDutyAssignFormat) != 0 {
            format = scratch.target
            lan.setDLNAFormat(scratch.target)
        }
        if (duties & quantapPackedPipeRebuildDutyRebuildDownstream) != 0 {
            rebuildDownstreamDepthNow(scratch.target, reason: hostPipeCommitScratch.rebuildReason)
        }
        if (duties & quantapPackedPipeRebuildDutyAdoptNoRestamp) != 0 {
            adoptPackedPipeRebuildNoRestamp(scratch)
        }
        if (duties & quantapPackedPipeRebuildDutyClaimLocal) != 0 {
            if reenterPipeReadyUSBGate(label: "rebuild idle claim volume") {
                volume.applyOutputVolume(allowClientRestart: false)
            }
            output.prepareLocalDACSink(format: scratch.target)
        }
        if (duties & quantapPackedPipeRebuildDutyHogClock) != 0 {
            localRenderer.hogAssociatedDAC(format: scratch.target)
        }
        if (duties & quantapPackedPipeRebuildDutyOpenNominalOrHold) != 0 {
            openPackedPipeRebuildNominalOrHold(scratch.target)
        }
        if (duties & quantapPackedPipeRebuildDutySyncUI) != 0 {
            syncCaptureUI()
        }
    }

    func adoptPackedPipeRebuildNoRestamp(
        _ scratch: HostPipeCommitRebuildPending
    ) {
        output.resetPackedRings(to: scratch.target)
        httpAdoptPackedPipe(scratch.target)
        format = scratch.target
        lan.setDLNAFormat(scratch.target)
        syncCaptureUI()
    }

    func openPackedPipeRebuildNominalOrHold(_ target: StreamFormat) {
        openLocalDACAtNominalWhileHuntHolds(device: devices.selectedMonitorID, bits: target.bitDepth, channels: target.channels)
    }
}
