import CoreAudio
import Foundation
import Observation

@MainActor
@Observable
final class SessionOutputController {
    @ObservationIgnored weak var session: StreamSession!
    @ObservationIgnored var capsHandshakeGeneration: UInt64 = 0

    var rendererCaps = RendererCapabilities.unknown
    var rendererCapsLabel = "—"
    var pipeCeiling = PipeCeiling.unknown
    var rendererReady = false
    var serverReady = false
    var rendererConnected = false
    var monitorLive = false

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
    }
}

extension SessionOutputController {
    var canStartTap: Bool {
        session.output.canStartTap(
            selectedMonitorID: session.devices.selectedMonitorID,
            usesLocalRenderer: session.usesLocalRenderer,
            usesRemoteHTTP: session.usesRemoteHTTP,
            selectedIsRemoteRenderer: session.lan.selectedRenderer?.isRemoteRenderer == true,
            isLocalDACMode: session.isLocalDACMode,
            outputIsUnsafe: session.devices.selectedMonitorOutputIsUnsafe()
        )
    }

    var httpSinkIdle: Bool {
        session.analyser.httpIdleCause(for: session.music.lastMusicFormat).isIdle
    }

    var httpSinkIdleReason: String {
        RemoteHTTPIdleGate.chrome(session.analyser.remoteHTTPIdleFacts(for: session.music.lastMusicFormat)) ?? ""
    }
}
