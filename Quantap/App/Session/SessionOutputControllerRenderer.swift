import AppKit
import AudioToolbox
import Foundation

enum LocalRendererPlay {
    static func publishesStopped(halLive: Bool) -> Bool {
        !halLive
    }

    static func chromeFollowsStoppedHop(
        dlnaPlaying: Bool,
        hopPlaying: Bool,
        hopPaused: Bool,
        hopTransitioning: Bool = false
    ) -> Bool {
        dlnaPlaying && !hopPlaying && !hopPaused && !hopTransitioning
    }
}

extension SessionOutputController {
    func handshakeRendererCaps() async {
        capsHandshakeGeneration &+= 1
        let gen = capsHandshakeGeneration
        let dacID = session.devices.selectedMonitorID
        let targetMode = session.lan.outputMode
        let targetMonitorOn = session.lan.lanMonitorEnabled
        let targetRendererID = session.lan.selectedRenderer?.id
        let stillValid = {
            !Task.isCancelled &&
                self.capsHandshakeGeneration == gen &&
                self.session.devices.selectedMonitorID == dacID &&
                self.session.lan.outputMode == targetMode &&
                self.session.lan.lanMonitorEnabled == targetMonitorOn &&
                self.session.lan.selectedRenderer?.id == targetRendererID
        }
        if session.usesLocalDAC {
            session.localRenderer.outputDeviceID = dacID
        }
        var dac = RendererCapabilities.unknown
        if session.usesLocalDAC, dacID != 0 {
            dac = await Task.detached(priority: .userInitiated) {
                HALAudioDevice.capabilities(of: dacID)
            }.value
            guard stillValid() else { return }
        }
        session.devices.dacCaps = dac

        var advertised = RendererCapabilities.unknown
        if session.usesRemoteHTTP, let cm = rendererConnectionManagerURL() {
            let sameRenderer = session.lan.remoteCapsRendererID == targetRendererID
            if RendererCapabilities.reusesCachedRemoteCaps(
                sameRenderer: sameRenderer,
                cachedUnknown: session.lan.advertisedRemoteCaps.isUnknown,
                pcmRateOpen: session.lan.advertisedRemoteCaps.pcmRateOpen
            ) {
                advertised = session.lan.advertisedRemoteCaps
            } else {
                do {
                    advertised = try await ConnectionManager.getProtocolInfo(controlURL: cm)
                    guard stillValid() else { return }
                    session.lan.remoteCapsRendererID = targetRendererID
                } catch {
                    guard stillValid(), !(error is CancellationError) else { return }
                    session.log(.stream, "GetProtocolInfo failed: \(error.localizedDescription) — caps unknown, reconcile uses ceiling or profile")
                }
            }
        } else {
            session.lan.remoteCapsRendererID = nil
        }
        guard stillValid() else { return }
        session.lan.advertisedRemoteCaps = advertised
        if let ceiling = session.lan.ceilingForSelectedRemoteRenderer() {
            session.lan.remoteCaps = ceiling.capabilities
        } else {
            session.lan.remoteCaps = advertised
        }

        // One published ceiling: Local DAC ∩ remote when both are armed.
        let ceiling = PipeCeiling.publish(
            remote: session.lan.remoteCaps,
            dac: dac,
            remoteArmed: session.usesRemoteHTTP,
            localDACArmed: session.usesLocalDAC && dacID != 0,
            remoteName: session.lan.selectedRenderer?.name,
            dacName: session.devices.monitorOutputName,
            previousGeneration: session.output.pipeCeiling.generation
        )
        session.output.pipeCeiling = ceiling
        let pipe = ceiling.caps
        session.output.rendererCaps = pipe
        session.output.rendererCapsLabel = pipe.detailLabel
        session.http.sourceCaps = pipe
        session.syncLocalDACEndpointPrefs()
        session.restoreDSPCrossfeedForOutput()
        // Single reconcile after caps: prefs first, then intent transition, then L pick.
        let sessionOnBeforeReconcile = session.dsp.isUpsamplingEnabled
        session.reconcileDSPWithEndpoint()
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
        if httpSinkIdle {
            session.log(.stream, httpSinkIdleReason)
        }
        session.log(.stream, ceiling.publishLine)
        session.log(.stream, "Endpoint \(ceiling.ownerLabel) \(pipe.detailLabel) · Local DAC \(dac.isUnknown ? "—" : dac.detailLabel)")
    }

    func rendererConnectionManagerURL() -> URL? {
        if session.lan.selectedRenderer?.isLocalRenderer == true || session.lan.selectedRenderer == nil {
            return session.localRenderer.connectionManagerURL
        }
        if let cm = session.lan.selectedRenderer?.connectionManagerURL, cm.scheme != "quantap" {
            return cm
        }
        return nil
    }

    func setOutputMode(_ mode: OutputMode) {
        guard mode != session.lan.outputMode else { return }
        session.lan.outputMode = mode
        session.pushLoudnessToLiveDSP()
        switch mode {
        case .localDAC:
            session.lan.selectRenderer(.localDAC)
        case .localRenderer:
            session.lan.selectRenderer(session.localRenderer.device ?? .localRenderer)
        case .remoteRenderer:
            if let stored = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey),
               let match = session.remoteRenderers.last(where: { $0.matchesRemoteProfileKey(stored) }) {
                session.lan.retargetRemoteRendererProfile(fromKey: stored, to: match)
                session.lan.selectRenderer(match)
            } else {
                session.log(
                    .stream,
                    session.remoteRenderers.isEmpty
                        ? "Output → Remote renderer — Find remote renderers"
                        : "Output → Remote renderer — Pick a renderer"
                )
                let previous = session.lan.selectedRenderer
                session.lan.leaveRemoteRendererUnpicked(previous: previous)
            }
        @unknown default:
            break
        }
    }

    /// Safe under hunt hold while SetURI+Play remain gated until lock.
    func ensureMediaServerRunning(format: StreamFormat) async throws {
        try ensureMediaServerNow(format: format)
    }

    func ensureMediaServerNow(format: StreamFormat) throws {
        session.hostPipeCommitScratch.flow.mediaStaged = format
        quantap_pipeline_ensure_media(session.hostPipeCommitCtx())
        session.hostPipeCommitScratch.flow.mediaStaged = nil
        guard session.http.port != 0 else {
            noteSinkFailure("HTTP stream never bound a port")
            throw CaptureError.osStatus("HTTP listen", -1)
        }
        session.output.serverReady = true
    }

    /// Local DAC exclusive starts on Start; hogging at launch snaps Music's mix to 48 kHz off-grid.
    func armRendererURI(play: Bool) async throws {
        try await armRendererURINow(play: play)
    }

    func armRendererURILoggingFailure(play: Bool) async {
        do {
            try await armRendererURI(play: play)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            noteSinkFailure(error.localizedDescription)
            session.log(.error, "Renderer arm failed: \(error.localizedDescription)")
        }
    }

    func armRendererURINow(play: Bool, skipLocalDACStart: Bool = false, skipLiveWait: Bool = false) async throws {
        await joinChromeListenStop()
        session.output.rendererConnected = false
        let packed = session.format.sampleRate >= StreamFormat.minRate ? session.format : session.http.format
        attachOutputRings(format: packed.sampleRate >= StreamFormat.minRate ? packed : session.format)
        if !session.isLocalDACMode {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
            session.output.monitorLive = false
            session.postControlSession(op: Int32(quantapControlSessionSettings))
        }
        guard session.lan.selectedRenderer != nil else {
            session.lan.dlnaStatus = .serverOnly
            session.log(.stream, "No output selected")
            return
        }

        if session.isLocalDACMode {
            if session.devices.selectedMonitorID == 0 {
                session.log(.stream, "No Local DAC — local monitor idle")
            } else {
                session.localRenderer.cancelPull()
                if !skipLocalDACStart, !session.output.hasSourceToSinkDeadline() {
                    startLocalDACPlaybackNow(play: play)
                }
                // Source->Sink owns AUHAL; mark live so Swift does not retry exclusive start.
                let dacChrome = currentSourceToSinkDACChrome()
                if session.output.hasSourceToSinkDeadline() {
                    session.output.rendererConnected = true
                    session.output.monitorLive = play
                } else {
                    session.output.rendererConnected = dacChrome.exclusive != 0
                    session.output.monitorLive = (play ? dacChrome.live : dacChrome.exclusive) != 0
                }
                if !play {
                    if OutputSinkChrome.localDACArmWritesTransportStatus(session.output.listenSnapshot()) {
                        session.lan.dlnaStatus = .selected
                    }
                    let mode = dacChrome.exclusive != 0 ? "exclusive" : "shared"
                    session.log(.stream, "Local DAC \(session.devices.monitorOutputName) — \(mode) at Start")
                } else {
                    _ = skipLiveWait
                    let mode = dacChrome.exclusive != 0 ? "exclusive" : "shared"
                    if OutputSinkChrome.localDACArmWritesTransportStatus(session.output.listenSnapshot()) {
                        session.lan.dlnaStatus = .playing
                    }
                    session.log(.stream, "Local DAC \(mode) \(session.devices.monitorOutputName) from packed ring")
                    session.output.monitorLive = dacChrome.live != 0
                }
            }
        } else {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
            session.output.monitorLive = false
        }

        if session.usesLocalRenderer {
            try await armLocalTestRenderer(play: play)
        }

        if session.usesRemoteHTTP {
            session.lan.streamURL = session.http.lanStreamURL
        }

        if session.usesRemoteHTTP, !httpSinkIdle, play {
            playRemoteHTTPTask.run { [weak self] token in
                guard let self, let session, playRemoteHTTPTask.isCurrent(token) else { return }
                await session.output.playRemoteHTTP()
                guard playRemoteHTTPTask.isCurrent(token) else { return }
                session.output.rendererConnected = session.output.rendererConnected || session.lan.dlnaStatus == .playing
            }
        } else {
            playRemoteHTTPTask.cancel()
            if session.usesRemoteHTTP, httpSinkIdle {
                session.log(.stream, httpSinkIdleReason)
            }
            if !play, !session.usesLocalRenderer {
                await stopHTTPRendererTransport()
            }
        }

        if !session.isLocalDACMode, !session.usesLocalRenderer, !session.usesRemoteHTTP {
            session.lan.dlnaStatus = .serverOnly
        }
    }

    func armLocalTestRenderer(play: Bool) async throws {
        var selected = session.lan.selectedRenderer ?? .localRenderer
        if let device = session.localRenderer.device {
            session.lan.selectedRenderer = device
            selected = device
        }
        let url = session.http.loopbackStreamURL
        guard let url else {
            noteSinkFailure("HTTP stream never bound a port")
            throw CaptureError.osStatus("HTTP listen", -1)
        }
        session.lan.streamURL = url
        session.lan.dlnaFormat = session.http.format
        prepareLocalDACSink(format: session.http.format)
        guard let control = selected.controlURL, control.scheme != "quantap" else {
            noteSinkFailure("no AVTransport control URL", transport: .noControlURL)
            session.log(.stream, "Renderer has no AVTransport control URL")
            return
        }
        // Never SetURI+Play Mix*L chrome while the rate is unproven.
        if GridSession.holdsEgressUntilProven(phase: session.gridHuntState) {
            QuantapLog.mixClock(.general, "local renderer SetURI hunt hold — no SetURI+Play", component: .http)
            session.output.rendererConnected = session.output.sourceToSinkExclusive
            if !play {
                session.lan.dlnaStatus = .selected
                session.output.monitorLive = session.output.sourceToSinkExclusive
            }
            return
        }
        session.lan.dlnaStatus = .settingURI
        session.music.applyDIDLFromKnownTrack()
        try await AVTransport.setURI(
            controlURL: control,
            streamURL: url,
            format: session.http.format,
            body: session.http.streamBody,
            title: session.http.didlTitle,
            artist: session.http.didlArtist
        )
        guard !Task.isCancelled, session.usesLocalRenderer else { return }
        session.output.rendererConnected = session.output.sourceToSinkExclusive
        if !play {
            session.lan.dlnaStatus = .selected
            session.output.monitorLive = session.output.sourceToSinkExclusive
            session.log(.stream, "Local renderer exclusive \(session.devices.monitorOutputName) — HAL/GET idle until Start")
            return
        }
        // SetURI SOAP can outlast a repark.
        guard session.reenterEgressProvenGate(label: "local renderer Play after SetURI") else {
            session.lan.dlnaStatus = .selected
            return
        }
        session.log(.stream, "DMS \(url.absoluteString) — Play on exclusive \(session.devices.monitorOutputName)")
        try await AVTransport.play(controlURL: control)
        guard !Task.isCancelled, session.usesLocalRenderer else { return }
        if !session.output.sourceToSinkLive {
            prepareLocalDACSink(format: session.http.format)
        }
        let mode = session.output.sourceToSinkExclusive ? "exclusive" : "shared"
        session.log(.stream, "Local renderer \(mode) \(session.devices.monitorOutputName) GET \(url.absoluteString)")
        guard session.output.sourceToSinkLive else {
            await session.output.haltLocalRendererAfterHALMiss(
                control: control,
                log: "Renderer Play did not start HAL on \(session.devices.monitorOutputName)"
            )
            return
        }
        let loop = session.output.sourceToSinkControlLoop()
        _ = SourceToSinkControlDoor.bind(loop)
        _ = SourceToSinkControlDoor.resume(loop, Float(session.volume.localDACGain))
        session.volume.applyOutputVolume()
        session.lan.dlnaStatus = .playing
        session.output.monitorLive = true
    }
}

extension SessionOutputController {
    func copySourceToSinkDeadline() -> OpaquePointer? {
        SourceToSinkDeadlineDoor.copyDeadline()
    }

    func hasSourceToSinkDeadline() -> Bool {
        SourceToSinkDeadlineDoor.hasDeadline()
    }

    func copySourceToSinkSourceChrome(_ chrome: inout QuantapSourceToSinkSourceChrome) -> Bool {
        quantap_source_to_sink_copy_source_chrome(&chrome) != 0
    }
}

extension SessionOutputController {
    func commandRendererPlay() async {
        if session.isLocalDACMode {
            if session.usesRemoteHTTP, !httpSinkIdle {
                await playRemoteHTTP()
            }
            return
        }
        guard let selected = session.lan.selectedRenderer else { return }
        if selected.isRemoteRenderer {
            if session.usesRemoteHTTP, !httpSinkIdle {
                await playRemoteHTTP()
            }
            return
        }
        if selected.isLocalRenderer {
            prepareLocalDACSink(format: session.format)
            if session.devices.selectedMonitorID == 0 {
                noteSinkFailure("No Local DAC — pick speakers or the DAC under Local DAC")
                session.log(.error, "No Local DAC — pick speakers or the DAC under Local DAC")
                return
            }
            if session.usesLoopback, session.devices.selectedMonitorID == session.devices.selectedLoopbackID {
                noteSinkFailure("Local DAC cannot play into \(session.devices.loopbackDeviceName)")
                session.log(.error, "Local DAC cannot play into \(session.devices.loopbackDeviceName) — pick another output")
                return
            }
        }
        guard let control = selected.controlURL, control.scheme != "quantap" else {
            noteSinkFailure("no AVTransport control URL", transport: .noControlURL)
            session.log(.stream, "Renderer has no AVTransport control URL")
            return
        }
        // Never AVTransport Play Mix*L while the rate is unproven.
        if GridSession.holdsEgressUntilProven(phase: session.gridHuntState) {
            QuantapLog.mixClock(.general, "renderer Play hunt hold — no AVTransport Play", component: .http)
            return
        }
        do {
            try await AVTransport.play(controlURL: control)
            guard !Task.isCancelled,
                  session.lan.selectedRenderer?.id == selected.id,
                  selected.isLocalRenderer ? session.usesLocalRenderer : session.usesRemoteHTTP else { return }
            if selected.isLocalRenderer {
                if LocalRendererPlay.publishesStopped(halLive: sourceToSinkLive) {
                    await haltLocalRendererAfterHALMiss(
                        control: control,
                        log: "Play SOAP returned but Local DAC HAL is not live"
                    )
                    return
                }
                let mode = sourceToSinkExclusive ? "exclusive" : "shared"
                session.lan.dlnaStatus = .playing
                session.log(.stream, "Local renderer \(mode) \(session.devices.monitorOutputName) via HTTP PCM")
            } else {
                session.lan.dlnaStatus = .playing
            }
        } catch {
            if AVTransport.isCancellationError(error) { return }
            guard session.lan.selectedRenderer?.id == selected.id else { return }
            noteSinkFailure(error.localizedDescription)
            session.log(.error, "AVTransport Play failed: \(error.localizedDescription)")
        }
    }

    private var httpStopControlURL: URL? {
        guard session.usesHTTPOut else { return nil }
        return session.usesLocalRenderer
            ? (session.localRenderer.controlURL ?? session.lan.selectedRenderer?.controlURL)
            : session.lan.selectedRenderer?.controlURL
    }

    func stopHTTPRendererTransport() async {
        await stopHTTPControlURL(httpStopControlURL)
    }

    func stopHTTPRendererTransportNow() {
        guard let control = httpStopControlURL, control.scheme != "quantap" else { return }
        playRemoteHTTPTask.cancel()
        do {
            try AVTransport.stopNow(controlURL: control)
            session.lan.dlnaStatus = .stopped
        } catch {
            if case UPnPSOAP.SOAPError.fault(701) = error {
                session.lan.dlnaStatus = .stopped
                return
            }
            session.log(.stream, "Renderer stop failed: \(error.localizedDescription)")
        }
    }

    func haltLocalRendererAfterHALMiss(control: URL, log: String) async {
        do {
            try await AVTransport.stop(controlURL: control)
        } catch {
            session.log(.error, "AVTransport Stop after a HAL miss failed: \(error.localizedDescription)")
        }
        session.lan.dlnaStatus = .stopped
        monitorLive = false
        session.captureModel.status = OutputSinkChrome.rendererFailedLine(
            "HAL did not start on \(session.devices.monitorOutputName)"
        )
        session.log(.error, log)
    }

    func stopHTTPControlURL(_ control: URL?) async {
        guard let control, control.scheme != "quantap" else { return }
        playRemoteHTTPTask.cancel()
        do {
            try await AVTransport.stop(controlURL: control)
            session.lan.dlnaStatus = .stopped
        } catch {
            if AVTransport.isCancellationError(error) { return }
            if case UPnPSOAP.SOAPError.fault(701) = error {
                session.lan.dlnaStatus = .stopped
                return
            }
            noteSinkFailure(error.localizedDescription)
            session.log(.stream, "Renderer stop failed: \(error.localizedDescription)")
        }
    }

    func playRemoteHTTP() async {
        await joinChromeListenStop()
        if GridSession.holdsEgressUntilProven(phase: session.gridHuntState) {
            QuantapLog.mixClock(.general, "remote SetURI hunt hold — no SetURI+Play", component: .http)
            return
        }
        guard let selected = session.lan.selectedRenderer, selected.isRemoteRenderer else { return }
        guard let control = selected.controlURL, control.scheme != "quantap" else {
            noteSinkFailure("no AVTransport control URL", transport: .noControlURL)
            session.log(.stream, "Renderer has no AVTransport control URL")
            return
        }
        guard let url = session.http.lanStreamURL else {
            noteSinkFailure("HTTP stream never bound a port")
            return
        }
        do {
            session.music.applyDIDLFromKnownTrack()
            do {
                try await AVTransport.stop(controlURL: control)
            } catch {
                if AVTransport.isCancellationError(error) { return }
            }
            guard !Task.isCancelled else { return }
            try await AVTransport.setURI(
                controlURL: control,
                streamURL: url,
                format: session.http.format,
                body: session.http.streamBody,
                title: session.http.didlTitle,
                artist: session.http.didlArtist
            )
            // SetURI SOAP can outlast a repark or Stop, so check cancellation and re-enter the proven gate.
            guard !Task.isCancelled else { return }
            guard session.reenterEgressProvenGate(label: "remote Play after SetURI") else {
                session.lan.dlnaStatus = .selected
                return
            }
            try await AVTransport.play(controlURL: control)
            guard !Task.isCancelled,
                  session.usesRemoteHTTP,
                  session.lan.selectedRenderer?.id == selected.id else { return }
            if !session.isStreaming, !session.enginePlaying {
                try? await AVTransport.stop(controlURL: control)
                session.lan.dlnaStatus = .stopped
                return
            }
            session.lan.dlnaStatus = .playing
            session.log(.stream, "Remote renderer playing \(url.absoluteString)")
        } catch {
            if AVTransport.isCancellationError(error) { return }
            guard session.lan.selectedRenderer?.id == selected.id else { return }
            noteSinkFailure(error.localizedDescription)
            session.log(.error, "Remote Play failed: \(error.localizedDescription)")
        }
    }

    func fillPipelineHTTP(_ out: UnsafeMutablePointer<QuantapPipelineHTTPFacts>) {
        let scratch = session.hostPipeCommitScratch
        let staged = scratch.flow.mediaStaged ?? session.format
        let control = session.lan.selectedRenderer?.controlURL?.absoluteString ?? ""
        let httpSnap = session.http.chromeSnapshot(lanHost: session.lan.cachedLANIPv4)
        let stream = (session.usesRemoteHTTP ? httpSnap.lan : httpSnap.loopback)?.absoluteString ?? ""
        scratch.upnpAV.note(
            controlURL: control,
            streamURL: stream,
            rate: staged.sampleRate,
            bits: Int32(staged.bitDepth),
            channels: Int32(staged.channels),
            wavBody: session.http.streamBody == .wav ? 1 : 0
        )
        out.pointee.port = Int32(session.http.port)
        out.pointee.matches = (session.http.port != 0 && session.http.format.matches(staged)) ? 1 : 0
        out.pointee.httpOut = session.usesHTTPOut ? 1 : 0
        out.pointee.sinkIdle = httpSinkIdle ? 1 : 0
        out.pointee.streaming = session.enginePlaying ? 1 : 0
        out.pointee.needsRearm = session.http.streamNeedsRearm(pcmWaiting: httpPCMWaiting) ? 1 : 0
        out.pointee.localDAC = session.isLocalDACMode ? 1 : 0
        out.pointee.huntPhase = TrackRateRace.sessionPhase(session.gridHuntState)
        out.pointee.av = scratch.upnpAV.raw
        out.pointee.httpServer = session.http.http.serverRaw
    }

    var httpPCMWaiting: Bool {
        session.buffer.ingestHasSignal() || session.buffer.bufferedSeconds > quantap_http_idle_rearm_pcm_cushion_seconds()
    }

    func noteHTTPIdleRearmMusic() {
        let music = session.music.lastMusicFormat
        quantap_http_idle_rearm_note_music(music.sampleRate, Int32(music.bitDepth), Int32(music.channels), music.isFloat ? 1 : 0)
    }

    func refreshHTTPIdleRearmFacts() {
        _ = session.analyser.remoteHTTPIdleFacts(for: session.music.lastMusicFormat)
    }

    func bindHTTPIdleRearmPack() {
        let ring = session.buffer.rawRingPointer()
        session.httpIdleRearmPack = ring
        quantap_http_idle_rearm_bind_pack(ring, session.buffer.ringMeter.map { UnsafeMutableRawPointer($0) })
    }

    nonisolated func unbindHTTPIdleRearmPack(_ ring: UnsafeMutableRawPointer?) {
        guard let ring else { return }
        quantap_http_idle_rearm_unbind_pack(ring)
    }

    func setPlayBindInProgress(_ on: Bool) {
        session.bindInProgress = on
        quantap_http_idle_rearm_note_bind(on ? 1 : 0)
    }

    var tapEgressLeadRate: Double {
        session.buffer.format.sampleRate
    }
}

extension SessionOutputController {
    @discardableResult
    func copySourceToSinkDACChrome(_ chrome: inout QuantapSourceToSinkDACChrome) -> Bool {
        quantap_source_to_sink_copy_dac_chrome(&chrome) != 0
    }

    func currentSourceToSinkDACChrome() -> QuantapSourceToSinkDACChrome {
        var chrome = QuantapSourceToSinkDACChrome()
        _ = copySourceToSinkDACChrome(&chrome)
        return chrome
    }

    func sourceToSinkControlLoop() -> OpaquePointer? {
        SessionExecutionControl.activeLoop.controlLoopRef
    }

    func sourceToSinkClockIntentCtx() -> UnsafeMutableRawPointer {
        session.hostPipeCommitCtx()
    }

    var sourceToSinkLive: Bool {
        currentSourceToSinkDACChrome().live != 0
    }

    var sourceToSinkExclusive: Bool {
        currentSourceToSinkDACChrome().exclusive != 0
    }

    var sourceToSinkDigitallySilent: Bool {
        currentSourceToSinkDACChrome().digitallySilent != 0
    }

    var sourceToSinkHALBusy: Bool {
        currentSourceToSinkDACChrome().halBusy != 0
    }

    var sourceToSinkMusicIO: Bool {
        currentSourceToSinkDACChrome().musicIO != 0
    }

    var sourceToSinkEgressAccepting: Bool {
        currentSourceToSinkDACChrome().egressAccepting != 0
    }

    var sourceToSinkPhysicalHz: Double {
        currentSourceToSinkDACChrome().physicalHz
    }

    var sourceToSinkOutputDeviceID: AudioDeviceID {
        AudioDeviceID(currentSourceToSinkDACChrome().outputDevice)
    }

    func halClientKind(from chrome: QuantapSourceToSinkDACChrome) -> DACHALClientKind {
        if chrome.clientKind == Int32(quantapDACHALClientInteger) {
            return .integer(
                DACIntegerLayout(
                    planar: false,
                    containerBytes: Int(chrome.auClientContainerBytes),
                    bits: Int(chrome.auClientBits),
                    payloadBits: Int(chrome.auClientBits),
                    alignedHigh: chrome.auClientAlignedHigh != 0,
                    channels: 2
                )
            )
        }
        if chrome.clientKind == Int32(quantapDACHALClientFloat32Declined) {
            return .float32Declined
        }
        if chrome.clientKind == Int32(quantapDACHALClientFloat32) {
            return .float32
        }
        return .idle
    }

    func integerDeclineReason(from chrome: QuantapSourceToSinkDACChrome) -> String? {
        guard chrome.integerDeclined != 0 else { return nil }
        let hz = chrome.integerDeclineRateHz >= StreamFormat.minRate
            ? StreamFormat.rateLabel(for: chrome.integerDeclineRateHz)
            : "unknown rate"
        return "integer AUHAL declined at \(hz)"
    }

    var sourceToSinkClientIsInteger: Bool {
        currentSourceToSinkDACChrome().clientKind == Int32(quantapDACHALClientInteger)
    }

    func setSourceToSinkEgressAccepting(_ on: Bool) {
        SourceToSinkDeadlineDoor.setEgressAccepting(on)
    }

    func setSourceToSinkEgressLead(frames: Int) {
        SourceToSinkDeadlineDoor.setEgressLead(frames: frames)
    }

    func logSourceToSinkStatus() {
        var status = QuantapDACStatus()
        guard SourceToSinkDeadlineDoor.copyStatus(&status) else { return }
        if let line = session.sourceToSinkStatusLog.next(status, streaming: session.enginePlaying) {
            QuantapLog.mixClock(.general, line, component: .dac)
        }
    }

    func sourceToSinkToneRate() -> (hz: Double, stale: Bool) {
        var stale: Int32 = 0
        let hz = quantap_source_to_sink_tone_rate(&stale)
        return (hz, stale != 0)
    }

    func stageSourceToSinkTone(_ blob: UnsafePointer<QuantapToneBlob>, rate: Double) {
        quantap_source_to_sink_stage_tone(blob, rate)
    }

    func stageSourceToSinkCompareTone(_ blob: UnsafePointer<QuantapToneBlob>?, rate: Double) {
        quantap_source_to_sink_stage_compare_tone(blob, rate)
    }
}
