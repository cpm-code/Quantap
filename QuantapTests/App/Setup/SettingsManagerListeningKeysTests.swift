@testable import Quantap
import XCTest

@MainActor
final class SettingsManagerListeningKeysTests: XCTestCase {
    func testListeningKeysMatchStreamSessionConstants() {
        let keys: [(String, String)] = [
            (StreamSession.outputVolumeKey, "outputVolume"),
            (StreamSession.outputVolumeAnalogDbKey, "outputVolumeAnalogDb"),
            (StreamSession.outputVolumeModeKey, "outputVolumeMode"),
            (StreamSession.outputVolumeSafetyPercentKey, "outputVolumeSafetyPercent"),
            (StreamSession.outputBalanceKey, "outputBalance"),
            (StreamSession.lastMusicRateKey, "lastMusicSampleRate"),
            (StreamSession.lastMusicDepthKey, "lastMusicBitDepth"),
            (StreamSession.useTrackSampleRateHistoryKey, "useTrackSampleRateHistory"),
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
            XCTAssertEqual(symbol, value)
            XCTAssertTrue(SettingsManager.listeningKeys.contains(symbol), "listeningKeys missing \(value)")
        }
        XCTAssertEqual(StreamSession.outputVolumeAllowAboveSafetyKey, "outputVolumeAllowAboveSafety")
        XCTAssertTrue(SettingsManager.retiredListeningKeys.contains(StreamSession.outputVolumeAllowAboveSafetyKey))
        XCTAssertFalse(SettingsManager.listeningKeys.contains(StreamSession.outputVolumeAllowAboveSafetyKey))
        XCTAssertEqual(StreamSession.localDACEndpointByUIDKey, "localDACEndpointByUID")
        XCTAssertEqual(StreamSession.outputVolumeModeByUIDKey, "outputVolumeModeByUID")
        XCTAssertEqual(StreamSession.selectedMonitorUIDKey, "selectedMonitorUID")
        XCTAssertEqual(StreamSession.rendererProfilesKey, "rendererProfiles")
        XCTAssertEqual(StreamSession.lastRemoteRendererProfileKey, "lastLANProfileKey")
        XCTAssertEqual(SettingsManager.localDACEndpointKey, StreamSession.localDACEndpointByUIDKey)
        XCTAssertEqual(SettingsManager.volumeModeByUIDKey, StreamSession.outputVolumeModeByUIDKey)
        XCTAssertEqual(SettingsManager.selectedMonitorUIDKey, StreamSession.selectedMonitorUIDKey)
        XCTAssertEqual(SettingsManager.rendererProfilesKey, StreamSession.rendererProfilesKey)
        XCTAssertEqual(SettingsManager.lastRemoteRendererProfileKey, StreamSession.lastRemoteRendererProfileKey)
        XCTAssertEqual(Set(SettingsManager.dashboardExpandedKeys()), Set(DashboardPanelID.allCases.map(\.storageKey)))
    }
}
