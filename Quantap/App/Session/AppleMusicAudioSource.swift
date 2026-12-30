import AppKit
import Foundation

@MainActor
final class AppleMusicAudioSource: AudioSource {
    let kind: AudioSourceKind = .appleMusic

    private weak var engine: PlaybackEngine?

    var usesHostPackedPipe: Bool {
        true
    }

    var usesTapCapture: Bool {
        true
    }

    func capturesFromLoopback(in engine: PlaybackEngine) -> Bool {
        engine.session?.devices.captureKind == .loopback
    }

    func isCurrentlyPlaying(in engine: PlaybackEngine) -> Bool {
        engine.session?.music.musicPlaying ?? false
    }

    func syncPlayingChrome(dacChrome: QuantapSourceToSinkDACChrome, in engine: PlaybackEngine) {
        // Music posts playerInfo only on transitions, so fall back to TAP Music IO if launched mid-track.
        let playing = engine.session?.coordinator.chromePlaying(tapMusicIO: dacChrome.musicIO != 0) ?? false
        engine.session?.music.setMusicPlaying(playing)
    }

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
        engine?.session?.gridHuntState == .playing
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
        engine?.session?.output.monitoringStartStatus ?? "Monitoring"
    }

    func activate(in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        if !session.isPreview {
            session.music.watchMusicLifecycle()
            session.music.refreshMusicPlaybackSettings(force: true)
        }
        session.output.ensureAppleMusicCaptureReady()
        session.captureModel.status = session.output.monitoringStartStatus
    }

    func deactivate(in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        let wasLive = session.isStreaming
            || session.output.sourceToSinkLive
            || session.output.sourceToSinkExclusive
            || session.captureModel.tapIOStartArmed
        session.teardownBag.cancelTask(forKey: "appleMusicCapturePrepare")
        session.transitions.cancel(lane: .armTap)
        session.teardownBag.cancelTask(forKey: "selectLoopback")
        session.music.cancelSettingsRefreshTask()
        session.devices.dacRetargetTask?.cancel()
        session.devices.dacRetargetTask = nil
        session.output.listenTransitionTask.cancel()
        session.output.playRemoteHTTPTask.cancel()
        session.transitions.cancelAll()
        session.output.cancelBindTask()
        session.pipeModeTask?.cancel()
        session.pipeModeTask = nil
        session.gridHunt.cancelRunningTasks()
        session.output.setIsStartingStreaming(false)
        session.phase = .monitoring
        if !session.isPreview, wasLive {
            session.postControlSession(op: Int32(quantapControlSessionStop))
        }
        session.setIsStreaming(false)
        session.output.noteStreamingStopped()
        session.output.beginChromeListenStop()
        session.output.resetAppleMusicCapturePrepared()
    }

    func prepareCaptureIfNeeded(in engine: PlaybackEngine) async {
        guard let session = engine.session else { return }
        session.output.markAppleMusicCapturePrepared()
        await session.output.hijackLoopbackAtLaunch()
        await session.captureModel.preflightMicrophoneAccess()
    }

    func watchSourceAvailability(in engine: PlaybackEngine) {
        engine.session?.music.watchMusicLifecycle()
    }

    func startLifecycleWatchers(in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        if session.dsp.isUpsamplingEnabled, let fmt = session.analyser.musicFormatForDSPHop() {
            session.computeAndApplyDSPMultiplier(for: fmt, reconfigure: false)
        }
        watchSourceAvailability(in: engine)
        session.music.refreshMusicPlaybackSettings(force: true)
    }

    func noteAppBecameActive(in engine: PlaybackEngine) {
        engine.session?.music.refreshMusicPlaybackSettings()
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
        guard let session = engine.session else { return }
        let wasUsingDSPSoftVol = session.volume.usesDSPSoftwareVolume
        // Mirror and persist before `applyPipeMode`, which reads `isUpsamplingEnabled` as `sessionOn` and skips writing prefs.
        commitDSPEnableState(dspOn, persist: persist, updateUserChoseOff: false, in: engine)
        if !dspOn, !session.volume.usesHardwareVolume {
            session.volume.applyOutputVolume(allowClientRestart: false)
        }
        if postControlSettings {
            session.postControlSession(op: Int32(quantapControlSessionSettings), dspOn: dspOn)
        }
        let result = session.applyPipeMode(dspOn ? .mixTimesL : .mix, reason: reason, persist: persist)
        if dspOn,
           session.volume.usesDSPSoftwareVolume,
           result.volumePending == 0,
           result.spawn == 0,
           result.blockLog.0 == 0 {
            session.volume.applyOutputVolume(
                allowClientRestart: false,
                alignHoldDelay: !wasUsingDSPSoftVol
            )
        }
    }

    func prepareForDACRetarget(in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        session.applyRememberedMusicChain()
        if session.format.sampleRate >= StreamFormat.minRate {
            session.httpAdoptPackedPipe(session.format)
        }
    }

    func handleDACUnplugRecovery(shouldResume _: Bool, in engine: PlaybackEngine) {
        prepareForDACRetarget(in: engine)
    }

    func applyRendererTransition(reason _: String, shouldArmPlay: Bool, in engine: PlaybackEngine) async {
        guard let session = engine.session else { return }
        session.applyRememberedMusicChain()
        await session.output.armRendererURILoggingFailure(play: shouldArmPlay)
    }

    func noteLocalDACMonitorReleased(in engine: PlaybackEngine) {
        engine.session?.postControlSession(op: Int32(quantapControlSessionSettings))
    }

    func applyDownstreamSettingsChange(
        reason _: String,
        dspOn: Bool?,
        multiplierMode: DSPMultiplierMode?,
        in engine: PlaybackEngine
    ) {
        engine.session?.postControlSession(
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
        guard let session = engine.session else { return }
        session.applyRememberedMusicChain()
        if rebuildPackedPipe {
            session.runPackedPipeRebuildSync(reason: reason, rebuildKernel: rebuildKernel)
        }
        if postControlSettings {
            session.postSourceToSinkControlSettingsIfOwned()
        }
    }

    func applyEndpointCapsReconciled(sessionOnBeforeReconcile: Bool, in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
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
        engine.session?.output.applyListenStatus(dacLive: dacLive)
    }

    func liveStatusLine(sinkName: String, in engine: PlaybackEngine) -> String {
        guard let session = engine.session else { return "Streaming → \(sinkName)" }
        if capturesFromLoopback(in: engine) {
            return "Streaming — Music → \(session.devices.loopbackDeviceName) → \(sinkName)"
        }
        return session.music.musicOutputMuted
            ? "Streaming \(session.format.shortLabel) — Music muted → \(sinkName)"
            : "Streaming \(session.format.shortLabel) → \(sinkName)"
    }

    func isDisplayChromeLive(in engine: PlaybackEngine) -> Bool {
        guard let session = engine.session else { return false }
        if session.isStreaming { return true }
        var openChrome = QuantapSourceToSinkSourceChrome()
        return session.output.copySourceToSinkSourceChrome(&openChrome)
            && (openChrome.tapInstalled != 0 || openChrome.ioArmed != 0 || openChrome.playing != 0)
    }

    func paintSourceChrome(
        in engine: PlaybackEngine,
        anyWindowVisible: Bool?
    ) -> QuantapSourceToSinkSourceChrome? {
        engine.session?.paintAppleMusicTapSourceChrome(anyWindowVisible: anyWindowVisible)
    }

    func firstRunFacts(in engine: PlaybackEngine) -> FirstRunFacts {
        guard let session = engine.session else {
            return FirstRunFacts(
                hasLoopbackDriver: false,
                systemOutputIsLoopback: false,
                mic: CaptureMicrophoneGate.permission(),
                musicRunning: false,
                tccMinted: false,
                tapInstalled: false,
                canStart: false,
                isStreaming: false,
                usesProcessTap: false,
                isPreview: true
            )
        }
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
            usesProcessTap: usesProcessTapCapture(in: engine),
            isPreview: session.isPreview,
            usesLocalDAC: session.usesLocalDAC,
            usesLocalRenderer: session.usesLocalRenderer,
            remoteMode: session.lan.outputMode == .remoteRenderer
        )
    }

    func applySignalPathOverlay(_: inout SignalPathSnapshot, in _: PlaybackEngine) {}
}

extension AppleMusicAudioSource {
    func syncControlSettingsOnNoop(in engine: PlaybackEngine) {
        engine.session?.postSourceToSinkControlSettingsIfOwned()
    }

    func applyMultiplierModeChange(changed: Bool, mode: DSPMultiplierMode, in engine: PlaybackEngine) {
        guard let session = engine.session else { return }
        if changed {
            if let fmt = session.analyser.musicFormatForDSPHop() {
                session.computeAndApplyDSPMultiplier(for: fmt)
            }
            session.applyRememberedMusicChain()
        }
        session.postSourceToSinkControlSettingsIfOwned(forcedMultiplierMode: mode)
    }

    func applyDSPUserConfig(
        plan: QuantapDSPUserConfigPlanOut,
        applied: DSPSettings,
        persistParameters: (QuantapDSPPersistedParameters, Bool) -> Void,
        in engine: PlaybackEngine
    ) {
        guard let session = engine.session else { return }
        var next = applied
        defer { session.postSourceToSinkControlSettingsIfOwned() }
        if plan.enableChanged != 0 {
            next.isUpsamplingEnabled = session.dsp.isUpsamplingEnabled
            session.adoptClampedDSPSettings(next, push: false)
            session.postSourceToSinkControlSettingsIfOwned()
            if plan.isPreview == 0 {
                persistParameters(next.parameters, false)
                session.persistPresetMultiplierMode(next.upsampleMultiplierMode)
            }
        } else {
            session.adoptClampedDSPSettings(next, push: true)
            if plan.configOn != 0 {
                session.applyDSPABSlots()
            }
            if plan.isPreview == 0 {
                persistParameters(next.parameters, true)
                session.persistPresetMultiplierMode(next.upsampleMultiplierMode)
            }
        }
        let logLine = quantapBridgedFixedCString(plan.logLine)
        if !logLine.isEmpty {
            session.log(.format, logLine)
        }
        if let fmt = session.analyser.musicFormatForDSPHop() {
            session.computeAndApplyDSPMultiplier(for: fmt, reconfigure: false)
        }
        session.applyRememberedMusicChain()
        session.output.applyLiveBufferTarget()
        session.analyser.publishDSPDelayVisual()
        if plan.enableChanged != 0 {
            session.applyPipeMode(
                plan.wantOn != 0 ? .mixTimesL : .mix,
                reason: HostPipePerformSwiftPolicy.pipeModeApplyReason(
                    Int32(quantapPipeModeApplyReasonDSPPreset)
                ),
                persist: !session.isPreview
            )
            if plan.wantOn != 0 {
                session.applyDSPABSlots()
            }
            return
        }
        if plan.rebuilds != 0 {
            session.runPackedPipeRebuildSync(reason: "DSP preset", rebuildKernel: true)
        }
        session.syncReplayGainForActiveTrack()
    }

    func restoreAfterDiagnostic(dspChanged: Bool, dspEnabled _: Bool, in engine: PlaybackEngine) async {
        await engine.session?.rebuildPackedPipeNow(
            reason: "Bit tests diagnostic restore",
            rebuildKernel: dspChanged
        )
    }

    func finishLocalDACRetarget(job: UInt64, resume: Bool, reason: String, in engine: PlaybackEngine) async {
        guard let session = engine.session else { return }
        if !resume, !session.enginePlaying {
            session.output.prepareLocalDACSink(format: session.format)
            return
        }
        if session.dsp.isUpsamplingEnabled {
            guard !session.devices.localDACRetargetJobShouldAbort(job) else { return }
        }
        session.output.prepareLocalDACSink(format: session.format)
        let pipe = session.analyser.pipeFormat(for: session.analyser.tapClockFormat())
        guard await session.devices.rebuildPipeIfDACMismatch(pipe, job: job, reason: reason),
              let liveSession = engine.session,
              engine.activeSourceKind == .appleMusic else { return }
        if resume {
            await liveSession.output.startStreaming()
            guard !liveSession.devices.localDACRetargetJobShouldAbort(job),
                  engine.activeSourceKind == .appleMusic else { return }
        }
        guard let postSession = engine.session else { return }
        if postSession.output.serverReady {
            await postSession.output.armRendererURILoggingFailure(play: resume || postSession.enginePlaying)
            guard !postSession.devices.localDACRetargetJobShouldAbort(job),
                  engine.activeSourceKind == .appleMusic else { return }
        }
        await engine.session?.output.reopenLocalDACIfNominalLagsPipe(pipe)
    }

    func localDACLiveLogMessage(reason: String, monitorName: String, in engine: PlaybackEngine) -> String {
        if capturesFromLoopback(in: engine) {
            return "\(reason) — loopback DMR exclusive on \(monitorName)"
        }
        let mute = engine.session?.music.musicOutputMuted == true ? "on" : "off"
        return "\(reason) — DMR exclusive \(monitorName), mute=\(mute)"
    }
}
