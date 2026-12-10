import Foundation

extension StreamSession {
    func cycleDSPABBank(_ bank: DSPABBank) {
        guard !diagnostics.bitExactDiagnosticActive else { return }
        switch DSPABCycleAction.resolve(dspOn: dsp.isUpsamplingEnabled) {
        case .needsDSP:
            log(.format, "A/B needs DSP on — Source and the pipe clock stay put. Turn DSP on first.")
            return
        case .cycle:
            break
        }
        setDSPABBankSlot(bank, DSPABSlot.cycle(from: dspAB.dspABSlot(bank), presetReady: dspAB.dspABPresetReady(bank)))
    }

    func setDSPABGate(_ on: Bool) {
        guard !diagnostics.bitExactDiagnosticActive else { return }
        switch DSPABCompare.gateAction(
            dspOn: dsp.isUpsamplingEnabled,
            wantOn: on,
            interp: dspAB.dspABInterpSlot,
            peq: dspAB.dspABPEQSlot
        ) {
        case Int32(quantapDSPABGateNeedsDSP):
            log(.format, "A/B needs DSP on — Source and the pipe clock stay put. Turn DSP on first.")
        case Int32(quantapDSPABGateAlreadyOn):
            break
        case Int32(quantapDSPABGateHold):
            setDSPABBankSlot(.interpolator, .bypass)
        case Int32(quantapDSPABGateLive):
            clearDSPAB()
            log(.format, "A | B off — Live interpolator and Live PEQ.")
        default:
            break
        }
    }

    func clearDSPAB() {
        dspAB.dspABInterpSlot = .live
        dspAB.dspABPEQSlot = .live
        applyDSPABSlots()
    }

    func parkDSPABHearing() {
        dspAB.dspABBypass = false
        dspAB.dspToneABBypass = false
        dspAB.dspABCompareDesigning = false
        dspAB.dspABCompareReady = false
        dspAB.dspABPipeCompare = false
        postSourceToSinkControlSettingsIfOwned()
    }

    func setDSPABBankSlot(_ bank: DSPABBank, _ slot: DSPABSlot) {
        guard !diagnostics.bitExactDiagnosticActive else { return }
        guard dsp.isUpsamplingEnabled else {
            log(.format, "A/B needs DSP on — Source and the pipe clock stay put. Turn DSP on first.")
            return
        }
        if slot == .preset, !dspAB.dspABPresetReady(bank) {
            let fallback = bank == .interpolator ? "Pick a DSP preset first." : "Pick a PEQ preset first."
            log(.format, dspAB.dspABPresetBlockReason(bank) ?? fallback)
            return
        }
        if slot == dspAB.dspABSlot(bank) { return }
        if bank == .interpolator { dspAB.dspABInterpSlot = slot } else { dspAB.dspABPEQSlot = slot }
        applyDSPABSlots()
        let title = bank == .interpolator ? "Interpolator" : "PEQ"
        log(.format, "\(title) \(dspAB.dspABHearingLabel(bank)) — \(dspAB.dspABCostCaption).")
    }

    func setDSPABBankPreset(_ bank: DSPABBank, _ id: UUID) {
        guard !diagnostics.bitExactDiagnosticActive else { return }
        if bank == .interpolator { dspAB.dspABInterpPresetID = id } else { dspAB.dspABPEQPresetID = id }
        let verdict = dspABCompareVerdict(bank == .interpolator ? .dsp(id) : .peq(id))
        switch verdict {
        case .block:
            if bank == .interpolator, dspAB.dspABInterpSlot == .preset {
                dspAB.dspABInterpSlot = .live
                applyDSPABSlots()
            } else if bank == .peq, dspAB.dspABPEQSlot == .preset {
                dspAB.dspABPEQSlot = .live
                applyDSPABSlots()
            }
            log(.format, verdict.message)
            return
        case .allow:
            break
        }
        if bank == .interpolator { dspAB.dspABInterpSlot = .preset } else { dspAB.dspABPEQSlot = .preset }
        applyDSPABSlots()
        let title = bank == .interpolator ? "Interpolator" : "PEQ"
        let label = dspAB.dspABHearingLabel(bank)
        log(.format, "\(title) \(label) — \(dspAB.dspABCostCaption).")
    }

    func applyDSPABSlots() {
        volume.unitVolumeCurveToken &+= 1
        guard dsp.isUpsamplingEnabled else {
            parkDSPABHearing()
            dspAB.dspABInterpSlot = .live
            dspAB.dspABPEQSlot = .live
            stageSourceToSinkHearingTone()
            return
        }
        let output = dspAB.dspABEffectiveOutput
        let hearingB = output != Int32(quantapDSPABOutputLiveFIR)
        dspAB.dspABBypass = hearingB
        let holdToneBypass = DSPABCompare.liveToneABBypass(interp: dspAB.dspABInterpSlot, peq: dspAB.dspABPEQSlot)
        dspAB.dspToneABBypass = DSPSourceToSinkHearingTone.choice(
            holdToneBypass: holdToneBypass,
            levelMatchDb: toneBypassLevelMatchDb,
            hasPreset: false,
            hasSolo: false
        ).choice == Int32(quantapHearingToneBypass)
        if DSPABCompare.keepDualPipeline(output: output), !isPreview {
            armDSPABComparePipeline()
        } else {
            dspAB.dspABCompareDesigning = false
            dspAB.dspABCompareReady = false
            dspAB.dspABPipeCompare = false
        }
        analyser.publishDSPDelayVisual()
        postSourceToSinkControlSettingsIfOwned()
        stageSourceToSinkHearingTone()
        volume.syncUnitVolumeDACBump()
    }

    /// PEQ preset compare plays on lane A, so stage the preset curve here.
    func stageSourceToSinkHearingTone(rate: Double? = nil) {
        guard !isPreview else { return }
        let engine = output.sourceToSinkToneRate()
        let hz = rate ?? LocalDACClock.liveRate(engine.hz, or: dsp.toneSampleRate)
        guard hz >= StreamFormat.minRate else { return }
        let planned = DSPSourceToSinkHearingTone.plan(
            dspTone: dsp.dspTone,
            soloBand: dsp.toneSoloBandIndex,
            peqSlot: dspAB.dspABPEQSlot,
            peqPreset: dspAB.dspABPEQSlot == .preset ? dspAB.dspABPEQPresetID.flatMap { peqConfig(id: $0)?.curve } : nil,
            holdToneBypass: DSPABCompare.liveToneABBypass(interp: dspAB.dspABInterpSlot, peq: dspAB.dspABPEQSlot),
            levelMatchDb: toneBypassLevelMatchDb
        )
        var design = DSPToneDesign.make(curve: planned.curve, sampleRate: hz)
        if planned.switchedOff {
            design.bypass = true
            design.kindLabel = "bypass"
        }
        design.withToneBlob { blob in
            self.output.stageSourceToSinkTone(blob, rate: hz)
        }
    }

    func restageSourceToSinkHearingToneIfStale() {
        let engine = output.sourceToSinkToneRate()
        if engine.stale, engine.hz >= StreamFormat.minRate {
            stageSourceToSinkHearingTone(rate: engine.hz)
        }
    }

    func dspConfig(id: UUID) -> DSPUserConfig? {
        dsp.dspUserConfigs.first { $0.id == id }
            ?? DSPUserConfig.factory.first { $0.id == id }
    }

    func peqConfig(id: UUID) -> DSPToneUserConfig? {
        dsp.dspToneUserConfigs.first { $0.id == id }
            ?? DSPToneUserConfig.factory.first { $0.id == id }
    }

    func resolvedMultiplier(forDSPPreset config: DSPUserConfig) -> Int {
        let caps = analyser.endpointCaps()
        let baseRate = resolvedTapHz
        return caps.resolvedMultiplier(
            mode: DSPMultiplierMode.clamped(config.upsampleMultiplierMode),
            nativeRate: baseRate,
            allowed: DSPLive.allowedMultipliers
        )
    }

    func dspABCompareVerdict(_ target: DSPABCompareTarget) -> DSPABCompareVerdict {
        let dspPreset: DSPUserConfig?
        let resolvedL: Int?
        let matches: Bool
        if let id = target.dspID, let config = dspConfig(id: id) {
            dspPreset = config
            resolvedL = resolvedMultiplier(forDSPPreset: config)
            matches = configMatches(config)
        } else {
            dspPreset = nil
            resolvedL = nil
            matches = false
        }
        let peqPreset: DSPToneUserConfig? = if let id = target.peqID {
            peqConfig(id: id)
        } else {
            nil
        }
        var resolved = resolvedL
        if let config = dspPreset,
           DSPABCompare.resolvedLMatches(
               liveMode: dsp.upsampleMultiplierMode,
               liveL: max(dsp.upsampleMultiplier, 1),
               presetMode: config.upsampleMultiplierMode,
               presetResolvedL: resolvedL ?? 0
           ) {
            resolved = max(dsp.upsampleMultiplier, 1)
        }
        return DSPABCompare.verdict(
            target: target,
            dspEnabled: dsp.isUpsamplingEnabled,
            liveL: max(dsp.upsampleMultiplier, 1),
            toneShaping: dsp.dspTone.isShaping,
            dspPreset: dspPreset,
            peqPreset: peqPreset,
            liveMatchesDSP: matches,
            resolvedPresetL: resolved
        )
    }

    func dspABCompareBlockReason(_ target: DSPABCompareTarget) -> String? {
        let verdict = dspABCompareVerdict(target)
        if case .block = verdict {
            return verdict.message
        }
        return nil
    }

    func armDSPABComparePipeline() {
        guard dsp.isUpsamplingEnabled, !isPreview, dspAB.dspABEffectiveOutput == Int32(quantapDSPABOutputDual) else {
            dspAB.dspABCompareDesigning = false
            dspAB.dspABCompareReady = false
            return
        }
        let kind = DSPABCompare.kind(interp: dspAB.dspABInterpSlot, peq: dspAB.dspABPEQSlot)
        let frozen: DSPToneCurve? = if dspAB.dspABPEQSlot == .preset, let id = dspAB.dspABPEQPresetID, let config = peqConfig(id: id) {
            config.curve
        } else {
            nil
        }
        switch kind {
        case Int32(quantapDSPABKindNone):
            dspAB.dspABCompareDesigning = false
            dspAB.dspABCompareReady = false
        case Int32(quantapDSPABKindPEQOff):
            dspAB.dspABCompareDesigning = true
        case Int32(quantapDSPABKindPEQCurve):
            guard frozen != nil else {
                dspAB.dspABPEQSlot = .live
                applyDSPABSlots()
                return
            }
            dspAB.dspABCompareDesigning = true
        case Int32(quantapDSPABKindDSP):
            guard let id = dspAB.dspABInterpPresetID, dspConfig(id: id) != nil else {
                dspAB.dspABInterpSlot = .live
                applyDSPABSlots()
                return
            }
            dspAB.dspABCompareDesigning = true
        default:
            dspAB.dspABCompareDesigning = false
            dspAB.dspABCompareReady = false
        }
    }

    func dropDSPABInterpPreset(reason: String) {
        if dspAB.dspABInterpSlot == .preset {
            dspAB.dspABInterpSlot = .live
        }
        if let id = dspAB.dspABInterpPresetID,
           case .block(let code, _, _) = dspABCompareVerdict(.dsp(id)),
           code == quantapDSPABBlockPresetSameKnobs {
            dspAB.dspABInterpPresetID = nil
        }
        applyDSPABSlots()
        log(.format, reason)
    }

    func dropDSPABPEQPreset(reason: String) {
        if dspAB.dspABPEQSlot == .preset {
            dspAB.dspABPEQSlot = .live
        }
        applyDSPABSlots()
        log(.format, reason)
    }

    func syncDSPABCompareAfterLiveChange() {
        if dspAB.dspABInterpSlot == .preset, let id = dspAB.dspABInterpPresetID {
            let verdict = dspABCompareVerdict(.dsp(id))
            if case .block = verdict {
                dropDSPABInterpPreset(reason: verdict.message)
                return
            }
        }
        if dspAB.dspABPEQSlot == .preset, let id = dspAB.dspABPEQPresetID {
            let verdict = dspABCompareVerdict(.peq(id))
            if case .block = verdict {
                dropDSPABPEQPreset(reason: verdict.message)
                return
            }
        }
        applyDSPABSlots()
    }
}

enum DSPSourceToSinkHearingTone {
    static func choice(
        holdToneBypass: Bool,
        levelMatchDb: Double,
        hasPreset: Bool,
        hasSolo: Bool
    ) -> QuantapHearingToneChoice {
        var choice = QuantapHearingToneChoice()
        quantap_hearing_tone_choose(holdToneBypass ? 1 : 0, levelMatchDb, hasPreset ? 1 : 0, hasSolo ? 1 : 0, &choice)
        return choice
    }

    static func plan(
        dspTone: DSPToneCurve,
        soloBand: Int?,
        peqSlot: DSPABSlot,
        peqPreset: DSPToneCurve?,
        holdToneBypass: Bool,
        levelMatchDb: Double
    ) -> (curve: DSPToneCurve, switchedOff: Bool) {
        let heard = choice(
            holdToneBypass: holdToneBypass,
            levelMatchDb: levelMatchDb,
            hasPreset: peqSlot == .preset && peqPreset != nil,
            hasSolo: soloBand != nil
        )
        switch Int(heard.choice) {
        case quantapHearingToneLevelMatch:
            var flat = dspTone.flattened()
            flat.on = true
            flat.trimDb = heard.trimDb
            return (flat, false)
        case quantapHearingToneBypass:
            return (dspTone, true)
        case quantapHearingTonePreset:
            return (peqPreset ?? dspTone, false)
        case quantapHearingToneSolo:
            if let soloBand { return (dspTone.soloing(band: soloBand), false) }
            return (dspTone, false)
        default:
            return (dspTone, false)
        }
    }
}
