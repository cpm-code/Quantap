import AppKit
import CoreAudio
import Foundation
import Network
import Observation
import UniformTypeIdentifiers

extension StreamSession {
    func setIfChanged<T: Equatable>(_ key: ReferenceWritableKeyPath<StreamSession, T>, _ value: T) {
        if self[keyPath: key] != value {
            self[keyPath: key] = value
        }
    }

    func publishDeviceChromeFromHAL(dacChrome: QuantapSourceToSinkDACChrome? = nil) {
        let monitorID: AudioObjectID = {
            if let dacChrome, dacChrome.outputDevice != 0 {
                return AudioObjectID(dacChrome.outputDevice)
            }
            var chrome = QuantapSourceToSinkDACChrome()
            if dacChrome == nil, self.output.copySourceToSinkDACChrome(&chrome), chrome.outputDevice != 0 {
                return AudioObjectID(chrome.outputDevice)
            }
            return devices.selectedMonitorID
        }()
        if let dev = devices.monitorDevices.first(where: { $0.id == monitorID })
            ?? devices.monitorDevices.first(where: { $0.id == devices.selectedMonitorID }) {
            setIfChanged(\.devices.monitorOutputName, dev.displayName)
        }
        if devices.selectedLoopbackID != 0,
           let loop = devices.loopbackDevices.first(where: { $0.id == devices.selectedLoopbackID }) {
            setIfChanged(\.devices.loopbackDeviceName, loop.name)
        }
    }

    func syncCaptureUI(paintSource: Bool = true, dacChrome: QuantapSourceToSinkDACChrome? = nil) {
        if !TapProbeLog.shared.pcmTraceEnabled {
            setIfChanged(\.telemetry.tapSampleDump, "")
        }
        applyDigTraceBudget()
        if telemetry.tapProbeLogPath.isEmpty {
            telemetry.tapProbeLogPath = TapProbeLog.shared.fileURL.path
        }
        publishDeviceChromeFromHAL(dacChrome: dacChrome)
        if paintSource {
            paintSourceToSinkSourceChrome()
        }
        if let cleared = TapLifecycleStartChrome.statusAfterMintProgress(
            current: captureModel.status,
            tccMinted: captureModel.tapTCCClientMinted,
            ioStartArmed: captureModel.tapIOStartArmed,
            isStreaming: isStreaming,
            canStart: output.canStartTap,
            rendererName: output.outputSinkName
        ) {
            setIfChanged(\.captureModel.status, cleared)
        }
        latchFirstRunChecklistIfComplete()
        writeE2EStatusIfArmed()
    }

    func log(_ kind: SessionEvent.Kind, _ message: String, echoOSLog: Bool = true) {
        let amount = QuantapLogPolicy.sessionAmount(error: kind == .error, health: kind == .health)
        let level: QuantapLogOSLevel = switch kind {
        case .error: .error
        case .health: .warning
        case .format: .notice
        case .info, .stream: .info
        }
        if echoOSLog {
            QuantapLog.write(amount, .session, level, message)
        }
        // Record DAC errors in tap-probe.log before the LiveScroll layout guard can drop the UI event.
        if let note = DACProbeNote.body(kind: kind, message: message) {
            TapProbeLog.shared.logDACError(note)
        }
        guard QuantapLog.allows(amount), LiveScroll.allowsLayout else { return }
        diagnostics.events = NewestFirstLog.prepend(
            SessionEvent(date: Date(), kind: kind, message: message),
            onto: diagnostics.events,
            cap: DashboardReserve.sessionEventCap
        )
    }

    static func displayTrackKey(_ key: String?) -> String? {
        guard let key, !key.isEmpty else { return nil }
        return key.replacingOccurrences(of: "\u{1e}", with: " — ")
    }

    func revealTapProbeLog() {
        let url = TapProbeLog.shared.fileURL
        if !FileManager.default.fileExists(atPath: url.path) {
            TapProbeLog.shared.beginSession(note: "opened from UI")
        }
        NSWorkspace.shared.activateFileViewerSelecting([url])
    }

    @discardableResult
    func applySettingsManager(
        _ action: SettingsManagerAction,
        uid: String = "",
        profileKey: String = ""
    ) -> SettingsManagerResult {
        if isPreview { return .noop(action) }
        let resolvedUID = uid.isEmpty ? devices.monitorUID(for: devices.selectedMonitorID) : uid
        let resolvedProfile = profileKey.isEmpty
            ? (lan.selectedRenderer?.isRemoteRenderer == true ? lan.selectedRenderer?.profileKey ?? "" : "")
            : profileKey
        let hasTrackIdentity = gridHunt.trackIdentity != nil
        let plan = SettingsManager.settingsPlan(
            action: action,
            uid: resolvedUID,
            profileKey: resolvedProfile,
            hasTrackIdentity: hasTrackIdentity
        )
        let result = SettingsManager.apply(
            action,
            uid: resolvedUID,
            profileKey: resolvedProfile,
            trackIdentity: gridHunt.trackIdentity,
            defaults: AppSettingsStore.defaults,
            trackRateStore: TrackRateStore.shared,
            plan: plan
        )
        let effects = plan.sessionEffects
        if effects & Int32(quantapSettingsManagerSessionReloadListeningDefaults) != 0 {
            reloadListeningDefaultsFromStore()
        }
        if effects & Int32(quantapSettingsManagerSessionLoadRendererProfiles) != 0 {
            lan.loadRendererProfiles()
        }
        if effects & Int32(quantapSettingsManagerSessionClearGridHuntPendingLock) != 0 {
            // Drop buffered lock Hz so a later notify flush cannot re-seed the DB.
            gridHunt.clearPendingLock()
        }
        if action == .forgetLocalDAC || action == .forgetAllLocalDACs
            || action == .forgetRemoteRenderer || action == .forgetAllRemoteRenderers {
            loadOutputProfiles()
        }
        if action == .forgetLocalDAC || action == .forgetAllLocalDACs {
            devices.setDoPEnabledByDACUID(
                DoPStore.load(from: AppSettingsStore.defaults.data(forKey: DoPStore.defaultsKey))
            )
            if localLibrary.isPlaying {
                localLibrary.reconfigureActivePlaybackIfNeeded()
                localLibrary.syncPreArmedNext()
            } else if playbackEngine.activeSource.usesDirectSourceCard {
                localLibrary.refreshIdlePipeFormatChrome()
            }
        }
        log(.info, "Settings \(SettingsManager.title(for: action)) mutate=\(result.didMutate)")
        return result
    }

    func setTapIOBufferDoublePeriod(_ on: Bool) {
        guard tapIOBufferDoublePeriod != on else { return }
        tapIOBufferDoublePeriod = on
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.tapIOBufferDoublePeriodKey)
        }
        HALIOPeriod.setDoublePeriod(on)
    }

    func setUseAudioWorkgroup(_ on: Bool) {
        guard useAudioWorkgroup != on else { return }
        useAudioWorkgroup = on
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.useAudioWorkgroupKey)
        }
        HALIOPeriod.setAudioWorkgroup(on)
    }

    func setRemoveFade(_ on: Bool) {
        guard removeFade != on else { return }
        removeFade = on
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.removeFadeKey)
        }
        quantap_pcm_splice_fade_remove_set(on ? 1 : 0)
    }

    nonisolated static func clampedOutputFadeMs(_ ms: Int) -> Int {
        min(max(ms, outputFadeMinMs), outputFadeMaxMs)
    }

    func pushOutputFadeInMs() {
        quantap_pcm_output_fade_in_ms_set(Int32(outputFadeInMs))
    }

    func pushOutputFadeOutMs() {
        quantap_pcm_output_fade_out_ms_set(Int32(outputFadeOutMs))
    }

    func restoreOutputFadeDurations(from defaults: UserDefaults) {
        if let stored = defaults.object(forKey: StreamSession.outputFadeInMsKey) as? Int {
            outputFadeInMs = StreamSession.clampedOutputFadeMs(stored)
        } else {
            outputFadeInMs = StreamSession.outputFadeDefaultInMs
        }
        pushOutputFadeInMs()
        if let stored = defaults.object(forKey: StreamSession.outputFadeOutMsKey) as? Int {
            outputFadeOutMs = StreamSession.clampedOutputFadeMs(stored)
        } else {
            outputFadeOutMs = StreamSession.outputFadeDefaultOutMs
        }
        pushOutputFadeOutMs()
    }

    func setOutputFadeInMs(_ ms: Int) {
        let clamped = StreamSession.clampedOutputFadeMs(ms)
        guard outputFadeInMs != clamped else { return }
        outputFadeInMs = clamped
        if !isPreview {
            AppSettingsStore.defaults.set(clamped, forKey: StreamSession.outputFadeInMsKey)
        }
        pushOutputFadeInMs()
    }

    func setOutputFadeOutMs(_ ms: Int) {
        let clamped = StreamSession.clampedOutputFadeMs(ms)
        guard outputFadeOutMs != clamped else { return }
        outputFadeOutMs = clamped
        if !isPreview {
            AppSettingsStore.defaults.set(clamped, forKey: StreamSession.outputFadeOutMsKey)
        }
        pushOutputFadeOutMs()
    }

    var lossyIntroActivityActive: Bool {
        quantap_grid_hunt_lossy_intro_active() != 0
    }

    func pushAllowLossyIntro() {
        quantap_grid_hunt_allow_lossy_intro_set(allowLossyIntro ? 1 : 0)
    }

    func setAllowLossyIntro(_ on: Bool) {
        guard allowLossyIntro != on else { return }
        allowLossyIntro = on
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.allowLossyIntroKey)
        }
        pushAllowLossyIntro()
    }

    func setUseTrackSampleRateHistory(_ on: Bool) {
        guard gridHunt.useTrackSampleRateHistory != on else { return }
        gridHunt.useTrackSampleRateHistory = on
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.useTrackSampleRateHistoryKey)
        }
        if !on {
            // Drop pending flush + trusted seed so history-off cannot re-seed.
            gridHunt.clearHistorySeedAndPendingLock()
            let next = CaptureChrome.RateOrigin.afterHistoryEnabled(sourceRateOrigin, historyEnabled: false)
            if sourceRateOrigin != next {
                sourceRateOrigin = next
            }
        }
        log(
            .info,
            on
                ? "Track sample-rate history on (seed/write quantap.sqlite)"
                : "Track sample-rate history off (cold park like empty DB)"
        )
    }

    func setUseAlbumBadgeHuntHint(_ on: Bool) {
        guard gridHunt.useAlbumBadgeHuntHint != on else { return }
        gridHunt.useAlbumBadgeHuntHint = on
        if !isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.useAlbumBadgeHuntHintKey)
        }
        gridHunt.refreshAlbumBadgeHuntHint()
        log(
            .info,
            on
                ? "Album-page badge hunt hint on"
                : "Album-page badge hunt hint off (hunt unchanged)"
        )
    }

    func setGridHuntOrderPreset(_ preset: GridHuntOrderPreset) {
        guard gridHunt.applyPreset(preset, persist: !isPreview) else { return }
        log(.info, "Grid hunt order preset \(preset.rawValue) → \(GridHuntOrder.label(for: GridSession.huntRates))")
    }

    func setGridHuntOrderCustomOrder(_ order: [GridHuntRate]) {
        guard gridHunt.applyCustomOrder(order, persist: !isPreview) else { return }
        log(.info, "Grid hunt walk custom → \(GridHuntOrder.label(for: order))")
    }

    func resetGridHuntOrderToProduction() {
        guard gridHunt.resetOrderToProduction(persist: !isPreview) else { return }
        log(.info, "Grid hunt order reset to production → \(GridHuntOrder.label(for: GridSession.huntRates))")
    }

    /// Refreshes the unread egress lead because pre-roll hold frames scale with the scrub allowance.
    func setIOProcAllowance(hz: Double, dial: IOProcDial, count: Int) {
        guard gridHunt.setIOProcAllowance(hz: hz, dial: dial, count: count, persist: !isPreview) else { return }
        output.refreshTapEgressLead()
    }

    func reloadListeningDefaultsFromStore() {
        let previousBody = http.streamBody
        let previousUnknownLength = http.wavUnknownLength
        dsp.always24BitPipe = false
        dsp.always32BitPipe = false
        dsp.dspISPHeadroom = false
        gridHunt.resetListeningDefaults()
        output.refreshTapEgressLead()
        dsp.dspOutputBits = .follow
        devices.dacPhysicalBits = .follow
        lan.httpStreamBody = .default
        lan.httpWAVUnknownLength = false
        lan.setLANMonitorEnabledState(true)
        lan.selectedLANAdapterName = ""
        diagnostics.tapPCMTraceEnabled = false
        diagnostics.tapPackTraceEnabled = false
        diagnostics.keepDigTracesWhileLive = false
        tapIOBufferDoublePeriod = true
        HALIOPeriod.setDoublePeriod(true)
        useAudioWorkgroup = true
        HALIOPeriod.setAudioWorkgroup(true)
        removeFade = true
        quantap_pcm_splice_fade_remove_set(1)
        outputFadeInMs = StreamSession.outputFadeDefaultInMs
        pushOutputFadeInMs()
        outputFadeOutMs = StreamSession.outputFadeDefaultOutMs
        pushOutputFadeOutMs()
        allowLossyIntro = false
        pushAllowLossyIntro()
        applyDigTraceBudget()
        diagnostics.logAmount = .general
        QuantapLogAmount.apply(diagnostics.logAmount)
        diagnostics.logComponents = 0
        QuantapLogComponent.apply(0)
        hopCards.hiddenStageMeters = SessionHopCardModel.defaultHiddenStageMeters
        hopCards.collapsedHopCards = []
        hopCards.overflowHiddenHopCards = []
        volume.outputVolumeSafetyPercent = HALDeviceVolume.safetyPercent
        volume.outputVolume = HALDeviceVolume.defaultScalar
        volume.outputBalance = 0
        volume.unitVolumeDACBumpEnabled = UnitVolumeDACBump.defaultEnabled
        volume.outputMuted = false
        let wasUsingDSPSoftVol = volume.usesDSPSoftwareVolume
        analyser.restoreSpectrumMode()
        restoreDSP(applyBoundProfile: false)
        let deferSoftwareGainRaise = localLibrary.isPlaying
            && volume.usesDSPSoftwareVolume
            && (localLibrary.pendingDeferredVolumeSync || localLibrary.activeConfig?.dspOn == false)
        if deferSoftwareGainRaise {
            localLibrary.pendingDeferredVolumeSync = true
            volume.applyPanAndPublishDecibels()
        } else {
            localLibrary.pendingDeferredVolumeSync = false
            volume.applyOutputVolume(
                allowClientRestart: true,
                alignHoldDelay: !wasUsingDSPSoftVol && volume.usesDSPSoftwareVolume
            )
        }
        syncReplayGainForActiveTrack()
        resetToneAndABForDefaultsReload()
        if localLibrary.isPlaying {
            localLibrary.reconfigureActivePlaybackIfNeeded()
            localLibrary.syncPreArmedNext()
        } else if playbackEngine.activeSource.usesDirectSourceCard {
            localLibrary.refreshIdlePipeFormatChrome()
        }
        // Last-format hunt/remembered is not a rate origin; Source shows File, DB, or Discovered.
        music.musicRateOrigin = .remembered
        music.clearConfirmedMusicBits()
        http.streamBody = lan.httpStreamBody
        http.wavUnknownLength = lan.httpWAVUnknownLength
        LANAddress.preferredBSDName = nil
        lan.refreshLANAdapters()
        lan.retargetLANOnAdapter()
        if !isPreview, usesHTTPOut,
           previousBody != http.streamBody || previousUnknownLength != http.wavUnknownLength {
            output.scheduleArmRendererURI()
        }
        AppSettingsStore.shared.resetPanelOrder()
        diagnostics.bitExactLastWAVURL = nil
    }
}

enum DACProbeNote {
    static func body(kind: SessionEvent.Kind, message: String) -> String? {
        guard kind == .error, isDAC(message) else { return nil }
        return "dac-error reason=\(oneLine(message))"
    }

    private static func isDAC(_ message: String) -> Bool {
        if message.contains("DAC") { return true }
        if message.contains("did not take exclusive") { return true }
        if message.contains("did not start HAL") { return true }
        return false
    }

    private static func oneLine(_ message: String) -> String {
        message
            .replacingOccurrences(of: "\r\n", with: " ")
            .replacingOccurrences(of: "\n", with: " ")
            .replacingOccurrences(of: "\r", with: " ")
    }
}

extension StreamSession {
    func tapPackPathLiveForDigBudget() -> Bool {
        TapIORunningWait.isLive(
            armed: captureModel.tapIOStartArmed,
            tapPresent: captureModel.tapIOStartArmed
        )
    }

    func applyDigTraceBudget() {
        applyDigTraceEffective(demote: digTraceShouldDemote())
    }

    func digTraceShouldDemote() -> Bool {
        TapProbeLog.digShouldDemote(
            logAmount: diagnostics.logAmount,
            packTraceArmed: diagnostics.tapPackTraceEnabled,
            pcmTraceArmed: diagnostics.tapPCMTraceEnabled,
            tapPackPathLive: tapPackPathLiveForDigBudget(),
            keepDigWhileLive: diagnostics.keepDigTracesWhileLive
        )
    }

    func applyDigTraceEffective(demote: Bool) {
        _ = TapProbeLog.shared.applyDigEffective(
            packTrace: diagnostics.tapPackTraceEnabled && !demote,
            pcmTrace: diagnostics.tapPCMTraceEnabled && !demote
        )
    }

    func handleSystemDidWake() {
        guard !isPreview else { return }
        analyser.screensAsleep = false
        devices.scheduleHardwareDeviceRefresh()
        let wasStreaming = isStreaming || playbackEngine.activeSource.isActivePlayback
        if wasStreaming {
            if !restoreSessionAfterSleep() {
                setIsStreaming(false)
                phase = .monitoring
                output.noteStreamingStopped()
                log(.stream, OutputSinkChrome.sleepStoppedLine)
            }
            captureModel.status = OutputSinkChrome.sleepStoppedLine
        }
        lan.handleSystemDidWake()
        analyser.syncMeterPump()
        analyser.refreshSessionChrome()
    }

    @discardableResult
    func restoreSessionAfterSleep() -> Bool {
        guard isStreaming || playbackEngine.activeSource.isActivePlayback else { return false }
        let stoppedOwned = playbackEngine.stopActivePlaybackIfOwned()
        setIsStreaming(false)
        phase = .monitoring
        if !stoppedOwned {
            postControlSession(op: Int32(quantapControlSessionStop))
        }
        output.beginChromeListenStop()
        captureModel.status = OutputSinkChrome.sleepStoppedLine
        log(.stream, OutputSinkChrome.sleepStoppedLine)
        return true
    }
}
