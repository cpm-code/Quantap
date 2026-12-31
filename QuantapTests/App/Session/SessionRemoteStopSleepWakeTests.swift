import Foundation
import Network
@testable import Quantap
import Synchronization
import Testing

@MainActor
final class SessionRemoteStopSleepWakeTests {
    @Test func remoteStopFailureLeavesPlayUnsent() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        session.gridHuntState = .playing
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://127.0.0.1:9/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:9/ctl"),
            connectionManagerURL: URL(string: "http://127.0.0.1:9/cm"),
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        await session.output.playRemoteHTTP()
        #expect(session.captureModel.status.hasPrefix("Remote renderer failed"))
        #expect(DashboardStatusBadge.isFailure(session.captureModel.status))
        #expect(session.lan.dlnaStatus != .playing)
    }

    @Test func remoteStopFailureDoesNotSendSetURIOrPlay() async throws {
        let recorder = AVTransportSOAPRecorder()
        try recorder.start()
        defer { recorder.stop() }
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        session.gridHuntState = .playing
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://127.0.0.1:\(recorder.port)/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:\(recorder.port)/ctl"),
            connectionManagerURL: URL(string: "http://127.0.0.1:\(recorder.port)/cm"),
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        await session.output.playRemoteHTTP()
        #expect(recorder.actions == ["Stop"])
        #expect(session.captureModel.status.hasPrefix("Remote renderer failed"))
        #expect(session.lan.dlnaStatus != .playing)
    }

    @Test func rendererOnlyStartRefreshesCaps() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://127.0.0.1:9/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:9/ctl"),
            connectionManagerURL: URL(string: "http://127.0.0.1:9/cm"),
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.output.rendererReady = true
        session.output.serverReady = true
        session.output.rendererConnected = true
        session.music.lastMusicFormat = StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2)
        #expect(session.output.canStartTap)
        let before = session.output.capsHandshakeGeneration
        await session.output.startMusicTapStreaming()
        #expect(session.output.capsHandshakeGeneration > before)
        #expect(!session.usesLocalDAC)
        #expect(session.usesRemoteHTTP)
        await session.output.stopStreaming()
    }

    @Test(arguments: [
        (OutputMode.localDAC, true),
        (OutputMode.localRenderer, true),
        (OutputMode.remoteRenderer, false),
    ])
    func wakeAfterSleepStopClearsStreamingLatch(mode: OutputMode, lanMonitor: Bool) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(mode)
        session.lan.setLANMonitorEnabledState(lanMonitor)
        if mode == .remoteRenderer {
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Living Room",
                location: #require(URL(string: "http://127.0.0.1:9/desc.xml")),
                controlURL: URL(string: "http://127.0.0.1:9/ctl"),
                connectionManagerURL: URL(string: "http://127.0.0.1:9/cm"),
                kind: .remoteRenderer,
                udn: "uuid:living-room"
            ))
        }
        session.setIsStreaming(true)
        session.output.setMonitorLive(true)
        session.phase = .playing
        session.handleSystemDidWake()
        #expect(!session.isStreaming)
        #expect(session.phase == .monitoring)
        #expect(!session.output.monitorLive)
        #expect(session.captureModel.status == OutputSinkChrome.sleepStoppedLine)
        if mode == .remoteRenderer {
            #expect(!session.usesLocalDAC)
            #expect(session.usesRemoteHTTP)
        } else {
            #expect(session.usesLocalDAC)
        }
    }

    @Test func restoreSessionAfterSleepClearsStreamingLatch() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.setIsStreaming(true)
        session.phase = .playing
        session.output.setMonitorLive(true)
        #expect(session.restoreSessionAfterSleep())
        #expect(!session.isStreaming)
        #expect(!session.output.monitorLive)
        #expect(!session.restoreSessionAfterSleep())
    }

    @Test func chromeRefreshCopiesLocalDACLiveIntoMonitorLive() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        session.output.setMonitorLive(true)
        session.analyser.refreshSessionChrome(anyWindowVisible: false)
        #expect(session.usesLocalDAC)
        #expect(session.output.monitorLive == (session.output.currentSourceToSinkDACChrome().live != 0))
    }

    @Test func wakeLeavesIdleSessionUnchanged() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.setIsStreaming(false)
        session.phase = .monitoring
        session.captureModel.status = "Monitoring"
        session.handleSystemDidWake()
        #expect(!session.isStreaming)
        #expect(session.phase == .monitoring)
        #expect(session.captureModel.status == "Monitoring")
    }

    @Test func wakeStopsActiveLocalLibraryPlaybackAndCancelsArmRendererURI() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.applyInputSourceMode(.localFiles)
        session.setIsStreaming(true)
        session.phase = .playing
        session.output.setMonitorLive(true)
        session.output.armRendererURITask.run { _ in
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(5))
            }
        }
        #expect(session.output.armRendererURITask.isRunning)
        session.handleSystemDidWake()
        #expect(!session.output.armRendererURITask.isRunning)
        #expect(!session.isStreaming)
        #expect(session.phase == .monitoring)
        #expect(!session.output.monitorLive)
        #expect(!session.localLibrary.isPlaying)
        #expect(session.captureModel.status == OutputSinkChrome.sleepStoppedLine)
    }

    @Test func offMainFlowPushPopAndRebuildReasonStayOffMain() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let ctxBits = UInt(bitPattern: session.hostPipeCommitCtx())
        #expect(session.hostPipeCommitScratch.flowFrameCount == 1)
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            DispatchQueue.global().async {
                let ctx = UnsafeMutableRawPointer(bitPattern: ctxBits)!
                quantap_host_flow_push(ctx)
                "off-main rebuild".withCString { reason in
                    quantap_host_set_text(ctx, Int32(quantapHostTextRebuildReason), reason)
                }
                cont.resume()
            }
        }
        #expect(session.hostPipeCommitScratch.flowFrameCount == 2)
        #expect(session.hostPipeCommitScratch.rebuildReason == "off-main rebuild")
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            DispatchQueue.global().async {
                quantap_host_flow_pop(UnsafeMutableRawPointer(bitPattern: ctxBits)!)
                cont.resume()
            }
        }
        #expect(session.hostPipeCommitScratch.flowFrameCount == 1)
    }

    @Test func offMainBoundPerformAppliesOnlyAfterMainDrain() async {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.registerHostPipeCommitCallbacksIfNeeded()
        let before = session.dsp.upsampleMultiplier
        let want = before == 4 ? 2 : 4
        let ctxBits = UInt(bitPattern: session.hostPipeCommitCtx())
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            DispatchQueue.global().async {
                var effect = QuantapHostEffect()
                effect.duties = UInt32(quantapDSPMultiplierDutyApply)
                effect.liveMultiplier = Int32(want)
                quantap_host_perform_effect(
                    UnsafeMutableRawPointer(bitPattern: ctxBits)!,
                    Int32(quantapDSPMultiplierHostApplyEffect),
                    &effect
                )
                cont.resume()
            }
        }
        #expect(session.dsp.upsampleMultiplier == before)
        session.applyPendingHostPipePerforms()
        #expect(session.dsp.upsampleMultiplier == want)
    }

    @Test func offMainBoundPerformNudgesLiveControlToDrainOnMain() async {
        let control = SessionExecutionControl(manual: false)
        let prevControl = SessionExecutionControl.activeOverride
        let prevLoop = SessionExecutionControl.activeLoopOverride.withLock { $0 }
        SessionExecutionControl.activeOverride = control
        SessionExecutionControl.activeLoopOverride.withLock { $0 = control.loop }
        defer {
            SessionExecutionControl.activeOverride = prevControl
            SessionExecutionControl.activeLoopOverride.withLock { $0 = prevLoop }
        }

        let session = StreamSession(preview: .idle)
        session.registerHostPipeCommitCallbacksIfNeeded()
        control.onMainNudge = { [weak session] in
            session?.applyPendingHostPipePerforms()
        }
        _ = session.makeSessionExecutionPlayBindings()
        defer { session.clearPlayPath() }

        let targetPipe = session.analyser.pipeFormat(for: session.analyser.tapClockFormat())
        let staleRate = targetPipe.sampleRate == 96_000 ? 44_100.0 : 96_000.0
        session.format = StreamFormat(sampleRate: staleRate, bitDepth: 16, channels: 2)
        let ctxBits = UInt(bitPattern: session.hostPipeCommitCtx())
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            DispatchQueue.global().async {
                var effect = QuantapHostEffect()
                effect.duties = UInt32(quantapPipeCommitDutyPublishFormat)
                quantap_host_perform_effect(
                    UnsafeMutableRawPointer(bitPattern: ctxBits)!,
                    Int32(quantapPipeCommitHostApplyEffect),
                    &effect
                )
                cont.resume()
            }
        }

        let deadline = Date().addingTimeInterval(2.0)
        while session.format != targetPipe, Date() < deadline {
            try? await Task.sleep(nanoseconds: 5_000_000)
        }
        #expect(session.format == targetPipe)
    }
}

private final class AVTransportSOAPRecorder: @unchecked Sendable {
    private let lock = NSLock()
    private var listener: NWListener?
    private var recorded: [String] = []
    private(set) var port: UInt16 = 0

    var actions: [String] {
        lock.lock()
        defer { lock.unlock() }
        return recorded
    }

    func start() throws {
        let params = NWParameters.tcp
        params.requiredLocalEndpoint = .hostPort(host: .ipv4(.loopback), port: .any)
        let listener = try NWListener(using: params)
        let ready = DispatchSemaphore(value: 0)
        listener.stateUpdateHandler = { state in
            if case .ready = state { ready.signal() }
            if case .failed = state { ready.signal() }
        }
        listener.newConnectionHandler = { [weak self] connection in
            self?.accept(connection)
        }
        listener.start(queue: DispatchQueue(label: "quantap.test.avtransport"))
        guard ready.wait(timeout: .now() + 2) == .success, let assigned = listener.port else {
            throw URLError(.cannotConnectToHost)
        }
        self.listener = listener
        port = assigned.rawValue
    }

    func stop() {
        listener?.cancel()
        listener = nil
    }

    private func accept(_ connection: NWConnection) {
        connection.start(queue: DispatchQueue(label: "quantap.test.avtransport.conn"))
        connection.receive(minimumIncompleteLength: 1, maximumLength: 16_384) { [weak self] data, _, _, _ in
            let text = data.flatMap { String(data: $0, encoding: .utf8) } ?? ""
            self?.note(text)
            let body = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
            connection.send(content: Data(body.utf8), completion: .contentProcessed { _ in
                connection.cancel()
            })
        }
    }

    private func note(_ request: String) {
        let action = if request.contains("#Stop") || request.contains(">Stop<") || request.contains("Stop>") {
            "Stop"
        } else if request.contains("SetAVTransportURI") {
            "SetAVTransportURI"
        } else if request.contains("#Play") || request.contains(">Play<") {
            "Play"
        } else {
            "other"
        }
        lock.lock()
        recorded.append(action)
        lock.unlock()
    }
}
