import Foundation
@testable import Quantap
import Testing

@MainActor
struct SettingsManagerListeningKeysTests {
    @Test func listeningKeysMatchStreamSessionConstants() {
        let keys: [(String, String)] = [
            (StreamSession.outputVolumeKey, "outputVolume"),
            (StreamSession.outputVolumeAnalogDbKey, "outputVolumeAnalogDb"),
            (StreamSession.outputVolumeModeKey, "outputVolumeMode"),
            (StreamSession.outputVolumeSafetyPercentKey, "outputVolumeSafetyPercent"),
            (StreamSession.outputBalanceKey, "outputBalance"),
            (StreamSession.lastMusicRateKey, "lastMusicSampleRate"),
            (StreamSession.lastMusicDepthKey, "lastMusicBitDepth"),
            (StreamSession.useTrackSampleRateHistoryKey, "useTrackSampleRateHistory"),
            (StreamSession.useAlbumBadgeHuntHintKey, "useAlbumBadgeHuntHint"),
            (StreamSession.gridHuntOrderPresetKey, "gridHuntOrderPreset"),
            (StreamSession.gridHuntOrderCustomKey, "gridHuntOrderCustom"),
            (StreamSession.srcClearOutWindowsKey, "ioprocAllowances"),
            (StreamSession.always24BitPipeKey, "always24BitPipe"),
            (StreamSession.always32BitPipeKey, "always32BitPipe"),
            (StreamSession.dspOutputBitsKey, "dspOutputBits"),
            (StreamSession.dspLimitCeilingDbKey, "dspLimitCeilingDb"),
            (StreamSession.dacPhysicalBitsKey, "dacPhysicalBits"),
            (StreamSession.httpStreamBodyKey, "httpStreamBody"),
            (StreamSession.httpWAVUnknownLengthKey, "httpWavUnknownLength"),
            (StreamSession.tapIOBufferDoublePeriodKey, "tapIOBufferDoublePeriod"),
            (StreamSession.useAudioWorkgroupKey, "useAudioWorkgroup"),
            (StreamSession.removeFadeKey, "removeFade"),
            (StreamSession.outputFadeInMsKey, "outputFadeInMs"),
            (StreamSession.outputFadeOutMsKey, "outputFadeOutMs"),
            (StreamSession.allowLossyIntroKey, "allowLossyIntro"),
            (StreamSession.tapPCMTraceKey, "tapPCMTraceEnabled"),
            (StreamSession.tapPackTraceKey, "tapPackTraceEnabled"),
            (StreamSession.keepDigTracesWhileLiveKey, "keepDigTracesWhileLive"),
            (StreamSession.logAmountKey, "quantapLogAmount"),
            (StreamSession.logComponentsKey, "quantapLogComponents"),
            (StreamSession.hiddenStageMetersKey, "hiddenStageMeters"),
            (StreamSession.collapsedHopCardsKey, "collapsedHopCards"),
            (StreamSession.spectrumEnableKey, "spectrumEnable"),
            (StreamSession.spectrumWindowKey, "spectrumWindow"),
            (StreamSession.spectrumSlopeKey, "spectrumSlope"),
            (StreamSession.spectrumSmoothingKey, "spectrumSmoothing"),
            (StreamSession.spectrumAveragingKey, "spectrumAveraging"),
            (StreamSession.spectrumChannelKey, "spectrumChannel"),
            (StreamSession.spectrumSecondaryKey, "spectrumSecondary"),
            (StreamSession.spectrumMeteringKey, "spectrumMetering"),
            (StreamSession.spectrumPlotFloorKey, "spectrumPlotFloor"),
            (StreamSession.spectrumZoomKey, "spectrumZoom"),
            (StreamSession.spectrumZoomLoKey, "spectrumZoomLoHz"),
            (StreamSession.spectrumZoomHiKey, "spectrumZoomHiHz"),
            (StreamSession.spectrumLegendKey, "spectrumLegendHidden"),
            (StreamSession.spectrumDeltaLegendKey, "spectrumDeltaLegendHidden"),
            (StreamSession.spectrumDeltaAKey, "spectrumDeltaA"),
            (StreamSession.spectrumDeltaBKey, "spectrumDeltaB"),
            (StreamSession.dspPhaseKey, "dspPhase"),
            (StreamSession.dspPassbandKey, "dspPassband"),
            (StreamSession.dspAllowImagingKey, "dspAllowImaging"),
            (StreamSession.dspSoloDeltaKey, "dspSoloDelta"),
            (StreamSession.dspDitherKey, "dspDither"),
            (StreamSession.dspPrototypeKey, "dspPrototype"),
            (StreamSession.dspPhaseMathKey, "dspPhaseMath"),
            (StreamSession.dspHybridSplitKey, "dspHybridSplit"),
            (StreamSession.dspConvolveKey, "dspConvolve"),
            (StreamSession.isUpsamplingEnabledKey, "isUpsamplingEnabled"),
            (StreamSession.upsampleMultiplierModeKey, "upsampleMultiplierMode"),
            (StreamSession.upsampleFilterLengthKey, "upsampleFilterLength"),
            (StreamSession.dspUserConfigsKey, "dspUserConfigs"),
            (StreamSession.dspToneCurveKey, "dspToneCurve"),
            (StreamSession.dspToneUserConfigsKey, "dspToneUserConfigs"),
            (StreamSession.lanMonitorEnabledKey, "lanMonitorEnabled"),
            (StreamSession.lanAdapterBSDNameKey, "lanAdapterBSDName"),
            (StreamSession.bitExactWAVDirectoryKey, "bitExactWAVDirectory"),
            (StreamSession.bitExactLastWAVPathKey, "bitExactLastWAVPath"),
        ]
        for (symbol, value) in keys {
            #expect(symbol == value)
            #expect(SettingsManager.listeningKeys.contains(symbol), "listeningKeys missing \(value)")
        }
        #expect(StreamSession.outputVolumeAllowAboveSafetyKey == "outputVolumeAllowAboveSafety")
        #expect(SettingsManager.retiredListeningKeys.contains(StreamSession.outputVolumeAllowAboveSafetyKey))
        #expect(!(SettingsManager.listeningKeys.contains(StreamSession.outputVolumeAllowAboveSafetyKey)))
        #expect(StreamSession.localDACEndpointByUIDKey == "localDACEndpointByUID")
        #expect(StreamSession.outputVolumeModeByUIDKey == "outputVolumeModeByUID")
        #expect(StreamSession.selectedMonitorUIDKey == "selectedMonitorUID")
        #expect(StreamSession.rendererProfilesKey == "rendererProfiles")
        #expect(StreamSession.lastRemoteRendererProfileKey == "lastLANProfileKey")
        #expect(SettingsManager.localDACEndpointKey == StreamSession.localDACEndpointByUIDKey)
        #expect(SettingsManager.volumeModeByUIDKey == StreamSession.outputVolumeModeByUIDKey)
        #expect(SettingsManager.selectedMonitorUIDKey == StreamSession.selectedMonitorUIDKey)
        #expect(SettingsManager.rendererProfilesKey == StreamSession.rendererProfilesKey)
        #expect(SettingsManager.lastRemoteRendererProfileKey == StreamSession.lastRemoteRendererProfileKey)
        #expect(Set(SettingsManager.dashboardExpandedKeys()) == Set(DashboardPanelID.allCases.map(\.storageKey)))
    }

    @Test func outputFadeDurationsClampPersistAndPushToNative() throws {
        let prevIn = quantap_pcm_output_fade_in_ms_get()
        let prevOut = quantap_pcm_output_fade_out_ms_get()
        let defaults = AppSettingsStore.defaults
        let savedIn = defaults.object(forKey: StreamSession.outputFadeInMsKey)
        let savedOut = defaults.object(forKey: StreamSession.outputFadeOutMsKey)
        defer {
            if let savedIn { defaults.set(savedIn, forKey: StreamSession.outputFadeInMsKey) }
            else { defaults.removeObject(forKey: StreamSession.outputFadeInMsKey) }
            if let savedOut { defaults.set(savedOut, forKey: StreamSession.outputFadeOutMsKey) }
            else { defaults.removeObject(forKey: StreamSession.outputFadeOutMsKey) }
            quantap_pcm_output_fade_in_ms_set(prevIn)
            quantap_pcm_output_fade_out_ms_set(prevOut)
        }

        #expect(StreamSession.clampedOutputFadeMs(-10) == 0)
        #expect(StreamSession.clampedOutputFadeMs(0) == 0)
        #expect(StreamSession.clampedOutputFadeMs(12) == 12)
        #expect(StreamSession.clampedOutputFadeMs(200) == 200)
        #expect(StreamSession.clampedOutputFadeMs(500) == 200)

        defaults.removeObject(forKey: StreamSession.outputFadeInMsKey)
        defaults.removeObject(forKey: StreamSession.outputFadeOutMsKey)

        let session = StreamSession(liveRuntimeWithoutHAL: true)
        #expect(session.outputFadeInMs == StreamSession.outputFadeDefaultInMs)
        #expect(session.outputFadeOutMs == StreamSession.outputFadeDefaultOutMs)
        session.setOutputFadeInMs(35)
        session.setOutputFadeOutMs(0)
        #expect(session.outputFadeInMs == 35)
        #expect(session.outputFadeOutMs == 0)
        #expect(defaults.object(forKey: StreamSession.outputFadeInMsKey) as? Int == 35)
        #expect(defaults.object(forKey: StreamSession.outputFadeOutMsKey) as? Int == 0)
        #expect(quantap_pcm_output_fade_in_ms_get() == 35)
        #expect(quantap_pcm_output_fade_out_ms_get() == 0)

        session.setOutputFadeInMs(999)
        session.setOutputFadeOutMs(-5)
        #expect(session.outputFadeInMs == 200)
        #expect(session.outputFadeOutMs == 0)
        #expect(defaults.object(forKey: StreamSession.outputFadeInMsKey) as? Int == 200)
        #expect(defaults.object(forKey: StreamSession.outputFadeOutMsKey) as? Int == 0)
        #expect(quantap_pcm_output_fade_in_ms_get() == 200)
        #expect(quantap_pcm_output_fade_out_ms_get() == 0)

        let suiteName = "quantap.test.outputFade.\(UUID().uuidString)"
        let isolated = try #require(UserDefaults(suiteName: suiteName))
        defer { isolated.removePersistentDomain(forName: suiteName) }
        isolated.set(75, forKey: StreamSession.outputFadeInMsKey)
        isolated.set(350, forKey: StreamSession.outputFadeOutMsKey)
        session.restoreOutputFadeDurations(from: isolated)
        #expect(session.outputFadeInMs == 75)
        #expect(session.outputFadeOutMs == 200)
        #expect(quantap_pcm_output_fade_in_ms_get() == 75)
        #expect(quantap_pcm_output_fade_out_ms_get() == 200)
    }
}
