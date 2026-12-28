import Foundation

extension SessionOutputController {
    func setSyncOffsetMs(_ ms: Double) {
        guard let session else { return }
        let clamped = Self.clampedSyncMs(ms)
        let previous = session.telemetry.syncOffsetMs
        session.telemetry.syncOffsetMs = clamped
        applyLiveBufferTarget()
        guard abs(clamped - previous) >= 0.5 else { return }
        if abs(clamped - previous) >= 40 || (clamped == 0 && previous != 0) {
            session.log(.stream, "Sync offset +\(healthMillisecondsLabel(clamped)) · live target \(healthSecondsAsMillisecondsLabel(session.buffer.liveSeconds))")
        }
    }

    /// DSP emits ~93 ms bursts at 44.1 kHz, so the 50 ms Match-Music floor underruns without a wider target.
    func liveBufferTargetSeconds() -> Double {
        guard let session else { return quantap_pcm_ring_live_target_seconds(0, 0, StreamFormat.cdRate) }
        let tapRate = LocalDACClock.liveRate(
            session.playbackEngine.activeSource.sourceFormat?.sampleRate ?? 0,
            or: StreamFormat.cdRate
        )
        return quantap_pcm_ring_live_target_seconds(
            Self.clampedSyncMs(session.telemetry.syncOffsetMs),
            session.dsp.isUpsamplingEnabled ? 1 : 0,
            tapRate
        )
    }

    /// Caps live fill below the 8 s hold; Local DAC stays near live + slack without the 2 s LAN preroll.
    func liveFillCeilingSeconds(forDAC: Bool) -> Double {
        ClockDomainFill.ceilingSeconds(
            liveTarget: liveBufferTargetSeconds(),
            lanLeadSeconds: HTTPStreamPace.lanLeadSeconds,
            usesRemoteHTTP: session?.usesRemoteHTTP ?? false,
            forDAC: forDAC
        )
    }

    func applyLiveBufferTarget() {
        guard let session else { return }
        let seconds = liveBufferTargetSeconds()
        let packedCeiling = liveFillCeilingSeconds(forDAC: false)
        let dacCeiling = liveFillCeilingSeconds(forDAC: true)
        session.buffer.setLiveSeconds(seconds, fillCeiling: packedCeiling)
        session.httpRing.setLiveSeconds(seconds, fillCeiling: packedCeiling)
        session.rendererFillCeilingSeconds = dacCeiling
        refreshTapEgressLead()
    }

    /// Assigns the single unread pre-roll to whichever reader directly consumes the TAP ring.
    func refreshTapEgressLead() {
        guard let session else { return }
        var fanoutLead: Int32 = 0
        var sinkLead: Int32 = 0
        quantap_tap_egress_lead_plan(
            session.dsp.isUpsamplingEnabled ? 1 : 0,
            session.outputRouter.needsFanout ? 1 : 0,
            tapEgressLeadRate,
            &fanoutLead,
            &sinkLead
        )
        session.fanout.setEgressLead(frames: Int(fanoutLead))
        setSourceToSinkEgressLead(frames: Int(sinkLead))
    }

    static func clampedSyncMs(_ ms: Double) -> Double {
        quantap_pcm_ring_clamp_sync_ms(ms)
    }

    func matchMusicTiming() {
        setSyncOffsetMs(0)
    }

    func cancelBindTask() {
        guard let session else { return }
        session.bindGeneration &+= 1
        session.bindTask?.cancel()
        session.bindTask = nil
        setPlayBindInProgress(false)
    }

    func startPlayBind(reason: String) {
        guard let session, playBindNeeded else { return }
        if session.playbackEngine.holdsEgressUntilProven { return }
        if session.bindInProgress { return }
        if let until = session.bindCooldownUntil, Date() < until { return }
        session.bindGeneration &+= 1
        let generation = session.bindGeneration
        setPlayBindInProgress(true)
        session.bindTask?.cancel()
        session.bindTask = Task { [weak self, weak session] in
            guard let self, let session else { return }
            if session.usesLocalDAC {
                await bringLocalDACLive(reason: reason, generation: generation)
            }
            guard let session = self.session else { return }
            if session.usesRemoteHTTP || session.usesLocalRenderer {
                await bringHTTPSinkLive(generation: generation)
            }
            if let session = self.session, session.bindGeneration == generation {
                setPlayBindInProgress(false)
            }
        }
    }

    private func bringHTTPSinkLive(generation: UInt64? = nil) async {
        guard let initialSession = session else { return }
        let remote = initialSession.usesRemoteHTTP
        let local = initialSession.usesLocalRenderer
        guard initialSession.isStreaming, remote || local, !Task.isCancelled else { return }
        if let generation, initialSession.bindGeneration != generation { return }
        if remote, httpSinkIdle {
            initialSession.log(.stream, httpSinkIdleReason)
            return
        }
        if !OutputSinkChrome.httpSinkBindShouldPlay(listenSnapshot()) {
            if initialSession.lan.dlnaStatus == .playing {
                noteHTTPSinkPlaying()
                if sinksReadyForLiveStatus {
                    initialSession.captureModel.status = sourceToSinkLiveStatus
                }
            }
            return
        }
        await commandRendererPlay()
        guard let session, session.isStreaming, session.usesRemoteHTTP || session.usesLocalRenderer, !Task.isCancelled else { return }
        if let generation, session.bindGeneration != generation { return }
        if session.lan.dlnaStatus == .playing {
            noteHTTPSinkPlaying()
            if sinksReadyForLiveStatus {
                session.captureModel.status = sourceToSinkLiveStatus
            }
            return
        }
        session.bindCooldownUntil = Date().addingTimeInterval(0.8)
        if session.lan.dlnaStatus.kind == Int32(quantapDLNATransportFailed)
            || session.lan.dlnaStatus == .noControlURL {
            noteSinkFailure(session.lan.dlnaStatus.label, transport: session.lan.dlnaStatus)
        }
    }

    private func noteHTTPSinkPlaying() {
        guard let session else { return }
        if session.usesLocalRenderer {
            setMonitorLive(sourceToSinkLive)
        } else if !session.usesLocalDAC {
            setMonitorLive(session.telemetry.httpClientCount > 0)
        }
        rendererConnected = true
        session.bindCooldownUntil = nil
    }

    private var sinksReadyForLiveStatus: Bool {
        let listen = listenSnapshot(dacLive: sourceToSinkLive)
        return OutputSinkChrome.sinksReady(listen)
    }

    func bringLocalDACLive(reason: String, generation: UInt64? = nil) async {
        if let preSession = session {
            guard preSession.isStreaming, preSession.usesLocalDAC, !Task.isCancelled else { return }
            if let generation, preSession.bindGeneration != generation { return }
            if hasSourceToSinkDeadline() {
                setMonitorLive(sourceToSinkLive)
                if monitorLive {
                    preSession.bindCooldownUntil = nil
                    if sinksReadyForLiveStatus {
                        preSession.captureModel.status = sourceToSinkLiveStatus
                    }
                    preSession.log(.stream, "\(reason) — Source→Sink owns \(preSession.devices.monitorOutputName)")
                } else {
                    preSession.bindCooldownUntil = Date().addingTimeInterval(0.8)
                }
                return
            }
            if preSession.playbackEngine.holdsEgressUntilProven {
                preSession.bindCooldownUntil = Date().addingTimeInterval(0.8)
                return
            }
        } else {
            return
        }
        await resumeOrStartLocalDAC()
        guard let session, session.isStreaming, !Task.isCancelled else { return }
        if let generation, session.bindGeneration != generation { return }
        setMonitorLive(session.volume.isRendererLive)
        if !monitorLive {
            session.bindCooldownUntil = Date().addingTimeInterval(0.8)
            if session.playbackEngine.holdsEgressUntilProven {
                return
            }
            session.captureModel.status = "\(Self.localDACFailedPrefix)\(session.devices.monitorOutputName) — check Local DAC"
            session.log(.error, "\(reason) — DMR did not take exclusive \(session.devices.monitorOutputName)")
            return
        }
        session.bindCooldownUntil = nil
        if sinksReadyForLiveStatus {
            session.captureModel.status = sourceToSinkLiveStatus
        }
        session.log(
            .stream,
            session.playbackEngine.activeSource.localDACLiveLogMessage(
                reason: reason,
                monitorName: session.devices.monitorOutputName,
                in: session.playbackEngine
            )
        )
    }

    static let localDACFailedPrefix = "Local DAC failed on "

    var sourceToSinkLiveStatus: String {
        guard let session else { return "" }
        return session.playbackEngine.activeSource.liveStatusLine(sinkName: outputSinkName, in: session.playbackEngine)
    }

    var sourceToSinkWaitingStatus: String {
        guard let session else { return "" }
        return session.playbackEngine.activeSource.waitingStatusLine(sinkName: outputSinkName, in: session.playbackEngine)
    }

    func resetPackedRings(to format: StreamFormat) {
        guard let session else { return }
        if session.outputRouter.needsFanout {
            session.fanout.resetPlayPathWithBarrier(packRing: session.buffer, format: format)
        } else {
            session.buffer.reset(to: format)
            session.httpRing.reset(to: format)
        }
        session.localRenderer.resetPlayRing(to: format)
    }

    /// Format reset uses `resetPlayPathWithBarrier` because `stop()` alone does not wait for idle.
    func attachOutputRings(format: StreamFormat) {
        guard let session else { return }
        let router = session.outputRouter
        session.http.prerollSeconds = router.usesRemoteHTTP
            ? HTTPStreamPace.lanLeadSeconds
            : HTTPStreamPace.loopbackLeadSeconds
        if router.needsFanout {
            session.fanout.resetPlayPathWithBarrier(packRing: session.buffer, format: format)
            session.http.setBuffer(session.httpRing)
            session.meterPump.setSinkRings(http: session.httpRing, dac: nil)
            session.fanout.start()
        } else {
            session.fanout.stop()
            session.http.setBuffer(session.buffer)
            if router.isLocalDACMode {
                session.meterPump.setSinkRings(http: session.buffer, dac: session.buffer)
            } else if router.usesRemoteHTTP {
                session.meterPump.setSinkRings(http: session.buffer, dac: nil)
            } else {
                session.meterPump.setSinkRings(http: session.buffer, dac: session.localRenderer.playRing)
            }
        }
        refreshTapEgressLead()
    }

    func startLocalDACPlaybackNow(play: Bool) {
        guard play else { return }
        rendererConnected = true
    }

    func resumeOrStartLocalDAC() async {
        guard let session else { return }
        session.volume.applyOutputVolume()
        await commandRendererPlay()
        guard !Task.isCancelled, let session = self.session, session.usesLocalDAC, session.isStreaming || session.enginePlaying else { return }
        // Play SOAP / startLocalDAC can outlast a repark.
        guard session.reenterEgressProvenGate(label: "resumeOrStart volume") else {
            session.holdDownstreamPlayPath()
            return
        }
        if sourceToSinkLive {
            setSourceToSinkEgressAccepting(true)
        }
        session.volume.applyOutputVolume()
    }

    func prepareLocalDACSink(format: StreamFormat) {
        guard let session else { return }
        session.devices.applyMonitorOutputSelection(session.devices.selectedMonitorID)
        // Use the pipe format being armed so stale tapIOFormat during a rate switch doesn't pin the old clock.
        let playFormat = format
        let device = session.devices.selectedMonitorID
        session.localRenderer.outputDeviceID = device
        // Never claim/set DAC at an unproven Mix*L rate while hunting; Play owns the first program.
        session.lan.setDLNAFormat(playFormat)
        if session.playbackEngine.activeSource.usesMixerRateFeedback,
           session.openLocalDACAtNominalWhileHuntHolds(
               device: device,
               bits: playFormat.bitDepth,
               channels: playFormat.channels,
               onlyWhileHeld: true
           ) {
            return
        }
        session.localRenderer.formatHint = playFormat
        session.localRenderer.hogAssociatedDAC(format: playFormat)
    }
}

enum HTTPStreamBody: String, CaseIterable, Identifiable, Codable, Sendable {
    case wav
    case lpcm

    static let `default`: HTTPStreamBody = .wav

    static let pickerHelp =
        "WAV includes a header. Raw PCM is the same GET without one."

    var id: String {
        rawValue
    }

    var pickerLabel: String {
        switch self {
        case .wav: "WAV"
        case .lpcm: "Raw PCM"
        }
    }

    var policyCode: Int32 {
        self == .lpcm ? Int32(quantapHTTPStreamBodyLPCM) : Int32(quantapHTTPStreamBodyWAV)
    }

    var sendsWAVHeader: Bool {
        quantap_http_stream_body_sends_wav_header(policyCode) != 0
    }

    func contentType(format: StreamFormat) -> String {
        QuantapCString.fillIf(128) { buf, n in
            format.dlnaMimeType.withCString { mime in
                quantap_http_stream_body_content_type(policyCode, mime, buf, n) > 0
            }
        } ?? ""
    }

    func didlLite(streamURL: URL, format: StreamFormat, title: String? = nil, artist: String? = nil) -> String {
        QuantapCString.fillIf(4_096) { buf, n in
            streamURL.absoluteString.withCString { url in
                format.dlnaMimeType.withCString { mime in
                    (title ?? "").withCString { titleC in
                        (artist ?? "").withCString { artistC in
                            quantap_http_stream_body_didl_lite(policyCode, url, mime, titleC, artistC, buf, n) > 0
                        }
                    }
                }
            }
        } ?? ""
    }
}

extension StreamFormat {
    static func egressHonestyPlan(hunting: Bool = false, logicalHz: Double = 0, physicalHz: Double? = nil, phase: DACIOPhase, targetHz: Double, fallbackFormatHz: Double = 0) -> QuantapEgressHonestyPlan {
        var plan = QuantapEgressHonestyPlan()
        quantap_egress_honesty_plan(hunting ? 1 : 0, logicalHz, physicalHz != nil ? 1 : 0, physicalHz ?? 0, policyCode(phase), targetHz, fallbackFormatHz, &plan)
        return plan
    }

    static func egressDetail(hunting: Bool, logicalHz: Double, physicalHz: Double?, phase: DACIOPhase, targetHz: Double, fallbackFormatHz: Double) -> String {
        let plan = egressHonestyPlan(hunting: hunting, logicalHz: logicalHz, physicalHz: physicalHz, phase: phase, targetHz: targetHz, fallbackFormatHz: fallbackFormatHz)
        switch plan.detailKind {
        case Int32(quantapEgressHonestyLogical):
            return rateLabel(for: logicalHz)
        case Int32(quantapEgressHonestyPhysical):
            return rateLabel(for: physicalHz ?? 0)
        case Int32(quantapEgressHonestyFallback):
            return rateLabel(for: fallbackFormatHz)
        default:
            return "—"
        }
    }

    static func dacHeroHz(physicalHz: Double) -> Double? {
        let plan = egressHonestyPlan(physicalHz: physicalHz, phase: .ready, targetHz: physicalHz)
        return plan.hasHeroHz != 0 ? plan.heroHz : nil
    }

    static func programInFlight(phase: DACIOPhase, targetHz: Double) -> Bool {
        egressHonestyPlan(phase: phase, targetHz: targetHz).programInFlight != 0
    }
}
