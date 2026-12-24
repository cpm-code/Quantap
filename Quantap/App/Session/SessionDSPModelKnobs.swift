import Foundation

extension SessionDSPModel {
    @discardableResult
    func applyDiagnosticSnapshotImmediately(
        _ snapshot: EngineDiagnosticSnapshot,
        forceMuted: Bool = false
    ) -> (dspChanged: Bool, always24Changed: Bool, always32Changed: Bool) {
        session.volume.outputVolume = snapshot.outputVolume
        session.volume.outputMuted = forceMuted ? true : snapshot.outputMuted
        session.volume.applyOutputVolume()
        session.dspAB.dspToneABBypass = snapshot.toneABBypass
        let always24Changed = session.dsp.always24BitPipe != snapshot.always24BitPipe
        if always24Changed {
            session.dsp.always24BitPipe = snapshot.always24BitPipe
        }
        let always32Changed = session.dsp.always32BitPipe != snapshot.always32BitPipe
        if always32Changed {
            session.dsp.always32BitPipe = snapshot.always32BitPipe
        }
        let dspChanged = session.dsp.isUpsamplingEnabled != snapshot.dspEnabled
        if dspChanged {
            session.playbackEngine.applyPipeModeChange(
                dspOn: snapshot.dspEnabled,
                reason: "diagnostic restore",
                persist: false
            )
        }
        if always24Changed || always32Changed, !dspChanged {
            session.playbackEngine.syncFormatChain(
                reason: "diagnostic restore",
                rebuildPackedPipe: false,
                rebuildKernel: false,
                postControlSettings: false
            )
        }
        if snapshot.dspEnabled {
            session.applyDSPABSlots()
        }
        return (dspChanged, always24Changed, always32Changed)
    }

    func restoreDiagnosticSnapshot(
        _ snapshot: EngineDiagnosticSnapshot,
        rebuildPipe: Bool
    ) async {
        let (dspChanged, always24Changed, always32Changed) = applyDiagnosticSnapshotImmediately(snapshot)
        guard rebuildPipe, dspChanged || always24Changed || always32Changed, !session.isPreview else { return }
        if session.isMusicSource {
            await session.rebuildPackedPipeNow(
                reason: "Bit tests diagnostic restore",
                rebuildKernel: dspChanged
            )
        } else if !dspChanged {
            session.playbackEngine.applyDownstreamChange(reason: "diagnostic restore", dspOn: snapshot.dspEnabled)
        }
    }

    func restoreDiagnosticPipeFormat(rebuild: Bool) async {
        guard let saved = session.diagnostics.bitExactDiagnosticPipeFormat else { return }
        session.diagnostics.bitExactDiagnosticPipeFormat = nil
        guard rebuild, !session.isPreview, session.isMusicSource else { return }
        if !LocalDACClock.rateMatches(session.format.sampleRate, saved.sampleRate)
            || session.format.bitDepth != saved.bitDepth
            || session.format.channels != saved.channels {
            await session.rebuildDownstreamDepth(saved, reason: "Bit tests WAV restore")
        }
    }
}

extension SessionDSPModel {
    func setUpsampleFilterLength(_ length: Int) {
        runDSPKnob(Int32(quantapDSPKnobKindFilterLength)) { $0.taps = Int32(clamping: length) }
    }

    func setDSPPassband(_ passband: DSPPassband) {
        runDSPKnob(Int32(quantapDSPKnobKindPassband)) { $0.hasPassband = 1; $0.passband = passband.doorCode }
    }

    func setDSPAllowImaging(_ on: Bool) {
        runDSPKnob(Int32(quantapDSPKnobKindAllowImaging)) { $0.hasImaging = 1; $0.imaging = on ? 1 : 0 }
    }

    func applyDSPSoloDelta(_ on: Bool) {
        runDSPKnob(Int32(quantapDSPKnobKindSoloGuide)) { $0.hasWantOn = 1; $0.wantOn = on ? 1 : 0 }
    }

    func setDSPPhase(_ phase: DSPPhase) {
        runDSPKnob(Int32(quantapDSPKnobKindPhase)) { $0.hasPhase = 1; $0.phase = phase.doorCode }
    }

    func setDSPPrototype(_ prototype: DSPPrototype) {
        runDSPKnob(Int32(quantapDSPKnobKindPrototype)) { $0.hasPrototype = 1; $0.prototype = prototype.doorCode }
    }

    func setDSPPhaseMath(_ math: DSPPhaseMath) {
        runDSPKnob(Int32(quantapDSPKnobKindPhaseMath)) { $0.hasPhaseMath = 1; $0.phaseMath = math.doorCode }
    }

    func setDSPHybridSplit(_ split: DSPHybridSplit) {
        runDSPKnob(Int32(quantapDSPKnobKindHybridSplit)) { $0.hasHybridSplit = 1; $0.hybridSplit = split.doorCode }
    }

    func setDSPConvolve(_ convolve: DSPConvolve) {
        runDSPKnob(Int32(quantapDSPKnobKindConvolve)) { $0.hasConvolve = 1; $0.convolve = convolve.doorCode }
    }

    private func runDSPKnob(_ kind: Int32, _ build: (inout QuantapDSPKnobStage) -> Void) {
        var stage = QuantapDSPKnobStage()
        build(&stage)
        let changed = applyDSPKnobStep(kind: kind, stage: stage)
        if changed || session.isMusicSource {
            session.playbackEngine.applyDownstreamChange(reason: "DSP knob")
        }
    }

    @discardableResult
    private func applyDSPKnobStep(kind: Int32, stage: QuantapDSPKnobStage) -> Bool {
        var work = QuantapDSPKnobSampleWork()
        work.kind = kind
        work.isPreview = session.isPreview ? 1 : 0
        work.stage = stage
        work.live = QuantapDSPKnobLiveSnap(
            phase: session.dsp.dspPhase.doorCode,
            convolve: session.dsp.dspConvolve.doorCode,
            solo: session.dsp.dspSoloDelta ? 1 : 0,
            passband: session.dsp.dspPassband.doorCode,
            imaging: session.dsp.dspAllowImaging ? 1 : 0,
            prototype: session.dsp.dspPrototype.doorCode,
            phaseMath: session.dsp.dspPhaseMath.doorCode,
            hybridSplit: session.dsp.dspHybridSplit.doorCode,
            filterLength: Int32(clamping: session.dsp.upsampleFilterLength),
            multiplier: Int32(clamping: session.dsp.upsampleMultiplier),
            multiplierMode: Int32(session.dsp.upsampleMultiplierMode.rawValue)
        )
        fillDSPKnobPolicy(&work)
        if kind == Int32(quantapDSPKnobKindSoloGuide) {
            var didChange = false
            if work.wantOn != 0, work.phaseChanged != 0 {
                var phaseStage = QuantapDSPKnobStage()
                phaseStage.hasPhase = 1
                phaseStage.phase = work.nextPhase
                didChange = applyDSPKnobStep(kind: Int32(quantapDSPKnobKindPhase), stage: phaseStage) || didChange
            }
            var soloStage = QuantapDSPKnobStage()
            soloStage.hasSolo = 1
            soloStage.solo = work.nextSolo
            didChange = applyDSPKnobStep(kind: Int32(quantapDSPKnobKindSoloDelta), stage: soloStage) || didChange
            return didChange
        }
        guard work.applies != 0, work.changed != 0 else { return false }
        applyKnobWork(work, persist: false)
        if work.writesPrefsEarly != 0 {
            applyKnobWork(work, persist: true)
        }
        let logLine = quantapBridgedFixedCString(work.logLine)
        if !logLine.isEmpty {
            session.log(.format, logLine)
        }
        if work.publishesDelay != 0 {
            session.analyser.publishDSPDelayVisual()
        }
        if work.syncsAB != 0 {
            session.syncDSPABCompareAfterLiveChange()
            if work.writesPrefsLate != 0 {
                applyKnobWork(work, persist: true)
            }
        }
        return true
    }

    private func fillDSPKnobPolicy(_ work: inout QuantapDSPKnobSampleWork) {
        quantap_dsp_knob_sample_policy_fill(&work)
    }

    private func applyKnobWork(_ work: QuantapDSPKnobSampleWork, persist: Bool) {
        let d = persist ? AppSettingsStore.defaults : nil
        switch work.kind {
        case Int32(quantapDSPKnobKindFilterLength):
            if persist { d?.set(Int(work.nextTaps), forKey: StreamSession.upsampleFilterLengthKey) }
            else { session.dsp.upsampleFilterLength = Int(work.nextTaps) }
        case Int32(quantapDSPKnobKindPassband):
            guard let v = DSPPassband.fromDoorCode(work.nextPassband) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspPassbandKey) } else { session.dsp.dspPassband = v }
        case Int32(quantapDSPKnobKindAllowImaging):
            if persist { d?.set(work.nextImaging != 0, forKey: StreamSession.dspAllowImagingKey) }
            else { session.dsp.dspAllowImaging = work.nextImaging != 0 }
        case Int32(quantapDSPKnobKindSoloDelta), Int32(quantapDSPKnobKindSoloGuide):
            if persist { d?.set(work.nextSolo != 0, forKey: StreamSession.dspSoloDeltaKey) }
            else { session.dsp.dspSoloDelta = work.nextSolo != 0 }
        case Int32(quantapDSPKnobKindPhase):
            guard let phase = DSPPhase.fromDoorCode(work.nextPhase),
                  let convolve = DSPConvolve.fromDoorCode(work.nextConvolve) else { return }
            if persist {
                d?.set(phase.persistName, forKey: StreamSession.dspPhaseKey)
                d?.set(convolve.persistName, forKey: StreamSession.dspConvolveKey)
                d?.set(work.nextSolo != 0, forKey: StreamSession.dspSoloDeltaKey)
            } else {
                session.dsp.dspPhase = phase; session.dsp.dspConvolve = convolve; session.dsp.dspSoloDelta = work.nextSolo != 0
            }
        case Int32(quantapDSPKnobKindPrototype):
            guard let v = DSPPrototype.fromDoorCode(work.nextPrototype) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspPrototypeKey) } else { session.dsp.dspPrototype = v }
        case Int32(quantapDSPKnobKindPhaseMath):
            guard let v = DSPPhaseMath.fromDoorCode(work.nextPhaseMath) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspPhaseMathKey) } else { session.dsp.dspPhaseMath = v }
        case Int32(quantapDSPKnobKindHybridSplit):
            guard let v = DSPHybridSplit.fromDoorCode(work.nextHybridSplit) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspHybridSplitKey) } else { session.dsp.dspHybridSplit = v }
        case Int32(quantapDSPKnobKindConvolve):
            guard let convolve = DSPConvolve.fromDoorCode(work.nextConvolve) else { return }
            if persist {
                d?.set(convolve.persistName, forKey: StreamSession.dspConvolveKey)
                d?.set(work.nextSolo != 0, forKey: StreamSession.dspSoloDeltaKey)
            } else {
                session.dsp.dspConvolve = convolve; session.dsp.dspSoloDelta = work.nextSolo != 0
            }
        default: break
        }
    }
}

extension SessionDSPModel {
    func applyDSPUserConfig(_ config: DSPUserConfig) {
        let plan = decideDSPUserConfig(config)
        guard plan.matches == 0 else {
            if session.isMusicSource { session.postSourceToSinkControlSettingsIfOwned() }
            return
        }
        if plan.configOn == 0 {
            session.clearDSPAB()
        } else if session.dspAB.dspABInterpPresetID == config.id {
            if session.dspAB.dspABInterpSlot == .preset {
                session.dspAB.dspABInterpSlot = .live
            }
            session.dspAB.dspABInterpPresetID = nil
        }
        var applied = DSPSettings(knobs: plan.nextKnobs, upsampleMultiplier: session.dsp.upsampleMultiplier, limitCeiling: session.dsp.dspLimitCeiling).clamped()
        if !session.isMusicSource {
            applied.isUpsamplingEnabled = plan.enableChanged != 0 ? (plan.wantOn != 0) : session.dsp.isUpsamplingEnabled
            session.adoptClampedDSPSettings(applied, push: false)
            if !applied.isUpsamplingEnabled {
                session.captureModel.signalPathDSPLiveAttached = false
            }
            if plan.isPreview == 0 {
                persistDSPKnobPrefs(applied.knobs, includeEnabledAndSolo: true)
                session.persistPresetMultiplierMode(applied.upsampleMultiplierMode)
                if plan.enableChanged != 0 {
                    AppSettingsStore.defaults.set(applied.isUpsamplingEnabled, forKey: StreamSession.isUpsamplingEnabledKey)
                    session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: applied.isUpsamplingEnabled))
                }
            }
            let logLine = quantapBridgedFixedCString(plan.logLine)
            if !logLine.isEmpty {
                session.log(.format, logLine)
            }
            let cfg = session.playbackEngine.resolveFilePlaybackConfig(
                forSampleRate: session.playbackEngine.activeSource.sourceFormat?.sampleRate
            )
            session.dsp.upsampleMultiplier = Int(cfg.multiplier)
            session.adoptDSPLastStage(multiplier: Int(cfg.multiplier))
            if applied.isUpsamplingEnabled {
                session.applyDSPABSlots()
            }
            session.output.applyLiveBufferTarget()
            session.analyser.publishDSPDelayVisual()
            session.playbackEngine.applyDownstreamChange(reason: "DSP preset", dspOn: applied.isUpsamplingEnabled)
            return
        }
        defer { session.postSourceToSinkControlSettingsIfOwned() }
        if plan.enableChanged != 0 {
            applied.isUpsamplingEnabled = session.dsp.isUpsamplingEnabled
            session.adoptClampedDSPSettings(applied, push: false)
            session.postSourceToSinkControlSettingsIfOwned()
            if plan.isPreview == 0 {
                persistDSPKnobPrefs(applied.knobs, includeEnabledAndSolo: false)
                session.persistPresetMultiplierMode(applied.upsampleMultiplierMode)
            }
        } else {
            session.adoptClampedDSPSettings(applied, push: true)
            if plan.configOn != 0 {
                session.applyDSPABSlots()
            }
            if plan.isPreview == 0 {
                persistDSPKnobPrefs(applied.knobs, includeEnabledAndSolo: true)
                session.persistPresetMultiplierMode(applied.upsampleMultiplierMode)
            }
        }
        let logLine = quantapBridgedFixedCString(plan.logLine)
        if !logLine.isEmpty {
            session.log(.format, logLine)
        }
        if let fmt = session.analyser.musicFormatForDSPHop() {
            session.computeAndApplyDSPMultiplier(for: fmt, reconfigure: false)
        }
        session.applyRememberedMusicChain()
        session.output.applyLiveBufferTarget()
        session.analyser.publishDSPDelayVisual()
        if plan.enableChanged != 0 {
            session.applyPipeMode(
                plan.wantOn != 0 ? .mixTimesL : .mix,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonDSPPreset)
                ),
                persist: !session.isPreview
            )
            if plan.wantOn != 0 {
                session.applyDSPABSlots()
            }
            return
        }
        if plan.rebuilds != 0 {
            session.runPackedPipeRebuildSync(reason: "DSP preset", rebuildKernel: true)
        }
    }

    private func decideDSPUserConfig(_ p: DSPUserConfig) -> QuantapDSPUserConfigPlanOut {
        var policyIn = QuantapDSPUserConfigSamplePolicyIn(
            hasPreset: 1,
            sessionOn: session.dsp.isUpsamplingEnabled ? 1 : 0,
            isPreview: session.isPreview ? 1 : 0,
            liveMultiplier: Int32(clamping: session.dsp.upsampleMultiplier),
            liveKnobs: session.dspSettings.knobs,
            preset: QuantapDSPUserConfigPresetIn(
                configOn: p.isUpsamplingEnabled ? 1 : 0,
                mode: Int32(p.upsampleMultiplierMode.rawValue),
                taps: Int32(clamping: p.taps),
                phase: p.phase.doorCode,
                passband: p.passband.doorCode,
                imaging: p.allowImaging ? 1 : 0,
                prototype: p.prototype.doorCode,
                phaseMath: p.phaseMath.doorCode,
                hybridSplit: p.hybridSplit.doorCode,
                convolve: p.convolve.doorCode
            ),
            configName: nil
        )
        var plan = QuantapDSPUserConfigPlanOut()
        p.name.withCString {
            policyIn.configName = $0
            quantap_dsp_user_config_decide(&policyIn, &plan)
        }
        return plan
    }

    private func persistDSPKnobPrefs(
        _ knobs: QuantapDSPPersistedKnobs,
        includeEnabledAndSolo: Bool
    ) {
        let defaults = AppSettingsStore.defaults
        defaults.set(Int(knobs.upsampleMultiplierModeValue), forKey: StreamSession.upsampleMultiplierModeKey)
        defaults.set(Int(knobs.upsampleFilterLengthValue), forKey: StreamSession.upsampleFilterLengthKey)
        if let v = DSPPhase.fromDoorCode(knobs.dspPhaseValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPhaseKey)
        }
        if let v = DSPPassband.fromDoorCode(knobs.dspPassbandValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPassbandKey)
        }
        defaults.set(knobs.dspAllowImagingFlag != 0, forKey: StreamSession.dspAllowImagingKey)
        if let v = DSPPrototype.fromDoorCode(knobs.prototypeValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPrototypeKey)
        }
        if let v = DSPPhaseMath.fromDoorCode(knobs.phaseMathValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPhaseMathKey)
        }
        if let v = DSPHybridSplit.fromDoorCode(knobs.hybridSplitValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspHybridSplitKey)
        }
        if let v = DSPConvolve.fromDoorCode(knobs.convolveValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspConvolveKey)
        }
        if includeEnabledAndSolo {
            defaults.set(knobs.isUpsamplingEnabledFlag != 0, forKey: StreamSession.isUpsamplingEnabledKey)
            defaults.set(knobs.dspSoloDeltaFlag != 0, forKey: StreamSession.dspSoloDeltaKey)
        }
    }

    /// Turns DSP off (mix, not persisted) when the enable gate blocks a session that is on.
    @discardableResult
    func applyDSPClamp() -> Int32 {
        let plan = decideDSPClamp()
        guard plan.didClamp != 0 else { return 0 }
        session.playbackEngine.applyPipeModeChange(
            dspOn: false,
            reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                Int32(quantapPipeModeApplyReasonClampNo24AtSource2)
            ),
            persist: false
        )
        session.dsp.dspAutoOffNotice = DSPAutoOffNotice.endpoint(reason: dspToggleHelp).text
        let line = quantapBridgedFixedCString(plan.logLine)
        if !line.isEmpty { session.log(.format, line) }
        return plan.didClamp
    }

    private func decideDSPClamp() -> QuantapDSPClampPlanOut {
        var plan = QuantapDSPClampPlanOut()
        let sessionOn: Int32 = session.dsp.isUpsamplingEnabled ? 1 : 0
        let blocked = session.dspEnableGateSample().blocked
        dspToggleHelp.withCString { quantap_dsp_clamp_decide(sessionOn, blocked, $0, &plan) }
        return plan
    }
}
