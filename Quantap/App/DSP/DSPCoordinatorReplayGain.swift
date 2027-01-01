import Foundation

extension StreamSession {
    var activeTrackPreGainDb: Double? {
        guard dsp.isUpsamplingEnabled, playbackEngine.supportsReplayGain else { return nil }
        let total = (dsp.activeReplayGainDb ?? 0) + dsp.activeDSDDSPBoostDb
        guard total.isFinite, abs(total) >= 0.05 else { return nil }
        return total
    }

    func applyingActiveReplayGain(to curve: DSPToneCurve) -> DSPToneCurve {
        guard let preGainDb = activeTrackPreGainDb else {
            return curve
        }
        var adjusted = curve
        if !adjusted.on {
            adjusted = adjusted.flattened()
            adjusted.on = true
            adjusted.trimDb = DSPToneCurve.clampTrimDb(preGainDb)
        } else {
            adjusted.trimDb = DSPToneCurve.clampTrimDb(adjusted.trimDb + preGainDb)
        }
        return adjusted
    }

    var liveToneCurveForDSP: DSPToneCurve {
        applyingActiveReplayGain(to: dsp.dspTone)
    }

    func resolvedTrackPreGainDb(
        tags: ReplayGainTags?,
        adjacentSameAlbum: Bool,
        isDecimatedDSD: Bool
    ) -> Double? {
        guard dsp.isUpsamplingEnabled, playbackEngine.supportsReplayGain else { return nil }
        let rg = ReplayGainMath.effectiveGainDb(
            mode: dsp.replayGainMode,
            preventClipping: dsp.replayGainPreventClipping,
            shuffleEnabled: localLibrary.shuffleEnabled,
            adjacentSameAlbum: adjacentSameAlbum,
            tags: tags
        ) ?? 0
        let dsdBoost = isDecimatedDSD ? Double(dsp.dsdPCMGain.rawValue) : 0
        let total = rg + dsdBoost
        guard total.isFinite, abs(total) >= 0.05 else { return nil }
        return total
    }

    func stageSourceToSinkTrackPreGain(nextOverride: (hasNext: Bool, nextDb: Double?)? = nil) {
        guard !isPreview else { return }
        let activeDb = activeTrackPreGainDb ?? 0
        let hasNext: Bool
        let nextDb: Double
        if let nextOverride {
            hasNext = nextOverride.hasNext
            nextDb = nextOverride.nextDb ?? 0
        } else if let armed = localLibrary.preArmedNext {
            hasNext = true
            nextDb = armed.preGainDb ?? 0
        } else {
            hasNext = false
            nextDb = 0
        }
        output.stageSourceToSinkTrackPreGain(activeDb: activeDb, hasNext: hasNext, nextDb: nextDb)
    }

    func setReplayGainMode(_ mode: ReplayGainMode) {
        guard dsp.replayGainMode != mode else { return }
        dsp.setReplayGainMode(mode)
        if !isPreview {
            AppSettingsStore.defaults.set(mode.rawValue, forKey: StreamSession.replayGainModeKey)
        }
        syncReplayGainForActiveTrack()
        localLibrary.syncPreArmedNext()
    }

    func setReplayGainPreventClipping(_ on: Bool) {
        guard dsp.replayGainPreventClipping != on else { return }
        dsp.setReplayGainPreventClipping(on)
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.replayGainPreventClippingKey)
        }
        syncReplayGainForActiveTrack()
        localLibrary.syncPreArmedNext()
    }

    func setDSDPCMLowPass(_ value: DSDPCMLowPass) {
        guard dsp.dsdPCMLowPass != value else { return }
        dsp.setDSDPCMLowPass(value)
        if !isPreview {
            AppSettingsStore.defaults.set(value.rawValue, forKey: StreamSession.dsdPCMLowPassKey)
        }
        log(.format, "DSD → PCM low-pass: \(value.displayLabel)")
        localLibrary.reconfigureActivePlaybackIfNeeded()
    }

    func setDSDPCMGain(_ value: DSDPCMGain) {
        guard dsp.dsdPCMGain != value else { return }
        dsp.setDSDPCMGain(value)
        if !isPreview {
            AppSettingsStore.defaults.set(value.rawValue, forKey: StreamSession.dsdPCMGainKey)
        }
        log(.format, "DSD → PCM gain: \(value.displayLabel)")
        syncReplayGainForActiveTrack()
        localLibrary.syncPreArmedNext()
        localLibrary.reconfigureActivePlaybackIfNeeded()
    }

    func setDSDPCMFilterPhase(_ value: DSDPCMFilterPhase) {
        guard dsp.dsdPCMFilterPhase != value else { return }
        dsp.setDSDPCMFilterPhase(value)
        if !isPreview {
            AppSettingsStore.defaults.set(value.rawValue, forKey: StreamSession.dsdPCMFilterPhaseKey)
        }
        log(.format, "DSD → PCM phase: \(value.displayLabel)")
        localLibrary.reconfigureActivePlaybackIfNeeded()
    }

    /// Records the gain C++ already applied at a gapless boundary, without pushing the tone.
    func adoptPromotedReplayGain(
        tags: ReplayGainTags?,
        adjacentSameAlbum: Bool,
        isDecimatedDSD: Bool
    ) {
        let next: Double? = if dsp.isUpsamplingEnabled, playbackEngine.supportsReplayGain {
            ReplayGainMath.effectiveGainDb(
                mode: dsp.replayGainMode,
                preventClipping: dsp.replayGainPreventClipping,
                shuffleEnabled: localLibrary.shuffleEnabled,
                adjacentSameAlbum: adjacentSameAlbum,
                tags: tags
            )
        } else {
            nil
        }
        let nextDSDBoost: Double = if dsp.isUpsamplingEnabled, playbackEngine.supportsReplayGain, isDecimatedDSD {
            Double(dsp.dsdPCMGain.rawValue)
        } else {
            0
        }
        dsp.setActiveReplayGainDb(next)
        dsp.setActiveDSDDSPBoostDb(nextDSDBoost)
    }

    func syncReplayGainForActiveTrack() {
        syncReplayGain(
            tags: localLibrary.currentTrack?.metadata?.replayGain,
            isDecimatedDSD: localLibrary.isCurrentTrackDecimatedDSD
        )
    }

    func syncReplayGain(
        tags: ReplayGainTags?,
        adjacentSameAlbum: Bool? = nil,
        isDecimatedDSD: Bool? = nil
    ) {
        let next: Double? = if dsp.isUpsamplingEnabled, playbackEngine.supportsReplayGain {
            ReplayGainMath.effectiveGainDb(
                mode: dsp.replayGainMode,
                preventClipping: dsp.replayGainPreventClipping,
                shuffleEnabled: localLibrary.shuffleEnabled,
                adjacentSameAlbum: adjacentSameAlbum ?? localLibrary.isCurrentTrackInAlbumSequence,
                tags: tags
            )
        } else {
            nil
        }
        let decimatedDSD = isDecimatedDSD ?? localLibrary.isCurrentTrackDecimatedDSD
        let nextDSDBoost: Double = if dsp.isUpsamplingEnabled, playbackEngine.supportsReplayGain, decimatedDSD {
            Double(dsp.dsdPCMGain.rawValue)
        } else {
            0
        }
        let rgChanged: Bool = switch (dsp.activeReplayGainDb, next) {
        case (nil, nil): false
        case (let a?, let b?): abs(a - b) >= 0.001
        default: true
        }
        let dsdChanged = abs(dsp.activeDSDDSPBoostDb - nextDSDBoost) >= 0.001
        guard rgChanged || dsdChanged else { return }
        dsp.setActiveReplayGainDb(next)
        dsp.setActiveDSDDSPBoostDb(nextDSDBoost)
        stageSourceToSinkTrackPreGain()
        if dsp.isUpsamplingEnabled {
            applyDSPABSlots(restageCompareTone: true)
        } else {
            stageSourceToSinkHearingTone()
        }
    }
}
