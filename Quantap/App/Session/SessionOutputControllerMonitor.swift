import AppKit
import CoreAudio
import Foundation
import Network
import Observation

extension SessionOutputController {
    func setHTTPStreamBody(_ body: HTTPStreamBody) {
        guard session.lan.httpStreamBody != body else { return }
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
        guard !session.isPreview, session.usesHTTPOut else { return }
        cancelBindTask()
        armRendererURITask.run { [weak session, weak self] _ in
            guard let session, let self else { return }
            await armRendererURILoggingFailure(play: session.isStreaming)
        }
    }

    func setHTTPWAVUnknownLength(_ on: Bool) {
        guard session.lan.httpWAVUnknownLength != on else { return }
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
        guard !session.isPreview else { return }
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
            session.lan.selectedRenderer = .localDAC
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
        guard session.devices.monitorDevices.contains(where: { $0.id == session.devices.selectedMonitorID }) else { return }
        session.devices.applyMonitorOutputSelection(session.devices.selectedMonitorID)
    }

    func publishBoundMediaServerEndpoints() {
        guard session.http.port != 0 else { return }
        session.lan.publishLANStreamEndpoints()
    }

    func bringUpServerAndRenderer() async {
        session.output.rendererConnected = false
        session.output.serverReady = false
        applyListedMonitorSelection()
        await session.playbackEngine.activeSource.prepareCaptureIfNeeded(in: session.playbackEngine)
        if let device = await session.localRenderer.waitUntilListening() {
            session.lan.ssdp.setRenderer(location: session.localRenderer.lanLocation)
            session.lan.mergeRenderers(session.lan.browser.renderers)
            if session.lan.outputMode == .localRenderer || session.lan.selectedRenderer?.isLocalRenderer == true {
                session.lan.selectedRenderer = device
            }
            session.log(.info, "Local renderer at \(device.location.absoluteString)")
        }
        await handshakeRendererCaps()
        session.output.rendererReady = true
        session.playbackEngine.syncFormatChain(reason: "bring up")
        var bringUpFailure: String?
        do {
            try await ensureMediaServerRunning(format: session.format)
        } catch {
            session.output.serverReady = session.http.port != 0
            bringUpFailure = error.localizedDescription
            session.log(.error, "MediaServer start: \(error.localizedDescription)")
        }
        publishBoundMediaServerEndpoints()
        do {
            try await armRendererURI(play: false)
        } catch {
            session.output.rendererConnected = session.output.sourceToSinkExclusive
            bringUpFailure = error.localizedDescription
            session.log(.error, "Output arm: \(error.localizedDescription)")
        }
        if let bringUpFailure {
            noteSinkFailure(bringUpFailure)
            session.log(.stream, "Not ready — serverReady=\(session.output.serverReady) rendererReady=\(session.output.rendererReady) rendererConnected=\(session.output.rendererConnected) dac=\(session.devices.selectedMonitorID != 0)")
        } else if canStartTap {
            session.captureModel.status = session.playbackEngine.activeSource.idleStatusLine
            session.log(.stream, session.playbackEngine.activeSource.readyLogMessage(in: session.playbackEngine))
        } else {
            session.lan.dlnaStatus = session.output.serverReady ? .serverOnly : .searching
            session.captureModel.status = "Waiting for Media Renderer or DAC…"
            session.log(.stream, "Not ready — serverReady=\(session.output.serverReady) rendererReady=\(session.output.rendererReady) rendererConnected=\(session.output.rendererConnected) dac=\(session.devices.selectedMonitorID != 0)")
        }
    }

    func markAppleMusicCapturePrepared() {
        appleMusicCapturePrepared = true
    }

    func resetAppleMusicCapturePrepared() {
        appleMusicCapturePrepared = false
    }

    func ensureAppleMusicCaptureReady() {
        guard !appleMusicCapturePrepared, !session.isPreview else { return }
        appleMusicCapturePrepared = true
        let task = Task { [weak session, weak self] in
            guard let session, let self else { return }
            await hijackLoopbackAtLaunch()
            await session.captureModel.preflightMicrophoneAccess()
            if session.isMusicSource {
                session.postControlSession(op: Int32(quantapControlSessionSettings))
            }
        }
        session.teardownBag.storeTask(task, forKey: "appleMusicCapturePrepare")
    }

    func noteAppBecameActive() {
        guard !session.isPreview else { return }
        session.lan.refreshLANAdapters()
        // Plist only — never Apple Events on focus (mix-rate Automation re-prompt).
        session.playbackEngine.activeSource.noteAppBecameActive(in: session.playbackEngine)
    }

    func armTap(force: Bool = false) {
        guard session.isMusicSource else { return }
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
        let task = Task { [weak session, weak self] in
            guard let session, let self else { return }
            await handshakeRendererCaps()
            let music = session.music.lastMusicFormat
            session.inputFormat = music
            let wanted = session.analyser.pipeFormat(for: music)
            session.format = wanted
            if session.isStreaming || session.captureModel.tapIOStartArmed, let actual = session.tapIOFormat, actual.matches(wanted) {
                session.tapIOFormat = actual
                session.syncCaptureUI()
                return
            }
            session.applyRememberedMusicChain()
        }
        session.teardownBag.replaceTask(task, forKey: "armTap")
    }

    func restoreRoutingOnQuit() {
        guard !didRestoreRoutingOnQuit else { return }
        didRestoreRoutingOnQuit = true
        session.localLibrary.stop()
        session.localLibrary.stopAllSecurityScope()
        session.flushPendingTonePersist()
        session.mixHALListenerStop()
        session.output.stopHTTPRendererTransportNow()
        quantap_dac_quit_close()
        session.isStreaming = false
        session.devices.alertOutputName = "—"
    }

    /// Disables App Nap/timer coalescing without `nice()`, which can invert real-time HAL IOProcs.
    func updateStreamingScheduler() {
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
                session.devices.selectedLoopbackID = match.id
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
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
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
        let want = session.devices.selectedMonitorID
        let bound = session.output.sourceToSinkOutputDeviceID
        guard LocalDACClock.shouldStopForDeviceChange(
            bound: bound,
            want: want,
            isLiveOrExclusive: session.output.sourceToSinkLive || session.output.sourceToSinkExclusive
        ) else { return }
        session.log(.stream, "Local DAC leave prior device before retarget")
        session.volume.sourceToSinkFadeOutThenHold(frames: StreamSession.dacSwitchFadeOut)
        session.localRenderer.outputDeviceID = want
    }

    private static func localDACNominalLagsPipe(_ have: Double?, pipeRate: Double) -> Bool {
        quantap_local_dac_nominal_lags_pipe(have == nil ? 0 : 1, have ?? 0, pipeRate) != 0
    }

    func localDACNominalLagsPipeAsync(_ pipe: StreamFormat) async -> Bool {
        let device = session.devices.selectedMonitorID
        guard device != 0 else { return false }
        return await localDACNominalLagsPipeAsync(pipe, device: device)
    }

    private func localDACNominalLagsPipeAsync(_ pipe: StreamFormat, device: AudioObjectID) async -> Bool {
        let have = await Task.detached(priority: .userInitiated) {
            HALAudioDevice.currentNominalRate(device)
        }.value
        return Self.localDACNominalLagsPipe(have, pipeRate: pipe.sampleRate)
    }

    /// Idle hog may reopen clock-only; live IO uses a silent Ready adopt so Nominal never changes while AUHAL is running.
    func reopenLocalDACIfNominalLagsPipe(_ pipe: StreamFormat) async {
        let device = session.devices.selectedMonitorID
        guard session.usesLocalDAC, device != 0, await localDACNominalLagsPipeAsync(pipe, device: device) else { return }
        let holdsUSB = session.playbackEngine.holdsPipeReadyUSB
        let live = session.output.sourceToSinkLive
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
            guard !Task.isCancelled, session.usesLocalDAC, session.devices.selectedMonitorID == device else { return }
            if await !localDACNominalLagsPipeAsync(pipe, device: device) { return }
            guard !Task.isCancelled, session.usesLocalDAC, session.devices.selectedMonitorID == device else { return }
        }
        _ = await requestEgress(
            format: pipe,
            reason: .readyOutput,
            outputDeviceID: device
        )
    }
}

private let usbChainWatchTrampoline: @convention(c) (UnsafeMutableRawPointer?) -> Void = { ctx in
    let token = ctx.map { UInt(bitPattern: $0) } ?? 0
    Task { @MainActor in
        CBridgeTokenRegistry.lookup(token, as: StreamSession.self)?.output.refreshUSBChainForSelectedMonitor()
    }
}

extension SessionOutputController {
    func startUSBChainWatch() {
        _ = quantap_usb_chain_watch_start(usbChainWatchTrampoline, session.hostPipeCommitCtx())
    }

    func stopUSBChainWatch() {
        quantap_usb_chain_watch_stop()
    }

    private static let usbChainProbeQueue = DispatchQueue(
        label: "com.quantap.usbChainProbe",
        qos: .userInitiated
    )

    func refreshUSBChainForSelectedMonitor() {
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
                guard let self, let session, !session.isPreview, session.devices.selectedMonitorID == deviceID else { return }
                session.setIfChanged(\.devices.usbChainText, chain)
                session.setIfChanged(\.devices.usbChainWarning, warning)
            }
        }
    }
}
