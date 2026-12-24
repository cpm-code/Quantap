import CoreAudio
import Foundation
import Observation

@MainActor
@Observable
final class SessionOutputController {
    @ObservationIgnored weak var session: StreamSession!
    @ObservationIgnored var capsHandshakeGeneration: UInt64 = 0
    @ObservationIgnored private(set) lazy var chromeListenStopTask = LatestTask(bag: session.teardownBag, key: "chromeListenStop")
    @ObservationIgnored private(set) lazy var playRemoteHTTPTask = LatestTask(bag: session.teardownBag, key: "playRemoteHTTP")
    @ObservationIgnored private(set) lazy var armRendererURITask = LatestTask(bag: session.teardownBag, key: "armRendererURI")
    @ObservationIgnored private(set) lazy var listenTransitionTask = LatestTask(bag: session.teardownBag, key: "listenTransition")

    var isStartingStreaming = false

    var rendererCaps = RendererCapabilities.unknown
    var rendererCapsLabel = "—"
    var pipeCeiling = PipeCeiling.unknown
    var rendererReady = false
    var serverReady = false
    var rendererConnected = false
    var monitorLive = false
    var remoteHTTPSawGet = false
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
        if !session.isStreaming || !session.usesHTTPOut {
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
    }

    func beginChromeListenStop() {
        cancelBindTask()
        playRemoteHTTPTask.cancel()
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
        let allowed = session.output.canStartTap(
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
        session.analyser.httpIdleCause(for: session.playbackEngine.effectiveSourceFormat).isIdle
    }

    var httpSinkIdleReason: String {
        RemoteHTTPIdleGate.chrome(session.analyser.remoteHTTPIdleFacts(for: session.playbackEngine.effectiveSourceFormat)) ?? ""
    }

    var armedSinkChrome: OutputSinkChrome.Armed {
        OutputSinkChrome.Armed(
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
            isStreaming: session.isStreaming,
            monitorLive: monitorLive,
            dacLive: dacLive,
            remotePlaying: session.lan.dlnaStatus == .playing,
            httpSinkIdle: httpSinkIdle,
            httpClients: session.telemetry.httpClientCount,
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
        session.lan.dlnaStatus = transport ?? .failed(message)
        session.captureModel.status = OutputSinkChrome.sinkFailedLine(
            usesRemoteHTTP: session.usesRemoteHTTP,
            usesLocalRenderer: session.usesLocalRenderer,
            message: message
        )
    }

    func noteLocalRendererHopError(_ message: String) {
        guard session.usesLocalRenderer else { return }
        noteSinkFailure(message)
        monitorLive = false
    }
}
