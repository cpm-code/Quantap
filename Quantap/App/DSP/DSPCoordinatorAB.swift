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
        guard dsp.isUpsamplingEnabled else {
            log(.format, "A/B needs DSP on — Source and the pipe clock stay put. Turn DSP on first.")
            return
        }
        if on {
            guard !dspAB.abArmed else { return }
            dspAB.abArmed = true
            dspAB.abListen = .a
            applyDSPABSlots()
            log(.format, "A | B armed — System B running in parallel.")
        } else {
            clearDSPAB()
            log(.format, "A | B off — Live system only.")
        }
    }

    func clearDSPAB() {
        dspAB.resetABState()
        applyDSPABSlots()
    }

    func setDSPABMode(_ mode: DSPABMode) {
        guard dspAB.abMode != mode else { return }
        dspAB.abMode = mode
        if mode == .ab {
            dspAB.abx.reset()
            if dspAB.abListen == .x { dspAB.abListen = .a }
        } else {
            dspAB.abListen = .a
        }
        applyDSPABSlots()
    }

    func setDSPABListen(_ target: DSPABListenTarget) {
        guard dspAB.abArmed else { return }
        if dspAB.abMode == .ab, target == .x { return }
        guard dspAB.abListen != target else { return }
        dspAB.abListen = target
        applyDSPABSlots()
    }

    func setDSPABCompareCrossfeed(_ code: Int32) {
        let next: Int32 = if code < 0 {
            -1
        } else {
            DSPCrossfeedCode.presets.contains(where: { $0.code == code }) ? code : 0
        }
        guard dspAB.abCompareCrossfeedCode != next else { return }
        dspAB.abCompareCrossfeedCode = next
        if dspAB.abArmed { applyDSPABSlots() }
    }

    func setDSPABCompareGainDb(_ db: Double) {
        let clamped = min(max((db * 10).rounded() / 10, -12.0), 12.0)
        guard abs(dspAB.abCompareGainDb - clamped) >= 0.01 else { return }
        dspAB.abCompareGainDb = clamped
        if dspAB.abArmed { applyDSPABSlots() }
    }

    func autoLevelMatchDSPAB() {
        let sr = dsp.toneSampleRate >= StreamFormat.minRate ? dsp.toneSampleRate : StreamFormat.dvdRate
        let matchA = DSPToneCurve.bypassLevelMatchDb(curve: dsp.dspTone, sampleRate: sr)
        let matchB: Double = switch dspAB.dspABPEQSlot {
        case .live: matchA
        case .bypass: 0.0
        case .preset:
            dspAB.dspABPEQPresetID.flatMap { peqConfig(id: $0)?.curve }.map {
                DSPToneCurve.bypassLevelMatchDb(curve: $0, sampleRate: sr)
            } ?? matchA
        }
        // Positive diff boosts quieter B to match A; negative diff trims louder B.
        setDSPABCompareGainDb(matchA - matchB)
    }

    func startDSPABX(trials: Int = 10) {
        guard dspAB.abArmed else { return }
        dspAB.abMode = .abx
        dspAB.abx.start(totalTrials: trials)
        dspAB.abListen = .x
        applyDSPABSlots()
    }

    func voteDSPABX(guessIsB: Bool) {
        guard dspAB.abxBlindActive else { return }
        dspAB.abx.vote(guessIsB: guessIsB)
        if dspAB.abx.isRevealed {
            dspAB.abListen = .a
        } else {
            dspAB.abListen = .x
        }
        applyDSPABSlots()
    }

    func revealDSPABX() {
        guard dspAB.abMode == .abx else { return }
        dspAB.abx.revealEarly()
        dspAB.abListen = .a
        applyDSPABSlots()
    }

    func parkDSPABHearing(postSettings: Bool = true) {
        dspAB.dspABBypass = false
        dspAB.dspToneABBypass = false
        dspAB.dspABCompareDesigning = false
        dspAB.dspABCompareReady = false
        dspAB.dspABPipeCompare = false
        if postSettings {
            postSourceToSinkControlSettingsIfOwned()
        }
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
        if bank == .interpolator {
            dspAB.dspABInterpSlot = slot
        } else {
            dspAB.dspABPEQSlot = slot
        }
        applyDSPABSlots()
        let title = bank == .interpolator ? "Interpolator" : "PEQ"
        log(.format, "\(title) \(dspAB.dspABExplainerLabel(bank)) — \(dspAB.dspABCostCaption).")
    }

    func setDSPABBankPreset(_ bank: DSPABBank, _ id: UUID) {
        guard !diagnostics.bitExactDiagnosticActive else { return }
        if bank == .interpolator {
            dspAB.dspABInterpPresetID = id
            let verdict = dspABCompareVerdict(.dsp(id))
            if case .block(let code, _, _) = verdict, code == quantapDSPABBlockPresetDifferentL {
                if dspAB.dspABInterpSlot == .preset {
                    dspAB.dspABInterpSlot = .live
                    applyDSPABSlots()
                }
                log(.format, verdict.message)
                return
            }
            dspAB.dspABInterpSlot = .preset
        } else {
            dspAB.dspABPEQPresetID = id
            dspAB.dspABPEQSlot = .preset
        }
        applyDSPABSlots()
        let title = bank == .interpolator ? "Interpolator" : "PEQ"
        let label = dspAB.dspABExplainerLabel(bank)
        log(.format, "\(title) \(label) — \(dspAB.dspABCostCaption).")
    }

    func applyDSPABSlots(restageCompareTone: Bool = true) {
        volume.unitVolumeCurveToken &+= 1
        guard dsp.isUpsamplingEnabled else {
            dspAB.resetABState()
            parkDSPABHearing(postSettings: false)
            reconcileCompareTone(forcePostSettings: true)
            stageSourceToSinkHearingTone()
            return
        }
        guard dspAB.abArmed else {
            parkDSPABHearing(postSettings: false)
            analyser.publishDSPDelayVisual()
            reconcileCompareTone(forcePostSettings: true)
            stageSourceToSinkHearingTone()
            volume.syncUnitVolumeDACBump()
            return
        }
        let hearB = dspAB.abEffectiveListenIsB
        dspAB.dspABBypass = hearB
        dspAB.dspToneABBypass = false
        dspAB.dspABCompareDesigning = dspAB.dspABInterpSlot != .bypass && !isPreview
        analyser.publishDSPDelayVisual()
        stageSourceToSinkHearingTone()
        if restageCompareTone {
            reconcileCompareTone(forcePostSettings: true)
        } else {
            postSourceToSinkControlSettingsIfOwned()
        }
        volume.syncUnitVolumeDACBump()
    }

    func reconcileCompareTone(
        rate: Double? = nil,
        forceRestage: Bool = false,
        forcePostSettings: Bool = false
    ) {
        let stagingHz = resolvedToneStagingRate(rate)
        let intentRate = stagingHz ?? (rate ?? dsp.toneSampleRate)
        let activeCurve: DSPToneCurve? = if dspAB.dspABPEQSlot == .preset {
            dspAB.dspABPEQPresetID.flatMap { peqConfig(id: $0)?.curve }
        } else {
            nil
        }
        let intent = CompareToneIntent(
            armed: dspAB.abArmed,
            slot: dspAB.dspABPEQSlot,
            presetID: dspAB.dspABPEQPresetID,
            curve: activeCurve,
            sampleRate: intentRate,
            replayGainDb: dsp.activeReplayGainDb
        )
        let prev = dspAB.lastStagedCompareIntent
        let changed = forceRestage || intent != prev
        if changed {
            let shouldBumpGen = forceRestage
                || (intent.armed && (
                    intent.slot != prev?.slot
                        || intent.presetID != prev?.presetID
                        || intent.curve != prev?.curve
                        || (intent.slot != .live && intent.replayGainDb != prev?.replayGainDb)
                        || (intent.slot != .live && (prev?.armed != true || intent.sampleRate != prev?.sampleRate))
                ))
                || (prev != nil && (intent.slot != prev?.slot || intent.presetID != prev?.presetID || intent.curve != prev?.curve))
            dspAB.applyReconciledCompareTone(intent: intent, bumpGen: shouldBumpGen)
            if let stagingHz {
                stageSourceToSinkCompareTone(rate: stagingHz)
            }
        }
        if changed || forcePostSettings {
            postSourceToSinkControlSettingsIfOwned()
        }
    }

    private func resolvedToneStagingRate(_ rate: Double?) -> Double? {
        guard !isPreview else { return nil }
        let engine = output.sourceToSinkToneRate()
        let hz = rate ?? LocalDACClock.liveRate(engine.hz, or: dsp.toneSampleRate)
        return hz >= StreamFormat.minRate ? hz : nil
    }

    private func bypassToneDesign(sampleRate: Double) -> DSPToneDesign {
        var design = DSPToneDesign.make(curve: .default, sampleRate: sampleRate)
        design.bypass = true
        design.kindLabel = "bypass"
        return design
    }

    func stageSourceToSinkCompareTone(rate: Double? = nil) {
        guard let hz = resolvedToneStagingRate(rate) else { return }
        guard dspAB.abArmed, dspAB.dspABPEQSlot != .live else {
            output.stageSourceToSinkCompareTone(nil, rate: hz)
            return
        }
        let design: DSPToneDesign
        if dspAB.dspABPEQSlot == .preset,
           let id = dspAB.dspABPEQPresetID,
           let curve = peqConfig(id: id)?.curve {
            design = DSPToneDesign.make(curve: applyingActiveReplayGain(to: curve), sampleRate: hz)
        } else {
            let bypassWithRG = applyingActiveReplayGain(to: .default)
            design = bypassWithRG.on
                ? DSPToneDesign.make(curve: bypassWithRG, sampleRate: hz)
                : bypassToneDesign(sampleRate: hz)
        }
        design.withToneBlob { blob in
            self.output.stageSourceToSinkCompareTone(blob, rate: hz)
        }
    }

    /// Lane A always runs Live PEQ; System B's PEQ is staged via `stageSourceToSinkCompareTone`.
    func stageSourceToSinkHearingTone(rate: Double? = nil) {
        guard let hz = resolvedToneStagingRate(rate) else { return }
        let planned = DSPSourceToSinkHearingTone.plan(
            dspTone: liveToneCurveForDSP,
            soloBand: dsp.toneSoloBandIndex,
            peqSlot: .live,
            peqPreset: nil,
            holdToneBypass: false,
            levelMatchDb: toneBypassLevelMatchDb
        )
        let design = planned.switchedOff
            ? bypassToneDesign(sampleRate: hz)
            : DSPToneDesign.make(curve: planned.curve, sampleRate: hz)
        design.withToneBlob { blob in
            self.output.stageSourceToSinkTone(blob, rate: hz)
        }
    }

    func restageSourceToSinkHearingToneIfStale() {
        let engine = output.sourceToSinkToneRate()
        if engine.stale, engine.hz >= StreamFormat.minRate {
            stageSourceToSinkHearingTone(rate: engine.hz)
            if dspAB.abArmed, dspAB.dspABPEQSlot != .live {
                reconcileCompareTone(rate: engine.hz, forceRestage: true)
            }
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

    func dropDSPABInterpPreset(reason: String, applySlots: Bool = true) {
        if dspAB.dspABInterpSlot == .preset {
            dspAB.dspABInterpSlot = .live
        }
        if let id = dspAB.dspABInterpPresetID,
           case .block(let code, _, _) = dspABCompareVerdict(.dsp(id)),
           code == quantapDSPABBlockPresetSameParameters {
            dspAB.dspABInterpPresetID = nil
        }
        if applySlots {
            applyDSPABSlots()
        }
        log(.format, reason)
    }

    func dropDSPABPEQPreset(reason: String, applySlots: Bool = true) {
        if dspAB.dspABPEQSlot == .preset {
            dspAB.dspABPEQSlot = .live
        }
        if applySlots {
            applyDSPABSlots()
        }
        log(.format, reason)
    }

    func syncDSPABCompareAfterLiveChange() {
        if dspAB.dspABInterpSlot == .preset, let id = dspAB.dspABInterpPresetID {
            let verdict = dspABCompareVerdict(.dsp(id))
            if case .block = verdict {
                dropDSPABInterpPreset(reason: verdict.message, applySlots: false)
            }
        }
        if dspAB.dspABPEQSlot == .preset, let id = dspAB.dspABPEQPresetID {
            let verdict = dspABCompareVerdict(.peq(id))
            if case .block = verdict {
                dropDSPABPEQPreset(reason: verdict.message, applySlots: false)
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
