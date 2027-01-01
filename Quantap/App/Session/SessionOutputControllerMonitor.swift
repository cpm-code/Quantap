import AppKit
import CoreAudio
import Foundation
import Network
import Observation

extension SessionOutputController {
    func setHTTPStreamBody(_ body: HTTPStreamBody) {
        guard let session, session.lan.httpStreamBody != body else { return }
        session.lan.httpStreamBody = body
        session.http.setStreamBody(body)
        if !session.isPreview {
            AppSettingsStore.defaults.set(body.rawValue, forKey: StreamSession.httpStreamBodyKey)
        }
        session.lan.updateSelectedRemoteRendererProfile { $0.streamBody = body }
        session.log(.stream, body == .wav
            ? "HTTP body WAV — header then PCM (Signature Rendu SE). Local and remote renderers share this GET."
            : "HTTP body raw PCM — no header. Local and remote renderers share this GET.")
        session.lan.streamURL = session.usesRemoteHTTP ? session.http.lanStreamURL : session.http.loopbackStreamURL
        scheduleArmRendererURI()
    }

    func scheduleArmRendererURI() {
        guard let session, !session.isPreview, session.usesHTTPOut else { return }
        cancelBindTask()
        armRendererURITask.run { [weak session, weak self] _ in
            guard let session, let self else { return }
            await armRendererURILoggingFailure(play: session.isStreaming)
        }
    }

    func setHTTPWAVUnknownLength(_ on: Bool) {
        guard let session, session.lan.httpWAVUnknownLength != on else { return }
        session.lan.httpWAVUnknownLength = on
        session.http.setWAVUnknownLength(on)
        if !session.isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.httpWAVUnknownLengthKey)
        }
        session.lan.updateSelectedRemoteRendererProfile { $0.wavUnknownLength = on }
        guard session.lan.httpStreamBody == .wav else { return }
        session.log(.stream, on
            ? "WAV header unknown length (0xFFFFFFFF) — workaround if the renderer stops at ~2 GiB. Same GET, new header."
            : "WAV header advertises ~2 GiB (Signature Rendu SE default).")
        session.lan.streamURL = session.usesRemoteHTTP ? session.http.lanStreamURL : session.http.loopbackStreamURL
        scheduleArmRendererURI()
    }
}

extension SessionOutputController {
    func startMonitoring() {
        guard let session, !session.isPreview else { return }
        if session.bringUpStarted {
            session.lan.browser.search()
            return
        }
        session.bringUpStarted = true
        session.lan.refreshLANAdapters()
        session.coordinator.start()
        session.lan.browser.search()
        session.analyser.startDisplayTimer()
        session.lan.mergeRenderers(session.lan.browser.renderers)
        if session.phase == .idle { session.phase = .monitoring }
        if session.lan.selectedRenderer == nil, session.lan.outputMode == .localDAC {
            session.lan.setSelectedRenderer(.localDAC)
        }
        if session.devices.monitorDevices.isEmpty, session.devices.loopbackDevices.isEmpty {
            session.devices.refreshAudioDevices()
        }
        session.captureModel.status = "Starting MediaServer and outputs…"
        session.log(.info, "Startup — MediaServer + Local DAC; Music Source installs when Music is running")
        let task = Task { [weak session] in
            guard let session else { return }
            await session.output.bringUpServerAndRenderer()
        }
        session.teardownBag.storeTask(task, forKey: "bringUpServer")
    }

    /// Applying an ID before the device list arrives would trigger a retarget and stop playback.
    func applyListedMonitorSelection() {
        guard let session, session.devices.monitorDevices.contains(where: { $0.id == session.devices.selectedMonitorID }) else { return }
        session.devices.applyMonitorOutputSelection(session.devices.selectedMonitorID)
    }

    func publishBoundMediaServerEndpoints() {
        guard let session, session.http.port != 0 else { return }
        session.lan.publishLANStreamEndpoints()
    }

    func bringUpServerAndRenderer() async {
        guard let session else { return }
        rendererConnected = false
        serverReady = false
        applyListedMonitorSelection()
        await session.playbackEngine.activeSource.prepareCaptureIfNeeded(in: session.playbackEngine)
        guard !Task.isCancelled else { return }
        if let device = await session.localRenderer.waitUntilListening() {
            guard !Task.isCancelled else { return }
            session.lan.ssdp.setRenderer(location: session.localRenderer.lanLocation)
            session.lan.mergeRenderers(session.lan.browser.renderers)
            if session.lan.outputMode == .localRenderer || session.lan.selectedRenderer?.isLocalRenderer == true {
                session.lan.setSelectedRenderer(device)
            }
            session.log(.info, "Local renderer at \(device.location.absoluteString)")
        }
        guard !Task.isCancelled else { return }
        await handshakeRendererCaps()
        guard !Task.isCancelled else { return }
        rendererReady = true
        session.playbackEngine.syncFormatChain(reason: "bring up")
        var bringUpFailure: String?
        do {
            try await ensureMediaServerRunning(format: session.format)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            serverReady = session.http.port != 0
            bringUpFailure = error.localizedDescription
            session.log(.error, "MediaServer start: \(error.localizedDescription)")
        }
        guard !Task.isCancelled else { return }
        publishBoundMediaServerEndpoints()
        do {
            try await armRendererURI(play: false)
        } catch {
            if AVTransport.isCancellationError(error) { return }
            rendererConnected = sourceToSinkExclusive
            bringUpFailure = error.localizedDescription
            session.log(.error, "Output arm: \(error.localizedDescription)")
        }
        guard !Task.isCancelled else { return }
        if let bringUpFailure {
            noteSinkFailure(bringUpFailure)
            session.log(.stream, "Not ready — serverReady=\(serverReady) rendererReady=\(rendererReady) rendererConnected=\(rendererConnected) dac=\(session.devices.selectedMonitorID != 0)")
        } else if canStartTap {
            session.captureModel.status = session.playbackEngine.activeSource.idleStatusLine
            session.log(.stream, session.playbackEngine.activeSource.readyLogMessage(in: session.playbackEngine))
        } else {
            session.lan.setDLNAStatus(serverReady ? .serverOnly : .searching)
            session.captureModel.status = "Waiting for Media Renderer or DAC…"
            session.log(.stream, "Not ready — serverReady=\(serverReady) rendererReady=\(rendererReady) rendererConnected=\(rendererConnected) dac=\(session.devices.selectedMonitorID != 0)")
        }
    }

    func markAppleMusicCapturePrepared() {
        appleMusicCapturePrepared = true
    }

    func resetAppleMusicCapturePrepared() {
        appleMusicCapturePrepared = false
    }

    func ensureAppleMusicCaptureReady() {
        guard let session, !appleMusicCapturePrepared, !session.isPreview else { return }
        appleMusicCapturePrepared = true
        let task = Task { [weak session, weak self] in
            guard let session, let self else { return }
            await hijackLoopbackAtLaunch()
            guard !Task.isCancelled else { return }
            await session.captureModel.preflightMicrophoneAccess()
            guard !Task.isCancelled else { return }
            if session.playbackEngine.usesTapCapture {
                session.postControlSession(op: Int32(quantapControlSessionSettings))
            }
        }
        session.teardownBag.storeTask(task, forKey: "appleMusicCapturePrepare")
    }

    func noteAppBecameActive() {
        guard let session, !session.isPreview else { return }
        session.lan.refreshLANAdapters()
        // Plist only — never Apple Events on focus (mix-rate Automation re-prompt).
        session.playbackEngine.activeSource.noteAppBecameActive(in: session.playbackEngine)
    }

    func armTap(force: Bool = false) {
        guard let session, session.playbackEngine.usesTapCapture else { return }
        if force, session.devices.monitorDevices.isEmpty, session.devices.loopbackDevices.isEmpty {
            session.devices.refreshAudioDevices()
        }
        if session.isStreaming || session.captureModel.tapIOStartArmed, !force {
            session.syncCaptureUI()
            return
        }
        guard TapLifecycle.mayArmDevice(
            force: force,
            lastArmAttempt: session.lastArmAttempt
        ) else { return }
        session.lastArmAttempt = Date()
        applyListedMonitorSelection()
        session.transitions.run(on: .armTap, session: session) { [weak session, weak self] epoch, token in
            guard let session, let self else { return }
            await handshakeRendererCaps()
            guard session.transitions.isCurrent(lane: .armTap, token: token),
                  session.matchesAsyncEpoch(epoch),
                  session.playbackEngine.usesTapCapture else { return }
            let music = session.music.lastMusicFormat
            session.inputFormat = session.musicSourceDisplayFormat(music)
            let wanted = session.analyser.pipeFormat(for: music)
            session.format = wanted
            if session.isStreaming || session.captureModel.tapIOStartArmed, let actual = session.tapIOFormat, actual.matches(wanted) {
                session.tapIOFormat = actual
                session.syncCaptureUI()
                return
            }
            session.applyRememberedMusicChain()
        }
    }

    func restoreRoutingOnQuit() {
        guard let session, !didRestoreRoutingOnQuit else { return }
        didRestoreRoutingOnQuit = true
        session.localLibrary.stop()
        session.localLibrary.stopAllSecurityScope()
        session.localLibrary.flushPendingPersistence()
        session.flushPendingTonePersist()
        session.mixHALListenerStop()
        quantap_dac_quit_close()
        stopHTTPRendererTransportNow(timeout: 0.5)
        setMonitorLive(false)
        session.setIsStreaming(false)
        session.devices.alertOutputName = "—"
    }

    /// Disables App Nap/timer coalescing without `nice()`, which can invert real-time HAL IOProcs.
    func updateStreamingScheduler() {
        guard let session else { return }
        if session.isStreaming {
            guard session.streamingActivity == nil else { return }
            session.streamingActivity = ProcessInfo.processInfo.beginActivity(
                options: [
                    .userInitiated,
                    .latencyCritical,
                    .suddenTerminationDisabled,
                    .automaticTerminationDisabled,
                ],
                reason: "Quantap live Source / DSP / DLNA"
            )
            return
        }
        if let token = session.streamingActivity {
            ProcessInfo.processInfo.endActivity(token)
            session.streamingActivity = nil
        }
    }

    func hijackLoopbackAtLaunch() async {
        guard let session else { return }
        applyListedMonitorSelection()
        if quantap_source_to_sink_swift_routes_launch_hijack() == 0 {
            await session.adoptCppLaunchLoopbackChrome(preferred: session.devices.selectedLoopbackID)
            let name = session.devices.loopbackDeviceName
            if !name.isEmpty, name != "—" {
                if session.devices.systemOutputIsLoopback {
                    let alerts = HALMonitorList.alertRouteCaption(deviceName: session.devices.alertOutputName)
                    session.log(.stream, "System Default → \(name). \(alerts). Restore on quit.")
                } else {
                    session.log(.error, "System Default did not move to \(name).")
                }
            }
            return
        }
        switch await session.hijackLoopbackAtLaunch(preferred: session.devices.selectedLoopbackID) {
        case .missing:
            let message = "Install a 2-channel loopback driver — Music has nowhere to mix. Do not use speakers (that snaps to 48 kHz)."
            session.captureModel.status = message
            session.log(.error, message)
        case .hijacked(let name, let isLoopbackDriver):
            session.devices.loopbackDeviceName = name
            if let match = session.devices.loopbackDevices.first(where: { $0.name == name }) {
                session.devices.setSelectedLoopbackID(match.id)
            }
            if !isLoopbackDriver {
                session.log(.error, "Loopback driver not found — using \(name). Install a 2-channel loopback driver.")
            } else if session.devices.systemOutputIsLoopback {
                let alerts = HALMonitorList.alertRouteCaption(deviceName: session.devices.alertOutputName)
                session.log(.stream, "System Default → \(name). \(alerts). Restore on quit.")
            } else {
                session.log(.error, "System Default did not move to \(name).")
            }
        }
    }
}

enum LoopbackHijackResult: Sendable {
    case missing
    case hijacked(name: String, isLoopbackDriver: Bool)
}

enum SystemOutputRestore {
    static var recordPath: String {
        let dir = QuantapPaths.applicationSupportDirectory()
        try? QuantapPaths.ensureDirectory(dir)
        return dir.appendingPathComponent("output-restore.txt").path
    }

    static func installRecordPathOnControlLoop() {
        guard !QuantapLog.isRunningUnderXCTest, let loop = SessionExecutionControl.sharedLoop.controlLoopRef else { return }
        recordPath.withCString { cPath in
            quantap_control_system_output_set_record_path(loop, cPath)
        }
    }

    static func restoreAfterCrash() {
        guard !QuantapLog.isRunningUnderXCTest else { return }
        _ = quantap_output_restore_at_launch(recordPath)
    }
}

extension SessionOutputController {
    func stopLocalDACIfBoundToOtherDevice() async {
        guard let session else { return }
        let want = session.devices.selectedMonitorID
        let bound = sourceToSinkOutputDeviceID
        guard LocalDACClock.shouldStopForDeviceChange(
            bound: bound,
            want: want,
            isLiveOrExclusive: sourceToSinkLive || sourceToSinkExclusive
        ) else { return }
        session.log(.stream, "Local DAC leave prior device before retarget")
        session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        session.localRenderer.outputDeviceID = want
    }

    private static func localDACNominalLagsPipe(_ have: Double?, pipeRate: Double) -> Bool {
        quantap_local_dac_nominal_lags_pipe(have == nil ? 0 : 1, have ?? 0, pipeRate) != 0
    }

    func localDACNominalLagsPipeAsync(_ pipe: StreamFormat) async -> Bool {
        guard let session else { return false }
        let device = session.devices.selectedMonitorID
        guard device != 0 else { return false }
        return await localDACNominalLagsPipeAsync(pipe, device: device)
    }

    private func localDACNominalLagsPipeAsync(_ pipe: StreamFormat, device: AudioObjectID) async -> Bool {
        let have = await runDetachedCancellable(priority: .userInitiated) {
            HALAudioDevice.currentNominalRate(device)
        }
        return Self.localDACNominalLagsPipe(have, pipeRate: pipe.sampleRate)
    }

    /// Idle hog may reopen clock-only; live IO uses a silent Ready adopt so Nominal never changes while AUHAL is running.
    func reopenLocalDACIfNominalLagsPipe(_ pipe: StreamFormat) async {
        guard let session else { return }
        let device = session.devices.selectedMonitorID
        guard session.usesLocalDAC, device != 0 else { return }
        let task = session.transitions.run(on: .dacReopen, session: session) { [weak self, weak session] epoch, token in
            guard let self, let session else { return }
            let lags = await localDACNominalLagsPipeAsync(pipe, device: device)
            guard session.transitions.isCurrent(lane: .dacReopen, token: token),
                  session.matchesAsyncEpoch(epoch),
                  session.usesLocalDAC,
                  session.devices.selectedMonitorID == device,
                  lags else { return }
            let holdsUSB = session.playbackEngine.holdsPipeReadyUSB
            let live = sourceToSinkLive
            QuantapLog.mixClock(
                .general,
                String(
                    format: "localDAC-reopen Nominal lags pipe want=%.0f device=%u hold=%d live=%d",
                    pipe.sampleRate,
                    device,
                    holdsUSB ? 1 : 0,
                    live ? 1 : 0
                ),
                component: .dac
            )
            if session.playbackEngine.activeSource.usesMixerRateFeedback,
               session.openLocalDACAtNominalWhileHuntHolds(
                   device: device,
                   bits: pipe.bitDepth,
                   channels: pipe.channels,
                   onlyWhileHeld: true
               ) {
                return
            }
            if quantap_local_dac_may_reopen_clock_only(live ? 1 : 0) != 0 {
                await withCheckedContinuation { (finished: CheckedContinuation<Void, Never>) in
                    self.requestEgressClockOnly(
                        format: pipe,
                        reason: .volumeWire,
                        outputDeviceID: device,
                        done: { finished.resume() }
                    )
                }
                if !session.reenterPipeReadyUSBGate(label: "nominal-lag reopen after clock-only") {
                    session.openLocalDACAtNominalWhileHuntHolds(device: device, bits: pipe.bitDepth, channels: pipe.channels, onlyWhileHeld: true)
                    return
                }
                guard session.transitions.isCurrent(lane: .dacReopen, token: token),
                      session.matchesAsyncEpoch(epoch),
                      session.usesLocalDAC,
                      session.devices.selectedMonitorID == device else { return }
                if await !localDACNominalLagsPipeAsync(pipe, device: device) { return }
                guard session.transitions.isCurrent(lane: .dacReopen, token: token),
                      session.matchesAsyncEpoch(epoch),
                      session.usesLocalDAC,
                      session.devices.selectedMonitorID == device else { return }
            }
            _ = await requestEgress(
                format: pipe,
                reason: .readyOutput,
                outputDeviceID: device
            )
        }
        await withTaskCancellationHandler {
            await task.value
        } onCancel: {
            task.cancel()
        }
    }
}

private let usbChainWatchTrampoline: @convention(c) (UnsafeMutableRawPointer?) -> Void = { ctx in
    let token = ctx.map { UInt(bitPattern: $0) } ?? 0
    Task { @MainActor in
        CBridgeTokenRegistry.lookup(token, as: StreamSession.self)?.output.refreshUSBChainForSelectedMonitor()
    }
}

extension SessionOutputController {
    private nonisolated static func stopNativeUSBChainWatch() {
        quantap_usb_chain_watch_stop()
    }

    func startUSBChainWatch() {
        guard let session else { return }
        _ = quantap_usb_chain_watch_start(usbChainWatchTrampoline, session.hostPipeCommitCtx())
        session.teardownBag.setCustomTeardown(forKey: "usbChainWatch", runPrevious: false) {
            Self.stopNativeUSBChainWatch()
        }
    }

    func stopUSBChainWatch() {
        session?.teardownBag.setCustomTeardown(forKey: "usbChainWatch", runPrevious: false, nil)
        Self.stopNativeUSBChainWatch()
    }

    private static let usbChainProbeQueue = DispatchQueue(
        label: "com.quantap.usbChainProbe",
        qos: .userInitiated
    )

    func refreshUSBChainForSelectedMonitor() {
        guard let session else { return }
        let deviceID = session.devices.selectedMonitorID
        if session.isPreview || deviceID == 0 {
            if !session.isPreview {
                stopUSBChainWatch()
            }
            session.setIfChanged(\.devices.usbChainText, "")
            session.setIfChanged(\.devices.usbChainWarning, "")
            return
        }
        startUSBChainWatch()
        let uid = session.devices.monitorDevices.first(where: { $0.id == deviceID })?.uid ?? ""
        Self.usbChainProbeQueue.async { [weak self] in
            var found: Int32 = 0
            let (rawChain, rawWarn) = QuantapCString.fillPair(2_048, 2_048) { cBuf, cn, wBuf, wn in
                found = uid.withCString {
                    quantap_usb_chain_copy_for_device(deviceID, $0, cBuf, cn, wBuf, wn)
                }
            }
            let chain = found != 0 ? rawChain : ""
            let warning = found != 0 ? rawWarn : ""
            Task { @MainActor [weak self] in
                guard let self, let session = self.session, !session.isPreview, session.devices.selectedMonitorID == deviceID else { return }
                session.setIfChanged(\.devices.usbChainText, chain)
                session.setIfChanged(\.devices.usbChainWarning, warning)
            }
        }
    }
}
