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
}
