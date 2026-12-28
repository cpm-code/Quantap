import Foundation
import Network
@testable import Quantap
import Synchronization
import Testing

@Suite("Live Runtime Async Transitions & Hotplug", .serialized)
@MainActor
final class LiveRuntimeAsyncTransitionAndHotplugTests {
    static let threadedControl = SessionExecutionControl(manual: false, virtualClock: true)

    isolated deinit {
        SessionExecutionControl.activeOverride = nil
        SessionExecutionControl.activeLoopOverride.withLock { $0 = nil }
        SourceToSinkDeadlineBridge.endSyntheticTap()
        SourceToSinkDeadlineBridge.releaseRendererRing()
    }

    private func installThreadedControl() {
        let control = Self.threadedControl
        control.onMainNudge = nil
        SessionExecutionControl.activeOverride = control
        SessionExecutionControl.activeLoopOverride.withLock { $0 = control.loop }
    }

    private func makeRemoteRenderer(port: UInt16, name: String = "Studio Renderer") throws -> DLNARenderer {
        try DLNARenderer(
            name: name,
            location: #require(URL(string: "http://127.0.0.1:\(port)/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:\(port)/ctl"),
            connectionManagerURL: URL(string: "http://127.0.0.1:\(port)/cm"),
            kind: .remoteRenderer,
            udn: "uuid:studio-\(port)"
        )
    }

    @Test func asyncRandomizedTransitionsPreserveSessionInvariants() async throws {
        installThreadedControl()
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let soapServer = ConfigurableSOAPTransportServer()
        try soapServer.start()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            soapServer.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try makeRemoteRenderer(port: soapServer.port)
        session.lan.mergeRenderers([renderer])
        session.localLibrary.persistsQueueState = false
        session.localLibrary.fileBridge = makeNoopFileBridge()
        session.playbackEngine.upstreamSourceSetter = { _ in }

        var rngState: UInt64 = 0x5EED_CAFE_BABE_1234
        func nextRand() -> UInt64 {
            rngState = rngState &* 6_364_136_223_846_793_005 &+ 1_442_695_040_888_963_407
            return rngState >> 33
        }

        var stopTasks: [Task<Void, Never>] = []
        for step in 0..<40 {
            switch Int(nextRand() % 6) {
            case 0:
                session.playbackEngine.switchSource(to: .appleMusic)
            case 1:
                session.playbackEngine.switchSource(to: .localFiles)
            case 2:
                session.lan.setOutputModeState(.localDAC)
                session.lan.setLANMonitorEnabledState(true)
            case 3:
                session.lan.setOutputModeState(.remoteRenderer)
                session.lan.setLANMonitorEnabledState(false)
                session.lan.setSelectedRenderer(renderer)
            case 4:
                let mode: PipeModeTarget = (step % 2 == 0) ? .mixTimesL : .mix
                session.applyPipeMode(mode, reason: "async-fuzz-\(step)", persist: false)
            default:
                let stop = Task { @MainActor in
                    await session.output.stopStreaming()
                }
                stopTasks.append(stop)
            }
            if step % 3 == 0 {
                await Task.yield()
            }
            if step % 7 == 0 {
                session.transitions.cancel(lane: .remoteTransport)
                session.transitions.cancel(lane: .armTap)
            }
        }

        for task in stopTasks {
            await task.value
        }
        await session.output.stopStreaming()
        await session.localLibrary.stopTask?.value
        await session.pipeModeTask?.value
        await session.teardownBag.task(forKey: "upstreamSourceSwitch")?.value

        #expect(session.transitions.task(for: .remoteTransport) == nil)
        #expect(session.transitions.task(for: .armTap) == nil)
        #expect(session.transitions.task(for: .outputPipeline) == nil)
        #expect(session.transitions.task(for: .dacReopen) == nil)
        #expect(!(session.isStreaming))
        #expect(session.inputSource.audioSourceKind == session.playbackEngine.activeSource.kind)
    }

    @Test func localLibraryOverNetworkRendererFormatSwitchAndDSPReconfigure() async throws {
        installThreadedControl()
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let soapServer = ConfigurableSOAPTransportServer()
        try soapServer.start()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            soapServer.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        let renderer = try makeRemoteRenderer(port: soapServer.port)
        let caps = RendererCapabilities.make(
            rates: [StreamFormat.cdRate, StreamFormat.dvdTimes2, StreamFormat.cdTimes2],
            bits: [16, 24]
        )
        session.lan.mergeRenderers([renderer])
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        session.output.rendererCaps = caps
        session.gridHuntState = .playing
        session.playbackEngine.upstreamSourceSetter = { _ in }
        session.playbackEngine.switchSource(to: .localFiles)

        let controller = session.localLibrary
        controller.persistsQueueState = false

        struct MockStatus {
            var active = true
            var paused = false
            var formatSwitchPending = false
            var sampleRate = StreamFormat.cdRate
            var bitsPerSample = 16
            var totalFrames: UInt64 = 44_100 * 60
            var transitionGen: UInt64 = 0
        }

        let reconfigureCalls = Mutex<[(Int, Bool, Int)]>([])
        let advanceCalls = Mutex<[(Int, Int)]>([])
        let pausedCalls = Mutex<[Bool]>([])
        let statusState = Mutex(MockStatus())

        controller.fileBridge = FilePlaybackControlBridge(
            start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
            stop: {
                statusState.withLock { $0.active = false }
            },
            setPaused: { paused in
                pausedCalls.withLock { $0.append(paused) }
                statusState.withLock { $0.paused = paused }
            },
            seek: { _ in true },
            reconfigure: { _, bits, dspOn, mult, _ in
                reconfigureCalls.withLock { $0.append((Int(bits), dspOn, Int(mult))) }
                return true
            },
            advanceFormatSwitch: { bits, mult, _ in
                advanceCalls.withLock { $0.append((Int(bits), Int(mult))) }
                statusState.withLock {
                    $0.formatSwitchPending = false
                    $0.sampleRate = StreamFormat.dvdTimes2
                    $0.bitsPerSample = 24
                    $0.transitionGen &+= 1
                }
                return true
            },
            setNext: { _, _, _, _ in true },
            status: {
                statusState.withLock { st in
                    LocalFilePlaybackStatus(
                        active: st.active, paused: st.paused, formatSwitchPending: st.formatSwitchPending, reachedEOF: false,
                        sampleRate: st.sampleRate, currentFrame: 0, totalFrames: st.totalFrames, transitionGen: st.transitionGen
                    )
                }
            }
        )

        let info44 = LocalAudioFileInfo(sampleRate: StreamFormat.cdRate, bitsPerSample: 16, channels: 2, totalFrames: 44_100 * 60, codec: "FLAC")
        let info96 = LocalAudioFileInfo(sampleRate: StreamFormat.dvdTimes2, bitsPerSample: 24, channels: 2, totalFrames: 96_000 * 60, codec: "FLAC")
        controller.queue = [
            LocalQueueItem(url: URL(fileURLWithPath: "/music/t1-44.flac"), info: info44, metadata: nil),
            LocalQueueItem(url: URL(fileURLWithPath: "/music/t2-96.flac"), info: info96, metadata: nil),
        ]
        controller.currentIndex = 0

        controller.startQueueItem(at: 0)
        await controller.startTask?.value
        await controller.teardownBag.task(forKey: "httpOutput")?.value
        #expect(controller.isPlaying)
        #expect(session.http.port > 0)
        #expect(abs(session.format.sampleRate - StreamFormat.cdRate) < 1.0)
        let initialActions = soapServer.actions
        #expect(initialActions.contains("SetAVTransportURI"))
        #expect(initialActions.contains("Play"))

        // Mid-playback DSP toggle triggers live reconfigure and HTTP transport refresh.
        session.applyPipeMode(.mixTimesL, reason: "e2e-lib-dsp-on", persist: false)
        controller.reconfigureActivePlaybackIfNeeded()
        await controller.reconfigureTask?.value
        await controller.teardownBag.task(forKey: "httpOutput")?.value
        #expect(controller.liveReconfigureCount >= 1)
        #expect(reconfigureCalls.withLock { $0.contains { $0.1 == true } })

        // Mid-queue format switch (44.1/16 -> 96/24) updates HTTP format and announces Play.
        let actionsBeforeSwitch = soapServer.actions.count
        statusState.withLock { $0.formatSwitchPending = true }
        controller.pollPlaybackStatus()
        await controller.formatSwitchTask?.value
        await controller.teardownBag.task(forKey: "httpOutput")?.value
        #expect(controller.currentIndex == 1)
        #expect(advanceCalls.withLock { !$0.isEmpty })
        #expect(abs(session.format.sampleRate - StreamFormat.dvdTimes2) < 1.0)
        let switchActions = Array(soapServer.actions.dropFirst(actionsBeforeSwitch))
        #expect(switchActions.contains("SetAVTransportURI"))
        #expect(switchActions.contains("Play"))

        // Pause -> resume -> stop lifecycle.
        controller.togglePlayPause()
        try await Task.sleep(for: .milliseconds(30))
        #expect(controller.isPaused)
        #expect(pausedCalls.withLock { $0.contains(true) })

        controller.togglePlayPause()
        await controller.teardownBag.task(forKey: "httpOutput")?.value
        #expect(!(controller.isPaused))
        #expect(pausedCalls.withLock { $0.contains(false) })

        controller.stop()
        await controller.stopTask?.value
        #expect(!(controller.isPlaying))
        #expect(soapServer.actions.contains("Stop"))
    }

    @Test func deviceHotplugAndRendererSOAPFaultRecovery() async throws {
        installThreadedControl()
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let soapServer = ConfigurableSOAPTransportServer()
        try soapServer.start()
        defer {
            session.localLibrary.stop()
            session.http.stop()
            soapServer.stop()
            quantap_source_to_sink_test_clear_slots()
        }

        // Unplug with no safe replacement while using Local DAC stops streaming cleanly; replug retargets.
        session.lan.setOutputModeState(.localDAC)
        session.lan.setLANMonitorEnabledState(true)
        session.setIsStreaming(true)
        session.output.setMonitorLive(true)
        session.phase = .playing
        await session.devices.handleMonitorUnplugged(replacement: 0)
        #expect(!(session.output.monitorLive))
        #expect(!(session.isStreaming))

        await session.devices.handleMonitorReplugged(replacement: 0)
        await session.devices.dacRetargetTask?.value

        // SOAP fault 701 ("Transition not available") on Stop is tolerated and continues to SetAVTransportURI + Play.
        let renderer = try makeRemoteRenderer(port: soapServer.port)
        try session.http.start(format: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        session.gridHuntState = .playing
        session.lan.mergeRenderers([renderer])
        session.lan.setSelectedRenderer(renderer)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)

        soapServer.setStopFaultCode(701)
        soapServer.clearActions()
        session.setIsStreaming(true)
        await session.output.playRemoteHTTP()
        #expect(soapServer.actions == ["Stop", "SetAVTransportURI", "Play"])
        #expect(session.lan.dlnaStatus == .playing)

        // SOAP fault 500 on Stop aborts SetAVTransportURI/Play and marks failure cleanly.
        soapServer.setStopFaultCode(500)
        soapServer.clearActions()
        session.lan.setDLNAStatus(.stopped)
        await session.output.playRemoteHTTP()
        #expect(soapServer.actions == ["Stop"])
        #expect(session.lan.dlnaStatus != .playing)
        #expect(DashboardStatusBadge.isFailure(session.captureModel.status))
    }
}

private func makeNoopFileBridge() -> FilePlaybackControlBridge {
    FilePlaybackControlBridge(
        start: { _, _, _, _, _, _, _, _, _, _, _, _ in true },
        stop: {},
        setPaused: { _ in },
        seek: { _ in true },
        reconfigure: { _, _, _, _, _ in true },
        advanceFormatSwitch: { _, _, _ in true },
        setNext: { _, _, _, _ in true },
        status: {
            LocalFilePlaybackStatus(
                active: false, paused: false, formatSwitchPending: false, reachedEOF: false,
                sampleRate: 44_100, currentFrame: 0, totalFrames: 0, transitionGen: 0
            )
        }
    )
}

private final class ConfigurableSOAPTransportServer: Sendable {
    private struct State {
        var listener: NWListener?
        var actions: [String] = []
        var stopFaultCode: Int?
        var port: UInt16 = 0
    }

    private let state = Mutex(State())

    var port: UInt16 {
        state.withLock { $0.port }
    }

    var actions: [String] {
        state.withLock { $0.actions }
    }

    func setStopFaultCode(_ code: Int?) {
        state.withLock { $0.stopFaultCode = code }
    }

    func clearActions() {
        state.withLock { $0.actions.removeAll() }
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
        listener.start(queue: DispatchQueue(label: "quantap.test.soap.e2e"))
        guard ready.wait(timeout: .now() + 2) == .success, let assigned = listener.port else {
            throw URLError(.cannotConnectToHost)
        }
        state.withLock {
            $0.listener = listener
            $0.port = assigned.rawValue
        }
    }

    func stop() {
        let listener = state.withLock { st -> NWListener? in
            let l = st.listener
            st.listener = nil
            return l
        }
        listener?.cancel()
    }

    private func accept(_ connection: NWConnection) {
        connection.start(queue: DispatchQueue(label: "quantap.test.soap.e2e.conn"))
        connection.receive(minimumIncompleteLength: 1, maximumLength: 16_384) { [weak self] data, _, _, _ in
            guard let self else {
                connection.cancel()
                return
            }
            let text = data.flatMap { String(data: $0, encoding: .utf8) } ?? ""
            let action = if text.contains("#Stop") || text.contains(">Stop<") || text.contains("Stop>") {
                "Stop"
            } else if text.contains("SetAVTransportURI") {
                "SetAVTransportURI"
            } else if text.contains("#Play") || text.contains(">Play<") {
                "Play"
            } else {
                "other"
            }
            let faultCode = state.withLock { st -> Int? in
                st.actions.append(action)
                return action == "Stop" ? st.stopFaultCode : nil
            }
            let response: String
            if let faultCode {
                let soap = "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><s:Fault><detail><UPnPError><errorCode>\(faultCode)</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>"
                response = "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: \(soap.utf8.count)\r\nConnection: close\r\n\r\n\(soap)"
            } else {
                let soap = "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:\(action)Response xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"/></s:Body></s:Envelope>"
                response = "HTTP/1.1 200 OK\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: \(soap.utf8.count)\r\nConnection: close\r\n\r\n\(soap)"
            }
            connection.send(content: Data(response.utf8), completion: .contentProcessed { _ in
                connection.cancel()
            })
        }
    }
}
