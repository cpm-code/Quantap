@testable import Quantap
import Testing

@Suite(.serialized)
@MainActor
final class SessionOutputListenTests {
    @Test func selectedRemoteRendererShowsVolumeOnlyWhenRenderingControlExists() throws {
        let session = StreamSession(preview: .idle)
        #expect(!session.showsRemoteRendererVolume)
        #expect(session.showsVolumeControls == session.showsDAC)

        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        let noRC = try DLNARenderer(
            name: "Plain",
            location: #require(URL(string: "http://192.168.1.9:9000/desc.xml")),
            controlURL: URL(string: "http://192.168.1.9:9000/AVTransport/ctrl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer
        )
        session.lan.setSelectedRenderer(noRC)
        #expect(!session.showsDAC)
        #expect(!session.showsRemoteRendererVolume)
        #expect(!session.showsVolumeControls)
        session.volume.setRemoteRendererVolume(20)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        session.volume.toggleRemoteRendererMute()
        #expect(!session.volume.remoteRendererMuted)
        session.volume.nudgeOutputVolume(-1)
        #expect(session.volume.remoteRendererVolumePercent == 100)

        let withRC = try DLNARenderer(
            name: "LSX",
            location: #require(URL(string: "http://192.168.86.200:9000/DeviceDescription.xml")),
            controlURL: URL(string: "http://192.168.86.200:9000/AVTransport/ctrl"),
            connectionManagerURL: nil,
            renderingControlURL: URL(string: "http://192.168.86.200:9000/RenderingControl/ctrl"),
            kind: .remoteRenderer
        )
        session.lan.setSelectedRenderer(withRC)
        #expect(session.showsRemoteRendererVolume)
        #expect(session.showsVolumeControls)
        #expect(!session.showsDAC)
        session.volume.setRemoteRendererVolume(33)
        #expect(session.volume.remoteRendererVolumePercent == 33)
        #expect(session.volume.remoteRendererVolumeRow == "33%")
        session.volume.toggleRemoteRendererMute()
        #expect(session.volume.remoteRendererMuted)
        #expect(session.volume.remoteRendererVolumeRow == "Mute")
        session.volume.setRemoteRendererVolume(50)
        #expect(!session.volume.remoteRendererMuted)
        session.volume.nudgeRemoteRendererVolume(2)
        #expect(session.volume.remoteRendererVolumePercent == 52)
        session.volume.nudgeOutputVolume(-2)
        #expect(session.volume.remoteRendererVolumePercent == 50)
        session.volume.setRemoteRendererVolume(200)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        session.volume.nudgeRemoteRendererVolume(1)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        session.volume.triggerPanicMute()
        #expect(session.volume.remoteRendererMuted)
        session.diagnostics.setBitExactDiagnosticActive(true)
        session.volume.outputMuted = false
        session.volume.triggerPanicMute()
        #expect(!session.volume.outputMuted)
        #expect(session.volume.remoteRendererMuted)
        session.diagnostics.setBitExactDiagnosticActive(false)

        session.lan.setSelectedRenderer(noRC)
        #expect(!session.showsRemoteRendererVolume)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        #expect(!session.volume.remoteRendererMuted)

        session.lan.setSelectedRenderer(withRC)
        session.lan.setLANMonitorEnabledState(true)
        #expect(session.showsDAC)
        #expect(session.showsRemoteRendererVolume)
        session.volume.setRemoteRendererVolume(40)
        session.volume.nudgeOutputVolume(2)
        #expect(session.volume.remoteRendererVolumePercent == 42)

        session.lan.setOutputModeState(.localDAC)
        session.lan.setSelectedRenderer(.localDAC)
        #expect(!session.showsRemoteRendererVolume)
        #expect(session.showsVolumeControls == session.showsDAC)
    }

    @Test func remoteRendererNudgeWaitsForVolumeLoadAndOutputModeResyncs() throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let withRC = try DLNARenderer(
            name: "LSX",
            location: #require(URL(string: "http://127.0.0.1:9/DeviceDescription.xml")),
            controlURL: URL(string: "http://127.0.0.1:9/AVTransport/ctrl"),
            connectionManagerURL: nil,
            renderingControlURL: URL(string: "http://127.0.0.1:9/RenderingControl/ctrl"),
            kind: .remoteRenderer
        )
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        session.lan.setSelectedRenderer(withRC)

        #expect(!session.volume.remoteRendererVolumeLoaded)
        #expect(session.volume.remoteRendererVolumeRow == "—")
        session.volume.nudgeRemoteRendererVolume(-1)
        session.volume.nudgeOutputVolume(-1)
        session.volume.toggleRemoteRendererMute()
        #expect(!session.volume.remoteRendererMuted)
        #expect(session.volume.remoteRendererVolumePercent == 100)
        #expect(session.volume.remoteRendererVolumeRow == "—")

        session.volume.setRemoteRendererVolume(40)
        #expect(session.volume.remoteRendererVolumeLoaded)
        #expect(session.volume.remoteRendererVolumePercent == 40)
        session.volume.nudgeRemoteRendererVolume(-1)
        #expect(session.volume.remoteRendererVolumePercent == 39)

        session.lan.setOutputModeState(.localDAC)
        #expect(!session.volume.remoteRendererVolumeLoaded)
        #expect(session.volume.remoteRendererVolumePercent == 100)
    }

    struct SinkFailureStatusCase: Sendable {
        let remote: Bool
        let startHTTP: Bool
        let dropControlURL: Bool
        let wantPrefix: String
        let wantNoControlURL: Bool
    }

    @Test(arguments: [
        SinkFailureStatusCase(
            remote: false, startHTTP: false, dropControlURL: false,
            wantPrefix: "Renderer failed", wantNoControlURL: false
        ),
        SinkFailureStatusCase(
            remote: false, startHTTP: true, dropControlURL: true,
            wantPrefix: "Renderer failed", wantNoControlURL: true
        ),
        SinkFailureStatusCase(
            remote: true, startHTTP: false, dropControlURL: false,
            wantPrefix: "Remote renderer failed", wantNoControlURL: false
        ),
        SinkFailureStatusCase(
            remote: true, startHTTP: true, dropControlURL: true,
            wantPrefix: "Remote renderer failed", wantNoControlURL: true
        ),
    ])
    func sinkFailureWritesTheStatusLine(_ c: SinkFailureStatusCase) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        if c.startHTTP {
            try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        }
        session.gridHuntState = .playing
        if c.remote {
            session.lan.setOutputModeState(.remoteRenderer)
            session.lan.setLANMonitorEnabledState(false)
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Living Room",
                location: #require(URL(string: "http://127.0.0.1:9/desc.xml")),
                controlURL: c.dropControlURL ? nil : URL(string: "http://127.0.0.1:9/ctl"),
                connectionManagerURL: nil,
                kind: .remoteRenderer,
                udn: "uuid:living-room"
            ))
            await session.output.playRemoteHTTP()
        } else {
            session.lan.setOutputModeState(.localRenderer)
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Local",
                location: #require(URL(string: "http://127.0.0.1:9/desc.xml")),
                controlURL: c.dropControlURL ? nil : URL(string: "http://127.0.0.1:9/ctl"),
                connectionManagerURL: nil,
                kind: .localRenderer,
                udn: "uuid:local"
            ))
            await session.output.armRendererURILoggingFailure(play: false)
        }
        #expect(session.captureModel.status.hasPrefix(c.wantPrefix))
        #expect(DashboardStatusBadge.isFailure(session.captureModel.status))
        if c.wantNoControlURL {
            #expect(session.lan.dlnaStatus == .noControlURL)
        } else {
            #expect(session.lan.dlnaStatus.kind == Int32(quantapDLNATransportFailed))
        }
    }

    @Test(arguments: [true, false])
    func lanRetargetPublishesTheLiveStreamURL(_ remote: Bool) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer { session.http.stop() }
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        if remote {
            session.lan.setOutputModeState(.remoteRenderer)
            session.lan.setLANMonitorEnabledState(false)
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Living Room",
                location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
                controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
                connectionManagerURL: nil,
                kind: .remoteRenderer,
                udn: "uuid:living-room"
            ))
        } else {
            session.lan.setOutputModeState(.localRenderer)
        }
        session.lan.streamURL = URL(string: "http://10.0.0.9:9/stale.wav")
        session.lan.retargetLANOnAdapter()
        let want = remote ? session.http.lanStreamURL : session.http.loopbackStreamURL
        #expect(session.lan.streamURL == want)
        #expect(session.lan.serverLANURL == session.http.lanStreamURL)
    }

    private func playLocalRendererHop(_ session: StreamSession) async throws {
        try session.localRenderer.start()
        let device = try #require(await session.localRenderer.waitUntilListening())
        try session.http.start(format: StreamFormat(sampleRate: 44_100, bitDepth: 16, channels: 2))
        let pcmServer = session.http
        session.localRenderer.streamPort = { pcmServer.port }
        session.lan.setSelectedRenderer(device)
        session.lan.setOutputModeState(.localRenderer)
        session.gridHuntState = .playing
        let control = try #require(device.controlURL)
        let stream = try #require(session.http.loopbackStreamURL)
        try await AVTransport.setURI(
            controlURL: control,
            streamURL: stream,
            format: session.http.format,
            body: session.http.streamBody
        )
        try await AVTransport.play(controlURL: control)
        for _ in 0..<40 {
            if session.localRenderer.hopState.isPlaying
                || session.localRenderer.hopState == .transitioning {
                break
            }
            try await Task.sleep(for: .milliseconds(25))
        }
        #expect(
            session.localRenderer.hopState.isPlaying
                || session.localRenderer.hopState == .transitioning
        )
        session.lan.setDLNAStatus(.playing)
    }

    @Test(arguments: [
        (dacChange: false, switchToLocalDAC: false),
        (dacChange: true, switchToLocalDAC: false),
        (dacChange: false, switchToLocalDAC: true),
    ])
    func localRendererStopHaltsTheHop(_ c: (dacChange: Bool, switchToLocalDAC: Bool)) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.http.stop()
            session.localRenderer.cancelPull()
        }
        try await playLocalRendererHop(session)
        session.setIsStreaming(true)
        session.phase = .playing
        session.output.setMonitorLive(true)

        if c.switchToLocalDAC {
            session.output.setOutputMode(.localDAC)
            for _ in 0..<40 {
                if session.localRenderer.hopState == .stopped, session.lan.dlnaStatus != .playing { break }
                try await Task.sleep(for: .milliseconds(25))
            }
        } else if c.dacChange {
            await session.devices.stopStreamingForDACChange()
        } else {
            await session.output.stopStreaming()
        }

        #expect(session.localRenderer.hopState == .stopped)
        #expect(session.lan.dlnaStatus != .playing)
        if !c.switchToLocalDAC {
            #expect(!session.isStreaming)
            #expect(!session.output.monitorLive)
        }
    }

    @Test(arguments: [
        (streaming: true, discoveredEmpty: true, wantKept: true),
        (streaming: true, discoveredEmpty: false, wantKept: true),
        (streaming: false, discoveredEmpty: true, wantKept: false),
        (streaming: false, discoveredEmpty: false, wantKept: false),
    ])
    func liveRemoteSelectionSurvivesADiscoveryMiss(_ c: (streaming: Bool, discoveredEmpty: Bool, wantKept: Bool)) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let selected = try DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        )
        let other = try DLNARenderer(
            name: "Kitchen",
            location: #require(URL(string: "http://192.168.1.51:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.51:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:kitchen"
        )
        let previous = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey)
        defer {
            if let previous {
                AppSettingsStore.defaults.set(previous, forKey: StreamSession.lastRemoteRendererProfileKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
            }
        }
        AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
        session.lan.mergeRenderers([selected], localDevice: nil)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setSelectedRenderer(selected)
        session.setIsStreaming(c.streaming)
        session.lan.mergeRenderers(c.discoveredEmpty ? [] : [other], localDevice: nil)
        if c.wantKept {
            #expect(session.lan.selectedRenderer?.id == selected.id)
        } else {
            #expect(session.lan.selectedRenderer == nil)
        }
    }

    @Test(arguments: [false, true])
    func switchingToRemoteWithoutAPickStopsThePreviousHTTPHop(_ streaming: Bool) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.http.stop()
            session.localRenderer.cancelPull()
        }
        try await playLocalRendererHop(session)
        session.setIsStreaming(streaming)
        session.phase = streaming ? .playing : .monitoring
        let previous = AppSettingsStore.defaults.string(forKey: StreamSession.lastRemoteRendererProfileKey)
        defer {
            if let previous {
                AppSettingsStore.defaults.set(previous, forKey: StreamSession.lastRemoteRendererProfileKey)
            } else {
                AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
            }
        }
        AppSettingsStore.defaults.removeObject(forKey: StreamSession.lastRemoteRendererProfileKey)
        session.output.setOutputMode(.remoteRenderer)
        for _ in 0..<40 {
            if session.localRenderer.hopState == .stopped { break }
            try await Task.sleep(for: .milliseconds(25))
        }
        #expect(session.lan.selectedRenderer == nil)
        #expect(session.localRenderer.hopState == .stopped)
        #expect(session.lan.dlnaStatus != .playing)
    }

    @Test func quitStopsTheLocalRendererHop() async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.http.stop()
            session.localRenderer.cancelPull()
        }
        try await playLocalRendererHop(session)
        session.setIsStreaming(true)
        session.output.restoreRoutingOnQuit()
        for _ in 0..<40 {
            if session.localRenderer.hopState == .stopped { break }
            try await Task.sleep(for: .milliseconds(25))
        }
        #expect(session.localRenderer.hopState == .stopped)
        #expect(session.lan.dlnaStatus != .playing)
        #expect(!session.isStreaming)
    }

    @Test(arguments: [
        (monitorID: AudioObjectID(0), loopback: false, want: "No Local DAC"),
        (monitorID: AudioObjectID(7), loopback: true, want: "cannot play into"),
    ])
    func localRendererPlayWithoutAUsableDACWritesTheFailedLine(
        _ c: (monitorID: AudioObjectID, loopback: Bool, want: String)
    ) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localRenderer)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Quantap Test",
            location: #require(URL(string: "http://127.0.0.1:8200/desc.xml")),
            controlURL: URL(string: "http://127.0.0.1:8200/ctl"),
            connectionManagerURL: nil,
            kind: .localRenderer,
            udn: "uuid:local"
        ))
        session.devices.setSelectedMonitorID(c.monitorID)
        session.devices.monitorOutputName = "Mojo 2"
        if c.loopback {
            session.devices.captureKind = .loopback
            session.devices.setSelectedLoopbackID(c.monitorID)
            session.devices.loopbackDeviceName = "BlackHole"
        }
        session.gridHuntState = .playing
        await session.output.commandRendererPlay()
        #expect(session.captureModel.status.hasPrefix("Renderer failed"))
        #expect(session.captureModel.status.contains(c.want))
        #expect(session.lan.dlnaStatus.kind == Int32(quantapDLNATransportFailed))
    }

    @Test(arguments: [
        (monitor: true, selectedRemote: false, wantLive: true),
        (monitor: false, selectedRemote: false, wantLive: false),
        (monitor: true, selectedRemote: true, wantLive: true),
    ])
    func liveStatusRewritesTheStreamingSinkName(
        _ c: (monitor: Bool, selectedRemote: Bool, wantLive: Bool)
    ) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.monitorOutputName = "Mojo 2"
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(c.monitor)
        if c.selectedRemote {
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Living Room",
                location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
                controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
                connectionManagerURL: nil,
                kind: .remoteRenderer,
                udn: "uuid:living-room"
            ))
            session.lan.setDLNAStatus(.playing)
            session.telemetry.httpClientCount = 1
            session.output.noteRemoteHTTPClients(1)
        }
        session.setIsStreaming(true)
        session.phase = .playing
        session.captureModel.status = "Streaming 24-bit 44.1 kHz → Old Sink"
        var liveChrome = QuantapSourceToSinkDACChrome()
        liveChrome.playing = 1
        liveChrome.live = c.monitor ? 1 : 0
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: liveChrome, syncMenuBar: false)
        if c.wantLive {
            #expect(session.captureModel.status == session.output.sourceToSinkLiveStatus)
            #expect(session.captureModel.status != "Streaming 24-bit 44.1 kHz → Old Sink")
        } else {
            #expect(session.captureModel.status == session.output.sourceToSinkWaitingStatus)
        }
    }

    @Test(arguments: [
        (localRenderer: true, wantFailed: true),
        (localRenderer: false, wantFailed: false),
    ])
    func localRendererHopErrorWritesTheFailedLine(_ c: (localRenderer: Bool, wantFailed: Bool)) {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(c.localRenderer ? .localRenderer : .localDAC)
        session.output.setMonitorLive(true)
        session.captureModel.status = "Streaming 24-bit 44.1 kHz → Mojo 2"
        session.output.noteLocalRendererHopError("Local renderer has no Local DAC to take exclusive")
        if c.wantFailed {
            #expect(session.captureModel.status.hasPrefix("Renderer failed"))
            #expect(!session.output.monitorLive)
            #expect(session.lan.dlnaStatus.kind == Int32(quantapDLNATransportFailed))
        } else {
            #expect(session.captureModel.status == "Streaming 24-bit 44.1 kHz → Mojo 2")
            #expect(session.output.monitorLive)
        }
    }

    @Test(arguments: [
        (monitor: false, idle: true, wantStart: false, wantLive: false, wantSink: "Living Room"),
        (monitor: false, idle: false, wantStart: true, wantLive: true, wantSink: "Living Room"),
        (monitor: true, idle: true, wantStart: true, wantLive: true, wantSink: "Mojo 2"),
        (monitor: true, idle: false, wantStart: true, wantLive: true, wantSink: "Living Room and Mojo 2"),
    ])
    func idleRemoteHTTPKeepsStartAndLiveStatusHonest(
        _ c: (monitor: Bool, idle: Bool, wantStart: Bool, wantLive: Bool, wantSink: String)
    ) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.setSelectedMonitorID(42)
        session.devices.monitorOutputName = "Mojo 2"
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(c.monitor)
        session.output.rendererReady = true
        session.output.serverReady = true
        session.lan.remoteCaps = c.idle
            ? RendererCapabilities(rates: [44_100], bitDepths: [16], channels: 2)
            : RendererCapabilities(rates: [44_100, 176_400], bitDepths: [16, 24], channels: 2)
        session.music.lastMusicFormat = StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)
        session.lan.setDLNAStatus(.playing)
        session.telemetry.httpClientCount = 1
        session.output.noteRemoteHTTPClients(1)
        session.setIsStreaming(true)
        session.phase = .playing
        session.captureModel.status = "Opening \(c.wantSink)…"
        var liveChrome = QuantapSourceToSinkDACChrome()
        liveChrome.playing = 1
        liveChrome.live = c.monitor ? 1 : 0
        #expect(session.output.httpSinkIdle == c.idle)
        if !c.monitor {
            #expect(session.output.canStartTap == c.wantStart)
        }
        #expect(session.output.outputSinkName == c.wantSink)
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: liveChrome, syncMenuBar: false)
        if c.wantLive {
            #expect(session.captureModel.status == session.output.sourceToSinkLiveStatus)
            #expect(session.captureModel.status.contains(c.wantSink))
        } else {
            #expect(session.captureModel.status != session.output.sourceToSinkLiveStatus)
        }
        if c.idle, !c.monitor {
            #expect(!session.output.playBindNeeded)
        }
    }

    @Test(arguments: [
        (remote: true, monitor: true, wantStreaming: true),
        (remote: true, monitor: false, wantStreaming: true),
        (remote: false, monitor: true, wantStreaming: false),
    ])
    func monitorUnplugKeepsRemoteStreamingWhenNoDACRemains(
        _ c: (remote: Bool, monitor: Bool, wantStreaming: Bool)
    ) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.setSelectedMonitorID(42)
        session.devices.monitorOutputName = "Mojo 2"
        session.devices.monitorDevices = []
        if c.remote {
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Living Room",
                location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
                controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
                connectionManagerURL: nil,
                kind: .remoteRenderer,
                udn: "uuid:living-room"
            ))
            session.lan.setOutputModeState(.remoteRenderer)
            session.lan.setLANMonitorEnabledState(c.monitor)
        } else {
            session.lan.setOutputModeState(.localDAC)
        }
        session.setIsStreaming(true)
        session.phase = .playing
        await session.devices.handleMonitorUnplugged(replacement: 0)
        #expect(session.isStreaming == c.wantStreaming)
        if c.remote, c.monitor {
            #expect(!session.output.monitorLive)
        }
    }

    @Test(arguments: [
        (remote: false, monitor: true),
        (remote: true, monitor: false),
        (remote: true, monitor: true),
    ])
    func nativePlayingDropClearsListenLatches(_ c: (remote: Bool, monitor: Bool)) async throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.monitorOutputName = "Mojo 2"
        if c.remote {
            try session.lan.setSelectedRenderer(DLNARenderer(
                name: "Living Room",
                location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
                controlURL: nil,
                connectionManagerURL: nil,
                kind: .remoteRenderer,
                udn: "uuid:living-room"
            ))
            session.lan.setOutputModeState(.remoteRenderer)
            session.lan.setLANMonitorEnabledState(c.monitor)
            session.lan.setDLNAStatus(.playing)
            session.telemetry.httpClientCount = 1
        } else {
            session.lan.setOutputModeState(.localDAC)
        }
        session.setIsStreaming(true)
        session.phase = .playing
        session.output.setMonitorLive(true)
        session.output.rendererConnected = true
        session.output.noteRemoteHTTPClients(1)
        session.captureModel.status = session.output.sourceToSinkLiveStatus
        var stoppedChrome = QuantapSourceToSinkDACChrome()
        stoppedChrome.playing = 0
        session.analyser.applySourceToSinkOpeningChrome(dacChrome: stoppedChrome, syncMenuBar: false)
        #expect(!session.isStreaming)
        #expect(session.phase == .monitoring)
        #expect(!session.output.monitorLive)
        #expect(!session.output.rendererConnected)
        #expect(!session.output.remoteHTTPSawGet)
        #expect(session.output.chromeListenStopTask.isRunning)
        #expect(session.captureModel.status == session.output.monitoringStartStatus)
        await session.output.joinChromeListenStop()
    }

    @Test(arguments: [
        (monitor: false, clients: 0, wantMonitorLive: false),
        (monitor: false, clients: 1, wantMonitorLive: true),
        (monitor: true, clients: 0, wantMonitorLive: true),
        (monitor: true, clients: 1, wantMonitorLive: true),
    ])
    func remoteOnlyMonitorLiveFollowsHTTPGet(
        _ c: (monitor: Bool, clients: Int, wantMonitorLive: Bool)
    ) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.devices.monitorOutputName = "Mojo 2"
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(c.monitor)
        session.lan.setDLNAStatus(.playing)
        session.setIsStreaming(true)
        session.output.setMonitorLive(true)
        session.telemetry.httpClientCount = c.clients
        session.output.noteRemoteHTTPClients(c.clients)
        #expect(session.output.monitorLive == c.wantMonitorLive)
    }

    @Test(arguments: [
        (monitor: false, wantMonitorLive: false),
        (monitor: true, wantMonitorLive: true),
    ])
    func remoteRendererSwitchClearsRemoteOnlyLiveLatch(_ c: (monitor: Bool, wantMonitorLive: Bool)) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(c.monitor)
        session.output.setMonitorLive(true)
        session.output.setRemoteHTTPSawGet(true)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Kitchen",
            location: #require(URL(string: "http://192.168.1.51:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.51:8200/ctl"),
            connectionManagerURL: nil,
            kind: .remoteRenderer,
            udn: "uuid:kitchen"
        ))
        #expect(!session.output.remoteHTTPSawGet)
        #expect(session.output.monitorLive == c.wantMonitorLive)
    }

    @Test func localDACLiveFollowsHALNotALeftoverDeadline() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        session.devices.setSelectedMonitorID(42)
        #expect(!session.output.sourceToSinkLive)
        #expect(!session.volume.isRendererLive)
    }

    @Test(arguments: [
        (monitor: true, loaded: false, percent: 40, dacAtCap: true, wantBlocked: true),
        (monitor: true, loaded: true, percent: 40, dacAtCap: true, wantBlocked: false),
        (monitor: true, loaded: true, percent: 100, dacAtCap: true, wantBlocked: true),
        (monitor: true, loaded: false, percent: 40, dacAtCap: false, wantBlocked: false),
        (monitor: false, loaded: false, percent: 40, dacAtCap: false, wantBlocked: true),
        (monitor: false, loaded: true, percent: 40, dacAtCap: false, wantBlocked: false),
        (monitor: false, loaded: true, percent: 100, dacAtCap: false, wantBlocked: true),
    ])
    func louderNudgeWaitsForRemoteVolumeLoad(
        _ c: (monitor: Bool, loaded: Bool, percent: Int, dacAtCap: Bool, wantBlocked: Bool)
    ) throws {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        try session.lan.setSelectedRenderer(DLNARenderer(
            name: "Living Room",
            location: #require(URL(string: "http://192.168.1.50:8200/desc.xml")),
            controlURL: URL(string: "http://192.168.1.50:8200/ctl"),
            connectionManagerURL: nil,
            renderingControlURL: URL(string: "http://192.168.1.50:8200/RenderingControl/ctrl"),
            kind: .remoteRenderer,
            udn: "uuid:living-room"
        ))
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(c.monitor)
        session.devices.setSelectedMonitorID(42)
        session.volume.outputVolume = c.dacAtCap ? 1 : 0.2
        session.volume.remoteRendererVolumePercent = c.percent
        session.volume.remoteRendererVolumeLoaded = c.loaded
        #expect(session.showsDAC == c.monitor)
        #expect(session.showsRemoteRendererVolume)
        #expect(session.volume.louderOutputNudgeBlocked == c.wantBlocked)
    }
}
