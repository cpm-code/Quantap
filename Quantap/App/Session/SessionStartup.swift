import AppKit
import CoreAudio
import Foundation
import Network
import Observation
import Synchronization

extension StreamSession {
    enum PreviewLayout: Sendable {
        case streaming
        case idle
    }

    func completeHostedStartup() {
        telemetry.tapProbeLogPath = TapProbeLog.shared.fileURL.path
        let warmTask = Task.detached(priority: .utility) { _ = TrackRateStore.shared.warmOpen() }
        teardownBag.replaceTask(warmTask, forKey: "trackRateStoreWarmOpen")
        lan.wireDiscovery(session: self)
        lan.mergeRenderers([])
        wireStartupCallbacksAndRenderer()
        lan.ssdp.start()
        volume.restoreStartupSettings()
        volume.refreshHardwareVolumeSupport()
        volume.applyOutputVolume()
        discoverStartupDevices()
        restoreStartupPreferences()
        analyser.restoreSpectrumMode()
        restoreDSP()
        postControlSession(op: Int32(quantapControlSessionSettings))
        QuantapLogAmount.apply(diagnostics.logAmount)
        QuantapLogComponent.apply(diagnostics.logComponents)
        applyDigTraceBudget()
        playbackEngine.startLifecycleWatchers()
        _ = makeSessionExecutionPlayBindings()
        log(.info, "Quantap ready")
        output.startMonitoring()
        devices.startHardwareDeviceWatcher()
    }

    private func wireStartupCallbacksAndRenderer() {
        installedHostedCallbacks.withLock { $0 = true }
        TapProbeLog.shared.onRaceSummary = { [weak self] _, uiLine in
            Task { @MainActor in
                guard LiveScroll.allowsLayout, let self else { return }
                self.captureModel.formatRaceSummary = uiLine
                self.log(.format, uiLine)
            }
        }
        TapProbeLog.shared.onDiagLine = { [weak self] _, uiLine in
            Task { @MainActor in
                guard LiveScroll.allowsLayout, let self else { return }
                self.log(StreamSession.sessionKind(forDiagLine: uiLine), uiLine, echoOSLog: false)
            }
        }
        coordinator.setOnPlayerInfo { [weak self] info in
            Task { @MainActor in
                guard let session = self else { return }
                session.music.handlePlayerInfo(info)
            }
        }
        LiveScroll.onTrackChangeEnded = { [weak self] in
            self?.music.flushPendingTrackChrome()
        }
        localRenderer.onError = { [weak self] message in
            Task { @MainActor [weak self] in
                guard let self else { return }
                log(.error, message)
                output.noteLocalRendererHopError(message)
            }
        }
        let pcmServer = http
        localRenderer.streamPort = { pcmServer.port }
        localRenderer.onState = { [weak self] message in
            Task { @MainActor [weak self] in
                self?.log(.stream, message)
            }
        }
        do {
            try localRenderer.start()
        } catch {
            log(.error, "Local renderer failed to listen: \(error.localizedDescription)")
        }
        coordinator.setOnPlaybackChange { [weak self] playing in
            Task { @MainActor in
                self?.music.handlePlaybackChange(playing: playing)
            }
        }
    }

    private func discoverStartupDevices() {
        let allDevices = HALMainSignpost.measure("allDevices") { HALAudioDevice.all() }
        devices.applyLoopbackDevices(HALMainSignpost.measure("loopbacks") { HALAudioDevice.loopbacks(from: allDevices) })
        let excluding: AudioObjectID? = devices.selectedLoopbackID == 0 ? nil : devices.selectedLoopbackID
        devices.applyMonitorDevices(HALMainSignpost.measure("monitors") { HALAudioDevice.pickableMonitors(from: allDevices, excluding: excluding) }, handshake: false)
        if AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey)?.isEmpty != false {
            devices.persistSelectedMonitorUID(devices.selectedMonitorID)
        }
        devices.refreshCaptureSources()
        music.watchedMusicPID = (devices.captureSources.first(where: \.isMusic) ?? .music).resolvedPID() ?? 0
    }

    private func restoreStartupPreferences() {
        let defaults = AppSettingsStore.defaults
        defaults.restore(&dsp.always24BitPipe, forKey: StreamSession.always24BitPipeKey)
        defaults.restore(&dsp.always32BitPipe, forKey: StreamSession.always32BitPipeKey)
        if dsp.always24BitPipe, dsp.always32BitPipe {
            dsp.always24BitPipe = false
            defaults.set(false, forKey: StreamSession.always24BitPipeKey)
        }
        StreamSession.purgeRetiredListeningKeys(in: defaults)
        gridHunt.restoreStartupSettings()
        if let stored = defaults.object(forKey: StreamSession.dspOutputBitsKey) as? Int {
            dsp.dspOutputBits = DSPOutputPick.clamped(stored, rendererMax: 32)
        }
        if let stored = defaults.object(forKey: StreamSession.dacPhysicalBitsKey) as? Int {
            devices.dacPhysicalBits = DACWirePick.clamped(stored)
        }
        lan.restoreStartupSettings(isPreview: isPreview)
        http.streamBody = lan.httpStreamBody
        http.wavUnknownLength = lan.httpWAVUnknownLength
        defaults.restore(&tapIOBufferDoublePeriod, forKey: StreamSession.tapIOBufferDoublePeriodKey)
        HALIOPeriod.setDoublePeriod(tapIOBufferDoublePeriod)
        defaults.restore(&useAudioWorkgroup, forKey: StreamSession.useAudioWorkgroupKey)
        HALIOPeriod.setAudioWorkgroup(useAudioWorkgroup)
        defaults.restore(&removeFade, forKey: StreamSession.removeFadeKey)
        quantap_pcm_splice_fade_remove_set(removeFade ? 1 : 0)
        restoreOutputFadeDurations(from: defaults)
        defaults.restore(&allowLossyIntro, forKey: StreamSession.allowLossyIntroKey)
        pushAllowLossyIntro()
        defaults.restore(&diagnostics.tapPCMTraceEnabled, forKey: StreamSession.tapPCMTraceKey)
        defaults.restore(&diagnostics.tapPackTraceEnabled, forKey: StreamSession.tapPackTraceKey)
        defaults.restore(&diagnostics.keepDigTracesWhileLive, forKey: StreamSession.keepDigTracesWhileLiveKey)
        if let stored = AppSettingsStore.defaults.object(forKey: StreamSession.logAmountKey) as? Int {
            diagnostics.logAmount = QuantapLogAmount.parse(stored)
        }
        if let stored = AppSettingsStore.defaults.object(forKey: StreamSession.logComponentsKey) as? Int {
            diagnostics.logComponents = UInt32(truncatingIfNeeded: stored)
        }
        if let stored = AppSettingsStore.defaults.array(forKey: StreamSession.hiddenStageMetersKey) as? [String] {
            hopCards.hiddenStageMeters = Set(stored.compactMap(LiveMeterHop.init(rawValue:)))
        }
        if let stored = AppSettingsStore.defaults.array(forKey: StreamSession.collapsedHopCardsKey) as? [String] {
            hopCards.collapsedHopCards = HopCardSlot.decode(stored)
        }
    }

    nonisolated static func isMusicBundle(_ id: String?) -> Bool {
        AppleMusicBundle.matches(id)
    }

    nonisolated static func purgeRetiredListeningKeys(in defaults: UserDefaults) {
        for key in SettingsManager.retiredListeningKeys {
            defaults.removeObject(forKey: key)
        }
    }
}

/// Writes signal-path JSON for `scripts/e2e-blackhole-music.sh` only when `QUANTAP_E2E_STATUS_PATH` is set.
extension StreamSession {
    #if DEBUG
    /// Test-only override when `QUANTAP_E2E_STATUS_PATH` is unset.
    static var e2eStatusPathOverride: String?
    #endif

    private static let e2eStatusPath: String? = {
        let raw = ProcessInfo.processInfo.environment["QUANTAP_E2E_STATUS_PATH"]?
            .trimmingCharacters(in: .whitespacesAndNewlines)
        guard let raw, !raw.isEmpty else { return nil }
        return raw
    }()

    private static func armedE2EStatusPath() -> String? {
        #if DEBUG
        if let raw = e2eStatusPathOverride?.trimmingCharacters(in: .whitespacesAndNewlines),
           !raw.isEmpty {
            return raw
        }
        #endif
        return e2eStatusPath
    }

    private static let e2eWriteQueue = DispatchQueue(
        label: "com.quantap.e2e-status",
        qos: .utility
    )

    private struct E2EStatusStamp: Equatable {
        // periphery:ignore - E2EStatusStamp dedupe key via synthesized Equatable
        let generation: UInt64
        // periphery:ignore - E2EStatusStamp dedupe key via synthesized Equatable
        let tapOverloads: Int
        // periphery:ignore - E2EStatusStamp dedupe key via synthesized Equatable
        let dacOverloads: Int
        // periphery:ignore - E2EStatusStamp dedupe key via synthesized Equatable
        let renderUnderruns: Int
        // periphery:ignore - E2EStatusStamp dedupe key via synthesized Equatable
        let abnormalStops: Int
        // periphery:ignore - E2EStatusStamp dedupe key via synthesized Equatable
        let tapDrops: Int
    }

    private nonisolated static let e2eLastStamp = Mutex<E2EStatusStamp?>(nil)

    func e2eStatusPayload() -> [String: Any] {
        let snap = signalPathSnapshot
        let health = telemetry.halHealth
        return [
            "streaming": isStreaming,
            "gridPhase": String(describing: gridHuntState),
            "musicPlaying": isSourcePlaying,
            "dspOn": dsp.isUpsamplingEnabled,
            "lockedHz": gridLockedHz,
            "ownsLockRate": GridSession.ownsLockRate(gridHuntState),
            "mixName": devices.loopbackDeviceName,
            "systemOutputIsLoopback": devices.systemOutputIsLoopback,
            "pathHopIds": snap.hopsList.map(\.hopID.rawValue),
            "pathLabels": snap.hopsList.map(\.label),
            "tapOverloads": health.tapOverloads,
            "dacOverloads": health.outputOverloads,
            "renderUnderruns": health.renderUnderruns,
            "abnormalStops": health.abnormalStops,
            "tapDrops": health.droppedIngests,
        ]
    }

    func writeE2EStatusIfArmed() {
        guard let path = StreamSession.armedE2EStatusPath() else { return }
        let health = telemetry.halHealth
        let stamp = E2EStatusStamp(
            generation: signalPathSnapshot.generation,
            tapOverloads: health.tapOverloads,
            dacOverloads: health.outputOverloads,
            renderUnderruns: health.renderUnderruns,
            abnormalStops: health.abnormalStops,
            tapDrops: health.droppedIngests
        )
        let shouldWrite = StreamSession.e2eLastStamp.withLock { last -> Bool in
            guard stamp != last else { return false }
            last = stamp
            return true
        }
        guard shouldWrite else { return }
        var payload = e2eStatusPayload()
        payload["ts"] = QuantapJSON.iso8601String(from: Date())
        guard let data = try? JSONSerialization.data(
            withJSONObject: payload,
            options: [.sortedKeys]
        ) else { return }

        StreamSession.e2eWriteQueue.async {
            let url = URL(fileURLWithPath: path)
            let tmp = url.appendingPathExtension("tmp")
            do {
                try data.write(to: tmp, options: .atomic)
                _ = try FileManager.default.replaceItemAt(url, withItemAt: tmp)
            } catch {
                // First write: destination may not exist yet.
                try? data.write(to: url, options: .atomic)
                try? FileManager.default.removeItem(at: tmp)
            }
        }
    }
}

extension StreamSession {
    static let outputVolumeKey = "outputVolume"
    static let outputVolumeModeKey = "outputVolumeMode"
    static let outputVolumeModeByUIDKey = "outputVolumeModeByUID"
    /// Retired after the 40/60/80/100 cap replaced Allow-louder; kept for startup purge.
    static let outputVolumeAllowAboveSafetyKey = "outputVolumeAllowAboveSafety"
    static let outputVolumeSafetyPercentKey = "outputVolumeSafetyPercent"
    static let unitVolumeDACBumpKey = "unitVolumeDACBump"
    static let outputBalanceKey = "outputBalance"
    static let dacSwitchFadeOut = MixHuntFade.outFrames
    static let lastMusicRateKey = "lastMusicSampleRate"
    static let lastMusicDepthKey = "lastMusicBitDepth"
    static let always24BitPipeKey = "always24BitPipe"
    static let always32BitPipeKey = "always32BitPipe"
    static let useTrackSampleRateHistoryKey = "useTrackSampleRateHistory"
    static let useAlbumBadgeHuntHintKey = "useAlbumBadgeHuntHint"
    static let gridHuntOrderPresetKey = "gridHuntOrderPreset"
    static let gridHuntOrderCustomKey = "gridHuntOrderCustom"
    static let srcClearOutWindowsKey = IOProcAllowance.defaultsKey
    static let dspOutputBitsKey = "dspOutputBits"
    static let dspLimitCeilingDbKey = "dspLimitCeilingDb"
    static let dspISPHeadroomKey = "dspISPHeadroom"
    static let dspLoudnessEnabledKey = "dspLoudnessEnabled"
    static let dspLoudnessRefDbKey = "dspLoudnessRefDb"
    static let dspLoudnessStrengthKey = "dspLoudnessStrength"
    static let replayGainModeKey = "replayGainMode"
    static let replayGainPreventClippingKey = "replayGainPreventClipping"
    static let dsdPCMLowPassKey = "dsdPCMLowPass"
    static let dsdPCMGainKey = "dsdPCMGain"
    static let dsdPCMFilterPhaseKey = "dsdPCMFilterPhase"
    static let dacPhysicalBitsKey = "dacPhysicalBits"
    static let localDACEndpointByUIDKey = "localDACEndpointByUID"
    static let httpStreamBodyKey = "httpStreamBody"
    static let httpWAVUnknownLengthKey = "httpWavUnknownLength"
    static let tapIOBufferDoublePeriodKey = "tapIOBufferDoublePeriod"
    static let useAudioWorkgroupKey = "useAudioWorkgroup"
    static let removeFadeKey = "removeFade"
    nonisolated static let outputFadeMinMs = 0
    nonisolated static let outputFadeMaxMs = 200
    nonisolated static let outputFadeDefaultInMs = 12
    nonisolated static let outputFadeDefaultOutMs = 12
    static let outputFadeInMsKey = "outputFadeInMs"
    static let outputFadeOutMsKey = "outputFadeOutMs"
    static let allowLossyIntroKey = "allowLossyIntro"
    static let tapPCMTraceKey = "tapPCMTraceEnabled"
    static let tapPackTraceKey = "tapPackTraceEnabled"
    static let keepDigTracesWhileLiveKey = "keepDigTracesWhileLive"
    static let logAmountKey = "quantapLogAmount"
    static let logComponentsKey = "quantapLogComponents"
    static let hiddenStageMetersKey = "hiddenStageMeters"
    static let collapsedHopCardsKey = "collapsedHopCards"
    static let spectrumEnableKey = "spectrumEnable"
    static let spectrumWindowKey = "spectrumWindow"
    static let spectrumSlopeKey = "spectrumSlope"
    static let spectrumSmoothingKey = "spectrumSmoothing"
    static let spectrumAveragingKey = "spectrumAveraging"
    static let spectrumChannelKey = "spectrumChannel"
    static let spectrumSecondaryKey = "spectrumSecondary"
    static let spectrumMeteringKey = "spectrumMetering"
    static let spectrumPlotFloorKey = "spectrumPlotFloor"
    static let spectrumZoomKey = "spectrumZoom"
    static let spectrumZoomLoKey = "spectrumZoomLoHz"
    static let spectrumZoomHiKey = "spectrumZoomHiHz"
    static let spectrumLegendKey = "spectrumLegendHidden"
    static let spectrumDeltaLegendKey = "spectrumDeltaLegendHidden"
    static let spectrumDeltaAKey = "spectrumDeltaA"
    static let spectrumDeltaBKey = "spectrumDeltaB"
    static let dspPhaseKey = "dspPhase"
    static let dspPassbandKey = "dspPassband"
    static let dspAllowImagingKey = "dspAllowImaging"
    static let dspSoloDeltaKey = "dspSoloDelta"
    static let dspDitherKey = "dspDither"
    static let dspPrototypeKey = "dspPrototype"
    static let dspPhaseMathKey = "dspPhaseMath"
    static let dspHybridSplitKey = "dspHybridSplit"
    static let dspConvolveKey = "dspConvolve"
    static let upsampleFilterLengthKey = "upsampleFilterLength"
    static let isUpsamplingEnabledKey = "isUpsamplingEnabled"
    static let upsampleMultiplierModeKey = "upsampleMultiplierMode"
    static let dspUserConfigsKey = "dspUserConfigs"
    static let dspToneCurveKey = "dspToneCurve"
    static let dspToneUserConfigsKey = "dspToneUserConfigs"
    static let selectedMonitorUIDKey = "selectedMonitorUID"
    static let dacDoPEnabledByUIDKey = "quantap.dacDoPEnabledByUID"
    static let ignoredUnknownDACUSBWarningUIDsKey = "ignoredUnknownDACUSBWarningUIDs"
    static let unknownDACUSBQuietStartUIDsKey = "unknownDACUSBQuietStartUIDs"
    /// UIDs whose unknown-DAC prompt has been shown once; gates the Don't warn again box.
    static let unknownDACUSBWarningAckedUIDsKey = "unknownDACUSBWarningAckedUIDs"
    static let lanMonitorEnabledKey = "lanMonitorEnabled"
    static let lanAdapterBSDNameKey = "lanAdapterBSDName"
    static let rendererProfilesKey = "rendererProfiles"
    static let outputProfilesKey = "outputProfiles"
    static let activeOutputProfileByEndpointKey = "activeOutputProfileByEndpoint"
    static let bitExactWAVDirectoryKey = "bitExactWAVDirectory"
    static let bitExactLastWAVPathKey = "bitExactLastWAVPath"
    static let lastRemoteRendererProfileKey = "lastLANProfileKey"
}

private extension StreamSession {
    static func sessionKind(forDiagLine line: String) -> SessionEvent.Kind {
        if line.contains("HAL ") || line.hasPrefix("DSP block ") || line.contains("IO stopped abnormally") {
            return .health
        }
        if line.contains("Source grid") || line.contains("Source cadence")
            || line.contains("Source off unit-dyadic") || line.contains("Source window") {
            return .format
        }
        return .info
    }
}
