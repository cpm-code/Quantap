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
    @discardableResult
    func handshakeRendererCaps() async -> Bool {
        guard let session else { return false }
        capsHandshakeGeneration &+= 1
        let gen = capsHandshakeGeneration
        let dacID = session.devices.selectedMonitorID
        let targetMode = session.lan.outputMode
        let targetMonitorOn = session.lan.lanMonitorEnabled
        let targetRendererID = session.lan.selectedRenderer?.id
        let stillValid = { [weak self] () -> Bool in
            guard let self, let session = self.session else { return false }
            return !Task.isCancelled &&
                capsHandshakeGeneration == gen &&
                session.devices.selectedMonitorID == dacID &&
                session.lan.outputMode == targetMode &&
                session.lan.lanMonitorEnabled == targetMonitorOn &&
                session.lan.selectedRenderer?.id == targetRendererID
        }
        if session.usesLocalDAC {
            session.localRenderer.outputDeviceID = dacID
        }
        var dac = RendererCapabilities.unknown
        if session.usesLocalDAC, dacID != 0 {
            dac = await runDetachedCancellable(priority: .userInitiated) {
                HALAudioDevice.capabilities(of: dacID)
            }
            guard stillValid() else { return false }
        }
        guard let session = self.session else { return false }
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
                    guard stillValid(), let session = self.session else { return false }
                    session.lan.remoteCapsRendererID = targetRendererID
                } catch {
                    guard stillValid(), !(error is CancellationError), let session = self.session else { return false }
                    session.log(.stream, "GetProtocolInfo failed: \(error.localizedDescription) — caps unknown, reconcile uses ceiling or profile")
                }
            }
        } else {
            session.lan.remoteCapsRendererID = nil
        }
        guard stillValid(), let session = self.session else { return false }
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
            previousGeneration: pipeCeiling.generation
        )
        pipeCeiling = ceiling
        let pipe = ceiling.caps
        rendererCaps = pipe
        rendererCapsLabel = pipe.detailLabel
        session.http.sourceCaps = pipe
        session.syncLocalDACEndpointPrefs()
        session.restoreDSPCrossfeedForOutput()
        // Single reconcile after caps: prefs first, then intent transition, then L pick.
        let sessionOnBeforeReconcile = session.dsp.isUpsamplingEnabled
        session.reconcileDSPWithEndpoint()
        session.playbackEngine.applyEndpointCapsReconciled(sessionOnBeforeReconcile: sessionOnBeforeReconcile)
        if httpSinkIdle {
            session.log(.stream, httpSinkIdleReason)
        }
        session.log(.stream, ceiling.publishLine)
        session.log(.stream, "Endpoint \(ceiling.ownerLabel) \(pipe.detailLabel) · Local DAC \(dac.isUnknown ? "—" : dac.detailLabel)")
        return true
    }

    func rendererConnectionManagerURL() -> URL? {
        guard let session else { return nil }
        if session.lan.selectedRenderer?.isLocalRenderer == true || session.lan.selectedRenderer == nil {
            return session.localRenderer.connectionManagerURL
        }
        if let cm = session.lan.selectedRenderer?.connectionManagerURL, cm.scheme != "quantap" {
            return cm
        }
        return nil
    }

    func setOutputMode(_ mode: OutputMode) {
        guard let session, mode != session.lan.outputMode else { return }
        let wasUsingDSPSoftVol = session.volume.usesDSPSoftwareVolume
        session.lan.setOutputModeState(mode)
        switch mode {
        case .localDAC:
            if session.lan.selectedRenderer?.id == DLNARenderer.localDAC.id {
                session.volume.applyOutputVolume(
                    allowClientRestart: false,
                    alignHoldDelay: !wasUsingDSPSoftVol && session.volume.usesDSPSoftwareVolume
                )
            } else {
                session.lan.selectRenderer(.localDAC, wasUsingDSPSoftVol: wasUsingDSPSoftVol)
            }
        case .localRenderer:
            let target = session.localRenderer.device ?? .localRenderer
            if session.lan.selectedRenderer?.id == target.id {
                session.volume.applyOutputVolume(
                    allowClientRestart: false,
                    alignHoldDelay: !wasUsingDSPSoftVol && session.volume.usesDSPSoftwareVolume
                )
            } else {
                session.lan.selectRenderer(target, wasUsingDSPSoftVol: wasUsingDSPSoftVol)
            }
        case .remoteRenderer:
            if let stored = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey),
               let match = session.remoteRenderers.last(where: { $0.matchesRemoteProfileKey(stored) }) {
                session.lan.retargetRemoteRendererProfile(fromKey: stored, to: match)
                if session.lan.selectedRenderer?.id == match.id {
                    session.volume.applyOutputVolume(
                        allowClientRestart: false,
                        alignHoldDelay: !wasUsingDSPSoftVol && session.volume.usesDSPSoftwareVolume
                    )
                } else {
                    session.lan.selectRenderer(match, wasUsingDSPSoftVol: wasUsingDSPSoftVol)
                }
            } else {
                session.log(
                    .stream,
                    session.remoteRenderers.isEmpty
                        ? "Output → Remote renderer — Find remote renderers"
                        : "Output → Remote renderer — Pick a renderer"
                )
                let previous = session.lan.selectedRenderer
                session.lan.leaveRemoteRendererUnpicked(previous: previous, wasUsingDSPSoftVol: wasUsingDSPSoftVol)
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
        guard let session else { throw CaptureError.osStatus("Session released", -1) }
        session.hostPipeCommitScratch.flow.mediaStaged = format
        quantap_pipeline_ensure_media(session.hostPipeCommitCtx())
        session.hostPipeCommitScratch.flow.mediaStaged = nil
        guard session.http.port != 0 else {
            noteSinkFailure("HTTP stream never bound a port")
            throw CaptureError.osStatus("HTTP listen", -1)
        }
        serverReady = true
    }

    /// Local DAC exclusive starts on Start; hogging at launch snaps Music's mix to 48 kHz off-grid.
    func armRendererURI(play: Bool) async throws {
        try await armRendererURINow(play: play)
    }

    func armRendererURILoggingFailure(play: Bool) async {
        guard let session else { return }
        let expectedMode = session.lan.outputMode
        let expectedID = session.lan.selectedRenderer?.id
        do {
            try await armRendererURI(play: play)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            guard let session = self.session,
                  session.lan.outputMode == expectedMode,
                  session.lan.selectedRenderer?.id == expectedID else { return }
            noteSinkFailure(error.localizedDescription)
            session.log(.error, "Renderer arm failed: \(error.localizedDescription)")
        }
    }

    func armRendererURINow(play: Bool, skipLocalDACStart: Bool = false, skipLiveWait: Bool = false) async throws {
        await joinChromeListenStop()
        guard let session else { return }
        rendererConnected = false
        let packed = session.format.sampleRate >= StreamFormat.minRate ? session.format : session.http.format
        attachOutputRings(format: packed.sampleRate >= StreamFormat.minRate ? packed : session.format)
        if !session.isLocalDACMode {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
            setMonitorLive(false)
            session.postControlSession(op: Int32(quantapControlSessionSettings))
        }
        guard session.lan.selectedRenderer != nil else {
            session.lan.setDLNAStatus(.serverOnly)
            session.log(.stream, "No output selected")
            return
        }

        if session.isLocalDACMode {
            if session.devices.selectedMonitorID == 0 {
                session.log(.stream, "No Local DAC — local monitor idle")
            } else {
                session.localRenderer.cancelPull()
                if !skipLocalDACStart, !hasSourceToSinkDeadline() {
                    startLocalDACPlaybackNow(play: play)
                }
                // Source->Sink owns AUHAL; mark live so Swift does not retry exclusive start.
                let dacChrome = currentSourceToSinkDACChrome()
                if hasSourceToSinkDeadline() {
                    rendererConnected = true
                    setMonitorLive(play)
                } else {
                    rendererConnected = dacChrome.exclusive != 0
                    setMonitorLive((play ? dacChrome.live : dacChrome.exclusive) != 0)
                }
                if !play {
                    if OutputSinkChrome.localDACArmWritesTransportStatus(listenSnapshot()) {
                        session.lan.setDLNAStatus(.selected)
                    }
                    let mode = dacChrome.exclusive != 0 ? "exclusive" : "shared"
                    session.log(.stream, "Local DAC \(session.devices.monitorOutputName) — \(mode) at Start")
                } else {
                    _ = skipLiveWait
                    let mode = dacChrome.exclusive != 0 ? "exclusive" : "shared"
                    if OutputSinkChrome.localDACArmWritesTransportStatus(listenSnapshot()) {
                        session.lan.setDLNAStatus(.playing)
                    }
                    session.log(.stream, "Local DAC \(mode) \(session.devices.monitorOutputName) from packed ring")
                    setMonitorLive(dacChrome.live != 0)
                }
            }
        } else {
            session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
            setMonitorLive(false)
        }

        if session.usesLocalRenderer {
            try await armLocalTestRenderer(play: play)
        }

        if session.usesRemoteHTTP {
            session.lan.streamURL = session.http.lanStreamURL
        }

        if session.usesRemoteHTTP, !httpSinkIdle, play {
            playRemoteHTTPTask.run { [weak self] token in
                guard let self, let session = self.session, playRemoteHTTPTask.isCurrent(token) else { return }
                await playRemoteHTTP()
                guard playRemoteHTTPTask.isCurrent(token) else { return }
                rendererConnected = rendererConnected || session.lan.dlnaStatus == .playing
            }
        } else {
            playRemoteHTTPTask.cancel()
            session.transitions.cancel(lane: .remoteTransport)
            if session.usesRemoteHTTP, httpSinkIdle {
                session.log(.stream, httpSinkIdleReason)
            }
            if !play, !session.usesLocalRenderer {
                await stopHTTPRendererTransport()
            }
        }

        if !session.isLocalDACMode, !session.usesLocalRenderer, !session.usesRemoteHTTP {
            session.lan.setDLNAStatus(.serverOnly)
        }
    }

    func armLocalTestRenderer(play: Bool) async throws {
        guard let session else { return }
        var selected = session.lan.selectedRenderer ?? .localRenderer
        if let device = session.localRenderer.device {
            session.lan.setSelectedRenderer(device)
            selected = device
        }
        let url = session.http.loopbackStreamURL
        guard let url else {
            noteSinkFailure("HTTP stream never bound a port")
            throw CaptureError.osStatus("HTTP listen", -1)
        }
        session.lan.streamURL = url
        session.lan.setDLNAFormat(session.http.format)
        prepareLocalDACSink(format: session.http.format)
        guard let control = selected.controlURL, control.scheme != "quantap" else {
            noteSinkFailure("no AVTransport control URL", transport: .noControlURL)
            session.log(.stream, "Renderer has no AVTransport control URL")
            return
        }
        // Never SetURI+Play Mix*L chrome while the rate is unproven.
        if session.playbackEngine.holdsEgressUntilProven {
            QuantapLog.mixClock(.general, "local renderer SetURI hunt hold — no SetURI+Play", component: .http)
            rendererConnected = sourceToSinkExclusive
            if !play {
                session.lan.setDLNAStatus(.selected)
                setMonitorLive(sourceToSinkExclusive)
            }
            return
        }
        session.lan.setDLNAStatus(.settingURI)
        session.playbackEngine.applyDIDLFromActiveSource()
        try await AVTransport.setURI(
            controlURL: control,
            streamURL: url,
            format: session.http.format,
            body: session.http.streamBody,
            title: session.http.didlTitle,
            artist: session.http.didlArtist
        )
        guard !Task.isCancelled, let session = self.session, session.usesLocalRenderer else { return }
        rendererConnected = sourceToSinkExclusive
        if !play {
            session.lan.setDLNAStatus(.selected)
            setMonitorLive(sourceToSinkExclusive)
            session.log(.stream, "Local renderer exclusive \(session.devices.monitorOutputName) — HAL/GET idle until Start")
            return
        }
        // SetURI SOAP can outlast a repark.
        guard session.reenterEgressProvenGate(label: "local renderer Play after SetURI") else {
            session.lan.setDLNAStatus(.selected)
            return
        }
        session.log(.stream, "DMS \(url.absoluteString) — Play on exclusive \(session.devices.monitorOutputName)")
        try await AVTransport.play(controlURL: control)
        guard !Task.isCancelled, let session = self.session, session.usesLocalRenderer else { return }
        if !sourceToSinkLive {
            prepareLocalDACSink(format: session.http.format)
        }
        let mode = sourceToSinkExclusive ? "exclusive" : "shared"
        session.log(.stream, "Local renderer \(mode) \(session.devices.monitorOutputName) GET \(url.absoluteString)")
        guard sourceToSinkLive else {
            await haltLocalRendererAfterHALMiss(
                control: control,
                log: "Renderer Play did not start HAL on \(session.devices.monitorOutputName)"
            )
            return
        }
        if !session.isStreaming, !session.enginePlaying {
            try? await AVTransport.stop(controlURL: control)
            guard !Task.isCancelled, let session = self.session, session.usesLocalRenderer else { return }
            session.lan.setDLNAStatus(.stopped)
            return
        }
        let loop = sourceToSinkControlLoop()
        _ = SourceToSinkControlBridge.bind(loop)
        _ = SourceToSinkControlBridge.resume(loop, Float(session.volume.localDACGain))
        session.volume.applyOutputVolume()
        session.lan.setDLNAStatus(.playing)
        setMonitorLive(true)
    }
}
