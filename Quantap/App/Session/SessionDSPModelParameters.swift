import Foundation

extension SessionDSPModel {
    @discardableResult
    func applyDiagnosticSnapshotImmediately(
        _ snapshot: EngineDiagnosticSnapshot,
        forceMuted: Bool = false
    ) -> (dspChanged: Bool, always24Changed: Bool, always32Changed: Bool) {
        guard let session else { return (false, false, false) }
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
        guard let session else { return }
        let (dspChanged, always24Changed, always32Changed) = applyDiagnosticSnapshotImmediately(snapshot)
        guard rebuildPipe, dspChanged || always24Changed || always32Changed, !session.isPreview else { return }
        await session.playbackEngine.activeSource.restoreAfterDiagnostic(
            dspChanged: dspChanged,
            dspEnabled: snapshot.dspEnabled,
            in: session.playbackEngine
        )
    }

    func restoreDiagnosticPipeFormat(rebuild: Bool) async {
        guard let session, let saved = session.diagnostics.bitExactDiagnosticPipeFormat else { return }
        session.diagnostics.bitExactDiagnosticPipeFormat = nil
        guard rebuild, !session.isPreview, session.playbackEngine.usesHostPackedPipe else { return }
        if !LocalDACClock.rateMatches(session.format.sampleRate, saved.sampleRate)
            || session.format.bitDepth != saved.bitDepth
            || session.format.channels != saved.channels {
            await session.rebuildDownstreamDepth(saved, reason: "Bit tests WAV restore")
        }
    }
}

extension SessionDSPModel {
    func setUpsampleFilterLength(_ length: Int) {
        runDSPParameter(Int32(quantapDSPParameterKindFilterLength)) { $0.taps = Int32(clamping: length) }
    }

    func setDSPPassband(_ passband: DSPPassband) {
        runDSPParameter(Int32(quantapDSPParameterKindPassband)) { $0.hasPassband = 1; $0.passband = passband.bridgeCode }
    }

    func setDSPAllowImaging(_ on: Bool) {
        runDSPParameter(Int32(quantapDSPParameterKindAllowImaging)) { $0.hasImaging = 1; $0.imaging = on ? 1 : 0 }
    }

    func applyDSPSoloDelta(_ on: Bool) {
        runDSPParameter(Int32(quantapDSPParameterKindSoloGuide)) { $0.hasWantOn = 1; $0.wantOn = on ? 1 : 0 }
    }

    func setDSPPhase(_ phase: DSPPhase) {
        runDSPParameter(Int32(quantapDSPParameterKindPhase)) { $0.hasPhase = 1; $0.phase = phase.bridgeCode }
    }

    func setDSPPrototype(_ prototype: DSPPrototype) {
        runDSPParameter(Int32(quantapDSPParameterKindPrototype)) { $0.hasPrototype = 1; $0.prototype = prototype.bridgeCode }
    }

    func setDSPPhaseMath(_ math: DSPPhaseMath) {
        runDSPParameter(Int32(quantapDSPParameterKindPhaseMath)) { $0.hasPhaseMath = 1; $0.phaseMath = math.bridgeCode }
    }

    func setDSPHybridSplit(_ split: DSPHybridSplit) {
        runDSPParameter(Int32(quantapDSPParameterKindHybridSplit)) { $0.hasHybridSplit = 1; $0.hybridSplit = split.bridgeCode }
    }

    func setDSPConvolve(_ convolve: DSPConvolve) {
        runDSPParameter(Int32(quantapDSPParameterKindConvolve)) { $0.hasConvolve = 1; $0.convolve = convolve.bridgeCode }
    }

    private func runDSPParameter(_ kind: Int32, _ build: (inout QuantapDSPParameterStage) -> Void) {
        guard let session else { return }
        var stage = QuantapDSPParameterStage()
        build(&stage)
        let changed = applyDSPParameterStep(kind: kind, stage: stage)
        if changed || session.playbackEngine.usesHostPackedPipe {
            session.playbackEngine.applyDownstreamChange(reason: "DSP parameter")
        }
    }

    @discardableResult
    private func applyDSPParameterStep(kind: Int32, stage: QuantapDSPParameterStage) -> Bool {
        guard let session else { return false }
        var work = QuantapDSPParameterSampleWork()
        work.kind = kind
        work.isPreview = session.isPreview ? 1 : 0
        work.stage = stage
        work.live = QuantapDSPParameterLiveSnap(
            phase: session.dsp.dspPhase.bridgeCode,
            convolve: session.dsp.dspConvolve.bridgeCode,
            solo: session.dsp.dspSoloDelta ? 1 : 0,
            passband: session.dsp.dspPassband.bridgeCode,
            imaging: session.dsp.dspAllowImaging ? 1 : 0,
            prototype: session.dsp.dspPrototype.bridgeCode,
            phaseMath: session.dsp.dspPhaseMath.bridgeCode,
            hybridSplit: session.dsp.dspHybridSplit.bridgeCode,
            filterLength: Int32(clamping: session.dsp.upsampleFilterLength),
            multiplier: Int32(clamping: session.dsp.upsampleMultiplier),
            multiplierMode: Int32(session.dsp.upsampleMultiplierMode.rawValue)
        )
        fillDSPParameterPolicy(&work)
        if kind == Int32(quantapDSPParameterKindSoloGuide) {
            var didChange = false
            if work.wantOn != 0, work.phaseChanged != 0 {
                var phaseStage = QuantapDSPParameterStage()
                phaseStage.hasPhase = 1
                phaseStage.phase = work.nextPhase
                didChange = applyDSPParameterStep(kind: Int32(quantapDSPParameterKindPhase), stage: phaseStage) || didChange
            }
            var soloStage = QuantapDSPParameterStage()
            soloStage.hasSolo = 1
            soloStage.solo = work.nextSolo
            didChange = applyDSPParameterStep(kind: Int32(quantapDSPParameterKindSoloDelta), stage: soloStage) || didChange
            return didChange
        }
        guard work.applies != 0, work.changed != 0 else { return false }
        applyParameterWork(work, persist: false)
        if work.writesPrefsEarly != 0 {
            applyParameterWork(work, persist: true)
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
                applyParameterWork(work, persist: true)
            }
        }
        return true
    }

    private func fillDSPParameterPolicy(_ work: inout QuantapDSPParameterSampleWork) {
        quantap_dsp_parameter_sample_policy_fill(&work)
    }

    private func applyParameterWork(_ work: QuantapDSPParameterSampleWork, persist: Bool) {
        guard let session else { return }
        let d = persist ? AppSettingsStore.defaults : nil
        switch work.kind {
        case Int32(quantapDSPParameterKindFilterLength):
            if persist { d?.set(Int(work.nextTaps), forKey: StreamSession.upsampleFilterLengthKey) }
            else { session.dsp.upsampleFilterLength = Int(work.nextTaps) }
        case Int32(quantapDSPParameterKindPassband):
            guard let v = DSPPassband.fromBridgeCode(work.nextPassband) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspPassbandKey) } else { session.dsp.dspPassband = v }
        case Int32(quantapDSPParameterKindAllowImaging):
            if persist { d?.set(work.nextImaging != 0, forKey: StreamSession.dspAllowImagingKey) }
            else { session.dsp.dspAllowImaging = work.nextImaging != 0 }
        case Int32(quantapDSPParameterKindSoloDelta), Int32(quantapDSPParameterKindSoloGuide):
            if persist { d?.set(work.nextSolo != 0, forKey: StreamSession.dspSoloDeltaKey) }
            else { session.dsp.dspSoloDelta = work.nextSolo != 0 }
        case Int32(quantapDSPParameterKindPhase):
            guard let phase = DSPPhase.fromBridgeCode(work.nextPhase),
                  let convolve = DSPConvolve.fromBridgeCode(work.nextConvolve) else { return }
            if persist {
                d?.set(phase.persistName, forKey: StreamSession.dspPhaseKey)
                d?.set(convolve.persistName, forKey: StreamSession.dspConvolveKey)
                d?.set(work.nextSolo != 0, forKey: StreamSession.dspSoloDeltaKey)
            } else {
                session.dsp.dspPhase = phase; session.dsp.dspConvolve = convolve; session.dsp.dspSoloDelta = work.nextSolo != 0
            }
        case Int32(quantapDSPParameterKindPrototype):
            guard let v = DSPPrototype.fromBridgeCode(work.nextPrototype) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspPrototypeKey) } else { session.dsp.dspPrototype = v }
        case Int32(quantapDSPParameterKindPhaseMath):
            guard let v = DSPPhaseMath.fromBridgeCode(work.nextPhaseMath) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspPhaseMathKey) } else { session.dsp.dspPhaseMath = v }
        case Int32(quantapDSPParameterKindHybridSplit):
            guard let v = DSPHybridSplit.fromBridgeCode(work.nextHybridSplit) else { return }
            if persist { d?.set(v.persistName, forKey: StreamSession.dspHybridSplitKey) } else { session.dsp.dspHybridSplit = v }
        case Int32(quantapDSPParameterKindConvolve):
            guard let convolve = DSPConvolve.fromBridgeCode(work.nextConvolve) else { return }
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
        guard let session else { return }
        let plan = decideDSPUserConfig(config)
        guard plan.matches == 0 else {
            if session.dspAB.dspABInterpPresetID == config.id {
                if session.dspAB.dspABInterpSlot == .preset {
                    session.dspAB.dspABInterpSlot = .live
                }
                session.dspAB.dspABInterpPresetID = nil
                session.syncDSPABCompareAfterLiveChange()
            }
            session.playbackEngine.syncSourceControlSettings()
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
        let applied = DSPSettings(parameters: plan.nextParameters, upsampleMultiplier: session.dsp.upsampleMultiplier, limitCeiling: session.dsp.dspLimitCeiling).clamped()
        session.playbackEngine.activeSource.applyDSPUserConfig(
            plan: plan,
            applied: applied,
            persistParameters: { [weak self] parameters, include in
                self?.persistDSPParameterPrefs(parameters, includeEnabledAndSolo: include)
            },
            in: session.playbackEngine
        )
    }

    private func decideDSPUserConfig(_ p: DSPUserConfig) -> QuantapDSPUserConfigPlanOut {
        guard let session else { return QuantapDSPUserConfigPlanOut() }
        var policyIn = QuantapDSPUserConfigSamplePolicyIn(
            hasPreset: 1,
            sessionOn: session.dsp.isUpsamplingEnabled ? 1 : 0,
            isPreview: session.isPreview ? 1 : 0,
            liveMultiplier: Int32(clamping: session.dsp.upsampleMultiplier),
            liveParameters: session.dspSettings.parameters,
            preset: QuantapDSPUserConfigPresetIn(
                configOn: p.isUpsamplingEnabled ? 1 : 0,
                mode: Int32(p.upsampleMultiplierMode.rawValue),
                taps: Int32(clamping: p.taps),
                phase: p.phase.bridgeCode,
                passband: p.passband.bridgeCode,
                imaging: p.allowImaging ? 1 : 0,
                prototype: p.prototype.bridgeCode,
                phaseMath: p.phaseMath.bridgeCode,
                hybridSplit: p.hybridSplit.bridgeCode,
                convolve: p.convolve.bridgeCode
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

    private func persistDSPParameterPrefs(
        _ parameters: QuantapDSPPersistedParameters,
        includeEnabledAndSolo: Bool
    ) {
        let defaults = AppSettingsStore.defaults
        defaults.set(Int(parameters.upsampleMultiplierModeValue), forKey: StreamSession.upsampleMultiplierModeKey)
        defaults.set(Int(parameters.upsampleFilterLengthValue), forKey: StreamSession.upsampleFilterLengthKey)
        if let v = DSPPhase.fromBridgeCode(parameters.dspPhaseValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPhaseKey)
        }
        if let v = DSPPassband.fromBridgeCode(parameters.dspPassbandValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPassbandKey)
        }
        defaults.set(parameters.dspAllowImagingFlag != 0, forKey: StreamSession.dspAllowImagingKey)
        if let v = DSPPrototype.fromBridgeCode(parameters.prototypeValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPrototypeKey)
        }
        if let v = DSPPhaseMath.fromBridgeCode(parameters.phaseMathValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspPhaseMathKey)
        }
        if let v = DSPHybridSplit.fromBridgeCode(parameters.hybridSplitValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspHybridSplitKey)
        }
        if let v = DSPConvolve.fromBridgeCode(parameters.convolveValue) {
            defaults.set(v.persistName, forKey: StreamSession.dspConvolveKey)
        }
        if includeEnabledAndSolo {
            defaults.set(parameters.isUpsamplingEnabledFlag != 0, forKey: StreamSession.isUpsamplingEnabledKey)
            defaults.set(parameters.dspSoloDeltaFlag != 0, forKey: StreamSession.dspSoloDeltaKey)
        }
    }

    /// Turns DSP off (mix, not persisted) when the enable gate blocks a session that is on.
    @discardableResult
    func applyDSPClamp() -> Int32 {
        guard let session else { return 0 }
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
        guard let session else { return plan }
        let sessionOn: Int32 = session.dsp.isUpsamplingEnabled ? 1 : 0
        let blocked = session.dspEnableGateSample().blocked
        dspToggleHelp.withCString { quantap_dsp_clamp_decide(sessionOn, blocked, $0, &plan) }
        return plan
    }
}
