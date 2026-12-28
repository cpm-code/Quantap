import AppKit
import AudioToolbox
import Foundation

extension SessionOutputController {
    private enum RendererPlayPreflight {
        case playRemote
        case playControl(control: URL, selectedID: String, isLocalRenderer: Bool)
    }

    func commandRendererPlay() async {
        guard let target = preflightRendererPlay() else { return }
        switch target {
        case .playRemote:
            await playRemoteHTTP()
        case .playControl(let control, let selectedID, let isLocalRenderer):
            do {
                try await AVTransport.play(controlURL: control)
                guard !Task.isCancelled,
                      let session,
                      session.lan.selectedRenderer?.id == selectedID,
                      isLocalRenderer ? session.usesLocalRenderer : session.usesRemoteHTTP else { return }
                if isLocalRenderer {
                    if LocalRendererPlay.publishesStopped(halLive: sourceToSinkLive) {
                        await haltLocalRendererAfterHALMiss(
                            control: control,
                            log: "Play SOAP returned but Local DAC HAL is not live"
                        )
                        return
                    }
                    let mode = sourceToSinkExclusive ? "exclusive" : "shared"
                    session.lan.setDLNAStatus(.playing)
                    session.log(.stream, "Local renderer \(mode) \(session.devices.monitorOutputName) via HTTP PCM")
                } else {
                    session.lan.setDLNAStatus(.playing)
                }
            } catch {
                if AVTransport.isCancellationError(error) { return }
                guard let session, session.lan.selectedRenderer?.id == selectedID else { return }
                noteSinkFailure(error.localizedDescription)
                session.log(.error, "AVTransport Play failed: \(error.localizedDescription)")
            }
        }
    }

    private func preflightRendererPlay() -> RendererPlayPreflight? {
        guard let session else { return nil }
        if session.isLocalDACMode {
            return (session.usesRemoteHTTP && !httpSinkIdle) ? .playRemote : nil
        }
        guard let selected = session.lan.selectedRenderer else { return nil }
        if selected.isRemoteRenderer {
            return (session.usesRemoteHTTP && !httpSinkIdle) ? .playRemote : nil
        }
        if selected.isLocalRenderer {
            prepareLocalDACSink(format: session.format)
            if session.devices.selectedMonitorID == 0 {
                noteSinkFailure("No Local DAC — pick speakers or the DAC under Local DAC")
                session.log(.error, "No Local DAC — pick speakers or the DAC under Local DAC")
                return nil
            }
            if session.playbackEngine.capturesFromLoopback, session.devices.selectedMonitorID == session.devices.selectedLoopbackID {
                noteSinkFailure("Local DAC cannot play into \(session.devices.loopbackDeviceName)")
                session.log(.error, "Local DAC cannot play into \(session.devices.loopbackDeviceName) — pick another output")
                return nil
            }
        }
        guard let control = selected.controlURL, control.scheme != "quantap" else {
            noteSinkFailure("no AVTransport control URL", transport: .noControlURL)
            session.log(.stream, "Renderer has no AVTransport control URL")
            return nil
        }
        // Never AVTransport Play Mix*L while the rate is unproven.
        if session.playbackEngine.holdsEgressUntilProven {
            QuantapLog.mixClock(.general, "renderer Play hunt hold — no AVTransport Play", component: .http)
            return nil
        }
        return .playControl(control: control, selectedID: selected.id, isLocalRenderer: selected.isLocalRenderer)
    }

    private var httpStopControlURL: URL? {
        guard let session, session.usesHTTPOut else { return nil }
        return session.usesLocalRenderer
            ? (session.localRenderer.controlURL ?? session.lan.selectedRenderer?.controlURL)
            : session.lan.selectedRenderer?.controlURL
    }

    func stopHTTPRendererTransport() async {
        await stopHTTPControlURL(httpStopControlURL)
    }

    func stopHTTPRendererTransportNow(timeout: TimeInterval = UPnPSOAP.defaultTimeout) {
        guard let session, let control = httpStopControlURL, control.scheme != "quantap" else { return }
        playRemoteHTTPTask.cancel()
        session.transitions.cancel(lane: .remoteTransport)
        do {
            try AVTransport.stopNow(controlURL: control, timeout: timeout)
            session.lan.setDLNAStatus(.stopped)
        } catch {
            if case UPnPSOAP.SOAPError.fault(701) = error {
                session.lan.setDLNAStatus(.stopped)
                return
            }
            session.log(.stream, "Renderer stop failed: \(error.localizedDescription)")
        }
    }

    func haltLocalRendererAfterHALMiss(control: URL, log: String) async {
        do {
            try await AVTransport.stop(controlURL: control)
        } catch {
            session?.log(.error, "AVTransport Stop after a HAL miss failed: \(error.localizedDescription)")
        }
        guard !Task.isCancelled, let session, session.usesLocalRenderer else { return }
        session.lan.setDLNAStatus(.stopped)
        setMonitorLive(false)
        session.captureModel.status = OutputSinkChrome.rendererFailedLine(
            "HAL did not start on \(session.devices.monitorOutputName)"
        )
        session.log(.error, log)
    }

    func stopHTTPControlURL(_ control: URL?) async {
        guard let control, control.scheme != "quantap" else { return }
        if let session {
            playRemoteHTTPTask.cancel()
            session.transitions.cancel(lane: .remoteTransport)
        } else {
            return
        }
        do {
            try await AVTransport.stop(controlURL: control)
            guard let session, session.lan.selectedRenderer?.controlURL == control else { return }
            session.lan.setDLNAStatus(.stopped)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            guard let session, session.lan.selectedRenderer?.controlURL == control else { return }
            if case UPnPSOAP.SOAPError.fault(701) = error {
                session.lan.setDLNAStatus(.stopped)
                return
            }
            noteSinkFailure(error.localizedDescription)
            session.log(.stream, "Renderer stop failed: \(error.localizedDescription)")
        }
    }

    func playRemoteHTTP() async {
        guard let session else { return }
        let task = session.transitions.run(on: .remoteTransport, session: session) { [weak self, weak session] epoch, token in
            guard let self, let session else { return }
            await joinChromeListenStop()
            guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                  session.matchesAsyncEpoch(epoch) else { return }
            if session.playbackEngine.holdsEgressUntilProven {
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
                session.playbackEngine.applyDIDLFromActiveSource()
                do {
                    try await AVTransport.stop(controlURL: control)
                } catch {
                    if AVTransport.isCancellationError(error) { return }
                    if case UPnPSOAP.SOAPError.fault(701) = error {
                        // Renderers commonly return 701 ("Transition not available") when already stopped.
                    } else {
                        guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                              session.matchesAsyncEpoch(epoch),
                              session.lan.selectedRenderer?.id == selected.id else { return }
                        noteSinkFailure(error.localizedDescription)
                        session.log(.error, "AVTransport Stop failed: \(error.localizedDescription)")
                        return
                    }
                }
                guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                      session.matchesAsyncEpoch(epoch),
                      session.usesRemoteHTTP,
                      session.lan.selectedRenderer?.id == selected.id else { return }
                try await AVTransport.setURI(
                    controlURL: control,
                    streamURL: url,
                    format: session.http.format,
                    body: session.http.streamBody,
                    title: session.http.didlTitle,
                    artist: session.http.didlArtist
                )
                // SetURI SOAP can outlast a repark or Stop, so check cancellation and re-enter the proven gate.
                guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                      session.matchesAsyncEpoch(epoch),
                      session.usesRemoteHTTP,
                      session.lan.selectedRenderer?.id == selected.id else { return }
                guard session.reenterEgressProvenGate(label: "remote Play after SetURI") else {
                    session.lan.setDLNAStatus(.selected)
                    return
                }
                try await AVTransport.play(controlURL: control)
                guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                      session.matchesAsyncEpoch(epoch),
                      session.usesRemoteHTTP,
                      session.lan.selectedRenderer?.id == selected.id else { return }
                if !session.isStreaming, !session.enginePlaying {
                    try? await AVTransport.stop(controlURL: control)
                    guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                          session.matchesAsyncEpoch(epoch),
                          session.lan.selectedRenderer?.id == selected.id else { return }
                    session.lan.setDLNAStatus(.stopped)
                    return
                }
                session.lan.setDLNAStatus(.playing)
                session.log(.stream, "Remote renderer playing \(url.absoluteString)")
            } catch {
                if AVTransport.isCancellationError(error) { return }
                guard session.transitions.isCurrent(lane: .remoteTransport, token: token),
                      session.matchesAsyncEpoch(epoch),
                      session.lan.selectedRenderer?.id == selected.id else { return }
                noteSinkFailure(error.localizedDescription)
                session.log(.error, "Remote Play failed: \(error.localizedDescription)")
            }
        }
        await withTaskCancellationHandler {
            await task.value
        } onCancel: {
            task.cancel()
        }
    }

    func fillPipelineHTTP(_ out: UnsafeMutablePointer<QuantapPipelineHTTPFacts>) {
        guard let session else { return }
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
        out.pointee.huntPhase = session.playbackEngine.activeSource.usesMixerRateFeedback
            ? TrackRateRace.sessionPhase(session.gridHuntState)
            : (session.playbackEngine.activeSource.isRateProven
                ? Int32(quantapTrackRatePhasePlaying)
                : Int32(quantapTrackRatePhaseIdle))
        out.pointee.av = scratch.upnpAV.raw
        out.pointee.httpServer = session.http.http.serverRaw
    }

    var httpPCMWaiting: Bool {
        guard let session else { return false }
        return session.buffer.ingestHasSignal() || session.buffer.bufferedSeconds > quantap_http_idle_rearm_pcm_cushion_seconds()
    }

    func noteHTTPIdleRearmMusic() {
        guard let session else { return }
        let src = session.playbackEngine.effectiveSourceFormat
        quantap_http_idle_rearm_note_music(src.sampleRate, Int32(src.bitDepth), Int32(src.channels), src.isFloat ? 1 : 0)
    }

    func refreshHTTPIdleRearmFacts() {
        guard let session else { return }
        _ = session.analyser.remoteHTTPIdleFacts(for: session.playbackEngine.effectiveSourceFormat)
    }

    func bindHTTPIdleRearmPack() {
        guard let session else { return }
        let ring = session.buffer.rawRingPointer()
        session.httpIdleRearmPack = ring
        quantap_http_idle_rearm_bind_pack(ring, session.buffer.ringMeter.map { UnsafeMutableRawPointer($0) })
    }

    nonisolated func unbindHTTPIdleRearmPack(_ ring: UnsafeMutableRawPointer?) {
        guard let ring else { return }
        quantap_http_idle_rearm_unbind_pack(ring)
    }

    func setPlayBindInProgress(_ on: Bool) {
        session?.bindInProgress = on
        quantap_http_idle_rearm_note_bind(on ? 1 : 0)
    }

    var tapEgressLeadRate: Double {
        session?.buffer.format.sampleRate ?? StreamFormat.cdRate
    }
}
