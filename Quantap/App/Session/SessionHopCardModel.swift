import CoreAudio
import Foundation
import Observation

@MainActor
@Observable
final class SessionHopCardModel {
    @ObservationIgnored weak var session: StreamSession!

    static let defaultHiddenStageMeters: Set<LiveMeterHop> = [.dsp, .tap]

    var hiddenStageMeters: Set<LiveMeterHop> = defaultHiddenStageMeters
    var collapsedHopCards: Set<HopCardSlot> = []
    var overflowHiddenHopCards: Set<HopCardSlot> = []
}

extension SessionHopCardModel {
    func isStageMeterEnabled(_ hop: LiveMeterHop) -> Bool {
        !session.hopCards.hiddenStageMeters.contains(hop)
    }

    func toggleStageMeter(_ hop: LiveMeterHop) {
        var next = session.hopCards.hiddenStageMeters
        if next.contains(hop) {
            next.remove(hop)
        } else {
            next.insert(hop)
        }
        session.hopCards.hiddenStageMeters = next
        if !session.isPreview {
            AppSettingsStore.defaults.set(next.map(\.rawValue).sorted(), forKey: StreamSession.hiddenStageMetersKey)
        }
    }

    func isHopCardCollapsed(_ slot: HopCardSlot) -> Bool {
        session.hopCards.collapsedHopCards.contains(slot)
    }

    func isHopCardLayoutCollapsed(_ slot: HopCardSlot) -> Bool {
        isHopCardCollapsed(slot) || session.hopCards.overflowHiddenHopCards.contains(slot)
    }

    func toggleHopCardCollapsed(_ slot: HopCardSlot) {
        var next = session.hopCards.collapsedHopCards
        if next.contains(slot) {
            next.remove(slot)
        } else if session.hopCards.overflowHiddenHopCards.contains(slot) {
            return
        } else {
            next.insert(slot)
        }
        session.hopCards.collapsedHopCards = next
        if !session.isPreview {
            AppSettingsStore.defaults.set(HopCardSlot.encode(next), forKey: StreamSession.collapsedHopCardsKey)
        }
    }
}

extension SessionOutputController {
    func muteFadeThenWipeNow() {
        session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        session.wipePlayPath()
        session.localRenderer.wipePlayRing()
        session.http.dropToLive()
        session.buffer.dropToLive()
    }

    func toggleStreaming() {
        let shouldStop = session.isStreaming || isStartingStreaming
        if shouldStop {
            isStartingStreaming = false
            listenTransitionTask.run { [weak self] _ in
                await self?.stopStreaming()
            }
        } else {
            listenTransitionTask.run { [weak self] _ in
                await self?.startStreaming()
            }
        }
    }

    func stopStreaming() async {
        isStartingStreaming = false
        cancelBindTask()
        session.output.playRemoteHTTPTask.cancel()
        if session.playbackEngine.stopActivePlaybackIfOwned() {
            session.phase = .monitoring
            await session.output.stopHTTPRendererTransportJoiningChrome()
            return
        }
        if session.isPreview {
            session.isStreaming = false
            session.phase = .monitoring
            session.reclockPhase = .matching
            session.captureModel.status = "Preview idle — no HAL"
            return
        }
        session.postControlSession(op: Int32(quantapControlSessionStop))
        session.isStreaming = false
        session.phase = .monitoring
        session.output.noteStreamingStopped()
        await session.output.stopHTTPRendererTransportJoiningChrome()
        if session.lan.dlnaStatus.kind != Int32(quantapDLNATransportFailed) {
            session.captureModel.status = session.playbackEngine.activeSource.idleStatusLine
        }
    }

    func startStreaming() async {
        guard session.isMusicSource else { return }
        if session.isPreview {
            session.isStreaming = true
            session.phase = .playing
            session.reclockPhase = .ready
            session.captureModel.status = "Preview streaming — no HAL"
            return
        }
        guard !isStartingStreaming else { return }
        guard canStartTap else {
            session.captureModel.status = OutputSinkChrome.startBlockedLine
            session.log(.stream, "Start blocked — serverReady=\(session.output.serverReady) rendererReady=\(session.output.rendererReady) rendererConnected=\(session.output.rendererConnected) monitor=\(session.devices.selectedMonitorID)")
            return
        }
        session.devices.captureKind = .processTap
        await startMusicTapStreaming()
    }

    func startMusicTapStreaming() async {
        guard session.isMusicSource, !isStartingStreaming else { return }
        guard canStartTap else {
            session.captureModel.status = OutputSinkChrome.startBlockedLine
            session.log(.stream, "Start blocked — serverReady=\(session.output.serverReady) rendererReady=\(session.output.rendererReady)")
            return
        }
        isStartingStreaming = true
        defer { isStartingStreaming = false }
        await joinChromeListenStop()
        guard !Task.isCancelled else { return }
        session.devices.captureKind = .processTap
        if session.usesLocalDAC || session.usesRemoteHTTP {
            await handshakeRendererCaps()
            guard !Task.isCancelled, canStartTap, !session.isStreaming else { return }
        }
        session.postControlSession(op: Int32(quantapControlSessionStart))
        session.captureModel.status = session.output.openingSinkStatus
    }
}

extension SessionDiagnosticsModel {
    func beginBitExactWAVDiagnostic(url: URL) async {
        let file: BitExactWAVFile
        do {
            file = try await Task.detached(priority: .userInitiated) {
                try BitExactWAVFile.load(url: url)
            }.value
        } catch {
            session.log(.error, "Bit tests WAV: \(error.localizedDescription)")
            return
        }
        guard !Task.isCancelled else { return }
        rememberBitExactWAV(url)
        if let d = SyntheticBitDepth(rawValue: Int32(file.format.bitDepth)) {
            session.diagnostics.bitExactDiagnosticDepth = d
        }
        await session.beginBitExactIngest(
            label: "WAV \(file.format.shortLabel) “\(url.lastPathComponent)”",
            sourceKind: .wav(
                name: url.lastPathComponent,
                formatLabel: file.format.shortLabel,
                width: HopWidth.native(file.format.bitDepth)
            ),
            pipeFormat: file.format,
            duration: EngineDiagnosticModeController.wavPlayDuration(fileSeconds: file.durationSeconds)
        ) { _ in
            try SyntheticTapClip.wav(file)
        }
    }

    func exportBitExactPatternWAV(to url: URL) {
        let depth: SyntheticBitDepth = session.diagnostics.bitExactDiagnosticDepth == .int32
            ? .int24
            : session.diagnostics.bitExactDiagnosticDepth
        let sampleRate = session.bitExactExportSampleRate
        let stereo = session.diagnostics.bitExactDiagnosticStereo
        session.teardownBag.replaceDetachedThrowingTask(
            forKey: "exportBitExactWAV",
            work: {
                let file = BitExactWAVFile.quantapPattern(
                    depth: depth,
                    sampleRate: sampleRate,
                    stereo: stereo,
                    seconds: EngineDiagnosticModeController.quantapWAVExportSeconds
                )
                try file.encoded().write(to: url, options: .atomic)
                return file.format.shortLabel
            },
            onComplete: { [weak self] written in
                guard let self else { return }
                switch written {
                case .success(let formatLabel):
                    rememberBitExactWAVDirectory(url)
                    session.diagnostics.bitExactDiagnosticLastResult =
                        "Saved “\(url.lastPathComponent)”. Add it to Music and play to test decode→Source."
                    session.log(
                        .info,
                        "Wrote Quantap bit-test WAV “\(url.lastPathComponent)” (\(formatLabel), \(stereo.bitTestLabel)). Play it from Music to test decode→Source. Not an RME Bit Test file."
                    )
                case .failure(let error):
                    session.diagnostics.bitExactDiagnosticLastResult = "Save failed — \(error.localizedDescription)"
                    session.log(.error, "Bit tests WAV export: \(error.localizedDescription)")
                }
            }
        )
    }

    var bitExactLastWAVReplayLabel: String {
        guard let url = session.diagnostics.bitExactLastWAVURL else { return "Replay last WAV" }
        let name = url.lastPathComponent
        if name.count <= 24 { return "Replay \(name)" }
        return "Replay \(name.prefix(20))…"
    }

    var bitExactExportWAVSuggestedName: String {
        let stereo = session.diagnostics.bitExactDiagnosticStereo == .identical ? "LR" : "LneqR"
        let hz = Int(session.bitExactExportSampleRate.rounded())
        return "Quantap-bittest-\(session.diagnostics.bitExactDiagnosticDepth.rawValue)-\(hz)-\(stereo).wav"
    }

    private func rememberBitExactWAV(_ url: URL) {
        rememberBitExactWAVDirectory(url)
        session.diagnostics.bitExactLastWAVURL = url
        AppSettingsStore.defaults.set(url.path, forKey: StreamSession.bitExactLastWAVPathKey)
    }

    private func rememberBitExactWAVDirectory(_ url: URL) {
        AppSettingsStore.defaults.set(url.deletingLastPathComponent().path, forKey: StreamSession.bitExactWAVDirectoryKey)
    }
}

extension SessionAnalyserModel {
    func runSessionPolicyIfDue() {
        guard !LiveScroll.isActive, !session.output.sourceToSinkHALBusy else { return }
        let interval = SessionChromeCadence.policyTickSeconds(streamingOrMonitoring: session.isStreaming || session.captureModel.tapIOStartArmed)
        guard Date().timeIntervalSince(session.lastPolicyAt) >= interval else { return }
        session.lastPolicyAt = Date()
        logCPUProbeAtPolicyTick()
        runSessionPolicy()
    }

    /// Lock-free DAC callback check; runs before scroll and HAL-busy guards so a stalled DAC still logs.
    func logDACStatus() {
        session.output.logSourceToSinkStatus()
        session.volume.applyExternalHardwareVolumeIfPublished()
    }

    private func logCPUProbeAtPolicyTick() {
        guard QuantapLog.allows(.debug, component: .cpu) else { return }
        let line = CPUProbeLog.line(
            hal: session.telemetry.halHealth,
            chrome: session.chromeHealthMonitor.snapshot(),
            spectrum: session.meterPump.spectrumHealth.snapshot(),
            dsp: session.telemetry.dspHealth
        )
        QuantapLog.fieldTrace(line, amount: .debug, component: .cpu)
    }

    func runSessionPolicy() {
        repairLiveSessionPhase()
        if session.output.playBindNeeded, !session.bindInProgress, session.phase == .playing {
            session.output.startPlayBind(reason: "stream")
        }
        session.sourceRefreshTick += 1
        let every = session.isStreaming || session.captureModel.tapIOStartArmed ? 8 : 15
        if session.sourceRefreshTick % every == 0 {
            session.devices.refreshCaptureSources()
        }
    }

    func repairLiveSessionPhase() {
        if let next = SessionPhaseRepair.leavePreparingWhenNotStreaming(
            isStreaming: session.isStreaming,
            isMonitoring: session.captureModel.tapIOStartArmed || session.isStreaming,
            phase: session.phase
        ) {
            if session.phase != next {
                session.phase = next
            }
            return
        }
        session.syncLiveSessionPhase()
    }

    func publishSourceToSinkHALHealth(_ chrome: QuantapSourceToSinkSourceChrome) {
        var health = HALHealth()
        health.ioCycleUsage = chrome.ioCycleUsage
        health.ioCyclePeak = chrome.ioCyclePeak
        health.ioBufferFrames = UInt32(max(0, chrome.ioBufferFrames))
        health.probeUs = chrome.probeUs
        health.gridUs = chrome.gridUs
        health.huntUs = chrome.huntUs
        health.packUs = chrome.packUs
        health.convertUs = chrome.convertUs
        health.stereoPackUs = chrome.stereoPackUs
        health.writeUs = chrome.writeUs
        health.ioCallbacks = chrome.ioCallbacks
        health.ingestOn = chrome.ingestOn != 0
        var counts = QuantapTimingHealthCounts()
        quantap_timing_copy_health(&counts)
        health.tapOverloads = Int(clamping: counts.tapOverloads)
        health.outputOverloads = Int(clamping: counts.dacOverloads)
        health.renderUnderruns = Int(clamping: counts.renderUnderruns)
        health.abnormalStops = Int(clamping: counts.abnormalStops)
        health.droppedIngests = Int(clamping: max(counts.tapDrops, chrome.tapDrops))
        if !health.sameShownCapture(as: session.telemetry.halHealth) {
            session.telemetry.halHealth = health
        }
        if session.telemetry.halPressure != health.pressure {
            session.telemetry.halPressure = health.pressure
        }
    }

    func publishSourceToSinkDSPHealth(_ chrome: QuantapSourceToSinkDSPChrome, live: Bool) {
        var health = DSPLoopHealth()
        health.applySourceToSinkChrome(chrome, live: live, priorPeak: session.telemetry.dspHealth.usagePeak)
        if !health.sameShownLoad(as: session.telemetry.dspHealth) {
            session.telemetry.dspHealth = health
        }
    }
}

extension SessionOutputController {
    @discardableResult
    func requestEgress(
        format want: StreamFormat,
        reason: EgressClockReason,
        silent: Bool? = nil,
        offEpoch: UInt64? = nil,
        outputDeviceID: AudioDeviceID? = nil
    ) async -> StreamFormat {
        session.registerHostPipeCommitCallbacksIfNeeded()
        prepareSessionEgress(format: want, reason: reason, silent: silent, offEpoch: offEpoch, outputDeviceID: outputDeviceID)
        let flow = session.hostPipeCommitScratch.flow
        runEgressFlow()
        return StreamFormat(sampleRate: flow.egressPlayHz, bitDepth: Int(flow.egressPlayBits), channels: Int(flow.egressPlayChannels))
    }

    func requestEgressClockOnly(
        format want: StreamFormat,
        reason: EgressClockReason,
        outputDeviceID: AudioDeviceID,
        done: (@Sendable () -> Void)? = nil
    ) {
        session.registerHostPipeCommitCallbacksIfNeeded()
        prepareSessionEgress(format: want, reason: reason, silent: false, outputDeviceID: outputDeviceID, clockOnly: true)
        defer { done?() }
        precondition(reason.clockOnly, "requestEgressClockOnly is for clock-only reasons")
        runEgressFlow()
    }

    /// Stages egress scratch without running `quantap_egress_flow` so C++ callers can drive the flow themselves.
    func prepareSessionEgress(
        format want: StreamFormat,
        reason: EgressClockReason,
        silent: Bool? = nil,
        offEpoch: UInt64? = nil,
        outputDeviceID: AudioDeviceID? = nil,
        clockOnly: Bool = false
    ) {
        let staySilent = silent ?? reason.staysSilent
        let device = outputDeviceID ?? session.devices.selectedMonitorID
        session.hostPipeCommitScratch.flow.egressInit = makeEgressSession(
            want: want,
            reason: reason,
            staySilent: clockOnly ? 0 : (staySilent ? 1 : 0),
            clockOnly: clockOnly ? 1 : 0,
            device: device,
            offEpoch: offEpoch ?? 0
        )
    }

    func runEgressFlow() {
        quantap_egress_flow(session.hostPipeCommitCtx())
    }

    func sampleEgress(_ raw: UnsafeMutablePointer<QuantapEgressSession>) {
        let flow = session.hostPipeCommitScratch.flow
        if raw.pointee.phase == 0, raw.pointee.wantHz == 0 {
            raw.pointee = flow.egressInit
        }
        flow.egressPlayHz = raw.pointee.playHz
        flow.egressPlayBits = raw.pointee.playBits
        flow.egressPlayChannels = raw.pointee.playChannels
    }

    private func makeEgressSession(
        want: StreamFormat,
        reason: EgressClockReason,
        staySilent: Int32,
        clockOnly: Int32,
        device: AudioDeviceID,
        offEpoch: UInt64
    ) -> QuantapEgressSession {
        var state = QuantapEgressSession()
        state.reason = policyCode(reason)
        state.staySilent = staySilent
        state.clockOnly = clockOnly
        state.wantHz = want.sampleRate
        state.wantBits = Int32(want.bitDepth)
        state.wantChannels = Int32(want.channels)
        state.readyR = session.pipeModeEgressRate()
        state.mixHz = session.mixHzForDSPOff()
        state.dspOn = session.dsp.isUpsamplingEnabled ? 1 : 0
        state.pipeReady = session.pipeMode.isReady ? 1 : 0
        state.multiplier = Int32(max(session.dsp.upsampleMultiplier, 1))
        state.device = device
        state.monitorLive = session.output.monitorLive ? 1 : 0
        state.isLocalDACMode = session.isLocalDACMode ? 1 : 0
        state.holdsPipeReady = session.playbackEngine.holdsPipeReadyUSB ? 1 : 0
        state.holdsUntilProven = session.playbackEngine.holdsEgressUntilProven ? 1 : 0
        state.intendedFinalHz = intendedFinalEgressHz()
        state.offEpoch = offEpoch
        state.phase = 0
        return state
    }

    func publishHostPipeEgressFacts() {
        var sessionFacts = makeEgressSession(
            want: session.format,
            reason: .readyOutput,
            staySilent: 0,
            clockOnly: 0,
            device: session.devices.selectedMonitorID,
            offEpoch: 0
        )
        quantap_host_pipe_publish_egress(&sessionFacts)
    }
}

extension SessionOutputController {
    func egressResolved(_ want: StreamFormat) -> StreamFormat {
        EgressClock.resolve(
            want: want,
            mixHz: session.mixHzForDSPOff(),
            dspOn: session.dsp.isUpsamplingEnabled,
            multiplier: max(session.dsp.upsampleMultiplier, 1)
        ).format
    }

    /// Returns the pending oversampled USB rate when DSP is active or stored-on, or `0` when Mix rate may be programmed directly.
    func intendedFinalEgressHz() -> Double {
        let wantOS: Bool
        if session.dsp.isUpsamplingEnabled {
            wantOS = true
        } else if session.dsp.dspUserChoseOff {
            wantOS = false
        } else {
            let activeUID = session.devices.monitorUID(for: session.devices.selectedMonitorID)
            let uid = activeUID.isEmpty
                ? (AppSettingsStore.defaults.string(forKey: StreamSession.selectedMonitorUIDKey) ?? "")
                : activeUID
            let records = LocalDACEndpointRecord.records(from: AppSettingsStore.defaults.data(forKey: StreamSession.localDACEndpointByUIDKey))
            let row = LocalDACEndpointRecord.record(in: records, uid: uid)
            let global = AppSettingsStore.defaults.object(forKey: StreamSession.isUpsamplingEnabledKey) as? Bool
            wantOS = session.usesLocalDAC
                ? LocalDACEndpointRecord.storedDSPEnabled(record: row, global: global)
                : (global ?? false)
        }
        return quantap_intended_final_egress_hz(
            session.mixHzForDSPOff(),
            session.format.sampleRate,
            session.playbackEngine.effectiveSourceFormat.sampleRate,
            session.sourceToSinkDSPOffMixHz,
            session.dsp.isUpsamplingEnabled ? 1 : 0,
            Int32(session.dsp.upsampleMultiplier),
            Int32(session.resolvedDSPLiveL()),
            Int32(session.dsp.upsampleMultiplierMode.designMultiplier),
            wantOS ? 1 : 0
        )
    }
}

extension SessionGridHuntController {
    /// Bind track identity from the C++ commit plan before Swift overwrites it.
    func applyHuntTrackIdentity(
        _ next: TrackRateIdentity?,
        album: String? = nil,
        trackKey: String? = nil,
        durationMs: Int = 0
    ) {
        var input = huntIdentityCommitInput(next: next, album: album)
        var plan = QuantapHuntIdentityPlan()
        commitHuntIdentity(&input, plan: &plan, kind: session.music.track?.kind)
        applyHuntIdentityPlan(plan, next: next)
        noteHuntIdentityNotifyAction(plan.action, gaplessAlbumKeep: plan.gaplessAlbumKeep)
        refreshAlbumBadgeHuntHint(trackKey: trackKey, album: album, durationMs: durationMs)
    }

    private func commitHuntIdentity(
        _ input: inout QuantapHuntIdentityCommitInput,
        plan: inout QuantapHuntIdentityPlan,
        kind: String?
    ) {
        if let kind {
            kind.withCString { kindC in
                input.kind = kindC
                quantap_hunt_identity_commit(&input, &plan)
            }
        } else {
            quantap_hunt_identity_commit(&input, &plan)
        }
    }

    private func noteHuntIdentityNotifyAction(_ action: Int32, gaplessAlbumKeep: Int32) {
        quantap_hunt_identity_note_notify_action(action, gaplessAlbumKeep)
    }

    private func huntIdentityCommitInput(
        next: TrackRateIdentity?,
        album: String?
    ) -> QuantapHuntIdentityCommitInput {
        var input = QuantapHuntIdentityCommitInput()
        let previous = session.gridHunt.trackIdentity
        input.hasNextIdentity = next != nil ? 1 : 0
        input.hasPreviousIdentity = previous != nil ? 1 : 0
        input.identitiesEqual = previous == next ? 1 : 0
        input.sessionPhase = TrackRateRace.sessionPhase(session.gridHuntState)
        if let pending = session.gridHunt.pendingLockHz {
            input.hasPendingLockHz = 1
            input.pendingLockHz = pending
            if let at = session.gridHunt.pendingLockAt {
                input.hasPendingAge = 1
                input.pendingAgeSeconds = Date().timeIntervalSince(at)
            }
        }
        input.lockedHz = session.gridLockedHz
        input.candidateHz = session.gridHuntCandidateHz
        input.historyEnabled = session.gridHunt.useTrackSampleRateHistory ? 1 : 0
        input.streaming = session.isStreaming ? 1 : 0
        input.tapIOArmed = session.captureModel.tapIOStartArmed ? 1 : 0
        input.followsMusic = session.mixClockFollowsMusic ? 1 : 0
        input.albumUnchanged = album.map { $0 == session.music.musicAlbumName } ?? false ? 1 : 0
        input.previousKeyKind = previous?.keyKind ?? Int32(quantapTrackRateKeyNone)
        input.nextKeyKind = next?.keyKind ?? Int32(quantapTrackRateKeyNone)
        input.identitiesDistinct = (previous != nil && next != nil && previous != next) ? 1 : 0
        input.hardLeaveCommitted = session.gridHardLeave.committed != 0 ? 1 : 0
        input.confirm16 = Int32(session.telemetry.tapGridConfirm16)
        input.confirm24 = Int32(session.telemetry.tapGridConfirm24)
        input.modified24 = session.telemetry.tapModified24 ? 1 : 0
        input.measuredHz = session.telemetry.tapCadenceMeasuredHz
        input.cadenceLost = session.telemetry.tapCadenceLost ? 1 : 0
        if TrackRateRace.shouldLookupStore(
            hasFile: TrackRateRace.musicFileSeedHz(track: session.music.track) != nil,
            historyEnabled: session.gridHunt.useTrackSampleRateHistory,
            identity: next
        ), let next, let stored = TrackRateStore.shared.lookupHz(next) {
            input.hasStored = 1
            input.storedHz = stored
        }
        if let track = session.music.track, track.hasLocalFile {
            input.hasTrack = 1
            input.hasSampleRate = track.sampleRate != nil ? 1 : 0
            input.sampleRate = track.sampleRate ?? 0
            input.hasBitRate = track.bitRate != nil ? 1 : 0
            input.bitRate = Int32(track.bitRate ?? 0)
            input.hasProbedDepth = track.probedBitDepth != nil ? 1 : 0
            input.probedDepth = Int32(track.probedBitDepth ?? 0)
            input.hasProbedRate = track.probedSampleRate != nil ? 1 : 0
            input.probedRate = track.probedSampleRate ?? 0
        }
        return input
    }

    private func applyHuntIdentityPlan(_ plan: QuantapHuntIdentityPlan, next: TrackRateIdentity?) {
        let rememberedHz = plan.rememberHz
        let parkHz = plan.parkSeedHz
        let opCount = Int(plan.opCount)
        withUnsafeBytes(of: plan.ops) { raw in
            let ops = raw.bindMemory(to: Int32.self)
            for index in 0..<min(opCount, ops.count) {
                self.applyHuntIdentityChromeOp(ops[index], plan: plan, next: next, rememberedHz: rememberedHz, parkHz: parkHz)
            }
        }
    }

    /// Chrome and store ops only. HAL leave/wipe/park stay on the play-kick path.
    private func applyHuntIdentityChromeOp(
        _ op: Int32,
        plan: QuantapHuntIdentityPlan,
        next: TrackRateIdentity?,
        rememberedHz: Double,
        parkHz: Double
    ) {
        switch op {
        case Int32(quantapHuntIdentityOpAssignIdentity):
            guard let next else { return }
            session.gridHunt.trackIdentity = next
            session.gridHuntIdentityTrusted = plan.identityTrusted != 0
        case Int32(quantapHuntIdentityOpClearPending):
            session.gridHunt.clearPendingLock()
        case Int32(quantapHuntIdentityOpRememberPending):
            guard let next else { return }
            TrackRateStore.shared.rememberAsyncIfChanged(next, rateHz: rememberedHz)
            session.gridHunt.clearPendingLock()
        case Int32(quantapHuntIdentityOpClearSourceOrigin):
            session.sourceRateOrigin = nil
        case Int32(quantapHuntIdentityOpSetParkSeed):
            session.gridHunt.parkSeedHz = parkHz
        case Int32(quantapHuntIdentityOpClearParkSeed):
            session.gridHunt.parkSeedHz = nil
        case Int32(quantapHuntIdentityOpAssignSeedIdentity):
            session.gridHunt.seedIdentity = next
        case Int32(quantapHuntIdentityOpClearSeedIdentity):
            session.gridHunt.seedIdentity = nil
        case Int32(quantapHuntIdentityOpLogAdoptAfterHardLeave):
            QuantapLog.mixClock(.general, "hunt-identity adopt after hard leave — no soft restore", component: .hunt)
        case Int32(quantapHuntIdentityOpLogWipeRings):
            QuantapLog.mixClock(.general, "cross-track wipe — rings only (DAC stays live)", component: .dac)
        case Int32(quantapHuntIdentityOpLogKeepAlbum):
            QuantapLog.mixClock(.general, "hunt-identity keep — soft-ride (album continuum)", component: .hunt)
        case Int32(quantapHuntIdentityOpLogKeepSoft):
            QuantapLog.mixClock(.general, "hunt-identity keep — soft-ride join SRC (scrub-style)", component: .hunt)
        case Int32(quantapHuntIdentityOpLogKeepGrace):
            QuantapLog.mixClock(.general, "hunt-identity keep — playing grace", component: .hunt)
        case Int32(quantapHuntIdentityOpLogFlushPending):
            QuantapLog.mixClock(.general, String(format: "hunt-identity flush pending %.0f Hz", rememberedHz), component: .hunt)
        case Int32(quantapHuntIdentityOpLogSwitchFlush):
            QuantapLog.mixClock(
                .general,
                String(format: "hunt-identity switch flush %.0f Hz → new id", rememberedHz),
                component: .hunt
            )
        case Int32(quantapHuntIdentityOpLogKeepFlush):
            QuantapLog.mixClock(.general, String(format: "hunt-identity keep flush %.0f Hz → new id", rememberedHz), component: .hunt)
        default:
            break
        }
    }
}
