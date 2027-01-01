import CoreAudio
import Foundation
import Observation

@MainActor
@Observable
final class SessionOutputController {
    @ObservationIgnored weak var session: StreamSession?
    @ObservationIgnored var capsHandshakeGeneration: UInt64 = 0
    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    @ObservationIgnored private(set) lazy var chromeListenStopTask = LatestTask(bag: teardownBag, key: "chromeListenStop")
    @ObservationIgnored private(set) lazy var playRemoteHTTPTask = LatestTask(bag: teardownBag, key: "playRemoteHTTP")
    @ObservationIgnored private(set) lazy var armRendererURITask = LatestTask(bag: teardownBag, key: "armRendererURI")
    @ObservationIgnored private(set) lazy var listenTransitionTask = LatestTask(bag: teardownBag, key: "listenTransition")

    deinit {
        teardownBag.tearDown()
    }

    private(set) var isStartingStreaming = false

    func setIsStartingStreaming(_ value: Bool) {
        guard isStartingStreaming != value else { return }
        isStartingStreaming = value
    }

    var rendererCaps = RendererCapabilities.unknown
    var rendererCapsLabel = "—"
    var pipeCeiling = PipeCeiling.unknown
    var rendererReady = false
    var serverReady = false
    var rendererConnected = false
    private(set) var monitorLive = false

    func setMonitorLive(_ value: Bool) {
        guard monitorLive != value else { return }
        monitorLive = value
    }

    private(set) var remoteHTTPSawGet = false

    func setRemoteHTTPSawGet(_ value: Bool) {
        guard remoteHTTPSawGet != value else { return }
        remoteHTTPSawGet = value
    }

    @ObservationIgnored var appleMusicCapturePrepared = false
    @ObservationIgnored var didRestoreRoutingOnQuit = false

    func canStartTap(
        selectedMonitorID: AudioObjectID,
        usesLocalRenderer: Bool,
        usesRemoteHTTP: Bool,
        selectedIsRemoteRenderer: Bool,
        isLocalDACMode: Bool,
        outputIsUnsafe: Bool = false
    ) -> Bool {
        quantap_output_policy_can_start_tap(
            rendererReady ? 1 : 0,
            selectedMonitorID != 0 ? 1 : 0,
            serverReady ? 1 : 0,
            rendererConnected ? 1 : 0,
            usesLocalRenderer ? 1 : 0,
            usesRemoteHTTP ? 1 : 0,
            selectedIsRemoteRenderer ? 1 : 0,
            isLocalDACMode ? 1 : 0,
            outputIsUnsafe ? 1 : 0
        ) != 0
    }

    func resetReadiness() {
        rendererCaps = .unknown
        rendererCapsLabel = "—"
        pipeCeiling = .unknown
        rendererReady = false
        serverReady = false
        rendererConnected = false
        monitorLive = false
        remoteHTTPSawGet = false
    }

    func noteRemoteHTTPClients(_ count: Int) {
        guard let session, session.isStreaming, session.usesHTTPOut else {
            remoteHTTPSawGet = false
            return
        }
        if count > 0 {
            remoteHTTPSawGet = true
        }
        if session.usesRemoteHTTP, !session.usesLocalDAC {
            monitorLive = count > 0 && session.lan.dlnaStatus == .playing
        }
    }

    func noteStreamingStopped() {
        monitorLive = false
        rendererConnected = false
        remoteHTTPSawGet = false
        session?.music.clearConfirmedMusicBits()
    }

    func beginChromeListenStop() {
        cancelBindTask()
        armRendererURITask.cancel()
        playRemoteHTTPTask.cancel()
        session?.transitions.cancel(lane: .remoteTransport)
        noteStreamingStopped()
        chromeListenStopTask.run { [weak self] _ in
            guard let self else { return }
            await stopHTTPRendererTransport()
        }
    }

    func joinChromeListenStop() async {
        await chromeListenStopTask.join()
    }

    func stopHTTPRendererTransportJoiningChrome() async {
        if chromeListenStopTask.isRunning {
            await joinChromeListenStop()
            return
        }
        await stopHTTPRendererTransport()
    }
}

extension SessionOutputController {
    var canStartTap: Bool {
        guard let session else { return false }
        let allowed = canStartTap(
            selectedMonitorID: session.devices.selectedMonitorID,
            usesLocalRenderer: session.usesLocalRenderer,
            usesRemoteHTTP: session.usesRemoteHTTP,
            selectedIsRemoteRenderer: session.lan.selectedRenderer?.isRemoteRenderer == true,
            isLocalDACMode: session.isLocalDACMode,
            outputIsUnsafe: session.devices.selectedMonitorOutputIsUnsafe()
        )
        if allowed, session.usesRemoteHTTP, !session.usesLocalDAC, httpSinkIdle { return false }
        return allowed
    }

    var httpSinkIdle: Bool {
        guard let session else { return true }
        return session.analyser.httpIdleCause(for: session.playbackEngine.effectiveSourceFormat).isIdle
    }

    var httpSinkIdleReason: String {
        guard let session else { return "" }
        return RemoteHTTPIdleGate.chrome(session.analyser.remoteHTTPIdleFacts(for: session.playbackEngine.effectiveSourceFormat)) ?? ""
    }

    var armedSinkChrome: OutputSinkChrome.Armed {
        guard let session else {
            return OutputSinkChrome.Armed(
                usesLocalDAC: false,
                usesRemoteHTTP: false,
                usesLocalRenderer: false,
                rendererName: "",
                monitorOutputName: ""
            )
        }
        return OutputSinkChrome.Armed(
            usesLocalDAC: session.usesLocalDAC,
            usesRemoteHTTP: session.usesRemoteHTTP,
            usesLocalRenderer: session.usesLocalRenderer,
            rendererName: session.usesRemoteHTTP ? (session.lan.selectedRenderer?.name ?? "") : "",
            monitorOutputName: session.devices.monitorOutputName
        )
    }

    func listenSnapshot(dacLive: Bool = false) -> OutputSinkChrome.Listen {
        OutputSinkChrome.Listen(
            armed: armedSinkChrome,
            isStreaming: session?.isStreaming ?? false,
            monitorLive: monitorLive,
            dacLive: dacLive,
            remotePlaying: session?.lan.dlnaStatus == .playing,
            httpSinkIdle: httpSinkIdle,
            httpClients: session?.telemetry.httpClientCount ?? 0,
            remoteHTTPSawGet: remoteHTTPSawGet
        )
    }

    var outputSinkName: String {
        OutputSinkChrome.sinkName(armedSinkChrome, httpSinkIdle: httpSinkIdle)
    }

    var monitoringStartStatus: String {
        canStartTap
            ? OutputSinkChrome.monitoringLine(sinkName: outputSinkName)
            : OutputSinkChrome.startBlockedLine
    }

    var openingSinkStatus: String {
        OutputSinkChrome.openingLine(sinkName: outputSinkName)
    }

    var playBindNeeded: Bool {
        OutputSinkChrome.playBindNeeded(listenSnapshot())
    }

    var remoteSinkReady: Bool {
        OutputSinkChrome.remoteSinkReady(listenSnapshot())
    }

    func applyListenStatus(dacLive: Bool) {
        guard let session else { return }
        switch OutputSinkChrome.statusMove(
            current: session.captureModel.status,
            listen: listenSnapshot(dacLive: dacLive)
        ) {
        case .live:
            session.setIfChanged(\.captureModel.status, sourceToSinkLiveStatus)
        case .waiting:
            session.setIfChanged(\.captureModel.status, sourceToSinkWaitingStatus)
        case .unchanged:
            break
        }
    }

    func noteSinkFailure(_ message: String, transport: DLNATransportStatus? = nil) {
        guard let session else { return }
        session.lan.setDLNAStatus(transport ?? .failed(message))
        session.captureModel.status = OutputSinkChrome.sinkFailedLine(
            usesRemoteHTTP: session.usesRemoteHTTP,
            usesLocalRenderer: session.usesLocalRenderer,
            message: message
        )
    }

    func noteLocalRendererHopError(_ message: String) {
        guard let session, session.usesLocalRenderer else { return }
        noteSinkFailure(message)
        monitorLive = false
    }
}
