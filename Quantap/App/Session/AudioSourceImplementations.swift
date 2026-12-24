import AppKit
import Foundation

@MainActor
final class AppleMusicAudioSource: AudioSource {
    let kind: AudioSourceKind = .appleMusic

    private weak var engine: PlaybackEngine?

    func bind(engine: PlaybackEngine) {
        self.engine = engine
    }

    var isActivePlayback: Bool {
        guard let session = engine?.session else { return false }
        return session.isStreaming
    }

    var sourceFormat: StreamFormat? {
        guard let session = engine?.session else { return nil }
        if case .ready(let locked) = session.analyser.lockedMusicSeed() {
            return locked
        }
        if session.devices.tapSampleRate >= StreamFormat.minRate {
            return StreamFormat(
                sampleRate: session.devices.tapSampleRate,
                bitDepth: session.music.lastMusicFormat.bitDepth,
                channels: session.music.lastMusicFormat.channels
            )
        }
        return session.music.lastMusicFormat
    }

    var isRateProven: Bool {
        engine?.session.gridHuntState == .playing
    }

    var didlMetadata: (title: String, artist: String) {
        guard let session = engine?.session else { return ("", "") }
        if let track = session.music.track, !track.name.isEmpty || !track.artist.isEmpty {
            return (track.name, track.artist)
        }
        let raw = session.music.musicTrackTitle
        guard !raw.isEmpty else { return ("", "") }
        let parts = raw.split(separator: " — ", maxSplits: 1).map(String.init)
        if parts.count == 2 {
            return (parts[1], parts[0])
        }
        return (raw, "")
    }

    var idleStatusLine: String {
        engine?.session.output.monitoringStartStatus ?? "Monitoring"
    }

    func activate(in engine: PlaybackEngine) {
        let session = engine.session!
        if !session.isPreview {
            session.music.watchMusicLifecycle()
            session.music.refreshMusicPlaybackSettings(force: true)
        }
        session.output.ensureAppleMusicCaptureReady()
        session.captureModel.status = session.output.monitoringStartStatus
    }

    func deactivate(in engine: PlaybackEngine) {
        let session = engine.session!
        session.teardownBag.cancelTask(forKey: "appleMusicCapturePrepare")
        session.output.resetAppleMusicCapturePrepared()
    }

    func prepareCaptureIfNeeded(in engine: PlaybackEngine) async {
        let session = engine.session!
        session.output.markAppleMusicCapturePrepared()
        await session.output.hijackLoopbackAtLaunch()
        await session.captureModel.preflightMicrophoneAccess()
    }

    func watchSourceAvailability(in engine: PlaybackEngine) {
        engine.session.music.watchMusicLifecycle()
    }

    func startLifecycleWatchers(in engine: PlaybackEngine) {
        let session = engine.session!
        if session.dsp.isUpsamplingEnabled, let fmt = session.analyser.musicFormatForDSPHop() {
            session.computeAndApplyDSPMultiplier(for: fmt, reconfigure: false)
        }
        watchSourceAvailability(in: engine)
        session.music.refreshMusicPlaybackSettings(force: true)
    }

    func noteAppBecameActive(in engine: PlaybackEngine) {
        engine.session.music.refreshMusicPlaybackSettings()
    }

    func readyLogMessage(in _: PlaybackEngine) -> String {
        "Outputs ready — Music monitoring active, Start opens ingest"
    }

    func pollStatus(in _: PlaybackEngine) {}

    func reconfigureForDownstreamChange(in _: PlaybackEngine) {}

    func applyPipeModeChange(
        dspOn: Bool,
        reason: String,
        persist: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    ) {
        let session = engine.session!
        if postControlSettings {
            session.postControlSession(op: Int32(quantapControlSessionSettings), dspOn: dspOn)
        }
        session.applyPipeMode(dspOn ? .mixTimesL : .mix, reason: reason, persist: persist)
    }

    func applyDownstreamSettingsChange(
        reason _: String,
        dspOn: Bool?,
        multiplierMode: DSPMultiplierMode?,
        in engine: PlaybackEngine
    ) {
        engine.session.postControlSession(
            op: Int32(quantapControlSessionSettings),
            dspOn: dspOn,
            multiplierMode: multiplierMode
        )
    }

    func syncFormatChain(
        reason: String,
        rebuildPackedPipe: Bool,
        rebuildKernel: Bool,
        postControlSettings: Bool,
        in engine: PlaybackEngine
    ) {
        let session = engine.session!
        session.applyRememberedMusicChain()
        if rebuildPackedPipe {
            session.runPackedPipeRebuildSync(reason: reason, rebuildKernel: rebuildKernel)
        }
        if postControlSettings {
            session.postSourceToSinkControlSettingsIfOwned()
        }
    }

    func applyEndpointCapsReconciled(sessionOnBeforeReconcile: Bool, in engine: PlaybackEngine) {
        let session = engine.session!
        if session.dsp.isUpsamplingEnabled {
            let reconfigure = quantap_dsp_cold_should_reconfigure_after_reconcile(
                sessionOnBeforeReconcile ? 1 : 0,
                session.dsp.isUpsamplingEnabled ? 1 : 0
            ) != 0
            session.computeAndApplyDSPMultiplier(for: session.analyser.tapClockFormat(), reconfigure: reconfigure)
            // Control resolves Auto L from mode + dacMaxRateHz; same-L Source->Sink skips DSP rebuild.
            session.postControlSession(op: Int32(quantapControlSessionSettings))
        } else if !session.usesLocalDAC {
            session.postControlSession(op: Int32(quantapControlSessionSettings))
        }
    }

    func applyOpeningLiveStatus(dacLive: Bool, in engine: PlaybackEngine) {
        engine.session.output.applyListenStatus(dacLive: dacLive)
    }

    func liveStatusLine(sinkName: String, in engine: PlaybackEngine) -> String {
        let session = engine.session!
        return session.music.musicOutputMuted
            ? "Streaming \(session.format.shortLabel) — Music muted → \(sinkName)"
            : "Streaming \(session.format.shortLabel) → \(sinkName)"
    }

    func isDisplayChromeLive(in engine: PlaybackEngine) -> Bool {
        let session = engine.session!
        if session.isStreaming { return true }
        var openChrome = QuantapSourceToSinkSourceChrome()
        return session.output.copySourceToSinkSourceChrome(&openChrome)
            && (openChrome.tapInstalled != 0 || openChrome.ioArmed != 0 || openChrome.playing != 0)
    }

    func isPlaying(in engine: PlaybackEngine, dacChrome: QuantapSourceToSinkDACChrome) -> Bool {
        // Music posts playerInfo only on transitions, so fall back to TAP Music IO if launched mid-track.
        engine.session.coordinator.chromePlaying(tapMusicIO: dacChrome.musicIO != 0)
    }

    func paintSourceChrome(
        in engine: PlaybackEngine,
        anyWindowVisible: Bool?
    ) -> QuantapSourceToSinkSourceChrome? {
        engine.session.paintAppleMusicTapSourceChrome(anyWindowVisible: anyWindowVisible)
    }

    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts {
        let session = engine.session!
        let music = session.devices.captureSources.first(where: \.isMusic) ?? .music
        return FirstRunFacts(
            hasLoopbackDriver: session.devices.loopbackDevices.contains(where: \.isLoopbackDriver),
            systemOutputIsLoopback: session.devices.systemOutputIsLoopback,
            mic: CaptureMicrophoneGate.permission(),
            musicRunning: music.resolvedPID() != nil,
            tccMinted: session.captureModel.tapTCCClientMinted,
            tapInstalled: session.captureModel.isTapAllowed,
            canStart: session.output.canStartTap,
            isStreaming: session.isStreaming,
            usesProcessTap: !session.usesLoopback,
            isPreview: session.isPreview,
            usesLocalDAC: session.usesLocalDAC,
            usesLocalRenderer: session.usesLocalRenderer,
            remoteMode: session.lan.outputMode == .remoteRenderer
        )
    }

    func applySignalPathOverlay(_: inout SignalPathSnapshot, in _: PlaybackEngine) {}
}

@MainActor
final class LocalFileAudioSource: AudioSource {
    let kind: AudioSourceKind = .localFiles

    private weak var engine: PlaybackEngine?

    func bind(engine: PlaybackEngine) {
        self.engine = engine
    }

    var isActivePlayback: Bool {
        engine?.session.localLibrary.isPlaying ?? false
    }

    var sourceFormat: StreamFormat? {
        guard let info = engine?.session.localLibrary.currentTrack?.info,
              info.sampleRate >= StreamFormat.minRate else {
            return nil
        }
        return StreamFormat(
            sampleRate: info.sampleRate,
            bitDepth: info.bitsPerSample,
            channels: info.channels,
            isFloat: false
        )
    }

    var isRateProven: Bool {
        true
    }

    var didlMetadata: (title: String, artist: String) {
        guard let track = engine?.session.localLibrary.currentTrack else { return ("", "") }
        return (track.displayTitle, track.displayArtist)
    }

    var idleStatusLine: String {
        if let track = engine?.session.localLibrary.currentTrack {
            return "Library — \(track.displayTitle)"
        }
        return "Open Library (⌘L)"
    }

    var usesDirectSourceCard: Bool {
        true
    }

    var showsLocalTransportAccessory: Bool {
        true
    }

    var usesEmbeddedCoverArt: Bool {
        true
    }

    var showsSettingsConflictBadge: Bool {
        false
    }

    var usesDirectPlaybackToggle: Bool {
        true
    }

    func activate(in engine: PlaybackEngine) {
        let session = engine.session!
        if !session.isPreview {
            session.localLibrary.activateNowPlaying()
        }
        if let track = session.localLibrary.currentTrack {
            let artist = track.displayArtist
            let title = track.displayTitle
            let cardLine = artist.isEmpty ? title : "\(artist) — \(title)"
            engine.publishTrackMetadata(
                AudioSourceMetadata(
                    title: cardLine,
                    album: track.displayAlbum,
                    artist: artist,
                    trackKey: track.url.path,
                    codecLabel: session.localLibrary.activeCodecLabel
                ),
                playing: session.localLibrary.isPlaying && !session.localLibrary.isPaused
            )
            if track.info != nil {
                session.localLibrary.refreshIdlePipeFormatChrome()
            }
            session.captureModel.status = "Library — \(title)"
        } else {
            session.captureModel.status = "Open Library (⌘L)"
        }
    }

    func deactivate(in engine: PlaybackEngine) {
        engine.session.localLibrary.stop()
        engine.session.localLibrary.deactivateNowPlaying()
    }

    func pollStatus(in engine: PlaybackEngine) {
        engine.session.localLibrary.pollPlaybackStatus()
    }

    func reconfigureForDownstreamChange(in engine: PlaybackEngine) {
        let lib = engine.session.localLibrary
        if lib.isPlaying {
            lib.reconfigureActivePlaybackIfNeeded()
        } else {
            lib.refreshIdlePipeFormatChrome()
        }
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
        } else if !engine.session.localLibrary.isPlaying {
            engine.session.localLibrary.refreshIdlePipeFormatChrome()
        }
    }

    func syncDownstreamChrome(
        dspLive: Bool,
        dspChrome: QuantapSourceToSinkDSPChrome,
        anyWindowVisible: Bool?,
        in engine: PlaybackEngine
    ) {
        let session = engine.session!
        let attached = session.dsp.isUpsamplingEnabled && dspLive && dspChrome.dspOn != 0 && isActivePlayback
        session.setIfChanged(\.captureModel.signalPathDSPLiveAttached, attached)
        if attached, dspChrome.multiplier > 0 {
            session.setIfChanged(\.dsp.upsampleMultiplier, Int(dspChrome.multiplier))
        }
        session.analyser.syncMeterPump(
            displayLive: isActivePlayback,
            anyWindowVisible: anyWindowVisible
        )
    }

    func handleControlSession(op: Int32, in engine: PlaybackEngine) -> Bool {
        if op == Int32(quantapControlSessionSettings) {
            reconfigureForDownstreamChange(in: engine)
        } else if op == Int32(quantapControlSessionStop) {
            _ = stopActivePlaybackIfOwned(in: engine)
        }
        return true
    }

    func isDisplayChromeLive(in engine: PlaybackEngine) -> Bool {
        engine.session.localLibrary.isPlaying
    }

    func isPlaying(in engine: PlaybackEngine, dacChrome _: QuantapSourceToSinkDACChrome) -> Bool {
        let lib = engine.session.localLibrary
        return lib.isPlaying && !lib.isPaused
    }

    func paintSourceChrome(
        in _: PlaybackEngine,
        anyWindowVisible _: Bool?
    ) -> QuantapSourceToSinkSourceChrome? {
        nil
    }

    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts {
        let session = engine.session!
        return FirstRunFacts(
            hasLoopbackDriver: true,
            systemOutputIsLoopback: true,
            mic: .granted,
            musicRunning: true,
            tccMinted: true,
            tapInstalled: true,
            canStart: true,
            isStreaming: session.localLibrary.isPlaying,
            usesProcessTap: false,
            isPreview: session.isPreview,
            usesLocalDAC: session.usesLocalDAC,
            usesLocalRenderer: session.usesLocalRenderer,
            remoteMode: session.lan.outputMode == .remoteRenderer
        )
    }

    func applySignalPathOverlay(_ snapshot: inout SignalPathSnapshot, in engine: PlaybackEngine) {
        let lib = engine.session.localLibrary
        let info = lib.currentTrack?.info
        let codec = (info?.codec.isEmpty == false ? info?.codec.uppercased() : nil) ?? "PCM"
        snapshot.applyLocalLibraryPath(
            playing: lib.isPlaying,
            paused: lib.isPaused,
            codec: codec,
            sampleRate: info?.sampleRate ?? 0,
            bitsPerSample: info?.bitsPerSample ?? 0
        )
    }

    func sourceCardTitle(in engine: PlaybackEngine) -> String {
        engine.session.localLibrary.activeCodecLabel
    }

    func sourceCardSystemImage(in _: PlaybackEngine) -> String {
        InputSourceMode.localFiles.systemImage
    }

    func sourceStatusLabel(in engine: PlaybackEngine, fallback _: String) -> String {
        let lib = engine.session.localLibrary
        if lib.isPlaying {
            return lib.isPaused ? "Paused" : "Playing"
        }
        return lib.currentTrack == nil ? "Idle" : "Stopped"
    }

    func sourceStatusTone(in engine: PlaybackEngine) -> AudioSourceStatusTone {
        let lib = engine.session.localLibrary
        if lib.isPlaying {
            return lib.isPaused ? .paused : .active
        }
        return .idle
    }

    func embeddedCoverImage(in engine: PlaybackEngine) -> NSImage? {
        engine.session.localLibrary.currentCoverImage
    }

    func trackInsightInput(in engine: PlaybackEngine) -> AudioSourceInsightInput {
        let session = engine.session!
        if let track = session.localLibrary.currentTrack {
            return AudioSourceInsightInput(
                artist: track.displayArtist,
                title: track.displayTitle,
                cardLine: session.musicCardTrackName,
                album: track.displayAlbum,
                durationMs: Int((session.localLibrary.durationSeconds * 1_000).rounded())
            )
        }
        return AudioSourceInsightInput(
            artist: "",
            title: "",
            cardLine: session.musicCardTrackName,
            album: session.music.musicAlbumName,
            durationMs: 0
        )
    }

    func primaryTransportControl(in engine: PlaybackEngine) -> AudioSourcePrimaryControl {
        let lib = engine.session.localLibrary
        let playing = lib.isPlaying && !lib.isPaused
        return AudioSourcePrimaryControl(
            title: playing ? "Pause" : "Play",
            systemImage: playing ? "pause.fill" : "play.fill",
            isEnabled: !lib.queue.isEmpty,
            isStopAction: false,
            accessibilityLabel: playing ? "Pause Library" : "Play Library"
        )
    }

    func performPrimaryTransport(in engine: PlaybackEngine) {
        engine.session.localLibrary.togglePlayPause()
    }

    func liveStatusSourceName(in _: PlaybackEngine) -> String {
        "Library"
    }

    func stopActivePlaybackIfOwned(in engine: PlaybackEngine) -> Bool {
        engine.session.localLibrary.stop()
        return true
    }
}

@MainActor
final class SyntheticTestAudioSource: AudioSource {
    let kind: AudioSourceKind = .syntheticTest

    private weak var engine: PlaybackEngine?
    private(set) var running = false
    private(set) var syntheticFormat: StreamFormat?

    func bind(engine: PlaybackEngine) {
        self.engine = engine
    }

    var isActivePlayback: Bool {
        running
    }

    var sourceFormat: StreamFormat? {
        syntheticFormat ?? engine?.session.format
    }

    var isRateProven: Bool {
        true
    }

    var didlMetadata: (title: String, artist: String) {
        let label = engine?.session.diagnostics.bitExactDiagnosticSourceLabel ?? ""
        return (label, "")
    }

    func setSyntheticFormat(sampleRate: Double, bitDepth: Int = 24, channels: Int = 2) {
        guard sampleRate >= StreamFormat.minRate else {
            syntheticFormat = nil
            return
        }
        syntheticFormat = StreamFormat(sampleRate: sampleRate, bitDepth: bitDepth, channels: channels, isFloat: false)
    }

    var idleStatusLine: String {
        "Bit-exact synthetic test"
    }

    func activate(in _: PlaybackEngine) {
        running = true
    }

    func deactivate(in engine: PlaybackEngine) {
        running = false
        syntheticFormat = nil
        if !engine.session.isPreview {
            SourceToSinkDeadlineDoor.endSyntheticTap()
        }
    }

    func pollStatus(in _: PlaybackEngine) {}

    func reconfigureForDownstreamChange(in _: PlaybackEngine) {}

    func isDisplayChromeLive(in _: PlaybackEngine) -> Bool {
        running
    }

    func isPlaying(in _: PlaybackEngine, dacChrome _: QuantapSourceToSinkDACChrome) -> Bool {
        running
    }

    func paintSourceChrome(
        in engine: PlaybackEngine,
        anyWindowVisible: Bool?
    ) -> QuantapSourceToSinkSourceChrome? {
        engine.session.paintAppleMusicTapSourceChrome(anyWindowVisible: anyWindowVisible)
    }

    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts {
        engine.appleMusicSource.firstRunFacts(in: engine)
    }

    func applySignalPathOverlay(_: inout SignalPathSnapshot, in _: PlaybackEngine) {}
}
