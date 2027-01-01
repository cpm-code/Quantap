import AppKit
import Foundation

enum AudioSourceKind: String, CaseIterable, Identifiable, Sendable {
    case appleMusic
    case localFiles
    case syntheticTest

    var id: String {
        rawValue
    }

    var supportsOffGridMeasurement: Bool {
        self == .appleMusic
    }

    var usesMixerRateFeedback: Bool {
        self == .appleMusic
    }
}

extension InputSourceMode {
    var audioSourceKind: AudioSourceKind {
        switch self {
        case .appleMusic: .appleMusic
        case .localFiles: .localFiles
        }
    }
}

struct AudioSourceMetadata: Equatable, Sendable {
    var title: String = ""
    var album: String = ""
    var trackKey: String?
}

enum AudioSourceStatusTone: Equatable, Sendable {
    case fallback
    case active
    case paused
    case idle
}

struct AudioSourceInsightInput: Equatable, Sendable {
    let artist: String
    let title: String
    let cardLine: String
    let album: String
    let durationMs: Int
}

struct AudioSourcePrimaryControl: Equatable, Sendable {
    let title: String
    let systemImage: String
    let isEnabled: Bool
    let accessibilityLabel: String
}

struct AudioSourceCardRow: Equatable, Sendable {
    var label: String
    var value: String
}

struct AudioSourceCardPresentation: Equatable, Sendable {
    var formatText: String
    var rows: [AudioSourceCardRow]
    var extraBadge: String?
    var extraBadgeHelp: String?
    var statusHelp: String?
    var hoverTitle: String
    var hoverBody: String
}

@MainActor
protocol AudioSource: AnyObject {
    var kind: AudioSourceKind { get }
    var supportsOffGridMeasurement: Bool { get }
    var usesMixerRateFeedback: Bool { get }
    var usesHostPackedPipe: Bool { get }
    var usesTapCapture: Bool { get }
    var sourceFormat: StreamFormat? { get }
    var isRateProven: Bool { get }
    var didlMetadata: (title: String, artist: String) { get }
    var isActivePlayback: Bool { get }
    var idleStatusLine: String { get }
    var usesDirectSourceCard: Bool { get }
    var showsLocalTransportAccessory: Bool { get }
    var usesEmbeddedCoverArt: Bool { get }
    var usesAppIconCoverArt: Bool { get }
    var supportsReplayGain: Bool { get }
    var showsSettingsConflictBadge: Bool { get }
    var usesDirectPlaybackToggle: Bool { get }

    func capturesFromLoopback(in engine: PlaybackEngine) -> Bool
    func usesProcessTapCapture(in engine: PlaybackEngine) -> Bool
    func isCurrentlyPlaying(in engine: PlaybackEngine) -> Bool
    func syncPlayingChrome(dacChrome: QuantapSourceToSinkDACChrome, in engine: PlaybackEngine)
    func activate(in engine: PlaybackEngine)
    func deactivate(in engine: PlaybackEngine)
    func prepareCaptureIfNeeded(in engine: PlaybackEngine) async
    func startLifecycleWatchers(in engine: PlaybackEngine)
    func noteAppBecameActive(in engine: PlaybackEngine)
    func readyLogMessage(in engine: PlaybackEngine) -> String
    func noteStoppedForDeviceChange(in engine: PlaybackEngine)
    func prepareForDACRetarget(in engine: PlaybackEngine)
    func handleDACUnplugRecovery(shouldResume: Bool, in engine: PlaybackEngine)
    func finishLocalDACRetarget(job: UInt64, resume: Bool, reason: String, in engine: PlaybackEngine) async
    func applyRendererTransition(reason: String, shouldArmPlay: Bool, in engine: PlaybackEngine) async
    func noteLocalDACMonitorReleased(in engine: PlaybackEngine)
    func pollStatus(in engine: PlaybackEngine)
    func reconfigureForDownstreamChange(in engine: PlaybackEngine)
    func syncControlSettingsOnNoop(in engine: PlaybackEngine)
    func applyMultiplierModeChange(changed: Bool, mode: DSPMultiplierMode, in engine: PlaybackEngine)
    func applyDSPUserConfig(
        plan: QuantapDSPUserConfigPlanOut,
        applied: DSPSettings,
        persistParameters: (QuantapDSPPersistedParameters, Bool) -> Void,
        in engine: PlaybackEngine
    )
    func restoreAfterDiagnostic(dspChanged: Bool, dspEnabled: Bool, in engine: PlaybackEngine) async
    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    )
    func applyDownstreamSettingsChange(
        reason: String,
        dspOn: Bool?,
        multiplierMode: DSPMultiplierMode?,
        in engine: PlaybackEngine
    )
    func syncFormatChain(
        reason: String,
        rebuildPackedPipe: Bool,
        rebuildKernel: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    )
    func applyEndpointCapsReconciled(sessionOnBeforeReconcile: Bool, in engine: PlaybackEngine)
    func syncDownstreamChrome(
        dspLive: Bool,
        dspChrome: QuantapSourceToSinkDSPChrome,
        anyWindowVisible: Bool?,
        in engine: PlaybackEngine
    )
    func applyOpeningLiveStatus(dacLive: Bool, in engine: PlaybackEngine)
    func handleControlSession(op: Int32, in engine: PlaybackEngine) -> Bool
    func liveStatusLine(sinkName: String, in engine: PlaybackEngine) -> String
    func localDACLiveLogMessage(reason: String, monitorName: String, in engine: PlaybackEngine) -> String
    func waitingStatusLine(sinkName: String, in engine: PlaybackEngine) -> String
    func isDisplayChromeLive(in engine: PlaybackEngine) -> Bool
    func paintSourceChrome(
        in engine: PlaybackEngine,
        anyWindowVisible: Bool?
    ) -> QuantapSourceToSinkSourceChrome?
    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts
    func applySignalPathOverlay(_ snapshot: inout SignalPathSnapshot, in engine: PlaybackEngine)
    func sourceCardTitle(in engine: PlaybackEngine) -> String
    func sourceCardSystemImage(in engine: PlaybackEngine) -> String
    func sourceCardPresentation(in engine: PlaybackEngine) -> AudioSourceCardPresentation?
    func sourceStatusLabel(in engine: PlaybackEngine, fallback: String) -> String
    func sourceStatusTone(in engine: PlaybackEngine) -> AudioSourceStatusTone
    func embeddedCoverImage(in engine: PlaybackEngine) -> NSImage?
    func isLoadingEmbeddedCoverArt(in engine: PlaybackEngine) -> Bool
    func trackInsightInput(in engine: PlaybackEngine) -> AudioSourceInsightInput
    func primaryTransportControl(in engine: PlaybackEngine) -> AudioSourcePrimaryControl
    func performPrimaryTransport(in engine: PlaybackEngine)
    func liveStatusSourceName(in engine: PlaybackEngine) -> String
    func stopActivePlaybackIfOwned(in engine: PlaybackEngine) -> Bool
}

extension AudioSource {
    var supportsOffGridMeasurement: Bool {
        kind.supportsOffGridMeasurement
    }

    var usesMixerRateFeedback: Bool {
        kind.usesMixerRateFeedback
    }

    var usesHostPackedPipe: Bool {
        false
    }

    var usesTapCapture: Bool {
        false
    }

    func capturesFromLoopback(in _: PlaybackEngine) -> Bool {
        false
    }

    func usesProcessTapCapture(in engine: PlaybackEngine) -> Bool {
        usesTapCapture && !capturesFromLoopback(in: engine)
    }

    func syncPlayingChrome(dacChrome _: QuantapSourceToSinkDACChrome, in _: PlaybackEngine) {}

    var usesDirectSourceCard: Bool {
        false
    }

    var showsLocalTransportAccessory: Bool {
        false
    }

    var usesEmbeddedCoverArt: Bool {
        false
    }

    var usesAppIconCoverArt: Bool {
        false
    }

    var supportsReplayGain: Bool {
        false
    }

    var showsSettingsConflictBadge: Bool {
        true
    }

    var usesDirectPlaybackToggle: Bool {
        false
    }

    func sourceCardTitle(in engine: PlaybackEngine) -> String {
        engine.session?.captureSourceName ?? ""
    }

    func sourceCardSystemImage(in _: PlaybackEngine) -> String {
        DashboardSymbol.music
    }

    func sourceCardPresentation(in _: PlaybackEngine) -> AudioSourceCardPresentation? {
        nil
    }

    func sourceStatusLabel(in _: PlaybackEngine, fallback: String) -> String {
        fallback
    }

    func sourceStatusTone(in _: PlaybackEngine) -> AudioSourceStatusTone {
        .fallback
    }

    func embeddedCoverImage(in _: PlaybackEngine) -> NSImage? {
        nil
    }

    func isLoadingEmbeddedCoverArt(in _: PlaybackEngine) -> Bool {
        false
    }

    func trackInsightInput(in engine: PlaybackEngine) -> AudioSourceInsightInput {
        guard let session = engine.session else {
            return AudioSourceInsightInput(artist: "", title: "", cardLine: "", album: "", durationMs: 0)
        }
        return AudioSourceInsightInput(
            artist: session.music.track?.artist ?? "",
            title: session.music.track?.name ?? "",
            cardLine: session.musicCardTrackName,
            album: session.music.musicAlbumName,
            durationMs: session.music.lastTrackDurationMs
        )
    }

    func primaryTransportControl(in engine: PlaybackEngine) -> AudioSourcePrimaryControl {
        guard let session = engine.session else {
            let title = ListenButtonTitle.title(streaming: false)
            return AudioSourcePrimaryControl(
                title: title,
                systemImage: DashboardSymbol.start,
                isEnabled: false,
                accessibilityLabel: title
            )
        }
        let title = ListenButtonTitle.title(streaming: session.isStreaming)
        return AudioSourcePrimaryControl(
            title: title,
            systemImage: session.isStreaming ? DashboardSymbol.stop : DashboardSymbol.start,
            isEnabled: session.isStreaming || session.output.isStartingStreaming || session.output.canStartTap,
            accessibilityLabel: title
        )
    }

    func performPrimaryTransport(in engine: PlaybackEngine) {
        engine.session?.output.toggleStreaming()
    }

    func liveStatusSourceName(in engine: PlaybackEngine) -> String {
        engine.session?.captureSourceName ?? ""
    }

    func stopActivePlaybackIfOwned(in _: PlaybackEngine) -> Bool {
        false
    }

    func prepareCaptureIfNeeded(in _: PlaybackEngine) async {}

    func startLifecycleWatchers(in _: PlaybackEngine) {}

    func noteAppBecameActive(in _: PlaybackEngine) {}

    func readyLogMessage(in engine: PlaybackEngine) -> String {
        "Outputs ready — \(liveStatusSourceName(in: engine)) ready"
    }

    func commitDSPEnableState(_ dspOn: Bool, persist: Bool, updateUserChoseOff: Bool, in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        session.dsp.setIsUpsamplingEnabled(dspOn)
        if !dspOn {
            session.captureModel.signalPathDSPLiveAttached = false
            if session.dspAB.abArmed || session.dspAB.lastStagedCompareIntent != nil {
                session.applyDSPABSlots()
            }
        }
        if persist, !session.isPreview {
            AppSettingsStore.defaults.set(dspOn, forKey: StreamSession.isUpsamplingEnabledKey)
            if DSPEnablePersist.mayWriteEnabled(fromAutoClamp: false) {
                session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: dspOn))
            }
        }
        if updateUserChoseOff {
            session.dsp.dspUserChoseOff = !dspOn
            if dspOn {
                session.dsp.dspAutoOffNotice = nil
            }
        }
    }

    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool,
        postControlSettings _: Bool,
        in engine: PlaybackEngine
    ) {
        commitDSPEnableState(dspOn, persist: persist, updateUserChoseOff: true, in: engine)
        applyDownstreamSettingsChange(reason: reason, dspOn: dspOn, multiplierMode: nil, in: engine)
    }

    func noteStoppedForDeviceChange(in _: PlaybackEngine) {}

    func prepareForDACRetarget(in _: PlaybackEngine) {}

    func handleDACUnplugRecovery(shouldResume _: Bool, in engine: PlaybackEngine) {
        engine.applyDownstreamChange(reason: "DAC unplug recovery")
    }

    func finishLocalDACRetarget(job _: UInt64, resume _: Bool, reason _: String, in _: PlaybackEngine) async {}

    func syncControlSettingsOnNoop(in _: PlaybackEngine) {}

    func applyRendererTransition(reason: String, shouldArmPlay: Bool, in engine: PlaybackEngine) async {
        engine.applyDownstreamChange(reason: reason)
        if !isActivePlayback {
            await engine.session?.output.armRendererURILoggingFailure(play: shouldArmPlay)
        }
    }

    func noteLocalDACMonitorReleased(in _: PlaybackEngine) {}

    func applyDownstreamSettingsChange(
        reason _: String,
        dspOn: Bool?,
        multiplierMode _: DSPMultiplierMode?,
        in engine: PlaybackEngine
    ) {
        guard let session = engine.session else { return }
        let effectiveDSPOn = dspOn ?? session.dsp.isUpsamplingEnabled
        session.pipeModeTask?.cancel()
        session.pipeMode = effectiveDSPOn ? .mixTimesLReady : .mixReady
        session.stageSourceToSinkControlDSPIfOwned(dspOn: effectiveDSPOn)
        // Defer raising DAC pcmGain to 1.0 when enabling DSP on live software-volume playback
        // until bridge.reconfigure fades out and drains the unattenuated DSP-OFF egress ring.
        let deferSoftwareGainRaise = session.localLibrary.isPlaying
            && effectiveDSPOn
            && session.volume.usesDSPSoftwareVolume
        if !deferSoftwareGainRaise {
            session.localLibrary.pendingDeferredVolumeSync = false
            session.volume.applyOutputVolume(allowClientRestart: false)
        } else {
            session.localLibrary.pendingDeferredVolumeSync = true
            session.volume.applyPanAndPublishDecibels()
        }
        reconfigureForDownstreamChange(in: engine)
    }

    func syncFormatChain(
        reason: String,
        rebuildPackedPipe: Bool,
        rebuildKernel _: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    ) {
        if rebuildPackedPipe || postControlSettings {
            applyDownstreamSettingsChange(reason: reason, dspOn: nil, multiplierMode: nil, in: engine)
        }
    }

    func applyEndpointCapsReconciled(sessionOnBeforeReconcile _: Bool, in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        if session.dsp.isUpsamplingEnabled || !session.usesLocalDAC {
            engine.applyDownstreamChange(reason: "endpoint caps")
        }
    }

    func syncDownstreamChrome(
        dspLive _: Bool,
        dspChrome _: QuantapSourceToSinkDSPChrome,
        anyWindowVisible _: Bool?,
        in _: PlaybackEngine
    ) {}

    func applyOpeningLiveStatus(dacLive _: Bool, in _: PlaybackEngine) {}

    func handleControlSession(op _: Int32, in _: PlaybackEngine) -> Bool {
        false
    }

    func liveStatusLine(sinkName: String, in engine: PlaybackEngine) -> String {
        "Streaming — \(liveStatusSourceName(in: engine)) → \(sinkName)"
    }

    func localDACLiveLogMessage(reason: String, monitorName _: String, in engine: PlaybackEngine) -> String {
        "\(reason) — DMR started for \(liveStatusSourceName(in: engine))"
    }

    func waitingStatusLine(sinkName: String, in engine: PlaybackEngine) -> String {
        OutputSinkChrome.waitingLine(
            sinkName: sinkName,
            musicSource: usesTapCapture,
            captureSourceName: engine.session?.captureSourceName ?? ""
        )
    }

    func applyMultiplierModeChange(changed: Bool, mode: DSPMultiplierMode, in engine: PlaybackEngine) {
        guard changed, let session = engine.session else { return }
        let cfg = engine.resolveFilePlaybackConfig(
            forSampleRate: sourceFormat?.sampleRate,
            codec: session.localLibrary.currentTrack?.info?.codec
        )
        let prev = session.dsp.upsampleMultiplier
        session.dsp.setUpsampleMultiplier(Int(cfg.multiplier))
        if (prev > 1) != (session.dsp.upsampleMultiplier > 1) {
            session.volume.syncUnitVolumeDACBump()
        }
        session.adoptDSPLastStage(multiplier: Int(cfg.multiplier))
        session.analyser.publishDSPDelayVisual()
        session.syncDSPABCompareAfterLiveChange()
        engine.applyDownstreamChange(reason: "multiplier mode", multiplierMode: mode)
    }

    func applyDSPUserConfig(
        plan: QuantapDSPUserConfigPlanOut,
        applied: DSPSettings,
        persistParameters: (QuantapDSPPersistedParameters, Bool) -> Void,
        in engine: PlaybackEngine
    ) {
        guard let session = engine.session else { return }
        var next = applied
        next.isUpsamplingEnabled = plan.enableChanged != 0 ? (plan.wantOn != 0) : session.dsp.isUpsamplingEnabled
        session.adoptClampedDSPSettings(next, push: false)
        if !next.isUpsamplingEnabled {
            session.captureModel.signalPathDSPLiveAttached = false
        }
        if plan.isPreview == 0 {
            persistParameters(next.parameters, true)
            session.persistPresetMultiplierMode(next.upsampleMultiplierMode)
            if plan.enableChanged != 0 {
                AppSettingsStore.defaults.set(next.isUpsamplingEnabled, forKey: StreamSession.isUpsamplingEnabledKey)
                session.persistLocalDACEndpointPrefs(LocalDACEndpointRecord(dspEnabled: next.isUpsamplingEnabled))
            }
        }
        let logLine = quantapBridgedFixedCString(plan.logLine)
        if !logLine.isEmpty {
            session.log(.format, logLine)
        }
        let cfg = engine.resolveFilePlaybackConfig(
            forSampleRate: sourceFormat?.sampleRate,
            codec: session.localLibrary.currentTrack?.info?.codec
        )
        let prev = session.dsp.upsampleMultiplier
        session.dsp.setUpsampleMultiplier(Int(cfg.multiplier))
        if (prev > 1) != (session.dsp.upsampleMultiplier > 1) {
            session.volume.syncUnitVolumeDACBump()
        }
        session.adoptDSPLastStage(multiplier: Int(cfg.multiplier))
        if next.isUpsamplingEnabled {
            session.syncDSPABCompareAfterLiveChange()
        }
        session.output.applyLiveBufferTarget()
        session.analyser.publishDSPDelayVisual()
        engine.applyDownstreamChange(reason: "DSP preset", dspOn: next.isUpsamplingEnabled)
        session.syncReplayGainForActiveTrack()
    }

    func restoreAfterDiagnostic(dspChanged: Bool, dspEnabled: Bool, in engine: PlaybackEngine) async {
        if !dspChanged {
            engine.applyDownstreamChange(reason: "diagnostic restore", dspOn: dspEnabled)
        }
    }
}
