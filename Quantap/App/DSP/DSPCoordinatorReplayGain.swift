import Foundation

extension StreamSession {
    func applyingActiveReplayGain(to curve: DSPToneCurve) -> DSPToneCurve {
        guard dsp.isUpsamplingEnabled,
              playbackEngine.supportsReplayGain,
              let rgDb = dsp.activeReplayGainDb,
              rgDb.isFinite,
              abs(rgDb) >= 0.05
        else {
            return curve
        }
        var adjusted = curve
        if !adjusted.on {
            adjusted = adjusted.flattened()
            adjusted.on = true
            adjusted.trimDb = DSPToneCurve.clampTrimDb(rgDb)
        } else {
            adjusted.trimDb = DSPToneCurve.clampTrimDb(adjusted.trimDb + rgDb)
        }
        return adjusted
    }

    var liveToneCurveForDSP: DSPToneCurve {
        applyingActiveReplayGain(to: dsp.dspTone)
    }

    func setReplayGainMode(_ mode: ReplayGainMode) {
        guard dsp.replayGainMode != mode else { return }
        dsp.setReplayGainMode(mode)
        if !isPreview {
            AppSettingsStore.defaults.set(mode.rawValue, forKey: StreamSession.replayGainModeKey)
        }
        syncReplayGainForActiveTrack()
    }

    func setReplayGainPreventClipping(_ on: Bool) {
        guard dsp.replayGainPreventClipping != on else { return }
        dsp.setReplayGainPreventClipping(on)
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.replayGainPreventClippingKey)
        }
        syncReplayGainForActiveTrack()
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

    func syncReplayGainForActiveTrack() {
        syncReplayGain(tags: localLibrary.currentTrack?.metadata?.replayGain)
    }

    func syncReplayGain(tags: ReplayGainTags?, adjacentSameAlbum: Bool? = nil) {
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
        let changed: Bool = switch (dsp.activeReplayGainDb, next) {
        case (nil, nil): false
        case (let a?, let b?): abs(a - b) >= 0.001
        default: true
        }
        guard changed else { return }
        dsp.setActiveReplayGainDb(next)
        if dsp.isUpsamplingEnabled {
            applyDSPABSlots(restageCompareTone: true)
        } else {
            stageSourceToSinkHearingTone()
        }
    }
}
