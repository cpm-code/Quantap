import AppKit
import Foundation

@MainActor
final class LocalFileAudioSource: AudioSource {
    let kind: AudioSourceKind = .localFiles

    private weak var engine: PlaybackEngine?

    func bind(engine: PlaybackEngine) {
        self.engine = engine
    }

    var isActivePlayback: Bool {
        engine?.session?.localLibrary.isPlaying ?? false
    }

    func isCurrentlyPlaying(in engine: PlaybackEngine) -> Bool {
        guard let lib = engine.session?.localLibrary else { return false }
        return lib.isPlaying && !lib.isPaused
    }

    var sourceFormat: StreamFormat? {
        guard let info = engine?.session?.localLibrary.currentTrack?.info,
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
        guard let track = engine?.session?.localLibrary.currentTrack else { return ("", "") }
        return (track.displayTitle, track.displayArtist)
    }

    var idleStatusLine: String {
        if let track = engine?.session?.localLibrary.currentTrack {
            return loc("Library — \(track.displayTitle)")
        }
        return loc("Open Library (⌘L)")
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

    var supportsReplayGain: Bool {
        true
    }

    var showsSettingsConflictBadge: Bool {
        false
    }

    var usesDirectPlaybackToggle: Bool {
        true
    }

    func activate(in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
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
                    trackKey: track.url.path
                )
            )
            if track.info != nil {
                session.localLibrary.refreshIdlePipeFormatChrome()
            }
            session.captureModel.status = loc("Library — \(title)")
        } else {
            session.captureModel.status = loc("Open Library (⌘L)")
        }
    }

    func deactivate(in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        session.devices.dacRetargetTask?.cancel()
        session.devices.dacRetargetTask = nil
        session.output.armRendererURITask.cancel()
        session.output.playRemoteHTTPTask.cancel()
        session.output.listenTransitionTask.cancel()
        session.transitions.cancelAll()
        session.output.cancelBindTask()
        session.pipeModeTask?.cancel()
        session.pipeModeTask = nil
        session.localLibrary.stop()
        session.localLibrary.deactivateNowPlaying()
    }

    func noteStoppedForDeviceChange(in engine: PlaybackEngine) {
        engine.session?.localLibrary.noteStoppedForDeviceChange()
    }

    func handleDACUnplugRecovery(shouldResume: Bool, in engine: PlaybackEngine) {
        guard let lib = engine.session?.localLibrary else { return }
        if shouldResume, lib.wasPlayingBeforeDeviceChange {
            lib.resumeAfterDeviceChange()
        } else {
            engine.applyDownstreamChange(reason: "DAC unplug recovery")
        }
    }

    func pollStatus(in engine: PlaybackEngine) {
        engine.session?.localLibrary.pollPlaybackStatus()
    }

    func reconfigureForDownstreamChange(in engine: PlaybackEngine) {
        guard let lib = engine.session?.localLibrary else { return }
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
        } else if let lib = engine.session?.localLibrary, !lib.isPlaying {
            lib.refreshIdlePipeFormatChrome()
        }
    }

    func syncDownstreamChrome(
        dspLive: Bool,
        dspChrome: QuantapSourceToSinkDSPChrome,
        anyWindowVisible: Bool?,
        in engine: PlaybackEngine
    ) {
        guard let session = engine.session else { return }
        let attached = session.dsp.isUpsamplingEnabled && dspLive && dspChrome.dspOn != 0 && isActivePlayback
        session.setIfChanged(\.captureModel.signalPathDSPLiveAttached, attached)
        if attached, dspChrome.multiplier > 0 {
            let prev = session.dsp.upsampleMultiplier
            session.dsp.setUpsampleMultiplier(Int(dspChrome.multiplier))
            if (prev > 1) != (session.dsp.upsampleMultiplier > 1) {
                session.volume.syncUnitVolumeDACBump()
            }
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
        engine.session?.localLibrary.isPlaying ?? false
    }

    func paintSourceChrome(
        in _: PlaybackEngine,
        anyWindowVisible _: Bool?
    ) -> QuantapSourceToSinkSourceChrome? {
        nil
    }

    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts {
        guard let session = engine.session else {
            return FirstRunFacts(
                hasLoopbackDriver: true,
                systemOutputIsLoopback: true,
                mic: .granted,
                musicRunning: true,
                tccMinted: true,
                tapInstalled: true,
                canStart: true,
                isStreaming: false,
                usesProcessTap: false,
                isPreview: true
            )
        }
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
        guard let lib = engine.session?.localLibrary else { return }
        let info = lib.currentTrack?.info
        let baseCodec = (info?.codec.isEmpty == false ? info?.codec.uppercased() : nil) ?? "PCM"
        let codec: String = if info?.isDSD == true {
            lib.isDoPActive ? "\(baseCodec) · DoP" : "\(baseCodec) → PCM"
        } else {
            baseCodec
        }
        snapshot.applyLocalLibraryPath(
            playing: lib.isPlaying,
            paused: lib.isPaused,
            codec: codec,
            sampleRate: info?.sampleRate ?? 0,
            bitsPerSample: info?.bitsPerSample ?? 0
        )
        if engine.session?.volume.isDoPSoftwareVolumeLocked == true {
            snapshot.replaceHop(
                .volume,
                detail: "Fixed (DoP)",
                tone: (lib.isPlaying && !lib.isPaused)
                    ? Int32(quantapSignalPathToneGreen)
                    : Int32(quantapSignalPathToneNeutral)
            )
        }
    }

    func sourceCardTitle(in engine: PlaybackEngine) -> String {
        engine.session?.localLibrary.activeCodecLabel ?? "PCM"
    }

    func sourceCardSystemImage(in _: PlaybackEngine) -> String {
        InputSourceMode.localFiles.systemImage
    }

    func sourceStatusLabel(in engine: PlaybackEngine, fallback _: String) -> String {
        guard let lib = engine.session?.localLibrary else { return "Idle" }
        if lib.isPlaying {
            return lib.isPaused ? "Paused" : "Playing"
        }
        return lib.currentTrack == nil ? "Idle" : "Stopped"
    }

    func sourceStatusTone(in engine: PlaybackEngine) -> AudioSourceStatusTone {
        guard let lib = engine.session?.localLibrary else { return .idle }
        if lib.isPlaying {
            return lib.isPaused ? .paused : .active
        }
        return .idle
    }

    func embeddedCoverImage(in engine: PlaybackEngine) -> NSImage? {
        engine.session?.localLibrary.currentCoverImage
    }

    func isLoadingEmbeddedCoverArt(in engine: PlaybackEngine) -> Bool {
        guard let lib = engine.session?.localLibrary else { return false }
        return lib.isLoadingCoverArt || lib.isDecodingCoverArt
    }

    func trackInsightInput(in engine: PlaybackEngine) -> AudioSourceInsightInput {
        guard let session = engine.session else {
            return AudioSourceInsightInput(artist: "", title: "", cardLine: "", album: "", durationMs: 0)
        }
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
        guard let lib = engine.session?.localLibrary else {
            return AudioSourcePrimaryControl(
                title: loc("Play"),
                systemImage: "play.fill",
                isEnabled: false,
                accessibilityLabel: loc("Play Library")
            )
        }
        let playing = lib.isPlaying && !lib.isPaused
        return AudioSourcePrimaryControl(
            title: playing ? loc("Pause") : loc("Play"),
            systemImage: playing ? "pause.fill" : "play.fill",
            isEnabled: !lib.queue.isEmpty,
            accessibilityLabel: playing ? loc("Pause Library") : loc("Play Library")
        )
    }

    func performPrimaryTransport(in engine: PlaybackEngine) {
        engine.session?.localLibrary.togglePlayPause()
    }

    func liveStatusSourceName(in _: PlaybackEngine) -> String {
        loc("Library")
    }

    func stopActivePlaybackIfOwned(in engine: PlaybackEngine) -> Bool {
        guard let lib = engine.session?.localLibrary else { return false }
        lib.stop()
        return true
    }
}

extension LocalFileAudioSource {
    func finishLocalDACRetarget(job _: UInt64, resume: Bool, reason: String, in engine: PlaybackEngine) async {
        guard let lib = engine.session?.localLibrary else { return }
        if resume {
            lib.resumeAfterDeviceChange()
        } else if lib.isPlaying {
            engine.applyDownstreamChange(reason: reason)
        }
    }
}
